/**
 * @file MeshLayersTest.cpp
 * @brief The [pm_ext] mesh layers (#417 phase 3): where their equations put them and what their
 *        shaders read, on a device (GL or WebGPU, see TestDevice.hpp). GltfMeshTest reads the files.
 */

#include "ExtensionTestEngine.hpp"

#include <MilkdropPreset/MeshLayers.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <string>

using libprojectM::MilkdropPreset::MeshLayers;
using libprojectM::Test::ExtensionPresetHead;
using libprojectM::Test::Near;
using libprojectM::Test::ShaderLines;
using libprojectM::Test::TemporaryDirectory;

namespace {

/** @brief Where a point of the mesh is on a picture of the given size, as uv, and its depth. */
auto Project(const MeshLayers::Placement& placement, const glm::vec3& point, int width = 100, int height = 100) -> glm::vec3
{
    const auto clip = MeshLayers::Transformation(placement, width, height) * glm::vec4(point, 1.0F);
    return {0.5F + 0.5F * clip.x / clip.w, 0.5F - 0.5F * clip.y / clip.w, clip.z / clip.w};
}

} // namespace

TEST(MeshPlacement, TheUnitSphereFillsTheShorterSide)
{
    // The point of the sphere a line of sight touches: the camera is 3 away, so its z is 1/3.
    const float height = std::sqrt(8.0F) / 3.0F;
    EXPECT_NEAR(Project({}, {0.0F, height, 1.0F / 3.0F}, 160, 90).y, 0.0F, 1e-5F);
    EXPECT_NEAR(Project({}, {0.0F, height, 1.0F / 3.0F}, 90, 160).y, 0.5F - 0.5F * 90.0F / 160.0F, 1e-5F);
    EXPECT_NEAR(Project({}, {height, 0.0F, 1.0F / 3.0F}, 90, 160).x, 1.0F, 1e-5F);
    EXPECT_LT(Project({}, {0.0F, 0.0F, 0.5F}).z, Project({}, {0.0F, 0.0F, -0.5F}).z);
}

TEST(MeshPlacement, RotationsTurnRoundTheMeshThenTipThenRoll)
{
    constexpr float quarter = 1.5707963F;
    // ry turns the front to the right, rx tips the top to the front, rz turns the right side up.
    EXPECT_GT(Project({.ry = quarter}, {0.0F, 0.0F, 0.5F}).x, 0.6F);
    EXPECT_LT(Project({.rx = quarter}, {0.0F, 0.5F, 0.0F}).z, Project({}, {0.0F, 0.0F, 0.0F}).z);
    EXPECT_LT(Project({.rz = quarter}, {0.5F, 0.0F, 0.0F}).y, 0.4F);
    // First ry, then rx: the axis ry turns around is the mesh's own and tips with it.
    const auto top = Project({.rx = 0.4F}, {0.0F, 0.5F, 0.0F});
    const auto turned = Project({.rx = 0.4F, .ry = 1.0F}, {0.0F, 0.5F, 0.0F});
    EXPECT_NEAR(top.x, turned.x, 1e-6F);
    EXPECT_NEAR(top.y, turned.y, 1e-6F);
}

namespace {

class MeshLayersTest : public libprojectM::Test::ExtensionRenderTest
{
protected:
    /** @brief The cube scaled so that its front face, seen straight, is a square around the centre. */
    static constexpr const char* Cube = "_file=test-cube.glb\n";

    auto Engine() -> libprojectM::Test::ExtensionTestEngine&
    {
        auto& engine = ExtensionRenderTest::Engine();
        engine.SetTextureDirectory(std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext");
        return engine;
    }

    /** @brief A preset whose composite shows the picture as it is. */
    static auto Preset(const std::string& extensions, const std::string& warp = "ret = 0;") -> std::string
    {
        return ExtensionPresetHead() + ShaderLines("warp_", "shader_body\n{\n" + warp + "\n}") +
               ShaderLines("comp_", "shader_body\n{\nret = tex2D(sampler_main, uv).xyz;\n}") +
               "[pm_ext]\npm_ext_version=1\n" + extensions;
    }

    /** @brief One mesh_N_ block. Without a shader it is material=flat. */
    static auto Mesh(int number, const std::string& equations, const std::string& shader = {}) -> std::string
    {
        const auto prefix = "mesh_" + std::to_string(number);
        auto block = prefix + Cube + prefix + "_per_frame_1=" + equations + "\n";
        if (!shader.empty())
        {
            block += prefix + "_material=shader\n" + ShaderLines(prefix + "_shader_", "shader_body\n{\n" + shader + "\n}");
        }
        return block;
    }

    static auto IsBlack(const std::array<int, 3>& pixel) -> bool
    {
        return pixel == std::array<int, 3>{0, 0, 0};
    }
};

} // namespace

TEST_F(MeshLayersTest, TheEquationsPlaceTheMeshUpright)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset(Mesh(0, "scale = 0.5; tx = -0.5; ty = 0.5;")));
    const auto frame = engine.Render(2);
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    EXPECT_FALSE(IsBlack(frame.At(0.25, 0.25)));
    EXPECT_TRUE(IsBlack(frame.At(0.75, 0.25)));
    EXPECT_TRUE(IsBlack(frame.At(0.25, 0.75)));
    EXPECT_TRUE(IsBlack(frame.At(0.75, 0.75)));
    EXPECT_EQ(engine.Stats().mesh_triangles, 12u);
    EXPECT_EQ(engine.Log().find("[pm_ext]"), std::string::npos) << engine.Log();

    // Time, q and the equations' own variables: q1 moves it, and n counts frames from 0.
    auto preset = Preset(Mesh(0, "n = n + 1; scale = 0.5; tx = if(above(n, 2), q1, -q1); ty = 0.5;"));
    preset.insert(preset.find("fDecay"), "per_frame_1=q1 = 0.5;\n");
    engine.Load(preset);
    EXPECT_FALSE(IsBlack(engine.Render(2).At(0.25, 0.25)));
    const auto later = engine.Render(1);
    EXPECT_TRUE(IsBlack(later.At(0.25, 0.25)));
    EXPECT_FALSE(IsBlack(later.At(0.75, 0.25)));
}

