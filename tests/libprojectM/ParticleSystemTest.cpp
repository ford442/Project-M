/**
 * @file ParticleSystemTest.cpp
 * @brief [pm_ext] particles_N_: births, start values, both evaluation paths, layers and blending (#417 phase 2).
 */

#include "EvalPathOverride.hpp"
#include "ExtensionTestEngine.hpp"

#include <MilkdropPreset/ParticleSystem.hpp>
#include <MilkdropPreset/PerPixelGlslLowering.hpp>

#include <cmath>
#include <set>

namespace {

using libprojectM::MilkdropPreset::ParticleSystem;
using libprojectM::MilkdropPreset::PerPixelGlslLowering;
using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::Frame;
using libprojectM::Test::Near;
using libprojectM::Test::SetPerPixelEvalOverride;
using libprojectM::Test::ShaderLines;
using libprojectM::Test::TestDevice;

class ParticleSystemTest : public libprojectM::Test::ExtensionRenderTest
{
protected:
    void TearDown() override
    {
        SetPerPixelEvalOverride(nullptr);
        ExtensionRenderTest::TearDown();
    }

    /** @brief A preset that clears to a dark blue every frame and shows the picture as it is. */
    static auto Preset(const std::string& keys, const std::string& warp = "ret = float3(0, 0, 0.2);", const std::string& frameKeys = {}) -> std::string
    {
        return ExtensionPresetHead() + frameKeys + ShaderLines("warp_", "shader_body\n{\n" + warp + "\n}") +
               ShaderLines("comp_", "shader_body\n{\nret = tex2D(sampler_main, uv).xyz;\n}") +
               "[pm_ext]\npm_ext_version=1\n" + keys;
    }

    /** @brief Whether this device and build run a system's equations on the GPU. */
    static auto GpuPathExpected() -> bool
    {
        return PerPixelGlslLowering::Available() && !TestDevice::IsWebGpu();
    }

    /** @brief Renders @p preset on a path of its own engine with a fixed seed. */
    auto RenderOnPath(const std::string& preset, bool cpu, int frames, uint32_t seed = 7) -> Frame
    {
        SetPerPixelEvalOverride(cpu ? "cpu" : nullptr);
        projectm_set_deterministic_seed(seed);
        libprojectM::Test::ExtensionTestEngine engine(*m_device);
        engine.Load(preset);
        const auto frame = engine.Render(frames);
        const auto stats = engine.Stats();
        EXPECT_GT(stats.particles, 0u);
        EXPECT_EQ(stats.particles_on_gpu, cpu || !GpuPathExpected() ? 0u : stats.particles);
        EXPECT_TRUE(engine.Failures().empty());
        projectm_clear_deterministic_seed();
        SetPerPixelEvalOverride(nullptr);
        return frame;
    }

    /** @brief Runs @p check on the CPU path and on the device's own. */
    void OnBothPaths(const std::function<void(bool cpu)>& check)
    {
        for (const bool cpu : {false, true})
        {
            SCOPED_TRACE(cpu ? "CPU" : "device");
            check(cpu);
        }
    }
};

constexpr std::array<int, 3> Background{0, 0, 51};

} // namespace

TEST(ParticleRandomTest, EveryRandCallGetsAVariableOfItsOwn)
{
    int calls{};
    EXPECT_EQ(ParticleSystem::ReplaceRandCalls("x = rand(10) + RAND (y);", calls),
              "x = (pmrand0*max(1,floor(10))) + (pmrand1*max(1,floor(y)));");
    EXPECT_EQ(calls, 2);
    EXPECT_EQ(ParticleSystem::ReplaceRandCalls("x = rand(rand(3) + (1));", calls),
              "x = (pmrand0*max(1,floor((pmrand1*max(1,floor(3))) + (1))));");
    EXPECT_EQ(calls, 2);
    // Other names, comments and calls the compiler refuses stay as they are.
    for (const char* text : {"grand(1) + rand1(2) + rand", "x = rand(", "x = rand();", "", "rand"})
    {
        EXPECT_EQ(ParticleSystem::ReplaceRandCalls(text, calls), text);
        EXPECT_EQ(calls, 0);
    }
    // A call inside one that is never closed still counts.
    EXPECT_EQ(ParticleSystem::ReplaceRandCalls("x = rand(1 + rand( 2 );", calls), "x = rand(1 + (pmrand0*max(1,floor( 2 )));");
    EXPECT_EQ(calls, 1);

    ParticleSystem::ReplaceRandCalls("x = 1; // rand(5)\n/* rand(6) */", calls);
    EXPECT_EQ(calls, 0);
}

