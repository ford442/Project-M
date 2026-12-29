/**
 * @file LineRenderingTest.cpp
 * @brief Waves, shape outlines, motion vectors and dots as anti-aliased quads (#428, line_rendering.h).
 *
 * LineRendererTest draws lines into a target of its own and adds up what they cover. LineRenderingTest
 * renders presets through the C API: every kind of line has the same share of a 1080p, a 1440p and a 4K
 * canvas, and is as bright as the four passes Milkdrop draws. Both run on GL and WebGPU (TestDevice.hpp).
 */

#include "ExtensionTestEngine.hpp"

#include <Renderer/LineRenderer.hpp>
#include <Renderer/ShaderCache.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::ExtensionTestEngine;
using libprojectM::Test::Frame;
using libprojectM::Test::ShaderLines;
namespace Renderer = libprojectM::Renderer;
namespace Device = Renderer::Device;
using Renderer::LineStyle;

// ---- Without a device ------------------------------------------------------------------------

TEST(LineRenderingStyle, OnePassCoversWhatFourDid)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto grey = [](const LineStyle& style, float level, float alpha) {
        return style.EquivalentColor({level, level, level, alpha});
    };
    for (const bool additive : {false, true})
    {
        const auto thin = LineStyle::Thin(additive);
        EXPECT_EQ(thin.EquivalentColor({0.1f, 0.2f, 0.7f, 0.3f}), (std::array<float, 4>{0.1f, 0.2f, 0.7f, 0.3f}));
        EXPECT_EQ(thin.EquivalentColor({-1.0f, 1.5f, nan, nan}), (std::array<float, 4>{0.0f, 1.0f, 0.0f, 0.0f}));
    }

    for (const auto passes : {LineStyle::Passes::HalfPixelOffsets, LineStyle::Passes::PixelOffsets})
    {
        const auto covering = LineStyle::Thick(passes, false);
        EXPECT_FLOAT_EQ(grey(covering, 0.6f, 0.0f)[3], 0.0f);
        EXPECT_FLOAT_EQ(grey(covering, 0.6f, 1.0f)[3], 1.0f);
        EXPECT_FLOAT_EQ(grey(covering, 0.6f, 1.0f)[0], 0.6f);
        // Faint passes hardly hide each other: four times the light of a thin line.
        const float passCovers = LineStyle::Width(LineStyle::Passes::Single);
        EXPECT_NEAR(grey(covering, 0.6f, 0.001f)[3] * covering.width, 0.004f * passCovers, 0.00002f);

        // Additive ones add up until the pixel is full, each channel on its own.
        const auto adding = LineStyle::Thick(passes, true);
        EXPECT_NEAR(grey(adding, 0.5f, 0.4f)[0] * adding.width, 0.8f * passCovers, 0.0001f);
        EXPECT_FLOAT_EQ(grey(adding, 0.5f, 0.4f)[3], 1.0f);
        // Two passes of a bright one fill it; what only one draws on stays at 0.9.
        EXPECT_NEAR(grey(adding, 0.9f, 1.0f)[0] * adding.width, adding.width - 0.1f * LineStyle::Overlaps(passes)[0], 0.0001f);
        const auto colored = adding.EquivalentColor({1.0f, 0.1f, 0.0f, 1.0f});
        EXPECT_FLOAT_EQ(colored[0], 1.0f);
        EXPECT_NEAR(colored[1] * adding.width, 0.4f * passCovers, 0.0001f);
        EXPECT_FLOAT_EQ(colored[2], 0.0f);
    }
}

