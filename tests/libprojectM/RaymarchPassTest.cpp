/**
 * @file RaymarchPassTest.cpp
 * @brief The [pm_ext] raymarch pass (#417 phase 4): how its shader is wrapped, without a device, and
 *        where and how it is blended in, on one (GL or WebGPU, see TestDevice.hpp).
 */

#include "ExtensionTestEngine.hpp"

#include <MilkdropPreset/ShaderTranspiler.hpp>

#include <gtest/gtest.h>

#include <string>

using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::Near;
using libprojectM::Test::ShaderLines;
namespace ShaderTranspiler = libprojectM::MilkdropPreset::ShaderTranspiler;

TEST(RaymarchShader, TheStepCountIsAConstantAndTheOutputPremultiplied)
{
    std::string code = "shader_body { for (int i = 0; i < RAYMARCH_STEPS; i++) { ret += 0.01; } ret_alpha = 0.5; }";
    ShaderTranspiler::PreprocessPresetShader(ShaderTranspiler::ShaderType::RaymarchShader, code, {.raymarchSteps = 96});
    EXPECT_NE(code.find("#define RAYMARCH_STEPS 96\n"), std::string::npos);
    EXPECT_NE(code.find("float ret_alpha = 1;"), std::string::npos);
    EXPECT_NE(code.find("float4(_prjm_unorm(ret.xyz) * ret_alpha, ret_alpha)"), std::string::npos);
}

namespace {

class RaymarchPassTest : public libprojectM::Test::ExtensionRenderTest
{
protected:
    /** @brief A preset whose composite shows the picture as it is. */
    static auto Preset(const std::string& layer, const std::string& raymarch, const std::string& warp = "ret = 0;",
                       const std::string& helpers = {}) -> std::string
    {
        return ExtensionPresetHead() + ShaderLines("warp_", "shader_body\n{\n" + warp + "\n}") +
               ShaderLines("comp_", "shader_body\n{\nret = tex2D(sampler_main, uv).xyz;\n}") +
               "[pm_ext]\npm_ext_version=1\nraymarch_steps=10\nraymarch_layer=" + layer + "\n" +
               ShaderLines("raymarch_shader_", helpers + "shader_body\n{\n" + raymarch + "\n}");
    }
};

} // namespace

TEST_F(RaymarchPassTest, BothLayersAreUprightAndCoverWhatRetAlphaSays)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // The warp keeps the frame; the pass writes uv into the left half and leaves the right one.
    for (const char* layer : {"warp", "composite"})
    {
        SCOPED_TRACE(layer);
        const bool warpLayer = std::string(layer) == "warp";
        engine.Load(Preset(layer, "ret = float3(uv, 1); ret_alpha = uv.x < 0.5 ? 1 : 0;",
                           warpLayer ? "ret = tex2D(sampler_main, uv).xyz;" : "ret = float3(0, 0, 0.2);"));
        const auto frame = engine.Render(3);
        ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
        for (const double v : {0.1, 0.5, 0.9})
        {
            EXPECT_TRUE(Near(frame.At(0.25, v), {64, static_cast<int>(v * 255), 255}, 6)) << v;
            EXPECT_TRUE(Near(frame.At(0.75, v), {0, 0, warpLayer ? 0 : 51})) << v;
        }
        const auto stats = engine.Stats();
        EXPECT_EQ(stats.raymarch_width, 64u);
        EXPECT_EQ(stats.raymarch_height, 64u);
        EXPECT_EQ(stats.raymarch_steps, 10u);
    }
}

TEST_F(RaymarchPassTest, OnlyTheWarpLayerFeedsBack)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // The picture halves every frame and the pass adds a transparent 0.25 over it (alpha 0.25,
    // colour 1). Fed back it converges to x = (0.75 x + 0.25) / 2 = 0.2; not fed back it is 0.25.
    const std::string warp = "ret = tex2D(sampler_main, uv).xyz * 0.5;";
    engine.Load(Preset("warp", "ret = 1; ret_alpha = 0.25;", warp));
    EXPECT_TRUE(Near(engine.Render(12).At(0.5, 0.5), {51, 51, 51}, 2));
    engine.Load(Preset("composite", "ret = 1; ret_alpha = 0.25;", warp));
    EXPECT_TRUE(Near(engine.Render(24).At(0.5, 0.5), {64, 64, 64}, 2));
}

