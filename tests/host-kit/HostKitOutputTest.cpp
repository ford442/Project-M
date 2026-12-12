/**
 * @file HostKitOutputTest.cpp
 * @brief projectm_host_output_*() and projectm_host_convert_rgba(): pixel formats, the newest
 *        frame reaching the consumer, and projectm_host_transport_*() through a real instance.
 */
#include "HostKitTestSupport.hpp"

#include <projectM-4/host_kit.h>
#include <projectM-4/offline_render.h>
#include <projectM-4/rhythm.h>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <vector>

namespace {

auto Converted(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height, projectm_host_pixel_format format) -> std::vector<uint8_t>
{
    std::vector<uint8_t> out(projectm_host_converted_size(format, width, height));
    EXPECT_TRUE(projectm_host_convert_rgba(rgba.data(), width, height, format, out.data(), out.size()));
    return out;
}

} // namespace

TEST(HostKitConvert, SizesAndArguments)
{
    EXPECT_EQ(projectm_host_converted_size(PROJECTM_HOST_PIXEL_RGBA8, 3, 2), 24U);
    EXPECT_EQ(projectm_host_converted_size(PROJECTM_HOST_PIXEL_BGRA8, 3, 2), 24U);
    EXPECT_EQ(projectm_host_converted_size(PROJECTM_HOST_PIXEL_NV12, 4, 2), 8U + 4U);
    EXPECT_EQ(projectm_host_converted_size(PROJECTM_HOST_PIXEL_NV12, 3, 3), 16U + 8U) << "odd sizes round up to even";
    EXPECT_EQ(projectm_host_converted_size(PROJECTM_HOST_PIXEL_NV12, 0, 3), 0U);
    EXPECT_EQ(projectm_host_converted_size(static_cast<projectm_host_pixel_format>(9), 4, 4), 0U);

    std::vector<uint8_t> rgba(16, 0);
    std::vector<uint8_t> out(16);
    EXPECT_FALSE(projectm_host_convert_rgba(rgba.data(), 2, 2, PROJECTM_HOST_PIXEL_RGBA8, out.data(), 15));
    EXPECT_FALSE(projectm_host_convert_rgba(nullptr, 2, 2, PROJECTM_HOST_PIXEL_RGBA8, out.data(), 16));
    EXPECT_EQ(projectm_host_output_create(static_cast<projectm_host_pixel_format>(9)), nullptr);
}

TEST(HostKitConvert, BgraSwapsRedAndBlue)
{
    const std::vector<uint8_t> rgba{1, 2, 3, 4, 250, 251, 252, 253};
    EXPECT_EQ(Converted(rgba, 2, 1, PROJECTM_HOST_PIXEL_BGRA8), (std::vector<uint8_t>{3, 2, 1, 4, 252, 251, 250, 253}));
    EXPECT_EQ(Converted(rgba, 2, 1, PROJECTM_HOST_PIXEL_RGBA8), rgba);
}

// BT.709 limited range: black 16/128/128, white 235/128/128, pure red Y 63 Cb 102 Cr 240,
// pure blue Y 32 Cb 240 Cr 118. Chroma is the 2x2 block average.
TEST(HostKitConvert, Nv12UsesBt709LimitedRange)
{
    auto solid = [](uint8_t r, uint8_t g, uint8_t b) {
        std::vector<uint8_t> rgba;
        for (int i = 0; i < 4; i++)
        {
            rgba.insert(rgba.end(), {r, g, b, 255});
        }
        return Converted(rgba, 2, 2, PROJECTM_HOST_PIXEL_NV12);
    };
    EXPECT_EQ(solid(0, 0, 0), (std::vector<uint8_t>{16, 16, 16, 16, 128, 128}));
    EXPECT_EQ(solid(255, 255, 255), (std::vector<uint8_t>{235, 235, 235, 235, 128, 128}));
    EXPECT_EQ(solid(255, 0, 0), (std::vector<uint8_t>{63, 63, 63, 63, 102, 240}));
    EXPECT_EQ(solid(0, 0, 255), (std::vector<uint8_t>{32, 32, 32, 32, 240, 118}));

    // Left column white, right column black: luma per pixel, chroma neutral (grey average).
    const std::vector<uint8_t> split{255, 255, 255, 255, 0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255};
    EXPECT_EQ(Converted(split, 2, 2, PROJECTM_HOST_PIXEL_NV12), (std::vector<uint8_t>{235, 16, 235, 16, 128, 128}));

    // A 3x1 image: luma rows/columns repeat the edge to even sizes.
    const std::vector<uint8_t> odd{255, 255, 255, 255, 0, 0, 0, 255, 255, 255, 255, 255};
    const auto nv12 = Converted(odd, 3, 1, PROJECTM_HOST_PIXEL_NV12);
    ASSERT_EQ(nv12.size(), 8U + 4U);
    EXPECT_EQ(std::vector<uint8_t>(nv12.begin(), nv12.begin() + 8), (std::vector<uint8_t>{235, 16, 235, 235, 235, 16, 235, 235}));
}