TEST(LineRenderingScale, FollowsTheCanvasHeight)
{
    Renderer::RenderContext context;
    const auto scaleAt = [&](int height) {
        context.viewportSizeY = height;
        return Renderer::LineRenderer::Scale(context);
    };
    const auto reference = Renderer::RenderContext::LineReferenceHeight;
    EXPECT_FLOAT_EQ(scaleAt(reference / 2), 1.0f) << "never smaller than Milkdrop's";
    EXPECT_FLOAT_EQ(scaleAt(reference), 1.0f);
    EXPECT_FLOAT_EQ(scaleAt(reference * 3), 3.0f);
    context.lineScale = 0.5f;
    EXPECT_FLOAT_EQ(scaleAt(reference * 3), 1.5f);
}

// ---- The renderer ----------------------------------------------------------------------------

/** @brief A line that is one pixel wide in every direction. */
static auto OnePixel() -> LineStyle
{
    LineStyle style;
    style.width = 1.0f;
    return style;
}

/** @brief Draws single lines on black. Points are in pixels from the bottom left corner. */
class LineRendererTest : public testing::Test
{
protected:
    static constexpr int kSize = 64;

    void SetUp() override
    {
        m_device = libprojectM::Test::TestDevice::Create();
        if (m_device == nullptr)
        {
            GTEST_SKIP() << "could not create a headless render device";
        }
        m_device->TakeErrors();
        m_shaders = std::make_unique<Renderer::ShaderCache>();
        m_lines = std::make_unique<Renderer::LineRenderer>();
        m_context.viewportSizeX = kSize;
        m_context.viewportSizeY = kSize;
        m_context.shaderCache = m_shaders.get();
    }

    void TearDown() override
    {
        m_lines.reset();
        m_shaders.reset();
        if (m_device != nullptr)
        {
            EXPECT_EQ(m_device->TakeErrors(), 0u) << "the device reported errors";
        }
    }

    static auto At(float x, float y) -> Renderer::Point
    {
        return {x / kSize * 2.0f - 1.0f, y / kSize * 2.0f - 1.0f};
    }

    /** @brief Draws whatever @a add adds to a batch with @a style, y pointing up. */
    template<typename Add>
    auto Draw(LineStyle style, const Add& add) -> Frame
    {
        style.flipped = true;
        const libprojectM::Test::TestTarget target(kSize, kSize);
        auto& commands = Device::Commands();
        Device::RenderPassDesc pass;
        pass.target = target.Handle();
        pass.viewport = Device::Rect{0, 0, kSize, kSize};
        pass.load = Device::LoadOp::Clear;
        pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
        commands.BeginRenderPass(pass);
        m_lines->Begin(m_context, style);
        add(*m_lines);
        m_lines->Draw();
        commands.EndRenderPass();
        return {kSize, kSize, target.Read()};
    }

    auto DrawStrip(const LineStyle& style, const std::vector<Renderer::Point>& points, float alpha = 1.0f, bool closed = false) -> Frame
    {
        const Renderer::Color white(1.0f, 1.0f, 1.0f, alpha);
        return Draw(style, [&](Renderer::LineRenderer& lines) {
            lines.AddStrip(points.data(), points.size(), &white, true, closed);
        });
    }

    /** @brief How many white pixels the frame's light would make. */
    static auto Light(const Frame& frame) -> double
    {
        return frame.Mean(0) / 255.0 * frame.width * frame.height;
    }

    static auto Brightest(const Frame& frame) -> int
    {
        int brightest = 0;
        for (size_t index = 0; index < frame.pixels.size(); index += 4)
        {
            brightest = std::max<int>(brightest, frame.pixels[index]);
        }
        return brightest;
    }

    std::unique_ptr<libprojectM::Test::TestDevice> m_device;
    std::unique_ptr<Renderer::ShaderCache> m_shaders;
    std::unique_ptr<Renderer::LineRenderer> m_lines;
    Renderer::RenderContext m_context;
};

