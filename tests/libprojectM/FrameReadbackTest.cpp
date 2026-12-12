/**
 * @file FrameReadbackTest.cpp
 * @brief projectm_readback_*(): frames read back through the pack-buffer ring are the frames a
 *        synchronous glReadPixels() sees, in submission order, and a full ring drops instead of
 *        waiting. Also projectm_set_rhythm_transport() through a real instance.
 */

#include "HeadlessGlContext.hpp"
#include "TestGl.hpp"

#include <gtest/gtest.h>

#include <projectM-4/frame_readback.h>
#include <projectM-4/offline_render.h>
#include <projectM-4/projectM.h>
#include <projectM-4/rhythm.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kWidth = 64;
constexpr int kHeight = 48; // Not square, so a transposed or mis-strided copy shows.
constexpr size_t kBytes = static_cast<size_t>(kWidth) * kHeight * 4;

class FrameReadbackTest : public ::testing::Test
{
protected:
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
        glGenTextures(1, &m_texture);
        glBindTexture(GL_TEXTURE_2D, m_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kWidth, kHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &m_framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        m_instance = projectm_create();
        if (m_instance == nullptr)
        {
            GTEST_SKIP() << "projectm_create() is unavailable with this context";
        }
        projectm_set_seed(m_instance, 3);
        projectm_set_window_size(m_instance, kWidth, kHeight);
        projectm_set_preset_duration(m_instance, 3600.0);
        projectm_load_preset_file(m_instance, (std::string(PROJECTM_PRESET_TESTS_DIR) + "/300-beatdetect-bassmidtreb.milk").c_str(), false);
    }

    void TearDown() override
    {
        if (m_instance != nullptr)
        {
            projectm_destroy(m_instance);
        }
        if (m_context && m_context->Valid())
        {
            glDeleteFramebuffers(1, &m_framebuffer);
            glDeleteTextures(1, &m_texture);
        }
    }

    void RenderFrame(int frame)
    {
        std::vector<float> samples(735 * 2);
        for (size_t i = 0; i < 735; i++)
        {
            samples[i * 2] = 0.7f * static_cast<float>(std::sin(0.03 * static_cast<double>(frame * 735 + static_cast<int>(i))));
            samples[i * 2 + 1] = samples[i * 2];
        }
        ASSERT_TRUE(projectm_render_offline_frame(m_instance, samples.data(), 735, frame / 60.0, m_framebuffer));
    }

    auto ReadPixelsNow() -> std::vector<uint8_t>
    {
        std::vector<uint8_t> pixels(kBytes);
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return pixels;
    }

    /// Polls without waiting until the oldest frame arrives (the fence flushes itself).
    auto AcquireSoon(std::vector<uint8_t>& out, uint32_t flags, projectm_readback_frame_info& info) -> bool
    {
        out.assign(kBytes, 0);
        info = {};
        info.struct_size = sizeof(info);
        for (int attempt = 0; attempt < 2000; attempt++)
        {
            if (projectm_readback_acquire(m_instance, out.data(), out.size(), flags, &info))
            {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }

    std::unique_ptr<libprojectM::Test::HeadlessGlContext> m_context;
    GLuint m_texture{0};
    GLuint m_framebuffer{0};
    projectm_handle m_instance{nullptr};
};

auto FlipRows(const std::vector<uint8_t>& image) -> std::vector<uint8_t>
{
    const size_t stride = static_cast<size_t>(kWidth) * 4;
    std::vector<uint8_t> flipped(image.size());
    for (int row = 0; row < kHeight; row++)
    {
        std::copy_n(image.begin() + static_cast<std::ptrdiff_t>(row * stride), stride,
                    flipped.begin() + static_cast<std::ptrdiff_t>((kHeight - 1 - row) * stride));
    }
    return flipped;
}

} // namespace

TEST_F(FrameReadbackTest, FramesArriveInOrderAndMatchASynchronousRead)
{
    EXPECT_EQ(projectm_readback_get_depth(m_instance), 3U);
    EXPECT_EQ(projectm_readback_pending(m_instance), 0U);

    std::vector<std::vector<uint8_t>> expected;
    for (int frame = 0; frame < 3; frame++)
    {
        RenderFrame(frame);
        expected.push_back(ReadPixelsNow());
        ASSERT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 100 + static_cast<uint64_t>(frame)));
    }
    EXPECT_NE(expected[0], expected[2]) << "the preset should change between frames";
    EXPECT_EQ(projectm_readback_pending(m_instance), 3U);
    EXPECT_EQ(projectm_readback_next_size(m_instance), kBytes);

    std::vector<uint8_t> pixels;
    projectm_readback_frame_info info{};
    ASSERT_TRUE(AcquireSoon(pixels, 0, info));
    EXPECT_EQ(info.struct_size, sizeof(info));
    EXPECT_EQ(info.width, static_cast<uint32_t>(kWidth));
    EXPECT_EQ(info.height, static_cast<uint32_t>(kHeight));
    EXPECT_EQ(info.tag, 100U);
    EXPECT_EQ(info.sequence, 0U);
    EXPECT_EQ(pixels, expected[0]) << "bottom row first, as read";

    ASSERT_TRUE(AcquireSoon(pixels, PROJECTM_READBACK_TOP_ROW_FIRST, info));
    EXPECT_EQ(info.tag, 101U);
    EXPECT_EQ(pixels, FlipRows(expected[1])) << "top row first";

    ASSERT_TRUE(projectm_readback_acquire(m_instance, pixels.data(), pixels.size(), PROJECTM_READBACK_WAIT, &info));
    EXPECT_EQ(info.tag, 102U);
    EXPECT_EQ(info.sequence, 2U);
    EXPECT_EQ(pixels, expected[2]);

    EXPECT_EQ(projectm_readback_pending(m_instance), 0U);
    EXPECT_FALSE(projectm_readback_acquire(m_instance, pixels.data(), pixels.size(), PROJECTM_READBACK_WAIT, &info)) << "nothing pending";
}

