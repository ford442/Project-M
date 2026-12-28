/**
 * @file FeedbackPrecisionTest.cpp
 * @brief The precision of the feedback loop, 8-bit or 16-bit float (#427, feedback_precision.h).
 *
 * Without a device: the "// feedback: 8bit" comment and the clamp every preset shader ends with.
 * On a device (GL or WebGPU, see TestDevice.hpp): trails that fade to black, float images that stop
 * at white like 8-bit ones, and when a new precision takes effect.
 */

#include "ExtensionTestEngine.hpp"

#include <MilkdropPreset/PresetFileParser.hpp>
#include <MilkdropPreset/ShaderTranspiler.hpp>
#include <ProjectMCWrapper.hpp>
#include <Renderer/Device/Gl/GlDevice.hpp>
#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/FeedbackFormat.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <sstream>
#include <string>

using libprojectM::MilkdropPreset::PresetFileParser;
using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::Near;
using libprojectM::Test::ShaderLines;
namespace Renderer = libprojectM::Renderer;
namespace ShaderTranspiler = libprojectM::MilkdropPreset::ShaderTranspiler;

// ---- Without a device ------------------------------------------------------------------------

TEST(FeedbackPrecisionComment, OnlyEightBitIsAnOverride)
{
    const auto asksForBytes = [](const std::string& preset) {
        PresetFileParser parser;
        std::istringstream stream(preset);
        EXPECT_TRUE(parser.Read(stream)) << preset;
        return parser.ByteFeedback();
    };
    EXPECT_TRUE(asksForBytes("// feedback: 8bit\nfDecay=1\n"));
    EXPECT_TRUE(asksForBytes("// tier: light\r\n//feedback:8bit  \r\nMILKDROP_PRESET_VERSION=201\r\nfDecay=1\r\n"));
    EXPECT_TRUE(asksForBytes("// feedback: 8bit\n// feedback: auto\nfDecay=1\n")) << "the first line counts";

    EXPECT_FALSE(asksForBytes("fDecay=1\n"));
    EXPECT_FALSE(asksForBytes("// feedback: 16bit\nfDecay=1\n"));
    EXPECT_FALSE(asksForBytes("// feedback:\nfDecay=1\n"));
    EXPECT_FALSE(asksForBytes("// feedback 8bit\nfDecay=1\n"));
    EXPECT_FALSE(asksForBytes("// no feedback: 8bit\nfDecay=1\n"));
    EXPECT_FALSE(asksForBytes("fDecay=1 // feedback: 8bit\n"));
}

TEST(FeedbackPrecisionClamp, EveryPresetShaderLimitsItsOutput)
{
    using ShaderTranspiler::ShaderType;
    for (const auto type : {ShaderType::WarpShader, ShaderType::CompositeShader, ShaderType::RaymarchShader, ShaderType::MeshShader})
    {
        std::string code = "shader_body { ret = 2.0; }";
        ShaderTranspiler::PreprocessPresetShader(type, code);
        EXPECT_NE(code.find("_return_value = float4(_prjm_unorm(ret.xyz"), std::string::npos) << ShaderTranspiler::ShaderTypeName(type);
        EXPECT_EQ(code.find("_prjm_dither(") != std::string::npos, type == ShaderType::WarpShader) << "only what feeds back";

        std::string glsl;
        std::string error;
        ASSERT_TRUE(ShaderTranspiler::TranspileToGlsl(code, {}, {}, M4::GLSLGenerator::Version_300_ES, glsl, error)) << error;
        EXPECT_TRUE(ShaderTranspiler::HasOutputClamp(glsl));
    }
    EXPECT_FALSE(ShaderTranspiler::HasOutputClamp("void main() { rast_FragData = vec4(2.0); }")) << "GLSL cached by an older engine";
}