TEST(ParticleRandomTest, NumbersAreStatelessAndSpread)
{
    double sum = 0.0;
    std::set<float> distinct;
    for (uint32_t particle = 0; particle < 1000; particle++)
    {
        const float value = ParticleSystem::RandomNumber(1, particle, 1, 16);
        EXPECT_GE(value, 0.0f);
        EXPECT_LE(value, 1.0f);
        EXPECT_EQ(value, ParticleSystem::RandomNumber(1, particle, 1, 16));
        distinct.insert(value);
        sum += value;
    }
    EXPECT_GT(distinct.size(), 990u);
    EXPECT_NEAR(sum / 1000.0, 0.5, 0.05);
    const float value = ParticleSystem::RandomNumber(1, 5, 1, 16);
    EXPECT_NE(value, ParticleSystem::RandomNumber(2, 5, 1, 16));
    EXPECT_NE(value, ParticleSystem::RandomNumber(1, 5, 2, 16));
    EXPECT_NE(value, ParticleSystem::RandomNumber(1, 5, 1, 17));
}

TEST_F(ParticleSystemTest, AParticleIsDrawnWhereXAndYSayOnBothLayers)
{
    for (const char* layer : {"feedback", "overlay"})
    {
        SCOPED_TRACE(layer);
        const auto preset = Preset(std::string("particles_0_count=1\nparticles_0_blend=alpha\nparticles_0_layer=") + layer +
                                   "\nparticles_0_init_1=x = 0.25; y = 0.75; size = 0.3; r = 1; g = 0.5; b = 0;\n"); // y = 1 is the top, as for custom waves.
        OnBothPaths([&](bool cpu) {
            const auto frame = RenderOnPath(preset, cpu, 3);
            EXPECT_TRUE(Near(frame.At(0.25, 0.25), {255, 128, 0}));
            EXPECT_TRUE(Near(frame.At(0.25, 0.75), Background));
            EXPECT_TRUE(Near(frame.At(0.75, 0.25), Background));
            // The dot is 0.3 wide.
            EXPECT_FALSE(Near(frame.At(0.35, 0.25), Background, 10));
            EXPECT_TRUE(Near(frame.At(0.42, 0.25), Background));
        });
    }
}

TEST_F(ParticleSystemTest, XAndYHaveTheSameScaleOnAWideCanvas)
{
    projectm_set_deterministic_seed(1);
    libprojectM::Test::ExtensionTestEngine engine(*m_device, 128, 64);
    ASSERT_TRUE(engine.Valid());
    // y is 0.25 to 0.75 on a canvas half as high as it is wide, like a custom wave's.
    engine.Load(Preset("particles_0_count=1\nparticles_0_blend=alpha\nparticles_0_init_1=x = 0.25; y = 0.625; size = 0.125;\n"));
    const auto frame = engine.Render(2);
    EXPECT_TRUE(Near(frame.At(0.25, 0.25), {255, 255, 255}));
    EXPECT_FALSE(Near(frame.At(0.285, 0.25), Background, 10));
    EXPECT_FALSE(Near(frame.At(0.25, 0.32), Background, 10));
    EXPECT_TRUE(Near(frame.At(0.33, 0.25), Background));
    EXPECT_TRUE(Near(frame.At(0.25, 0.41), Background));
    projectm_clear_deterministic_seed();
}

TEST_F(ParticleSystemTest, OnlyTheFeedbackLayerLeavesTrails)
{
    // The particle jumps to the other side after the first frames; the picture keeps what was drawn.
    const std::string equations = "particles_0_count=1\nparticles_0_life=100\nparticles_0_blend=alpha\n"
                                  "particles_0_init_1=size = 0.3; y = 0.5;\n"
                                  "particles_0_per_particle_1=x = if(above(age, 0.05), 0.75, 0.25);\n";
    const std::string keep = "ret = tex2D(sampler_main, uv).xyz;";
    OnBothPaths([&](bool cpu) {
        const auto feedback = RenderOnPath(Preset(equations + "particles_0_layer=feedback\n", keep), cpu, 8);
        EXPECT_TRUE(Near(feedback.At(0.25, 0.5), {255, 255, 255}));
        EXPECT_TRUE(Near(feedback.At(0.75, 0.5), {255, 255, 255}));
        const auto overlay = RenderOnPath(Preset(equations + "particles_0_layer=overlay\n", keep), cpu, 8);
        EXPECT_TRUE(Near(overlay.At(0.25, 0.5), {0, 0, 0}));
        EXPECT_TRUE(Near(overlay.At(0.75, 0.5), {255, 255, 255}));
    });
}