TEST_F(FrameReadbackTest, AFullRingDropsInsteadOfWaiting)
{
    ASSERT_TRUE(projectm_readback_set_depth(m_instance, 2));
    RenderFrame(0);
    EXPECT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 1));
    EXPECT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 2));
    EXPECT_FALSE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 3)) << "both slots busy";
    EXPECT_FALSE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 4));

    std::vector<uint8_t> pixels(kBytes);
    projectm_readback_frame_info info{};
    info.struct_size = sizeof(info);
    ASSERT_TRUE(projectm_readback_acquire(m_instance, pixels.data(), pixels.size(), PROJECTM_READBACK_WAIT, &info));
    EXPECT_EQ(info.tag, 1U);
    EXPECT_EQ(info.dropped, 2U);
    EXPECT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 5)) << "a slot is free again";
}

TEST_F(FrameReadbackTest, RefusesBadArgumentsAndKeepsTheFrame)
{
    EXPECT_FALSE(projectm_readback_set_depth(m_instance, 0));
    EXPECT_FALSE(projectm_readback_set_depth(m_instance, 9));
    EXPECT_EQ(projectm_readback_get_depth(m_instance), 3U);
    EXPECT_FALSE(projectm_readback_submit(m_instance, m_framebuffer, 0, kHeight, 0));
    EXPECT_FALSE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, 20000, 0));

    RenderFrame(0);
    ASSERT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 9));
    std::vector<uint8_t> small(kBytes - 1);
    EXPECT_FALSE(projectm_readback_acquire(m_instance, small.data(), small.size(), PROJECTM_READBACK_WAIT, nullptr));
    EXPECT_FALSE(projectm_readback_acquire(m_instance, nullptr, kBytes, PROJECTM_READBACK_WAIT, nullptr));
    EXPECT_EQ(projectm_readback_pending(m_instance), 1U) << "a refused acquire keeps the frame";

    // An old caller's shorter info struct gets only the fields it knows.
    struct {
        uint32_t struct_size;
        uint32_t width;
        uint32_t height;
        uint32_t canary;
    } shortInfo{static_cast<uint32_t>(sizeof(uint32_t) * 3), 0, 0, 0xABCDEFU};
    std::vector<uint8_t> pixels(kBytes);
    ASSERT_TRUE(projectm_readback_acquire(m_instance, pixels.data(), pixels.size(), PROJECTM_READBACK_WAIT,
                                          reinterpret_cast<projectm_readback_frame_info*>(&shortInfo)));
    EXPECT_EQ(shortInfo.struct_size, sizeof(uint32_t) * 3);
    EXPECT_EQ(shortInfo.width, static_cast<uint32_t>(kWidth));
    EXPECT_EQ(shortInfo.height, static_cast<uint32_t>(kHeight));
    EXPECT_EQ(shortInfo.canary, 0xABCDEFU);

    // Changing the depth discards frames in flight; destroying the instance frees the ring.
    ASSERT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 10));
    ASSERT_TRUE(projectm_readback_set_depth(m_instance, 4));
    EXPECT_EQ(projectm_readback_pending(m_instance), 0U);
    ASSERT_TRUE(projectm_readback_submit(m_instance, m_framebuffer, kWidth, kHeight, 11));
}

// The C API end of the host transport: offline frames on a fixed tempo report exactly the
// transport's beat grid (the grid a plugin's transport-synced output is checked against).
TEST_F(FrameReadbackTest, RhythmTransportDrivesTheBeatGrid)
{
    projectm_rhythm_transport transport{};
    transport.struct_size = sizeof(transport);
    transport.bpm = 150.0;
    transport.beats_per_bar = 4;
    transport.playing = 1;

    std::vector<uint64_t> beats;
    for (int frame = 0; frame <= 240; frame++)
    {
        transport.beat_position = frame / 60.0 * 150.0 / 60.0;
        ASSERT_TRUE(projectm_set_rhythm_transport(m_instance, &transport));
        EXPECT_TRUE(projectm_has_rhythm_transport(m_instance));
        RenderFrame(frame);

        projectm_rhythm_info info{};
        projectm_get_rhythm_info(m_instance, &info);
        EXPECT_EQ(info.bpm, 150.0f);
        EXPECT_EQ(info.beat_index, static_cast<uint64_t>(std::floor(transport.beat_position))) << "frame " << frame;
        if (info.beat != 0)
        {
            beats.push_back(info.beat_index);
        }
    }
    // 4 s at 150 BPM: beats 1..10 each reported once.
    ASSERT_EQ(beats.size(), 10U);
    for (size_t i = 0; i < beats.size(); i++)
    {
        EXPECT_EQ(beats[i], i + 1);
    }

    ASSERT_TRUE(projectm_set_rhythm_transport(m_instance, nullptr));
    EXPECT_FALSE(projectm_has_rhythm_transport(m_instance));
}
