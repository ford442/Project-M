/**
 * @file RhythmInfoV2Test.cpp
 * @brief projectm_get_rhythm_info_v2(): the size-versioned rhythm getter (projectM-4/rhythm.h).
 *
 * Without GL: the argument checks. On a real GL context: v2 reports the same values as the
 * unchanged v1 getter for the fields they share, fills only as many bytes as the caller says
 * it has, and a C caller (RhythmInfoCApi.c) gets the same.
 */

#include "HeadlessGlContext.hpp"

#include <gtest/gtest.h>

#include <projectM-4/projectM.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

extern "C" int ProjectMTestRhythmInfoFromC(projectm_handle instance, projectm_rhythm_info* outV1, projectm_rhythm_info_v2* outV2);

namespace {

constexpr double kSampleRate = 44100.0;
constexpr double kFps = 60.0;
constexpr double kPi = 3.14159265358979323846;
constexpr const char* kPreset = "[preset00]\nzoom=1.0\ndecay=0.98\n";

/** The fields a host built against the first v2 header knows about end here (onset_low starts the additions). */
constexpr size_t kSharedPrefix = offsetof(projectm_rhythm_info_v2, onset_low);

void ExpectSharedFieldsEqual(const projectm_rhythm_info& v1, const projectm_rhythm_info_v2& v2)
{
    EXPECT_EQ(v1.bpm, v2.bpm);
    EXPECT_EQ(v1.beat_phase, v2.beat_phase);
    EXPECT_EQ(v1.bar_phase, v2.bar_phase);
    EXPECT_EQ(v1.confidence, v2.confidence);
    EXPECT_EQ(v1.beat_index, v2.beat_index);
    EXPECT_EQ(v1.section, v2.section);
    EXPECT_EQ(v1.section_changed, v2.section_changed);
    EXPECT_EQ(v1.beat, v2.beat);
    EXPECT_EQ(v1.bar, v2.bar);
    EXPECT_EQ(v1.beat_pulse, v2.beat_pulse);
    EXPECT_EQ(v1.onset, v2.onset);
}

} // namespace

TEST(RhythmInfoV2, StructSizeIsTheFirstMember)
{
    EXPECT_EQ(offsetof(projectm_rhythm_info_v2, struct_size), 0U);
    EXPECT_EQ(sizeof(projectm_rhythm_info_v2::struct_size), sizeof(uint32_t));
}

TEST(RhythmInfoV2, RefusesBadArguments)
{
    projectm_rhythm_info_v2 info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(projectm_get_rhythm_info_v2(nullptr, &info, sizeof(info)), 0U);
    EXPECT_EQ(info.struct_size, sizeof(info)); // Untouched.
    EXPECT_EQ(projectm_get_rhythm_info_v2(nullptr, nullptr, sizeof(info)), 0U);
    EXPECT_EQ(projectm_get_rhythm_info_v2(nullptr, &info, 0), 0U);
}

class RhythmInfoV2GpuTest : public testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            return;
        }
        s_context = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        if (!s_context->Valid() || !s_context->InitializeGlad())
        {
            s_context.reset();
        }
    }

    static void TearDownTestSuite()
    {
        s_context.reset();
    }

    void SetUp() override
    {
        if (s_context == nullptr || !s_context->MakeCurrent())
        {
            GTEST_SKIP() << "could not create a headless OpenGL context";
        }
        m_instance = projectm_create();
        if (m_instance == nullptr)
        {
            GTEST_SKIP() << "projectm_create() is unavailable with this context";
        }
        projectm_set_window_size(m_instance, 32, 32);
        projectm_load_preset_data(m_instance, kPreset, false);
    }

    void TearDown() override
    {
        if (m_instance != nullptr)
        {
            projectm_destroy(m_instance);
        }
    }

    /** Feeds one frame of a 120 BPM kick and renders it. */
    void RenderFrame()
    {
        constexpr auto samplesPerFrame = static_cast<size_t>(kSampleRate / kFps);
        std::vector<float> samples(samplesPerFrame);
        for (auto& sample : samples)
        {
            const double beatTime = std::fmod(static_cast<double>(m_sample) / kSampleRate, 0.5);
            sample = static_cast<float>(0.8 * std::sin(2.0 * kPi * 60.0 * beatTime) * std::exp(-beatTime / 0.06));
            m_sample++;
        }
        projectm_pcm_add_float(m_instance, samples.data(), static_cast<unsigned int>(samples.size()), PROJECTM_MONO);
        m_time += 1.0 / kFps;
        projectm_set_frame_time(m_instance, m_time);
        projectm_opengl_render_frame(m_instance);
    }

    static std::unique_ptr<libprojectM::Test::HeadlessGlContext> s_context;
    projectm_handle m_instance{nullptr};
    double m_time{0.0};
    size_t m_sample{0};
};