TEST_F(ParticleSystemTest, AdditiveAddsAndAlphaCovers)
{
    const std::string equations = "particles_0_count=1\nparticles_0_init_1=size = 1; r = 0.5; g = 0; b = 0.5; a = 0.5;\n";
    OnBothPaths([&](bool cpu) {
        EXPECT_TRUE(Near(RenderOnPath(Preset(equations + "particles_0_blend=additive\n"), cpu, 2).At(0.5, 0.5), {64, 0, 115}));
        EXPECT_TRUE(Near(RenderOnPath(Preset(equations + "particles_0_blend=alpha\n"), cpu, 2).At(0.5, 0.5), {64, 0, 89}));
    });
}

TEST_F(ParticleSystemTest, StateIsKeptAndAParticleIsBornAgainAfterItsLife)
{
    // vx counts the frames since the birth, 60 a second; life is half a second.
    const auto preset = Preset("particles_0_count=1\nparticles_0_life=0.5\nparticles_0_blend=alpha\n"
                               "particles_0_init_1=size = 1; vx = 0;\n"
                               "particles_0_per_particle_1=r = vx / 60; g = age; b = life; vx = vx + 1;\n");
    OnBothPaths([&](bool cpu) {
        const auto before = RenderOnPath(preset, cpu, 22).At(0.5, 0.5);
        EXPECT_TRUE(Near(before, {89, 89, 128})) << "21 frames after the birth";
        const auto after = RenderOnPath(preset, cpu, 41).At(0.5, 0.5);
        EXPECT_TRUE(Near(after, {43, 43, 128}, 6)) << "10 frames after the second birth";
    });
}

TEST_F(ParticleSystemTest, TheSystemFillsUpOverTheFirstLife)
{
    // Each particle has a quarter of the width to itself.
    const auto preset = Preset("particles_0_count=4\nparticles_0_life=1\nparticles_0_blend=alpha\n"
                               "particles_0_init_1=x = (id + 0.5) / count; size = 0.2;\n");
    OnBothPaths([&](bool cpu) {
        const auto early = RenderOnPath(preset, cpu, 20); // The last two are born at 0 and 1/4 s.
        EXPECT_TRUE(Near(early.At(0.125, 0.5), Background));
        EXPECT_TRUE(Near(early.At(0.375, 0.5), Background));
        EXPECT_TRUE(Near(early.At(0.625, 0.5), {255, 255, 255}));
        EXPECT_TRUE(Near(early.At(0.875, 0.5), {255, 255, 255}));
        const auto full = RenderOnPath(preset, cpu, 62);
        EXPECT_TRUE(Near(full.At(0.125, 0.5), {255, 255, 255}));
        EXPECT_TRUE(Near(full.At(0.875, 0.5), {255, 255, 255}));
    });
}

TEST_F(ParticleSystemTest, EmittersPlaceTheBirths)
{
    const auto preset = [](const char* emitter) {
        return Preset(std::string("particles_0_count=2000\nparticles_0_life=0.1\nparticles_0_blend=alpha\nparticles_0_init_1=size = 0.08;\nparticles_0_emitter=") + emitter + "\n");
    };
    OnBothPaths([&](bool cpu) {
        const auto point = RenderOnPath(preset("point"), cpu, 12);
        EXPECT_TRUE(Near(point.At(0.5, 0.5), {255, 255, 255}));
        EXPECT_TRUE(Near(point.At(0.62, 0.5), Background));
        const auto ring = RenderOnPath(preset("ring"), cpu, 12);
        EXPECT_TRUE(Near(ring.At(0.5, 0.5), Background));
        EXPECT_FALSE(Near(ring.At(0.75, 0.5), Background, 60));
        EXPECT_FALSE(Near(ring.At(0.5, 0.25), Background, 60));
        EXPECT_TRUE(Near(ring.At(0.95, 0.5), Background));
        const auto screen = RenderOnPath(preset("screen"), cpu, 12);
        // A quarter of each frame's dots in every quadrant.
        for (const double u : {0.25, 0.75})
        {
            for (const double v : {0.25, 0.75})
            {
                double red = 0.0;
                for (int step = 0; step < 100; step++)
                {
                    red += screen.At(u - 0.2 + 0.04 * (step % 10), v - 0.2 + 0.04 * (step / 10))[0] / 100.0;
                }
                EXPECT_GT(red, 100.0) << u << ", " << v;
            }
        }
    });
}