TEST_F(LineRendererTest, ALineCoversItsLengthTimesItsWidth)
{
    for (const float width : {0.5f, 1.0f, 1.5f, 4.0f})
    {
        LineStyle style;
        style.width = width;
        for (const float angle : {0.0f, 0.3f, 0.7854f, 1.2f, 1.5708f, 3.0f})
        {
            // Coverage is worked out from the distance to the line, which is exact along rows and columns.
            // Elsewhere it depends a little on where between the pixels the line is, most of all at 45 degrees.
            double average = 0.0;
            for (int eighth = 0; eighth < 8; eighth++)
            {
                const float shift = static_cast<float>(eighth) / 8.0f;
                const float x = 32.0f - 20.0f * std::cos(angle) - shift * std::sin(angle) * std::sqrt(2.0f);
                const float y = 32.0f - 20.0f * std::sin(angle) + shift * std::cos(angle) * std::sqrt(2.0f);
                const double light = Light(DrawStrip(style, {At(x, y), At(x + 40.0f * std::cos(angle), y + 40.0f * std::sin(angle))})) / 40.0;
                EXPECT_NEAR(light, width, 0.13) << "width " << width << ", angle " << angle << ", shift " << shift;
                average += light / 8.0;
            }
            EXPECT_NEAR(average, width, width * 0.03) << "width " << width << ", angle " << angle;
        }
    }
}

TEST_F(LineRendererTest, JointsAreDrawnOnce)
{
    const auto thin = OnePixel();
    // Segments are shorter than the line is wide, and no bend is tighter than half its width.
    LineStyle wide;
    wide.width = 5.0f;
    std::vector<Renderer::Point> straight;
    std::vector<Renderer::Point> wave;
    for (int i = 0; i <= 160; i++)
    {
        const float x = 12.0f + 0.25f * static_cast<float>(i);
        straight.push_back(At(x, 20.5f));
        wave.push_back(At(x, 32.0f + 8.0f * std::sin(x * 0.2f)));
    }
    const std::vector<Renderer::Point> corners{At(10.5f, 10.5f), At(50.5f, 14.5f), At(14.5f, 30.5f), At(50.5f, 50.5f), At(50.5f, 20.5f)};
    for (const auto& style : {thin, wide})
    {
        for (const auto& points : {straight, wave, corners})
        {
            EXPECT_LE(Brightest(DrawStrip(style, points, 0.5f)), 129) << points.size() << " points, " << style.width << " wide";
        }
        // Many short segments are one long one.
        EXPECT_NEAR(Light(DrawStrip(style, straight)), Light(DrawStrip(style, {straight.front(), straight.back()})), 0.6);
    }

    // No hole on the outside of a sharp bend either: the wide line's joints are round.
    const auto bend = DrawStrip(wide, {At(10.0f, 32.0f), At(40.0f, 34.0f), At(10.0f, 36.0f)});
    EXPECT_GT(bend.At(41.5 / kSize, 1.0 - 34.0 / kSize)[0], 200);
}

TEST_F(LineRendererTest, ALoopIsClosedAndHasNoEnds)
{
    const std::vector<Renderer::Point> square{At(12.0f, 12.0f), At(52.0f, 12.0f), At(52.0f, 52.0f), At(12.0f, 52.0f)};
    EXPECT_NEAR(Light(DrawStrip(OnePixel(), square)), 120.0, 1.5);
    EXPECT_NEAR(Light(DrawStrip(OnePixel(), square, 1.0f, true)), 160.0, 1.5);
    auto closedByHand = square;
    closedByHand.push_back(square.front());
    EXPECT_NEAR(Light(DrawStrip(OnePixel(), closedByHand, 1.0f, true)), 160.0, 1.5) << "the last point is the first one";
    EXPECT_NEAR(Light(DrawStrip(OnePixel(), {square[0], square[1]}, 1.0f, true)), 40.0, 0.5) << "there and back";
}

