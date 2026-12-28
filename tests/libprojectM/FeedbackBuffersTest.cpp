/**
 * @file FeedbackBuffersTest.cpp
 * @brief The extra feedback buffers of [pm_ext] feedback_count=2..4 (#417 phase 5).
 *
 * Without a device: which names mean a buffer, and the outputs the warp shader gets. On a device
 * (GL or WebGPU, see TestDevice.hpp): what the shaders write and read, one frame apart.
 */

#include "ExtensionTestEngine.hpp"

#include <MilkdropPreset/FeedbackBuffers.hpp>
#include <MilkdropPreset/ShaderTranspiler.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <string>

using libprojectM::MilkdropPreset::FeedbackBuffers;
using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::Near;
using libprojectM::Test::ShaderLines;
namespace ShaderTranspiler = libprojectM::MilkdropPreset::ShaderTranspiler;

// ---- Without a device ------------------------------------------------------------------------

TEST(FeedbackBufferNames, OnlyTheBuffersThePresetAskedFor)
{
    EXPECT_EQ(FeedbackBuffers::Find("pm_fb1", 2), 1);
    EXPECT_EQ(FeedbackBuffers::Find("PC_pm_fb1", 2), 1);
    EXPECT_EQ(FeedbackBuffers::Find("PM_FB3", 4), 3);
    EXPECT_FALSE(FeedbackBuffers::Find("pm_fb2", 2).has_value());
    EXPECT_FALSE(FeedbackBuffers::Find("pm_fb1", 1).has_value());
    for (const char* other : {"pm_fb0", "pm_fb4", "fb1", "fc_fb1", "main", "pm_fb", ""})
    {
        EXPECT_FALSE(FeedbackBuffers::Find(other, 4).has_value()) << other;
    }
}

TEST(FeedbackBufferOutputs, FourBuffersTakeTheMotionVectorOutput)
{
    const auto preprocess = [](int feedbackCount) {
        std::string code = "shader_body { ret = 0; }";
        ShaderTranspiler::PreprocessPresetShader(ShaderTranspiler::ShaderType::WarpShader, code, {.feedbackCount = feedbackCount});
        return code;
    };
    const auto has = [](const std::string& code, const char* text) {
        return code.find(text) != std::string::npos;
    };

    const auto one = preprocess(1);
    EXPECT_TRUE(has(one, "_mv_tex_coords : COLOR1"));
    EXPECT_FALSE(has(one, "ret1"));
    EXPECT_FALSE(has(one, "#define PM_FEEDBACK_COUNT"));

    const auto three = preprocess(3);
    EXPECT_TRUE(has(three, "_mv_tex_coords : COLOR1"));
    EXPECT_TRUE(has(three, "_return_value1 : COLOR2"));
    EXPECT_TRUE(has(three, "_return_value2 : COLOR3"));
    EXPECT_FALSE(has(three, "ret3"));
    EXPECT_TRUE(has(three, "#define PM_FEEDBACK_COUNT 3"));

    const auto four = preprocess(4);
    EXPECT_FALSE(has(four, "_mv_tex_coords : COLOR1"));
    EXPECT_TRUE(has(four, "_return_value1 : COLOR1"));
    EXPECT_TRUE(has(four, "_return_value3 : COLOR3"));
}

// ---- On a device -----------------------------------------------------------------------------

namespace {

class FeedbackBuffersTest : public libprojectM::Test::ExtensionRenderTest
{
protected:
    /** @brief Four channels in the precision of the running preset: ENABLE_HDR_RENDERING builds have 16 bits. */
    auto BytesPerPixel() -> uint64_t
    {
        projectm_feedback_stats stats{};
        stats.struct_size = sizeof(stats);
        EXPECT_TRUE(projectm_get_feedback_stats(Engine().Handle(), &stats));
        return stats.active_bits / 2;
    }

    static auto Preset(int feedbackCount, const std::string& warp, const std::string& composite) -> std::string
    {
        return ExtensionPresetHead() + ShaderLines("warp_", "shader_body\n{\n" + warp + "\n}") +
               ShaderLines("comp_", "shader_body\n{\n" + composite + "\n}") +
               "[pm_ext]\npm_ext_version=1\nfeedback_count=" + std::to_string(feedbackCount) + "\n";
    }
};

} // namespace

TEST_F(FeedbackBuffersTest, EveryBufferHoldsWhatTheWarpWrote)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (const int count : {2, 3, 4})
    {
        SCOPED_TRACE(count);
        std::string warp = "ret = float3(0.1, 0.2, 0.3);";
        std::string composite = "ret = float3(tex2D(sampler_pm_fb1, uv).x, ";
        warp += "ret1 = float3(0.9, 0, 0);";
        composite += count > 2 ? "tex2D(sampler_pm_fb2, uv).y, " : "0, ";
        warp += count > 2 ? "ret2 = float3(0, 0.6, 0);" : "";
        composite += count > 3 ? "tex2D(sampler_pm_fb3, uv).z);" : "0);";
        warp += count > 3 ? "ret3 = float3(0, 0, 0.3);" : "";
        engine.Load(Preset(count, warp, composite));

        EXPECT_TRUE(Near(engine.Render(1).At(0.5, 0.5), {0, 0, 0})) << "the first frame reads the previous one: black";
        EXPECT_TRUE(Near(engine.Render(1).At(0.5, 0.5), {230, count > 2 ? 153 : 0, count > 3 ? 77 : 0}));
        ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
        EXPECT_EQ(engine.Stats().feedback_buffers, static_cast<uint32_t>(count - 1));
        EXPECT_EQ(engine.Stats().feedback_bytes, static_cast<uint64_t>(count - 1) * 2 * BytesPerPixel() * 64 * 64);
    }
}