TEST(FeedbackPrecisionFormat, SizesAndDither)
{
    using Renderer::FeedbackFormat;
    EXPECT_EQ(Renderer::FeedbackImageBytes(FeedbackFormat::RGBA8, 1920, 1080), 1920u * 1080u * 4u);
    EXPECT_EQ(Renderer::FeedbackImageBytes(FeedbackFormat::RGBA16F, 1920, 1080), 1920u * 1080u * 8u);
    EXPECT_EQ(Renderer::FeedbackImageBytes(FeedbackFormat::RGBA16F, 0, 1080), 0u);
    EXPECT_EQ(Renderer::WarpDitherAmplitude(FeedbackFormat::RGBA8), 1.0f / 255.0f);
    EXPECT_EQ(Renderer::WarpDitherAmplitude(FeedbackFormat::RGBA16F), 0.0f);

    // Half of it to either side must not carry a value past the middle between two steps.
    EXPECT_GT(Renderer::PresetWarpDitherAmplitude(FeedbackFormat::RGBA8, false), 0.99f / 255.0f);
    EXPECT_LT(Renderer::PresetWarpDitherAmplitude(FeedbackFormat::RGBA8, false), 1.0f / 255.0f);
    EXPECT_EQ(Renderer::PresetWarpDitherAmplitude(FeedbackFormat::RGBA8, true), 0.0f);
    EXPECT_EQ(Renderer::PresetWarpDitherAmplitude(FeedbackFormat::RGBA16F, false), 0.0f);
}

// ---- On a device -----------------------------------------------------------------------------

namespace {

class FeedbackPrecisionTest : public libprojectM::Test::ExtensionRenderTest
{
protected:
    static auto Preset(const std::string& warp, const std::string& composite = "ret = tex2D(sampler_main, uv).xyz;") -> std::string
    {
        return ExtensionPresetHead() + ShaderLines("warp_", "shader_body\n{\n" + warp + "\n}") +
               ShaderLines("comp_", "shader_body\n{\n" + composite + "\n}");
    }

    auto Stats() -> projectm_feedback_stats
    {
        projectm_feedback_stats stats{};
        stats.struct_size = sizeof(stats);
        EXPECT_TRUE(projectm_get_feedback_stats(Engine().Handle(), &stats));
        return stats;
    }

    /** @brief Skips the rest of a test of the float format on a device without it. */
    auto FloatSupported() -> bool
    {
        return Stats().float_supported;
    }

    /** @brief An engine on a GPU that samples float textures but does not render to them, as WebGL 2 without EXT_color_buffer_float. */
    static auto EngineWithoutFloatTargets() -> std::unique_ptr<libprojectM::Test::ExtensionTestEngine>
    {
        class ByteTargetsDevice final : public Renderer::Device::Gl::GlDevice
        {
        public:
            auto CanRenderTo(Renderer::Device::TextureFormat format) -> bool override
            {
                return format != Renderer::Device::TextureFormat::RGBA16F && GlDevice::CanRenderTo(format);
            }
        };
        auto* const instance = new libprojectM::projectMWrapper(std::nullopt, std::make_unique<ByteTargetsDevice>());
        return std::make_unique<libprojectM::Test::ExtensionTestEngine>(reinterpret_cast<projectm_handle>(instance));
    }

    /** @brief Grey that a custom warp shader without dither of its own fades by 2% a frame. */
    static auto FadingPreset() -> std::string
    {
        return Preset("ret = frame < 2 ? 0.45 : tex2D(sampler_main, uv_orig).xyz * 0.98;");
    }
};

} // namespace

TEST_F(FeedbackPrecisionTest, ATrailFadesToBlackIn16Bits)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    if (!FloatSupported())
    {
        GTEST_SKIP() << "no renderable 16-bit float format";
    }
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), PROJECTM_FEEDBACK_16BIT));
    engine.Load(FadingPreset());
    EXPECT_TRUE(Near(engine.Render(60).At(0.5, 0.5), {35, 35, 35}, 3));
    EXPECT_TRUE(Near(engine.Render(60).At(0.5, 0.5), {10, 10, 10}, 2));
    EXPECT_TRUE(Near(engine.Render(280).At(0.5, 0.5), {0, 0, 0}, 0));
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
}