TEST_F(LineRendererTest, WildPointsDoNotSpoilTheRest)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    const auto thin = OnePixel();

    // A point that is no number leaves a gap.
    EXPECT_NEAR(Light(DrawStrip(thin, {At(10.0f, 20.0f), At(20.0f, 20.0f), {nan, 0.0f}, At(40.0f, 20.0f), At(50.0f, 20.0f), {0.0f, infinity}})), 20.0, 0.3);
    // One far outside is where the line goes to.
    for (const float far : {1.0e3f, 1.0e5f})
    {
        EXPECT_NEAR(Light(DrawStrip(thin, {At(10.0f, 20.5f), {far, At(0.0f, 20.5f).Y()}})), 54.0, 0.6) << far;
        EXPECT_NEAR(Light(DrawStrip(thin, {{-far, At(0.0f, 20.5f).Y()}, At(10.0f, 20.5f), At(10.0f, 50.0f)})), 39.5, 1.0) << far;
        EXPECT_NEAR(Light(DrawStrip(thin, {{-far, -far}, {far, -far}, {far, far}})), 0.0, 0.001) << far;
    }
    // Where a float has no digits left for pixels, that segment may be missing, but nothing else changes.
    for (const float far : {1.0e18f, 3.0e38f})
    {
        const double light = Light(DrawStrip(thin, {{-far, At(0.0f, 20.5f).Y()}, At(10.0f, 20.5f), At(10.0f, 50.0f)}));
        EXPECT_GT(light, 29.0) << far;
        EXPECT_LT(light, 40.5) << far;
    }
    // Nothing to draw.
    EXPECT_EQ(Brightest(DrawStrip(thin, {})), 0);
    EXPECT_EQ(Brightest(DrawStrip(thin, {At(10.0f, 10.0f)})), 0);
    EXPECT_EQ(Brightest(DrawStrip(thin, {At(10.0f, 10.0f), At(10.0f, 10.0f), At(10.0f, 10.0f)}, 1.0f, true)), 0);
}

TEST_F(LineRendererTest, DotsHaveTheAreaOfASquare)
{
    const Renderer::Color white(1.0f, 1.0f, 1.0f, 1.0f);
    for (const float size : {0.5f, 1.0f, 2.0f, 6.0f})
    {
        for (const float shift : {0.0f, 0.25f, 0.5f})
        {
            const std::vector<Renderer::Point> points{At(16.0f + shift, 16.0f), At(48.0f, 48.0f + shift), {std::numeric_limits<float>::quiet_NaN(), 0.0f}};
            const auto frame = Draw(LineStyle::Dots(size, false), [&](Renderer::LineRenderer& lines) {
                lines.AddDots(points.data(), points.size(), &white, true);
            });
            EXPECT_NEAR(Light(frame), 2.0 * size * size, 2.0 * size * size * 0.15) << "size " << size << ", shift " << shift;
        }
    }
}

TEST_F(LineRendererTest, ColorsRunFromPointToPoint)
{
    const std::vector<Renderer::Point> points{At(8.0f, 32.5f), At(56.0f, 32.5f)};
    const std::vector<Renderer::Color> colors{{1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}};
    const auto frame = Draw(OnePixel(), [&](Renderer::LineRenderer& lines) {
        lines.AddStrip(points.data(), points.size(), colors.data(), false, false);
    });
    EXPECT_TRUE(libprojectM::Test::Near(frame.At(8.5 / kSize, 1.0 - 32.5 / kSize), {252, 0, 3}, 4));
    EXPECT_TRUE(libprojectM::Test::Near(frame.At(32.5 / kSize, 1.0 - 32.5 / kSize), {125, 0, 130}, 4));
}

// ---- Presets ---------------------------------------------------------------------------------