TEST_F(RaymarchPassTest, ItReadsThePictureUpright)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // warp layer: sampler_main is the previous frame. The warp stores uv and the pass's copy of it.
    engine.Load(Preset("composite", "ret = tex2D(sampler_main, uv).yxz;", "ret = float3(uv_orig, 0.5);"));
    EXPECT_TRUE(Near(engine.Render(2).At(0.2, 0.8), {204, 51, 128}, 6));

    engine.Load(Preset("warp", "ret = float3(uv.y, tex2D(sampler_main, uv).x, 0.5);", "ret = tex2D(sampler_main, uv_orig).xyz;"));
    // Frame n's green is frame n - 1's red: uv.y from the second frame on.
    EXPECT_TRUE(Near(engine.Render(4).At(0.2, 0.8), {204, 204, 128}, 6));
}

TEST_F(RaymarchPassTest, TheLoopRunsTheDeclaredStepsAndTheInputsAreTheCompositeShaders)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset("composite", "float n = 0; for (int i = 0; i < RAYMARCH_STEPS; i++) { n += 1; } ret = float3(n / 20, helper(rad), ang / 6.2831853);",
                       "ret = 0;", "float helper(float x) { return x * 0.5; }\n"));
    const auto frame = engine.Render(1);
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    // Right of the centre ang is 0, below it a quarter turn (uv.y grows downwards). rad is 1 in the corners.
    EXPECT_TRUE(Near(frame.At(0.5, 0.9), {128, 73, 64}, 4));
    EXPECT_TRUE(Near(frame.At(0.1, 0.51), {128, 73, 127}, 4));
}

TEST_F(RaymarchPassTest, TheResolutionScaleRendersFewerPixelsOfTheSamePicture)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset("composite", "ret = float3(uv, 0.5);"));
    const auto full = engine.Render(2);
    for (const float scale : {0.5f, 0.25f})
    {
        SCOPED_TRACE(scale);
        projectm_set_raymarch_resolution_scale(engine.Handle(), scale);
        const auto scaled = engine.Render(2);
        EXPECT_EQ(engine.Stats().raymarch_width, static_cast<uint32_t>(64 * scale));
        for (const double u : {0.2, 0.5, 0.8})
        {
            EXPECT_TRUE(Near(scaled.At(u, 0.3), full.At(u, 0.3), 3)) << u;
        }
    }
    projectm_set_raymarch_resolution_scale(engine.Handle(), 0.0f);
    EXPECT_FLOAT_EQ(projectm_get_raymarch_resolution_scale(engine.Handle()), 0.25f);
    projectm_set_raymarch_resolution_scale(engine.Handle(), 5.0f);
    EXPECT_FLOAT_EQ(projectm_get_raymarch_resolution_scale(engine.Handle()), 1.0f);
}

TEST_F(RaymarchPassTest, AShaderThatDoesNotCompileOnlyTurnsThePassOff)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (const char* broken : {"ret = no_such_function(uv);", "ret = ;", "this is not a shader"})
    {
        SCOPED_TRACE(broken);
        engine.Load(Preset("warp", broken, "ret = float3(0, 0.5, 0);"));
        EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), {0, 128, 0}));
        EXPECT_TRUE(engine.Failures().empty()) << engine.Failures().front();
        EXPECT_EQ(engine.Stats().raymarch_steps, 0u);
    }
    EXPECT_NE(engine.Log().find("The raymarch shader does not compile"), std::string::npos) << engine.Log();
}

TEST_F(RaymarchPassTest, TheFixturesRenderWithAndWithoutTheSection)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (const char* name : {"412-ext-raymarch.milk", "415-ext-raymarch-composite.milk"})
    {
        SCOPED_TRACE(name);
        const auto preset = Fixture(name);
        engine.LoadPrepared(preset);
        const auto with = engine.Render(6);
        EXPECT_GT(engine.Stats().raymarch_steps, 0u);
        engine.Load(WithoutExtensions(preset));
        const auto without = engine.Render(6);
        EXPECT_EQ(engine.Stats().raymarch_steps, 0u);
        EXPECT_TRUE(engine.Failures().empty());
        EXPECT_NE(with.pixels, without.pixels);
        EXPECT_GT(without.Mean(0) + without.Mean(1) + without.Mean(2), 0.5);
    }
}