TEST_F(FeedbackPrecisionTest, ATrailFadesIn8BitsWithDither)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), PROJECTM_FEEDBACK_8BIT));
    engine.Load(FadingPreset());
    EXPECT_TRUE(Near(engine.Render(60).At(0.5, 0.5), {35, 35, 35}, 6));
    const auto frame = engine.Render(400);
    for (const double at : {0.1, 0.3, 0.5, 0.7, 0.9})
    {
        EXPECT_TRUE(Near(frame.At(at, at), {0, 0, 0}, 1)) << at;
    }
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
}

TEST_F(FeedbackPrecisionTest, ATrailStopsAboveBlackWithPlainRounding)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load("// feedback: 8bit\n" + FadingPreset());
    EXPECT_TRUE(Near(engine.Render(400).At(0.5, 0.5), {24, 24, 24}, 1)) << "24 * 0.98 rounds to 24";
}

TEST_F(FeedbackPrecisionTest, DitherLeavesAStillPictureAlone)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), PROJECTM_FEEDBACK_8BIT));
    // The picture is copied onto itself every frame. The composite shows any change of one step in white.
    engine.Load(Preset("ret = frame < 2 ? float3(0.0, 100.0 / 255.0, 1.0) : tex2D(sampler_main, uv_orig).xyz;",
                       "ret = abs(tex2D(sampler_main, uv).xyz - float3(0.0, 100.0 / 255.0, 1.0)) * 255.0;"));
    const auto frame = engine.Render(200);
    for (const double at : {0.1, 0.3, 0.5, 0.7, 0.9})
    {
        EXPECT_TRUE(Near(frame.At(at, at), {0, 0, 0}, 1)) << at;
    }
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
}

TEST_F(FeedbackPrecisionTest, ShaderOutputStopsAtBlackAndWhite)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (const int bits : {8, 16})
    {
        SCOPED_TRACE(bits);
        ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), bits));
        // Red: above white. Green: below black. Blue: no number at all.
        engine.Load(Preset("ret = float3(4.0, -4.0, 0.0 / (time - time));",
                           "float3 image = tex2D(sampler_main, uv).xyz; ret = float3(image.x - 1.0, -image.y, image.z) * 100.0;"));
        EXPECT_TRUE(Near(engine.Render(3).At(0.5, 0.5), {0, 0, 0}, 0)) << "whatever is left would be 100 times as bright";
        ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    }
}

TEST_F(FeedbackPrecisionTest, AdditiveShapesStopAtWhite)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (const int bits : {8, 16})
    {
        SCOPED_TRACE(bits);
        ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), bits));
        // Three white additive shapes on a white image would add up to 4.
        std::string shapes;
        for (const char* shape : {"shapecode_0_", "shapecode_1_", "shapecode_2_"})
        {
            for (const char* key : {"enabled=1", "sides=4", "additive=1", "x=0.5", "y=0.5", "rad=0.5", "r=1", "g=1", "b=1", "a=1",
                                    "r2=1", "g2=1", "b2=1", "a2=1", "border_a=0"})
            {
                shapes += std::string(shape) + key + "\n";
            }
        }
        engine.Load(ExtensionPresetHead() + shapes + ShaderLines("warp_", "shader_body\n{\nret = 1.0;\n}") +
                    ShaderLines("comp_", "shader_body\n{\nfloat3 image = tex2D(sampler_main, uv).xyz;\nret = float3(image.x - 1.0, image.y, image.x * 0.25);\n}"));
        EXPECT_TRUE(Near(engine.Render(3).At(0.5, 0.5), {0, 255, 64}, 1));
        ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    }
}