namespace {

/** @brief A preset that draws nothing but what @a keys add, afresh every frame unless @a warp says otherwise. */
auto LinePreset(const std::string& keys, const std::string& warp = "0") -> std::string
{
    return ExtensionPresetHead() + "per_frame_1=decay=0;\n" + keys +
           ShaderLines("warp_", "shader_body {\nret = " + warp + ";\n}\n") + ShaderLines("comp_", "shader_body {\nret = tex2D(sampler_main, uv).xyz;\n}\n");
}

/** @brief A white custom wave from (@a x1, @a y1) to (@a x2, @a y2), 0..1 across the canvas. */
auto WavePreset(const std::array<std::string, 4>& line, const std::string& keys = {}) -> std::string
{
    // The first of two equal keys counts.
    return LinePreset(keys + "wavecode_0_enabled=1\nwavecode_0_samples=512\nwavecode_0_r=1\nwavecode_0_g=1\nwavecode_0_b=1\nwavecode_0_a=1\n" +
                      "wave_0_per_point1=x=" + line[0] + "+sample*(" + line[2] + "-(" + line[0] + "));\n" +
                      "wave_0_per_point2=y=" + line[1] + "+sample*(" + line[3] + "-(" + line[1] + "));\n");
}

const std::array<std::string, 4> Horizontal{"0", "0.37", "1", "0.37"};
const std::array<std::string, 4> Vertical{"0.37", "0", "0.37", "1"};

/** @brief How many lit pixels a line across the whole canvas has at each point, averaged over its middle half. */
auto Thickness(const Frame& frame, bool horizontal) -> double
{
    const int length = horizontal ? frame.width : frame.height;
    double sum = 0.0;
    for (int row = horizontal ? 0 : frame.height / 4; row < (horizontal ? frame.height : frame.height * 3 / 4); row++)
    {
        for (int column = horizontal ? frame.width / 4 : 0; column < (horizontal ? frame.width * 3 / 4 : frame.width); column++)
        {
            sum += frame.pixels[(static_cast<size_t>(row) * frame.width + column) * 4];
        }
    }
    return sum / 255.0 / (length / 2.0);
}

} // namespace

class LineRenderingTest : public libprojectM::Test::ExtensionRenderTest
{
protected:
    /** @brief Renders @a preset on a fresh engine. */
    auto Render(const std::string& preset, int width, int height, projectm_line_mode mode = PROJECTM_LINES_SMOOTH, float scale = 1.0f) -> Frame
    {
        ExtensionTestEngine engine(*m_device, width, height);
        EXPECT_TRUE(projectm_set_line_mode(engine.Handle(), mode));
        projectm_set_line_scale(engine.Handle(), scale);
        // A sound for the waves that follow it.
        std::vector<float> samples(1024);
        for (size_t i = 0; i < samples.size() / 2; i++)
        {
            samples[2 * i] = samples[2 * i + 1] = 0.4f * std::sin(static_cast<float>(i) * 0.05f);
        }
        projectm_pcm_add_float(engine.Handle(), samples.data(), 512, PROJECTM_STEREO);
        engine.Load(preset);
        auto frame = engine.Render(2);
        EXPECT_TRUE(engine.Failures().empty()) << engine.Failures().front();
        return frame;
    }

    /** @brief The light of both modes on a canvas where lines have their classic width. */
    void ExpectClassicBrightness(const std::string& preset, double tolerance)
    {
        const double classic = Render(preset, 320, 240, PROJECTM_LINES_CLASSIC).Mean(0);
        const double smooth = Render(preset, 320, 240).Mean(0);
        ASSERT_GT(classic, 0.03) << "the preset draws nothing";
        if (libprojectM::Test::TestDevice::IsWebGpu())
        {
            // The software Vulkan device draws an API line one pixel wide across it, not along its steeper axis.
            tolerance += 0.1;
        }
        EXPECT_NEAR(smooth / classic, 1.0, tolerance) << smooth << " against " << classic;
    }
};