TEST_F(MeshLayersTest, FlatIsTheBaseColorLit)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset(Mesh(0, "scale = 1;")));
    // The front face: 0.3 + 0.7 * 0.727 of the base color (0.8, 0.2, 0.1), which the file has linear.
    const double light = 255.0 * (0.3 + 0.7 * 0.727);
    const std::array<int, 3> expected{static_cast<int>(light * std::pow(0.8, 1.0 / 2.2)), static_cast<int>(light * std::pow(0.2, 1.0 / 2.2)),
                                      static_cast<int>(light * std::pow(0.1, 1.0 / 2.2))};
    EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), expected));
}

TEST_F(MeshLayersTest, TheNearerMeshIsInFrontInAnyOrder)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    const std::string green = "ret = float3(0, 1, 0);";
    const std::string red = "ret = float3(1, 0, 0);";
    for (const bool nearFirst : {true, false})
    {
        SCOPED_TRACE(nearFirst);
        engine.Load(Preset(Mesh(0, nearFirst ? "scale = 0.5; tz = 1;" : "scale = 0.5; tz = -1;", nearFirst ? green : red) +
                           Mesh(1, nearFirst ? "scale = 0.5; tz = -1;" : "scale = 0.5; tz = 1;", nearFirst ? red : green)));
        // Twice, so that the depth buffer of the frame before does not hide anything.
        EXPECT_TRUE(Near(engine.Render(3).At(0.5, 0.5), {0, 255, 0}));
        EXPECT_EQ(engine.Stats().mesh_triangles, 24u);
    }
}

TEST_F(MeshLayersTest, TheShaderReadsTheSurfaceAndThePicture)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());

    // The front face's texture coordinates run like the picture's. It covers 0.24 to 0.76.
    engine.Load(Preset(Mesh(0, "scale = 0.8;", "ret = float3(uv, normal.z);")));
    const auto surface = engine.Render(1);
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    EXPECT_TRUE(Near(surface.At(0.5, 0.5), {128, 128, 255}, 8));
    EXPECT_LT(surface.At(0.3, 0.5)[0], 60);
    EXPECT_GT(surface.At(0.7, 0.5)[0], 195);
    EXPECT_LT(surface.At(0.5, 0.3)[1], 60);
    EXPECT_GT(surface.At(0.5, 0.7)[1], 195);

    // uv_orig is the place on the picture, whatever the perspective, and rad and ang belong to it.
    engine.Load(Preset(Mesh(0, "scale = 1; ry = 0.6;", "ret = float3(uv_orig, ang / 6.2831853);")));
    const auto screen = engine.Render(1);
    EXPECT_TRUE(Near(screen.At(0.4, 0.7), {102, 179, 78}, 6));
    EXPECT_TRUE(Near(screen.At(0.6, 0.35), {153, 89, 215}, 6));

    // sampler_main is the previous frame, upright, with and without a custom warp shader.
    for (const char* warp : {"ret = float3(uv_orig, 0.5);", ""})
    {
        SCOPED_TRACE(warp);
        auto preset = Preset(Mesh(0, "scale = 0.8;", "ret = frame < 4 ? float3(0, uv_orig.y, 0) : tex2D(sampler_main, uv_orig).yxz;"), warp);
        if (std::string(warp).empty())
        {
            preset.erase(preset.find("warp_1"), preset.find("comp_1") - preset.find("warp_1"));
            preset.replace(preset.find("PSVERSION_WARP=3"), 16, "PSVERSION_WARP=0");
        }
        engine.Load(preset);
        const auto picture = engine.Render(6);
        ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
        // Every frame swaps red and green once more: at v = 0.3 one of them is 0.3, not 0.7.
        const auto pixel = picture.At(0.5, 0.3);
        EXPECT_NEAR(std::max(pixel[0], pixel[1]), 77, 8);
    }
}