TEST_F(FeedbackPrecisionTest, OldSchoolCompositesLookAlike)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // No composite shader: the video echo, a gamma of 2 (two additive passes) and all four filters.
    std::array<libprojectM::Test::Frame, 2> frames;
    for (size_t index = 0; index < frames.size(); index++)
    {
        ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), index == 0 ? 8 : 16));
        projectm_set_seed(engine.Handle(), 1); // The random hues of the old-school composite.
        engine.Load("MILKDROP_PRESET_VERSION=201\nPSVERSION=2\nPSVERSION_WARP=2\nPSVERSION_COMP=0\n[preset00]\n"
                    "fDecay=1\nfGammaAdj=2\nfVideoEchoZoom=1\nfVideoEchoAlpha=0.5\nnVideoEchoOrientation=1\nzoom=1\nwarp=0\nfWaveAlpha=0\n"
                    "ob_size=0\nib_size=0\nmv_a=0\nbBrighten=1\nbDarken=1\nbSolarize=1\nbInvert=1\n" +
                    ShaderLines("warp_", "shader_body\n{\nret = float3(uv_orig, 0.8);\n}"));
        frames.at(index) = engine.Render(3);
        ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    }
    for (const double u : {0.1, 0.3, 0.5, 0.7, 0.9})
    {
        for (const double v : {0.1, 0.5, 0.9})
        {
            EXPECT_TRUE(Near(frames[1].At(u, v), frames[0].At(u, v), 6)) << u << ", " << v;
        }
    }
}

TEST_F(FeedbackPrecisionTest, EveryImageThatFeedsBackFollowsThePrecision)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    if (!FloatSupported())
    {
        GTEST_SKIP() << "no renderable 16-bit float format";
    }
    // 1/1024 is no 8-bit level, so a value that arrives everywhere has never been stored in one.
    // The extra pass writes it, the warp copies it to the main image and to a feedback buffer, and
    // the composite adds up the three it reads (the blur of the main image is the third).
    const auto preset =
        ExtensionPresetHead() + "warp_nPasses=2\n" +
        ShaderLines("warp_pass1_", "shader_body\n{\nret = 1.0 / 1024.0;\n}") +
        ShaderLines("warp_", "shader_body\n{\nret = tex2D(sampler_lastpass, uv_orig).xyz;\nret1 = ret;\n}") +
        ShaderLines("comp_", "shader_body\n{\nret = float3(tex2D(sampler_main, uv).x, tex2D(sampler_pm_fb1, uv).x, GetBlur1(uv).x) * 512.0;\n}") +
        "[pm_ext]\npm_ext_version=1\nfeedback_count=2\n";

    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 16));
    engine.Load(preset);
    EXPECT_TRUE(Near(engine.Render(4).At(0.5, 0.5), {128, 128, 128}, 3));
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    const auto wide = Stats();
    EXPECT_EQ(wide.active_bits, 16u);

    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 8));
    engine.Load("// feedback: 8bit\n" + preset); // Without dither, which would let 1 of 4 pixels through.
    EXPECT_TRUE(Near(engine.Render(4).At(0.5, 0.5), {0, 0, 0}, 0));
    const auto narrow = Stats();
    EXPECT_EQ(narrow.active_bits, 8u);
    // The pair, its copy, two images of the extra buffer and one of the pass, and the blur levels.
    EXPECT_GT(narrow.image_bytes, 6u * 4 * 64 * 64);
    EXPECT_EQ(wide.image_bytes, 2 * narrow.image_bytes);
}

TEST_F(FeedbackPrecisionTest, ARunningPresetKeepsItsPrecision)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    if (!FloatSupported())
    {
        GTEST_SKIP() << "no renderable 16-bit float format";
    }
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 16));
    engine.Load(FadingPreset());
    engine.Render(2);
    EXPECT_EQ(Stats().active_bits, 16u);

    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 8));
    EXPECT_TRUE(Near(engine.Render(400).At(0.5, 0.5), {0, 0, 0}, 0)) << "still fading in 16 bits";
    auto stats = Stats();
    EXPECT_EQ(stats.requested_bits, 8u);
    EXPECT_EQ(stats.active_bits, 16u);

    projectm_set_window_size(engine.Handle(), 48, 48);
    engine.Render(1);
    EXPECT_EQ(Stats().active_bits, 16u) << "a resize is no preset change";
    projectm_set_window_size(engine.Handle(), 64, 64);

    engine.Load(FadingPreset());
    engine.Render(1);
    EXPECT_EQ(Stats().active_bits, 8u);
}