TEST_F(LineRenderingTest, SettingsAreCheckedAndKept)
{
    const auto handle = Engine().Handle();
    EXPECT_EQ(projectm_get_line_mode(handle), PROJECTM_LINES_SMOOTH);
    EXPECT_EQ(projectm_get_line_scale(handle), 1.0f);
    EXPECT_TRUE(projectm_set_line_mode(handle, PROJECTM_LINES_CLASSIC));
    EXPECT_FALSE(projectm_set_line_mode(handle, 2));
    EXPECT_FALSE(projectm_set_line_mode(handle, -1));
    EXPECT_EQ(projectm_get_line_mode(handle), PROJECTM_LINES_CLASSIC);

    projectm_set_line_scale(handle, 2.5f);
    EXPECT_EQ(projectm_get_line_scale(handle), 2.5f);
    projectm_set_line_scale(handle, std::numeric_limits<float>::quiet_NaN());
    projectm_set_line_scale(handle, std::numeric_limits<float>::infinity());
    EXPECT_EQ(projectm_get_line_scale(handle), 2.5f);
    projectm_set_line_scale(handle, 0.0f);
    EXPECT_EQ(projectm_get_line_scale(handle), 0.25f);
    projectm_set_line_scale(handle, 100.0f);
    EXPECT_EQ(projectm_get_line_scale(handle), 8.0f);
}

TEST_F(LineRenderingTest, ThicknessIsAShareOfTheHeight)
{
    // From 1080 lines on, the same share. Below, the pixels a line has at 1080: fewer would only be fainter.
    const std::array<std::pair<int, int>, 4> canvases{{{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}}};
    for (const bool thick : {false, true})
    {
        const std::string keys = thick ? "wavecode_0_bDrawThick=1\n" : "";
        for (const auto& [width, height] : canvases)
        {
            const double expected = LineStyle::Width(thick ? LineStyle::Passes::HalfPixelOffsets : LineStyle::Passes::Single) / std::min(height, 1080);
            for (const bool horizontal : {true, false})
            {
                const auto frame = Render(WavePreset(horizontal ? Horizontal : Vertical, keys), width, height);
                EXPECT_NEAR(Thickness(frame, horizontal) / height / expected, 1.0, 0.1)
                    << (thick ? "thick " : "thin ") << (horizontal ? "horizontal" : "vertical") << " line at " << width << "x" << height;
            }
        }
    }
}

TEST_F(LineRenderingTest, ClassicLinesAreOnePixelOnEveryCanvas)
{
    for (const auto& [width, height] : {std::pair{640, 360}, std::pair{1920, 1080}})
    {
        const auto frame = Render(WavePreset(Horizontal), width, height, PROJECTM_LINES_CLASSIC);
        EXPECT_NEAR(Thickness(frame, true), 1.0, 0.05) << height;
        const auto scaled = Render(WavePreset(Horizontal), width, height, PROJECTM_LINES_CLASSIC, 4.0f);
        EXPECT_EQ(frame.pixels, scaled.pixels) << "the scale is for smooth lines";
    }
}

TEST_F(LineRenderingTest, AThickClassicWaveIsAsThickHorizontally)
{
    // The four passes are half a pixel apart in both directions. The vertical distance was half a pixel
    // of the width, so on a wide canvas a horizontal line stayed on one row. Half of all positions of a
    // line reach a second row; ten a tenth of a pixel apart find five.
    double rows = 0.0;
    double columns = 0.0;
    for (int tenth = 0; tenth < 10; tenth++)
    {
        // Both coordinates of a wave count in units of the longer side, from the center.
        const std::string at = "0.5+(10.05+" + std::to_string(tenth) + "*0.1)/512";
        const std::string keys = "wavecode_0_bDrawThick=1\n";
        rows += Thickness(Render(WavePreset({"0", at, "1", at}, keys), 512, 64, PROJECTM_LINES_CLASSIC), true) / 10.0;
        columns += Thickness(Render(WavePreset({at, "0", at, "1"}, keys), 512, 64, PROJECTM_LINES_CLASSIC), false) / 10.0;
    }
    EXPECT_NEAR(columns, 1.5, 0.11);
    EXPECT_NEAR(rows, 1.5, 0.11);
}