class HostKitGpuTest : public ::testing::Test
{
protected:
    static constexpr int kWidth = 64;
    static constexpr int kHeight = 36;

    void SetUp() override
    {
        if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            GTEST_SKIP() << "no headless OpenGL context";
        }
        m_context = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        if (!m_context->Valid() || !m_context->InitializeGlad())
        {
            GTEST_SKIP() << "could not create a headless OpenGL context";
        }
        m_framebuffer = std::make_unique<HostKitTest::Framebuffer>(kWidth, kHeight);
        m_instance = HostKitTest::CreateInstance(kWidth, kHeight, 11);
        if (m_instance == nullptr)
        {
            GTEST_SKIP() << "projectm_create() is unavailable with this context";
        }
    }

    void TearDown() override
    {
        if (m_instance != nullptr)
        {
            projectm_destroy(m_instance);
        }
        m_framebuffer.reset();
    }

    void Render(int frame)
    {
        std::vector<float> samples(735 * 2);
        for (size_t i = 0; i < 735; i++)
        {
            samples[i * 2] = 0.6f * static_cast<float>(std::sin(0.02 * static_cast<double>(frame * 735 + static_cast<int>(i))));
            samples[i * 2 + 1] = samples[i * 2];
        }
        ASSERT_TRUE(projectm_render_offline_frame(m_instance, samples.data(), 735, frame / 60.0, m_framebuffer->Id()));
    }

    std::unique_ptr<libprojectM::Test::HeadlessGlContext> m_context;
    std::unique_ptr<HostKitTest::Framebuffer> m_framebuffer;
    projectm_handle m_instance{nullptr};
};

// The consumer gets the newest finished frame, converted, top row first; frames it never took
// are counted as replaced, and a take with nothing new returns false.
TEST_F(HostKitGpuTest, OutputDeliversTheNewestFrame)
{
    std::unique_ptr<projectm_host_output, decltype(&projectm_host_output_destroy)> output(
        projectm_host_output_create(PROJECTM_HOST_PIXEL_BGRA8), &projectm_host_output_destroy);
    ASSERT_NE(output, nullptr);

    projectm_host_frame frame{};
    frame.struct_size = sizeof(frame);
    EXPECT_FALSE(projectm_host_output_take(output.get(), &frame)) << "nothing published yet";

    std::vector<std::vector<uint8_t>> expected;
    for (int i = 0; i < 2; i++)
    {
        Render(i);
        expected.push_back(m_framebuffer->ReadTopDown());
        ASSERT_TRUE(projectm_host_output_submit(output.get(), m_instance, m_framebuffer->Id(), kWidth, kHeight, 40 + static_cast<uint64_t>(i)));
    }
    EXPECT_EQ(projectm_host_output_pump(output.get(), m_instance, true), 2U);

    ASSERT_TRUE(projectm_host_output_take(output.get(), &frame));
    EXPECT_EQ(frame.struct_size, sizeof(frame));
    EXPECT_EQ(frame.width, static_cast<uint32_t>(kWidth));
    EXPECT_EQ(frame.height, static_cast<uint32_t>(kHeight));
    EXPECT_EQ(frame.format, PROJECTM_HOST_PIXEL_BGRA8);
    EXPECT_EQ(frame.tag, 41U) << "the newest frame";
    EXPECT_EQ(frame.replaced, 1U) << "frame 40 was never taken";
    EXPECT_EQ(frame.strides[0], static_cast<uint32_t>(kWidth * 4));
    EXPECT_EQ(frame.planes[1], nullptr);
    std::vector<uint8_t> bgra(frame.planes[0], frame.planes[0] + static_cast<size_t>(kWidth) * kHeight * 4);
    EXPECT_EQ(bgra, Converted(expected[1], kWidth, kHeight, PROJECTM_HOST_PIXEL_BGRA8));

    EXPECT_FALSE(projectm_host_output_take(output.get(), &frame)) << "no new frame";
    EXPECT_EQ(projectm_host_output_pump(output.get(), m_instance, false), 0U) << "nothing submitted";
}

TEST_F(HostKitGpuTest, Nv12OutputHasTwoPlanes)
{
    std::unique_ptr<projectm_host_output, decltype(&projectm_host_output_destroy)> output(
        projectm_host_output_create(PROJECTM_HOST_PIXEL_NV12), &projectm_host_output_destroy);
    Render(0);
    const auto expected = Converted(m_framebuffer->ReadTopDown(), kWidth, kHeight, PROJECTM_HOST_PIXEL_NV12);
    ASSERT_TRUE(projectm_host_output_submit(output.get(), m_instance, m_framebuffer->Id(), kWidth, kHeight, 1));
    ASSERT_EQ(projectm_host_output_pump(output.get(), m_instance, true), 1U);
    projectm_host_frame frame{};
    frame.struct_size = sizeof(frame);
    ASSERT_TRUE(projectm_host_output_take(output.get(), &frame));
    ASSERT_NE(frame.planes[1], nullptr);
    EXPECT_EQ(frame.planes[1], frame.planes[0] + static_cast<size_t>(kWidth) * kHeight);
    EXPECT_EQ(std::vector<uint8_t>(frame.planes[0], frame.planes[0] + expected.size()), expected);
}