TEST_F(ParticleSystemTest, BothPathsAndTwoRunsDrawTheSamePicture)
{
    if (!GpuPathExpected())
    {
        GTEST_SKIP() << "this build and device have only the CPU path";
    }
    const auto preset = Preset("particles_0_count=600\nparticles_0_life=0.6\nparticles_0_emitter=ring\nparticles_0_blend=alpha\n"
                               "particles_0_init_1=vx = 0.3 * cos(angle) + rand(100) * 0.001; vy = 0.3 * sin(angle);\n"
                               "particles_0_init_2=r = rand(2) * 0.5; g = q1; b = 0.2 + time * 0; size = 0.05;\n"
                               "particles_0_per_particle_1=x = x + vx * dt; y = y + vy * dt + rand(5) * 0.0002;\n"
                               "particles_0_per_particle_2=a = 1 - age / life; vy = vy + if(below(id % 7, 3), 0.01, sin(age * 9) * 0.01);\n",
                               "ret = float3(0, 0, 0.2);", "per_frame_1=q1 = 0.75;\n");
    const auto gpu = RenderOnPath(preset, false, 50);
    const auto cpu = RenderOnPath(preset, true, 50);
    size_t different = 0;
    for (size_t index = 0; index < gpu.pixels.size(); index++)
    {
        different += std::abs(gpu.pixels[index] - cpu.pixels[index]) > 8 ? 1 : 0;
    }
    EXPECT_LT(static_cast<double>(different) / static_cast<double>(gpu.pixels.size()), 0.01);
    EXPECT_GT(gpu.Mean(0), 5.0);

    EXPECT_EQ(gpu.pixels, RenderOnPath(preset, false, 50).pixels) << "the same seed";
    EXPECT_NE(gpu.pixels, RenderOnPath(preset, false, 50, 8).pixels) << "another seed";
}

TEST_F(ParticleSystemTest, EquationsTheGpuCannotRunTurnTheBlockOff)
{
    if (!PerPixelGlslLowering::Available())
    {
        GTEST_SKIP() << "nothing is refused without the expression tree";
    }
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    struct Case {
        const char* keys;
        const char* message;
    };
    for (const auto& [keys, message] : {
             Case{"particles_0_per_particle_1=x = megabuf(id);\n", "its per_particle code"},
             Case{"particles_0_per_particle_1=reg01 = reg01 + 1;\n", "its per_particle code"},
             Case{"particles_0_init_1=carried = carried + 0.01; x = carried;\n", "its init code"},
             Case{"particles_0_init_1=x = ;\n", "its init code does not compile"},
             Case{"particles_0_per_particle_1=x = no_such_function(1);\n", "its per_particle code does not compile"}})
    {
        SCOPED_TRACE(keys);
        engine.Load(Preset(std::string("particles_0_count=1\nparticles_0_init_9=size = 1;\n") + keys));
        EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), Background));
        EXPECT_TRUE(engine.Failures().empty()) << engine.Failures().front();
        EXPECT_EQ(engine.Stats().particles, 0u);
        EXPECT_NE(engine.Log().find(std::string("particles_0 is not rendered: ") + message), std::string::npos) << engine.Log();
    }
    std::string manyCalls = "particles_0_count=1\nparticles_0_init_1=x = 0";
    for (int call = 0; call <= ParticleSystem::MaxRandCalls; call++)
    {
        manyCalls += " + rand(2)";
    }
    engine.Load(Preset(manyCalls + ";\n"));
    engine.Render(1);
    EXPECT_NE(engine.Log().find("calls rand() 33 times"), std::string::npos) << engine.Log();
}

TEST_F(ParticleSystemTest, TheCpuPathCapsTheCountAndSaysSo)
{
    SetPerPixelEvalOverride("cpu");
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset("particles_0_count=10000\n"));
    engine.Render(2);
    EXPECT_EQ(engine.Stats().particles, static_cast<uint32_t>(ParticleSystem::MaxCpuCount));
    EXPECT_EQ(engine.Stats().particles_on_gpu, 0u);
    EXPECT_NE(engine.Log().find("particles_0_count=10000 reduced to 4096"), std::string::npos) << engine.Log();
}