TEST_F(LineRenderingTest, WavesKeepTheirBrightness)
{
    // A circle: classic lines are thinner the steeper they are, up to 45 degrees.
    const std::string circle = "wavecode_0_samples=64\nwave_0_per_point1=x=0.5+0.3*cos(sample*6.2831853);\n"
                               "wave_0_per_point2=y=0.5+0.3*sin(sample*6.2831853);\n";
    for (const char* thick : {"", "wavecode_0_bDrawThick=1\n"})
    {
        for (const char* additive : {"", "wavecode_0_bAdditive=1\n"})
        {
            for (const char* alpha : {"0.1", "0.4", "1"})
            {
                SCOPED_TRACE(std::string(thick) + additive + alpha);
                ExpectClassicBrightness(WavePreset(Horizontal, circle + thick + additive + "wavecode_0_r=0.5\nwavecode_0_a=" + alpha + "\n"), 0.08);
            }
        }
    }
}

TEST_F(LineRenderingTest, DotsKeepTheirBrightness)
{
    // 100 samples are 199 dots, which do not touch.
    const std::array<std::string, 4> line{"0.02", "0.4", "0.98", "0.8"};
    for (const char* thick : {"", "wavecode_0_bDrawThick=1\n"})
    {
        SCOPED_TRACE(thick);
        ExpectClassicBrightness(WavePreset(line, std::string(thick) + "wavecode_0_bUseDots=1\nwavecode_0_samples=50\nwavecode_0_a=0.5\n"), 0.12);
    }
}

TEST_F(LineRenderingTest, TheMainWaveKeepsItsBrightness)
{
    // The horizontal line wave (6) with thick lines, dots and additive drawing. A level line is where the
    // classic one is thickest, a tenth more than on average.
    for (const char* keys : {"", "bWaveThick=1\n", "bWaveDots=1\n", "bAdditiveWaves=1\n", "bWaveThick=1\nbAdditiveWaves=1\n"})
    {
        SCOPED_TRACE(keys);
        ExpectClassicBrightness(LinePreset("nWaveMode=6\nfWaveScale=1\nwave_r=0.5\nwave_g=0.5\nwave_b=0.5\nbMaximizeWaveColor=0\n" + std::string(keys) +
                                           "per_frame_2=wave_a=0.3;\n"),
                                0.15);
    }
}

TEST_F(LineRenderingTest, OutlinesAndMotionVectorsFollowTheScale)
{
    const std::string outline = LinePreset("shapecode_0_enabled=1\nshapecode_0_sides=4\nshapecode_0_rad=0.4\nshapecode_0_a=0\nshapecode_0_a2=0\n"
                                           "shapecode_0_border_r=1\nshapecode_0_border_g=1\nshapecode_0_border_b=1\nshapecode_0_border_a=0.5\n");
    // Vectors are drawn into the image that is about to be warped, and show where each pixel comes from.
    const std::string vectors = LinePreset("nMotionVectorsX=12\nnMotionVectorsY=9\nmv_a=1\nmv_r=1\nmv_l=4\nper_frame_2=mv_a=1;zoom=1.1;\n", "tex2D(sampler_main, uv_orig).xyz");
    for (const auto& preset : {outline, vectors})
    {
        const double plain = Render(preset, 320, 240).Mean(0);
        ASSERT_GT(plain, 0.05);
        EXPECT_NEAR(Render(preset, 320, 240, PROJECTM_LINES_SMOOTH, 2.0f).Mean(0) / plain, 2.0, 0.2);
        EXPECT_NEAR(Render(preset, 720, 1080 * 2).Mean(0) / Render(preset, 360, 1080).Mean(0), 1.0, 0.1) << "twice the height";
    }
    EXPECT_NEAR(Render(outline, 320, 240).Mean(0) / Render(outline, 320, 240, PROJECTM_LINES_CLASSIC).Mean(0), 1.0, 0.3);
}