std::unique_ptr<libprojectM::Test::HeadlessGlContext> RhythmInfoV2GpuTest::s_context;

TEST_F(RhythmInfoV2GpuTest, MatchesV1AndReportsLoudness)
{
    projectm_set_rhythm_hint(m_instance, 120.0f);

    float maxBass = 0.0f;
    float maxRms = 0.0f;
    for (int frame = 0; frame < 180; frame++)
    {
        RenderFrame();

        projectm_rhythm_info v1{};
        projectm_get_rhythm_info(m_instance, &v1);

        projectm_rhythm_info_v2 v2{};
        v2.struct_size = sizeof(v2);
        ASSERT_EQ(projectm_get_rhythm_info_v2(m_instance, &v2, sizeof(v2)), sizeof(v2));
        EXPECT_EQ(v2.struct_size, sizeof(v2));
        ExpectSharedFieldsEqual(v1, v2);

        maxBass = std::max(maxBass, v2.bass);
        maxRms = std::max(maxRms, v2.rms);
    }

    EXPECT_GT(maxBass, 0.0f) << "bass loudness never reached the v2 struct";
    EXPECT_GT(maxRms, 0.0f) << "RMS never reached the v2 struct";
}

TEST_F(RhythmInfoV2GpuTest, ShorterStructIsFilledOnlyThatFar)
{
    projectm_set_rhythm_hint(m_instance, 120.0f);
    for (int frame = 0; frame < 30; frame++)
    {
        RenderFrame();
    }

    // A host built against a header that ended before onset_low.
    projectm_rhythm_info_v2 info;
    std::memset(&info, 0xAB, sizeof(info));
    ASSERT_EQ(projectm_get_rhythm_info_v2(m_instance, &info, kSharedPrefix), kSharedPrefix);
    EXPECT_EQ(info.struct_size, kSharedPrefix);
    EXPECT_EQ(info.bpm, 120.0f);

    const auto* bytes = reinterpret_cast<const unsigned char*>(&info);
    for (size_t index = kSharedPrefix; index < sizeof(info); index++)
    {
        ASSERT_EQ(bytes[index], 0xAB) << "byte " << index << " is past the caller's struct and was written";
    }

    // A host built against a longer, future header gets what this library has.
    std::vector<unsigned char> future(sizeof(projectm_rhythm_info_v2) + 64, 0xCD);
    ASSERT_EQ(projectm_get_rhythm_info_v2(m_instance, reinterpret_cast<projectm_rhythm_info_v2*>(future.data()), future.size()),
              sizeof(projectm_rhythm_info_v2));
    for (size_t index = sizeof(projectm_rhythm_info_v2); index < future.size(); index++)
    {
        ASSERT_EQ(future[index], 0xCD);
    }
}

TEST_F(RhythmInfoV2GpuTest, CallableFromC)
{
    projectm_set_rhythm_hint(m_instance, 120.0f);
    for (int frame = 0; frame < 30; frame++)
    {
        RenderFrame();
    }

    projectm_rhythm_info v1{};
    projectm_rhythm_info_v2 v2{};
    ASSERT_EQ(ProjectMTestRhythmInfoFromC(m_instance, &v1, &v2), 1);
    ExpectSharedFieldsEqual(v1, v2);
    EXPECT_EQ(v1.bpm, 120.0f);
}