// The transport bridge applies what the audio thread published, extrapolated to the render
// time; a tempo becomes a hint, and "none" hands the clock back to the audio.
TEST_F(HostKitGpuTest, TransportReachesTheInstance)
{
    std::unique_ptr<projectm_host_transport, decltype(&projectm_host_transport_destroy)> transport(
        projectm_host_transport_create(), &projectm_host_transport_destroy);
    ASSERT_NE(transport, nullptr);
    EXPECT_FALSE(projectm_host_transport_apply(transport.get(), m_instance, 0.0)) << "nothing published";

    // At t = 10 s the play head is at beat 16.25 (120 BPM). Rendering at 10.5 s: beat 17.25.
    projectm_host_transport_publish(transport.get(), 120.0, 16.25, 16.0, 4, true, 10.0);
    ASSERT_TRUE(projectm_host_transport_apply(transport.get(), m_instance, 10.5));
    EXPECT_TRUE(projectm_has_rhythm_transport(m_instance));
    Render(0);
    projectm_rhythm_info info{};
    projectm_get_rhythm_info(m_instance, &info);
    EXPECT_EQ(info.bpm, 120.0f);
    EXPECT_EQ(info.beat_index, 17U);
    EXPECT_NEAR(info.beat_phase, 0.25f, 1e-4f);
    EXPECT_NEAR(info.bar_phase, 1.25f / 4.0f, 1e-4f);

    // Extrapolation stops after a second (a stalled audio thread), and a stopped transport holds.
    projectm_host_transport_publish(transport.get(), 120.0, 20.0, 20.0, 4, true, 10.0);
    ASSERT_TRUE(projectm_host_transport_apply(transport.get(), m_instance, 60.0));
    Render(1);
    projectm_get_rhythm_info(m_instance, &info);
    EXPECT_EQ(info.beat_index, 22U);
    projectm_host_transport_publish(transport.get(), 120.0, 30.5, 28.0, 4, false, 10.0);
    ASSERT_TRUE(projectm_host_transport_apply(transport.get(), m_instance, 12.0));
    Render(2);
    projectm_get_rhythm_info(m_instance, &info);
    EXPECT_EQ(info.beat_index, 30U);
    EXPECT_NEAR(info.beat_phase, 0.5f, 1e-4f);

    projectm_host_transport_publish_tempo(transport.get(), 97.0f);
    ASSERT_TRUE(projectm_host_transport_apply(transport.get(), m_instance, 13.0));
    EXPECT_FALSE(projectm_has_rhythm_transport(m_instance));
    EXPECT_EQ(projectm_get_rhythm_hint(m_instance), 97.0f);

    projectm_host_transport_publish_none(transport.get());
    ASSERT_TRUE(projectm_host_transport_apply(transport.get(), m_instance, 14.0));
    EXPECT_EQ(projectm_get_rhythm_hint(m_instance), 0.0f);
    // "None" is applied once: a hint the application sets afterwards stays.
    projectm_set_rhythm_hint(m_instance, 128.0f);
    ASSERT_TRUE(projectm_host_transport_apply(transport.get(), m_instance, 15.0));
    EXPECT_EQ(projectm_get_rhythm_hint(m_instance), 128.0f);

    EXPECT_GT(projectm_host_clock_seconds(), 0.0);
}

// Audio fed through the adapter reaches the frame like audio fed directly.
TEST_F(HostKitGpuTest, FeedHandsTheAudioToTheInstance)
{
    std::unique_ptr<projectm_host_audio, decltype(&projectm_host_audio_destroy)> audio(
        projectm_host_audio_create(48000, 2, 0), &projectm_host_audio_destroy);
    std::vector<float> block(800 * 2);
    for (size_t i = 0; i < 800; i++)
    {
        block[i * 2] = 0.8f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 110.0 * static_cast<double>(i) / 48000.0));
        block[i * 2 + 1] = block[i * 2];
    }
    for (int frame = 0; frame < 20; frame++)
    {
        ASSERT_EQ(projectm_host_audio_push_interleaved(audio.get(), block.data(), PROJECTM_HOST_SAMPLE_FLOAT32, 800), 800U);
        EXPECT_GT(projectm_host_audio_feed(audio.get(), m_instance), 700U);
        ASSERT_TRUE(projectm_render_offline_frame(m_instance, nullptr, 0, frame / 60.0, m_framebuffer->Id()));
    }
    EXPECT_EQ(projectm_host_audio_available(audio.get()), 0U);
    projectm_rhythm_info_v2 info{};
    info.struct_size = sizeof(info);
    projectm_get_rhythm_info_v2(m_instance, &info, sizeof(info));
    EXPECT_GT(info.rms, 0.1f) << "the fed audio reached the analysis";
}