TEST_F(MeshLayersTest, ItLeavesTrails)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.Load(Preset(Mesh(0, "scale = 0.5; ty = 0.5; tx = if(above(n, 2), 0.5, -0.5); n = n + 1;"), "ret = tex2D(sampler_main, uv).xyz;"));
    const auto frame = engine.Render(6);
    EXPECT_FALSE(IsBlack(frame.At(0.25, 0.25)));
    EXPECT_FALSE(IsBlack(frame.At(0.75, 0.25)));
}

TEST_F(MeshLayersTest, WhatCannotBeDrawnIsLeftOut)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    const TemporaryDirectory directory("projectm-mesh-test");
    directory.Write("broken.glb", "glTF, but not really");
    engine.SetTextureDirectory(directory.Path());

    const auto expectNothing = [&](const std::string& extensions, const std::string& message) {
        SCOPED_TRACE(message);
        engine.Load(Preset(extensions, "ret = float3(0, 0, 0.2);"));
        EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), {0, 0, 51}));
        EXPECT_TRUE(engine.Failures().empty());
        EXPECT_NE(engine.Log().find(message), std::string::npos) << engine.Log();
    };
    expectNothing("mesh_0_file=missing.glb\n", "mesh_0 is not rendered: missing.glb: it is in none of the texture directories.");
    expectNothing("mesh_1_file=broken.glb\n", "mesh_1 is not rendered: broken.glb: it is not a glTF 2.0 file.");
    EXPECT_EQ(engine.Stats().mesh_triangles, 0u);
    engine.SetTextureDirectory(std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext");
    expectNothing(Mesh(2, "rx = = 1;"), "mesh_2 is not rendered: its per_frame code does not compile:");
    // Equations that place it nowhere: only this frame is without it.
    expectNothing(Mesh(3, "scale = 1; tx = 1e30 * 1e30;"), "");
}

TEST_F(MeshLayersTest, ABrokenShaderBecomesFlat)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    // One the transpiler refuses and one only the driver can.
    for (const char* shader : {"ret = no_such_thing(1);", "ret = float3(1, 1, 1) * undeclared;"})
    {
        SCOPED_TRACE(shader);
        engine.Load(Preset(Mesh(0, "scale = 1;", shader)));
        const auto pixel = engine.Render(2).At(0.5, 0.5);
        EXPECT_TRUE(engine.Failures().empty());
        EXPECT_NE(engine.Log().find("The shader of mesh_0 does not compile; mesh_0_material=flat is used."), std::string::npos) << engine.Log();
        EXPECT_GT(pixel[0], 150);
        EXPECT_GT(pixel[0], pixel[2] + 50);
    }
    m_device->TakeErrors(); // The driver's own, for the second shader on WebGPU.
}

TEST_F(MeshLayersTest, TheFileMayBeNextToThePreset)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    const TemporaryDirectory presets("projectm-mesh-test");
    const TemporaryDirectory textures("projectm-mesh-test-textures");
    std::ifstream cube(std::string(PROJECTM_PRESET_TESTS_DIR) + "/ext/test-cube.glb", std::ios::binary);
    std::stringstream contents;
    contents << cube.rdbuf();
    presets.Write("test-cube.glb", contents.str());
    presets.Write("test.milk", Preset(Mesh(0, "scale = 1;")));
    engine.SetTextureDirectory(textures.Path());

    const auto path = (presets.Path() / "test.milk").string();
    projectm_load_preset_file(engine.Handle(), path.c_str(), false);
    EXPECT_FALSE(IsBlack(engine.Render(2).At(0.5, 0.5)));

    // A texture directory comes first, any directory below it and any case.
    std::filesystem::create_directories(textures.Path() / "meshes");
    textures.Write("meshes/Test-Cube.GLB", "not a mesh");
    engine.SetTextureDirectory(textures.Path());
    projectm_load_preset_file(engine.Handle(), path.c_str(), false);
    EXPECT_TRUE(IsBlack(engine.Render(2).At(0.5, 0.5)));
}

TEST_F(MeshLayersTest, TheWindowMayChangeAndThePresetBePrepared)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    engine.LoadPrepared(Preset(Mesh(0, "scale = 0.5; tz = 1;", "ret = float3(0, 1, 0);") + Mesh(1, "scale = 0.5; tz = -1;")));
    EXPECT_TRUE(Near(engine.Render(2).At(0.5, 0.5), {0, 255, 0}));
    projectm_set_window_size(engine.Handle(), 48, 40);
    engine.Render(2);
    projectm_set_window_size(engine.Handle(), 64, 64);
    EXPECT_TRUE(Near(engine.Render(3).At(0.5, 0.5), {0, 255, 0}));
}

TEST_F(MeshLayersTest, TheFixtureRendersAndDegrades)
{
    auto& engine = Engine();
    ASSERT_TRUE(engine.Valid());
    const auto preset = Fixture("411-ext-mesh.milk");
    engine.Load(preset);
    const auto with = engine.Render(20);
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    EXPECT_EQ(engine.Stats().mesh_triangles, 12u);

    engine.Load(WithoutExtensions(preset));
    const auto without = engine.Render(20);
    ASSERT_TRUE(engine.Failures().empty()) << engine.Failures().front();
    EXPECT_EQ(engine.Stats().mesh_triangles, 0u);
    EXPECT_NE(with.pixels, without.pixels);
}
