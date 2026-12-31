/**
 * @file FfmpegPipe.hpp
 * @brief Runs the installed ffmpeg and feeds it raw frames, for projectm-render --mp4.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <sys/types.h>

/// An ffmpeg process that encodes the frames written to it. projectM neither ships nor
/// links ffmpeg: it is the program named by $FFMPEG, or `ffmpeg` on the PATH.
class FfmpegPipe
{
public:
    struct Job {
        std::string output; ///< The .mp4. Replaced if it exists.
        std::string audio;  ///< The song, muxed from its start; empty for a silent file.
        int width{0};
        int height{0};
        int fps{0};
        uint64_t frames{0}; ///< How many frames will be written: where the song is cut.
    };

    FfmpegPipe() = default;

    /// Ends a process still running, as Finish(false) does.
    ~FfmpegPipe();

    FfmpegPipe(const FfmpegPipe&) = delete;
    auto operator=(const FfmpegPipe&) -> FfmpegPipe& = delete;

    /// Starts ffmpeg. False, with a message on stderr, if it is not installed.
    auto Start(const Job& job) -> bool;

    /// Writes one RGBA8 frame, bottom row first. False, with a message on stderr, once ffmpeg has gone.
    auto Write(const unsigned char* data, size_t size) -> bool;

    /// Waits for ffmpeg to finish the file. False if it failed. With @a keep false it is
    /// killed instead, and the unfinished file removed.
    auto Finish(bool keep) -> bool;

private:
    std::string m_output;
    pid_t m_process{-1};
    int m_input{-1};
    bool m_stopped{false}; ///< ffmpeg ended before the last frame.
};
