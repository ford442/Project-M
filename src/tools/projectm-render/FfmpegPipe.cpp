#include "FfmpegPipe.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace {

/// A name that starts with '-' or looks like a protocol ("a:b.mp4") is still a file to ffmpeg.
auto FileArgument(const std::string& path) -> std::string
{
    return "file:" + path;
}

auto Arguments(const char* program, const FfmpegPipe::Job& job) -> std::vector<std::string>
{
    std::vector<std::string> arguments{
        program, "-hide_banner", "-loglevel", "error", "-nostdin", "-y",
        "-f", "rawvideo", "-pix_fmt", "rgba",
        "-s", std::to_string(job.width) + "x" + std::to_string(job.height),
        "-r", std::to_string(job.fps), "-i", "pipe:0"};
    if (!job.audio.empty())
    {
        // Cut at the last frame; a song that ends earlier leaves the rest silent.
        arguments.insert(arguments.end(), {"-i", FileArgument(job.audio), "-map", "0:v:0", "-map", "1:a:0", "-c:a", "aac", "-b:a", "192k"});
        arguments.insert(arguments.end(), {"-t", std::to_string(static_cast<double>(job.frames) / job.fps)});
    }
    // Rows come bottom first. Players take HD video for BT.709, which is not what ffmpeg converts to by itself.
    arguments.insert(arguments.end(), {"-vf", "vflip,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
                                       "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
                                       "-c:v", "libx264", "-crf", "18", "-movflags", "+faststart", "-f", "mp4", FileArgument(job.output)});
    return arguments;
}

} // namespace

FfmpegPipe::~FfmpegPipe()
{
    if (m_process > 0)
    {
        Finish(false);
    }
}

auto FfmpegPipe::Start(const Job& job) -> bool
{
    const char* program = std::getenv("FFMPEG");
    if (program == nullptr || *program == '\0')
    {
        program = "ffmpeg";
    }

    // Close-on-exec, or the child would hold the write end and never see the end of the frames.
    int ends[2]{-1, -1};
    if (pipe(ends) != 0)
    {
        std::fprintf(stderr, "projectm-render: could not create a pipe: %s\n", std::strerror(errno));
        return false;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);

    std::vector<std::string> arguments = Arguments(program, job);
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (auto& argument : arguments)
    {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[0], STDIN_FILENO);
    pid_t process{-1};
    const int error = posix_spawnp(&process, program, &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[0]);
    if (error != 0)
    {
        close(ends[1]);
        std::fprintf(stderr, "projectm-render: --mp4 needs ffmpeg, and '%s' could not be started: %s\n", program, std::strerror(error));
        return false;
    }

    // An ffmpeg that stops early must be a failed write, not the end of this process.
    std::signal(SIGPIPE, SIG_IGN);
    m_output = job.output;
    m_process = process;
    m_input = ends[1];
    return true;
}

auto FfmpegPipe::Write(const unsigned char* data, size_t size) -> bool
{
    while (size > 0)
    {
        const ssize_t written = write(m_input, data, size);
        if (written < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            std::fprintf(stderr, "projectm-render: ffmpeg stopped taking frames: %s\n", std::strerror(errno));
            m_stopped = true;
            return false;
        }
        data += written;
        size -= static_cast<size_t>(written);
    }
    return true;
}

auto FfmpegPipe::Finish(bool keep) -> bool
{
    // One that stopped by itself may never have touched the file, so what is there is not ours to remove.
    const bool discard = !keep && !m_stopped;
    if (discard)
    {
        kill(m_process, SIGKILL);
    }
    close(m_input);
    m_input = -1;
    int status{0};
    while (waitpid(m_process, &status, 0) < 0 && errno == EINTR)
    {
    }
    m_process = -1;
    if (discard)
    {
        std::remove(m_output.c_str());
        return true;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    {
        std::fprintf(stderr, "projectm-render: ffmpeg failed, so %s is not complete\n", m_output.c_str());
        return false;
    }
    return true;
}
