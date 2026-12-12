/**
 * @file HostKitThreadingTest.cpp
 * @brief Two hosts in one process, each on its own thread with its own GL context: every
 *        instance, adapter, output and transport is created, used and destroyed on a thread
 *        that is not the one that loaded the libraries, at the same time as the other, and
 *        each renders exactly what it renders alone.
 *
 * This is the situation inside a plugin host (two OBS sources, two plugin instances in a DAW):
 * libraries loaded once by the host's main thread, each instance driven by whichever render
 * or GUI thread the host gives it. SDL wants its windows created on the main thread, so the
 * contexts are made there; everything projectM is made on the workers.
 */
#include "HostKitTestSupport.hpp"

#include <projectM-4/host_kit.h>
#include <projectM-4/offline_render.h>

#include <gtest/gtest.h>

#include <cmath>
#include <thread>
#include <vector>

namespace {

constexpr int kWidth = 48;
constexpr int kHeight = 32;
constexpr int kFrames = 24;

struct HostRun {
    std::vector<uint64_t> hashes; //!< Per rendered frame, of the BGRA output.
    bool ran{false};
};

/// One complete host session: everything created, used and destroyed in this call.
auto RunHost(uint32_t seed, uint32_t sampleRate) -> HostRun
{
    HostRun run;
    HostKitTest::Framebuffer framebuffer(kWidth, kHeight);
    projectm_handle instance = HostKitTest::CreateInstance(kWidth, kHeight, seed);
    if (instance == nullptr)
    {
        return run;
    }
    auto* audio = projectm_host_audio_create(sampleRate, 2, 0);
    auto* output = projectm_host_output_create(PROJECTM_HOST_PIXEL_BGRA8);
    auto* transport = projectm_host_transport_create();

    const uint32_t framesPerVideoFrame = sampleRate / 60;
    std::vector<float> block(framesPerVideoFrame * 2);
    std::vector<float> engineAudio(4096 * 2);
    for (int frame = 0; frame < kFrames; frame++)
    {
        // The "audio thread" half, here inline so the run is deterministic.
        for (uint32_t i = 0; i < framesPerVideoFrame; i++)
        {
            const double t = static_cast<double>(frame * framesPerVideoFrame + i) / sampleRate;
            block[i * 2] = 0.7f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * (60.0 + seed * 40.0) * t));
            block[i * 2 + 1] = block[i * 2];
        }
        projectm_host_audio_push_interleaved(audio, block.data(), PROJECTM_HOST_SAMPLE_FLOAT32, framesPerVideoFrame);
        projectm_host_transport_publish(transport, 124.0, frame * 124.0 / 3600.0, 0.0, 4, true, frame / 60.0);

        // The render-thread half.
        const double now = frame / 60.0;
        projectm_host_transport_apply(transport, instance, now);
        const uint32_t count = projectm_host_audio_read(audio, engineAudio.data(), 4096);
        projectm_render_offline_frame(instance, engineAudio.data(), count, now, framebuffer.Id());
        projectm_host_output_submit(output, instance, framebuffer.Id(), kWidth, kHeight, static_cast<uint64_t>(frame));
        projectm_host_output_pump(output, instance, true);

        projectm_host_frame taken{};
        taken.struct_size = sizeof(taken);
        if (projectm_host_output_take(output, &taken) && taken.tag == static_cast<uint64_t>(frame))
        {
            run.hashes.push_back(HostKitTest::Hash(taken.planes[0], static_cast<size_t>(taken.strides[0]) * taken.height));
        }
    }

    projectm_host_transport_destroy(transport);
    projectm_host_output_destroy(output);
    projectm_host_audio_destroy(audio);
    projectm_destroy(instance);
    run.ran = true;
    return run;
}

} // namespace

TEST(HostKitThreading, TwoHostsOnTwoThreadsRenderWhatTheyRenderAlone)
{
    if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
    {
        GTEST_SKIP() << "no headless OpenGL context";
    }
    libprojectM::Test::HeadlessGlContext contextA;
    libprojectM::Test::HeadlessGlContext contextB;
    if (!contextA.Valid() || !contextB.Valid() || !contextA.InitializeGlad())
    {
        GTEST_SKIP() << "could not create two headless OpenGL contexts";
    }

    // Alone, one after the other, on the main thread.
    ASSERT_TRUE(contextA.MakeCurrent());
    const auto aloneA = RunHost(1, 48000);
    ASSERT_TRUE(contextB.MakeCurrent());
    const auto aloneB = RunHost(2, 96000);
    contextB.ReleaseCurrent();
    if (!aloneA.ran)
    {
        GTEST_SKIP() << "projectm_create() is unavailable with this context";
    }
    ASSERT_EQ(aloneA.hashes.size(), static_cast<size_t>(kFrames));
    ASSERT_EQ(aloneB.hashes.size(), static_cast<size_t>(kFrames));
    EXPECT_NE(aloneA.hashes, aloneB.hashes) << "different seeds and audio should render differently";

    // Together, each on its own worker thread with its own context.
    HostRun parallelA;
    HostRun parallelB;
    const auto worker = [](libprojectM::Test::HeadlessGlContext& context, uint32_t seed, uint32_t rate, HostRun& out) {
        if (context.MakeCurrent())
        {
            out = RunHost(seed, rate);
            context.ReleaseCurrent();
        }
        libprojectM::Test::HeadlessGlContext::ReleaseThreadResources();
    };
    std::thread threadA(worker, std::ref(contextA), 1U, 48000U, std::ref(parallelA));
    std::thread threadB(worker, std::ref(contextB), 2U, 96000U, std::ref(parallelB));
    threadA.join();
    threadB.join();

    ASSERT_TRUE(parallelA.ran);
    ASSERT_TRUE(parallelB.ran);
    EXPECT_EQ(parallelA.hashes, aloneA.hashes);
    EXPECT_EQ(parallelB.hashes, aloneB.hashes);
}