TEST_F(FeedbackPrecisionTest, APresetCanInsistOnEightBits)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 16));
    engine.Load("// feedback: 8bit\n" + FadingPreset());
    engine.Render(1);
    EXPECT_EQ(Stats().active_bits, 8u);
    engine.LoadPrepared("// feedback: 8bit\n" + FadingPreset());
    engine.Render(1);
    EXPECT_EQ(Stats().active_bits, 8u) << "prepared in the background";
}

TEST_F(FeedbackPrecisionTest, ASwitchBetweenPrecisionsKeepsThePicture)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    projectm_set_preset_start_clean(engine.Handle(), false);
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 8));
    engine.Load(Preset("ret = 0.5;"));
    engine.Render(3);

    // The new preset starts from the old one's picture: an 8-bit image flipped into a float one.
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 16));
    engine.Load(Preset("ret = tex2D(sampler_main, uv_orig).xyz;"));
    EXPECT_TRUE(Near(engine.Render(5).At(0.5, 0.5), {128, 128, 128}, 1));

    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 8));
    engine.Load(Preset("ret = tex2D(sampler_main, uv_orig).xyz;"));
    EXPECT_TRUE(Near(engine.Render(5).At(0.5, 0.5), {128, 128, 128}, 1));
}

TEST_F(FeedbackPrecisionTest, WithoutFloatTargetsItStaysAtEightBits)
{
    if (libprojectM::Test::TestDevice::IsWebGpu())
    {
        GTEST_SKIP() << "WebGPU always renders to RGBA16F";
    }
    auto& usual = Engine();
    ASSERT_TRUE(usual.Valid());
    ASSERT_TRUE(projectm_set_feedback_precision(usual.Handle(), 8));
    usual.Load(FadingPreset());

    const auto limited = EngineWithoutFloatTargets();
    ASSERT_TRUE(limited->Valid());
    EXPECT_TRUE(projectm_set_feedback_precision(limited->Handle(), 16)) << "asking for it is not an error";
    limited->Load(FadingPreset());
    EXPECT_EQ(limited->Render(10).pixels, usual.Render(10).pixels);

    projectm_feedback_stats stats{};
    stats.struct_size = sizeof(stats);
    ASSERT_TRUE(projectm_get_feedback_stats(limited->Handle(), &stats));
    EXPECT_EQ(stats.requested_bits, 16u);
    EXPECT_EQ(stats.active_bits, 8u);
    EXPECT_FALSE(stats.float_supported);
    EXPECT_TRUE(limited->Failures().empty());
}

TEST_F(FeedbackPrecisionTest, OtherValuesAreRefused)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    EXPECT_EQ(projectm_get_feedback_precision(engine.Handle()), PROJECTM_FEEDBACK_AUTO);
    ASSERT_TRUE(projectm_set_feedback_precision(engine.Handle(), 16));
    for (const int bits : {-1, 1, 10, 32})
    {
        EXPECT_FALSE(projectm_set_feedback_precision(engine.Handle(), bits)) << bits;
        EXPECT_EQ(projectm_get_feedback_precision(engine.Handle()), 16);
    }
    EXPECT_TRUE(projectm_set_feedback_precision(engine.Handle(), 0));
    EXPECT_FALSE(projectm_get_feedback_stats(engine.Handle(), nullptr));
    projectm_feedback_stats unsized{};
    EXPECT_FALSE(projectm_get_feedback_stats(engine.Handle(), &unsized));

    // A caller compiled against a header that had only the first two fields.
    projectm_feedback_stats shorter{};
    shorter.struct_size = 8;
    shorter.active_bits = 77;
    EXPECT_TRUE(projectm_get_feedback_stats(engine.Handle(), &shorter));
    EXPECT_EQ(shorter.active_bits, 77u);
}