TEST_F(ParticleSystemTest, SpritesAreUprightAndTintedLikeAShapesImage)
{
    const libprojectM::Test::TemporaryDirectory directory("pm-particle-test");
    // Red and green above blue and white.
    directory.WriteTga("quadrants.tga", 2, 2, {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}});
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.SetTextureDirectory(directory.Path());

    const std::string sprite = "particles_0_count=1\nparticles_0_blend=alpha\nparticles_0_texture=quadrants\nparticles_0_init_1=size = 0.8;";
    // A square shape of the same size, whose corners the uv of 0 and 1 are at.
    engine.Load(Preset({}, "ret = float3(0, 0, 0.2);", "shapecode_0_enabled=1\nshapecode_0_sides=4\nshapecode_0_textured=1\nshapecode_0_image=quadrants\nshapecode_0_rad=1.13137\nshapecode_0_tex_zoom=0.7071\n"
                                                       "shapecode_0_r=1\nshapecode_0_g=1\nshapecode_0_b=1\nshapecode_0_a=1\nshapecode_0_r2=1\nshapecode_0_g2=1\nshapecode_0_b2=1\nshapecode_0_a2=1\nshapecode_0_border_a=0\n"));
    const auto shape = engine.Render(2);
    engine.Load(Preset(sprite + "\n"));
    const auto frame = engine.Render(2);
    const std::array<std::array<int, 3>, 4> quadrants{{{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}}};
    for (int index = 0; index < 4; index++)
    {
        SCOPED_TRACE(index);
        const double u = index % 2 == 0 ? 0.15 : 0.85;
        const double v = index / 2 == 0 ? 0.15 : 0.85;
        EXPECT_TRUE(Near(frame.At(u, v), quadrants.at(index)));
        if (index < 3)
        {
            // The shape filters the image differently, but has the same colour in the same corner.
            const auto color = shape.At(u, v);
            EXPECT_EQ(std::max_element(color.begin(), color.end()) - color.begin(), index) << "a custom shape with the image";
        }
    }
    EXPECT_TRUE(Near(frame.At(0.05, 0.5), Background));

    engine.Load(Preset(sprite + " r = 0.5; g = 0.5; b = 0;\n"));
    EXPECT_TRUE(Near(engine.Render(2).At(0.85, 0.85), {128, 128, 0}));
}

TEST_F(ParticleSystemTest, AMissingSpriteFallsBackToDots)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    for (int load = 0; load < 2; load++)
    {
        engine.Load(Preset("particles_0_count=1\nparticles_0_blend=alpha\nparticles_0_texture=no_such_sprite\nparticles_0_init_1=size = 0.4;\n"));
        const auto frame = engine.Render(2);
        EXPECT_TRUE(Near(frame.At(0.5, 0.5), {255, 255, 255}));
        EXPECT_TRUE(Near(frame.At(0.32, 0.32), Background)) << "a corner of the quad";
    }
    EXPECT_NE(engine.Log().find("particles_0_texture=no_such_sprite was not found"), std::string::npos) << engine.Log();
}

TEST_F(ParticleSystemTest, FourSystemsDrawInOrder)
{
    std::string keys;
    for (int index = 3; index >= 0; index--)
    {
        const auto prefix = "particles_" + std::to_string(index) + "_";
        keys += prefix + "count=1\n" + prefix + "blend=alpha\n" + prefix + "init_1=x = " + std::to_string(0.2 * (index + 1)) +
                "; size = 0.3; r = " + std::to_string(0.25 * (index + 1)) + "; g = 0; b = 0;\n";
    }
    OnBothPaths([&](bool cpu) {
        const auto frame = RenderOnPath(Preset(keys), cpu, 2);
        for (int index = 0; index < 4; index++)
        {
            EXPECT_TRUE(Near(frame.At(0.2 * (index + 1), 0.5), {64 * (index + 1) - (index == 3 ? 1 : 0), 0, 0}, 4)) << index;
        }
    });
}

TEST_F(ParticleSystemTest, TheFixtureRendersWithAndWithoutTheSection)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    const auto preset = Fixture("410-ext-particles.milk");
    engine.LoadPrepared(preset);
    const auto with = engine.Render(30);
    EXPECT_EQ(engine.Stats().particles, 4096u);
    engine.Load(WithoutExtensions(preset));
    const auto without = engine.Render(30);
    EXPECT_EQ(engine.Stats().particles, 0u);
    EXPECT_TRUE(engine.Failures().empty());
    EXPECT_NE(with.pixels, without.pixels);
    EXPECT_GT(without.Mean(0) + without.Mean(1) + without.Mean(2), 0.5);
}