TEST_F(FeedbackBuffersTest, TheOrientationAndSizeAreSamplerMains)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // The warp writes uv_orig into both images, so they must agree everywhere.
    engine.Load(Preset(2, "ret = float3(uv_orig, 0); ret1 = float3(uv_orig, 0.5);",
                       "ret = float3(tex2D(sampler_pm_fb1, uv).xy, texsize_pm_fb1.x == texsize_main.x ? 1 : 0);"));
    const auto frame = engine.Render(3);
    for (const double u : {0.1, 0.5, 0.9})
    {
        for (const double v : {0.1, 0.5, 0.9})
        {
            EXPECT_TRUE(Near(frame.At(u, v), {static_cast<int>(u * 255), static_cast<int>(v * 255), 255}, 6)) << u << ", " << v;
        }
    }
}

TEST_F(FeedbackBuffersTest, ABufferFeedsBackIntoTheNextFrame)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // A counter: 8/255 more every frame. The composite sees the previous frame's value.
    engine.Load(Preset(2, "ret = 0; ret1 = tex2D(sampler_pc_pm_fb1, uv_orig).xyz + 8.0 / 255.0;",
                       "ret = tex2D(sampler_pm_fb1, uv).xyz;"));
    EXPECT_TRUE(Near(engine.Render(5).At(0.3, 0.7), {32, 32, 32}, 1));
    EXPECT_TRUE(Near(engine.Render(5).At(0.3, 0.7), {72, 72, 72}, 1));
}

TEST_F(FeedbackBuffersTest, TheCapFreesTheBuffersAndTheyRestartFromBlack)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset(3, "ret = float3(0, 1, 0); ret1 = tex2D(sampler_pm_fb1, uv_orig).xyz + 0.1; ret2 = 0.5;",
                       "ret = float3(tex2D(sampler_pm_fb1, uv).x, tex2D(sampler_main, uv).y, tex2D(sampler_pm_fb2, uv).z);"));
    EXPECT_TRUE(Near(engine.Render(6).At(0.5, 0.5), {128, 255, 128}, 5));

    projectm_set_max_feedback_buffers(engine.Handle(), 2);
    EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), {26, 255, 0}, 5)) << "one buffer left";
    EXPECT_EQ(engine.Stats().feedback_buffers, 1u);

    projectm_set_max_feedback_buffers(engine.Handle(), 1);
    EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), {0, 255, 0})) << "the main image is untouched";
    EXPECT_EQ(engine.Stats().feedback_buffers, 0u);
    EXPECT_EQ(engine.Stats().feedback_bytes, 0u);

    projectm_set_max_feedback_buffers(engine.Handle(), 4);
    EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), {26, 255, 128}, 5)) << "back, from black";

    projectm_set_max_feedback_buffers(engine.Handle(), 99);
    EXPECT_EQ(projectm_get_max_feedback_buffers(engine.Handle()), 4);
    projectm_set_max_feedback_buffers(engine.Handle(), -5);
    EXPECT_EQ(projectm_get_max_feedback_buffers(engine.Handle()), 1);
}

TEST_F(FeedbackBuffersTest, AResizeClearsThem)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset(2, "ret = 0; ret1 = tex2D(sampler_pm_fb1, uv_orig).xyz + 0.1;", "ret = tex2D(sampler_pm_fb1, uv).xyz;"));
    engine.Render(6);
    projectm_set_window_size(engine.Handle(), 48, 48);
    EXPECT_TRUE(Near(engine.Render(1).At(0.2, 0.9), {0, 0, 0}));
    EXPECT_EQ(engine.Stats().feedback_bytes, 2 * BytesPerPixel() * 48 * 48);
    projectm_set_window_size(engine.Handle(), 64, 64);
}

TEST_F(FeedbackBuffersTest, WithoutAWarpShaderTheyStayBlackAndTheLogSaysSo)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(ExtensionPresetHead() + ShaderLines("comp_", "shader_body\n{\nret = float3(tex2D(sampler_pm_fb1, uv).x, 0.5, 0);\n}") +
                "[pm_ext]\npm_ext_version=1\nfeedback_count=2\n");
    EXPECT_TRUE(Near(engine.Render(3).At(0.5, 0.5), {0, 128, 0}));
    EXPECT_EQ(engine.Stats().feedback_buffers, 0u);
    EXPECT_NE(engine.Log().find("without a warp shader that writes the buffers"), std::string::npos) << engine.Log();
}

TEST_F(FeedbackBuffersTest, BackgroundPreparationGivesTheSamePicture)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    const auto preset = Fixture("413-ext-feedback.milk");
    engine.LoadPrepared(preset);
    const auto prepared = engine.Render(6);
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    EXPECT_GT(prepared.Mean(0) + prepared.Mean(1) + prepared.Mean(2), 5.0) << "the fixture shows something";
}

TEST_F(FeedbackBuffersTest, WithoutTheSectionTheFixtureStillRenders)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (const char* name : {"413-ext-feedback.milk", "414-ext-feedback-four.milk"})
    {
        SCOPED_TRACE(name);
        // The writes are behind #ifdef PM_FEEDBACK_COUNT.
        engine.Load(WithoutExtensions(Fixture(name)));
        const auto frame = engine.Render(4);
        EXPECT_TRUE(engine.Failures().empty());
        EXPECT_EQ(engine.Log().find("Error"), std::string::npos) << engine.Log();
        EXPECT_EQ(engine.Stats().feedback_buffers, 0u);
        EXPECT_GT(frame.Mean(0) + frame.Mean(1) + frame.Mean(2), 0.5);
    }
}
