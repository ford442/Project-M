/**
 * @file PresetExtensionsTest.cpp
 * @brief The [pm_ext] section (#398): how the parser separates it, and what PresetExtensions reads from it.
 *
 * No GL: parsing only. The audio textures it switches on are tested in AudioTexturesTest.cpp.
 */
#include <gtest/gtest.h>

#include <MilkdropPreset/PresetExtensions.hpp>
#include <MilkdropPreset/PresetFileParser.hpp>

#include <algorithm>
#include <sstream>
#include <string>

using libprojectM::MilkdropPreset::MeshLayerDesc;
using libprojectM::MilkdropPreset::ParticleSystemDesc;
using libprojectM::MilkdropPreset::PresetExtensions;
using libprojectM::MilkdropPreset::PresetFileParser;
using libprojectM::MilkdropPreset::RaymarchPassDesc;

namespace {

auto Parse(const std::string& text, PresetFileParser& parser) -> bool
{
    std::istringstream stream(text, std::ios_base::in | std::ios_base::binary);
    return parser.Read(stream);
}

auto ReadExtensions(const std::string& text) -> PresetExtensions
{
    PresetFileParser parser;
    EXPECT_TRUE(Parse(text, parser));
    return PresetExtensions::Read(parser);
}

auto HasWarningContaining(const PresetExtensions& extensions, const std::string& text) -> bool
{
    return std::any_of(extensions.warnings.begin(), extensions.warnings.end(), [&text](const std::string& warning) {
        return warning.find(text) != std::string::npos;
    });
}

constexpr auto PresetHead = "[preset00]\nMILKDROP_PRESET_VERSION=201\nzoom=1.5\n";

} // namespace

// ---- The parser's sections ---------------------------------------------------------------

TEST(PresetExtensions, ExtensionKeysNeverReachThePresetValues)
{
    PresetFileParser parser;
    ASSERT_TRUE(Parse(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\naudio_tex=1\nzoom=3\n", parser));

    // zoom=3 under [pm_ext] does not shadow the preset's zoom, and the preset map has no pm_ext keys.
    EXPECT_FLOAT_EQ(parser.GetFloat("zoom", 0.0f), 1.5f);
    EXPECT_EQ(parser.PresetValues().count("pm_ext_version"), 0u);
    EXPECT_EQ(parser.PresetValues().count("audio_tex"), 0u);

    const auto* ext = parser.ExtensionSection();
    ASSERT_NE(ext, nullptr);
    EXPECT_EQ(ext->GetInt("pm_ext_version", 0), 1);
    EXPECT_TRUE(ext->GetBool("audio_tex", false));
    EXPECT_FLOAT_EQ(ext->GetFloat("zoom", 0.0f), 3.0f);
}

TEST(PresetExtensions, AnyOtherHeaderReturnsToThePresetKeys)
{
    // [pm_ext] first, then [preset00]: the preset's keys are read as without the section. Headers are
    // case-insensitive and may carry blanks.
    PresetFileParser parser;
    ASSERT_TRUE(Parse("  [ PM_EXT ]  \npm_ext_version=1\n[preset00]\nzoom=2\n[other]\nrot=0.5\n", parser));
    EXPECT_FLOAT_EQ(parser.GetFloat("zoom", 0.0f), 2.0f);
    EXPECT_FLOAT_EQ(parser.GetFloat("rot", 0.0f), 0.5f); // Keys of other sections stay where they always were.
    ASSERT_NE(parser.ExtensionSection(), nullptr);
    EXPECT_EQ(parser.ExtensionSection()->PresetValues().size(), 1u);
}

TEST(PresetExtensions, NoSectionNoExtensionParser)
{
    PresetFileParser parser;
    ASSERT_TRUE(Parse(PresetHead, parser));
    EXPECT_EQ(parser.ExtensionSection(), nullptr);

    auto const extensions = PresetExtensions::Read(parser);
    EXPECT_EQ(extensions.version, 0);
    EXPECT_FALSE(extensions.Any());
    EXPECT_TRUE(extensions.warnings.empty());
}

TEST(PresetExtensions, ASectionAloneIsNoPreset)
{
    PresetFileParser parser;
    EXPECT_FALSE(Parse("[pm_ext]\npm_ext_version=1\naudio_tex=1\n", parser));
}

TEST(PresetExtensions, ExtensionCodeKeepsItsOwnLines)
{
    PresetFileParser parser;
    ASSERT_TRUE(Parse(std::string(PresetHead) +
                          "per_frame_1=a=1;\n"
                          "[pm_ext]\npm_ext_version=1\n"
                          "particles_0_count=10\n"
                          "particles_0_per_particle_1=px = px + vx\n"
                          "particles_0_per_particle_2=py = py + vy\n"
                          "per_frame_1=b=2;\n",
                      parser));
    EXPECT_EQ(parser.GetCode("per_frame_"), "a=1;\n");
    auto const extensions = PresetExtensions::Read(parser);
    ASSERT_EQ(extensions.particles.size(), 1u);
    // Joined like Milkdrop equations: the missing ';' are inserted.
    EXPECT_EQ(extensions.particles[0].perParticleCode, "px = px + vx;\npy = py + vy\n");
    EXPECT_TRUE(HasWarningContaining(extensions, "Unknown key \"per_frame_1\""));
}

// ---- Version handling ----------------------------------------------------------------------

TEST(PresetExtensions, MissingVersionIgnoresTheSection)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\naudio_tex=1\n");
    EXPECT_EQ(extensions.version, 0);
    EXPECT_FALSE(extensions.audioTextures);
    EXPECT_TRUE(HasWarningContaining(extensions, "no pm_ext_version"));
}

TEST(PresetExtensions, InvalidVersionIgnoresTheSection)
{
    for (const char* version : {"0", "-3", "one", ""})
    {
        auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=" + version + "\naudio_tex=1\n");
        EXPECT_EQ(extensions.version, 0) << version;
        EXPECT_FALSE(extensions.Any()) << version;
        EXPECT_TRUE(HasWarningContaining(extensions, "pm_ext_version must be")) << version;
    }
}

TEST(PresetExtensions, NewerVersionKeepsTheKnownKeys)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=7\naudio_tex=1\nholograms=1\n");
    EXPECT_EQ(extensions.version, 7);
    EXPECT_TRUE(extensions.audioTextures);
    EXPECT_TRUE(HasWarningContaining(extensions, "newer than this build"));
    EXPECT_TRUE(HasWarningContaining(extensions, "Unknown key \"holograms\""));
}

TEST(PresetExtensions, KeysOutsideTheSectionAreReported)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) + "audio_tex=1\nparticles_0_count=5\n");
    EXPECT_FALSE(extensions.Any());
    EXPECT_TRUE(HasWarningContaining(extensions, "\"audio_tex\" is outside the [pm_ext] section"));
    EXPECT_TRUE(HasWarningContaining(extensions, "\"particles_0_count\" is outside"));
}

TEST(PresetExtensions, CommentLinesAreNotKeys)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) +
                                           "[pm_ext]\n// spectrum bars, see the guide\n//no space\n; INI style\npm_ext_version=1\naudio_tex=1\n");
    EXPECT_TRUE(extensions.audioTextures);
    EXPECT_TRUE(extensions.warnings.empty()) << extensions.warnings.front();
}

// ---- audio_tex and feedback_count ----------------------------------------------------------

TEST(PresetExtensions, AudioTextures)
{
    EXPECT_TRUE(ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\naudio_tex=1\n").audioTextures);
    EXPECT_FALSE(ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\naudio_tex=0\n").audioTextures);
    EXPECT_FALSE(ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\n").audioTextures);

    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\naudio_tex=1\n");
    EXPECT_TRUE(extensions.Any());
    EXPECT_TRUE(extensions.UnrenderedBlocks().empty()); // Rendered by this build.
    EXPECT_TRUE(extensions.warnings.empty());
}

TEST(PresetExtensions, FeedbackCountIsClamped)
{
    EXPECT_EQ(ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nfeedback_count=3\n").feedbackCount, 3);

    auto const high = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nfeedback_count=99\n");
    EXPECT_EQ(high.feedbackCount, PresetExtensions::MaxFeedbackBuffers);
    EXPECT_TRUE(HasWarningContaining(high, "clamped"));

    auto const low = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nfeedback_count=-2\n");
    EXPECT_EQ(low.feedbackCount, 1);
    EXPECT_FALSE(low.Any());

    auto const text = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nfeedback_count=lots\n");
    EXPECT_EQ(text.feedbackCount, 1);
    EXPECT_TRUE(HasWarningContaining(text, "not a number"));

    auto const two = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nfeedback_count=2\n");
    EXPECT_TRUE(two.UnrenderedBlocks().empty()); // Rendered by this build.
    EXPECT_EQ(two.ShaderOptions().feedbackCount, 2);
}

// ---- particles_N_ ---------------------------------------------------------------------------

TEST(PresetExtensions, ParticleSystem)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) +
                                           "[pm_ext]\npm_ext_version=1\n"
                                           "particles_1_count=4096\n"
                                           "particles_1_emitter=Ring // around the center\n"
                                           "particles_1_life=3.5\n"
                                           "particles_1_blend=alpha\n"
                                           "particles_1_layer=overlay\n"
                                           "particles_1_texture=sparkle\n"
                                           "particles_1_init_1=vx = 0.01\n"
                                           "particles_1_per_particle_1=px = px + vx;\n");
    ASSERT_EQ(extensions.particles.size(), 1u);
    const auto& system = extensions.particles[0];
    EXPECT_EQ(system.index, 1);
    EXPECT_EQ(system.count, 4096);
    EXPECT_EQ(system.emitter, ParticleSystemDesc::Emitter::Ring);
    EXPECT_FLOAT_EQ(system.life, 3.5f);
    EXPECT_EQ(system.blend, ParticleSystemDesc::Blend::Alpha);
    EXPECT_EQ(system.layer, ParticleSystemDesc::Layer::Overlay);
    EXPECT_EQ(system.texture, "sparkle");
    EXPECT_EQ(system.initCode, "vx = 0.01\n");
    EXPECT_EQ(system.perParticleCode, "px = px + vx;\n");
    EXPECT_TRUE(extensions.warnings.empty()) << extensions.warnings.front();
    EXPECT_EQ(extensions.UnrenderedBlocks(), std::vector<std::string>{"particles_1"});
}

TEST(PresetExtensions, ParticleClampsAndDefaults)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) +
                                           "[pm_ext]\npm_ext_version=1\n"
                                           "particles_0_count=999999999\n"
                                           "particles_0_emitter=volcano\n"
                                           "particles_0_life=1e9\n"
                                           "particles_0_blend=multiply\n"
                                           "particles_0_layer=sideways\n"
                                           "particles_0_texture=../../etc/passwd\n"
                                           "particles_2_count=0\n"
                                           "particles_3_life=nan\n"
                                           "particles_3_count=8\n"
                                           "particles_4_count=8\n"
                                           "particles_0_bogus=1\n");
    ASSERT_EQ(extensions.particles.size(), 2u);
    const auto& first = extensions.particles[0];
    EXPECT_EQ(first.count, PresetExtensions::MaxParticleCount);
    EXPECT_EQ(first.emitter, ParticleSystemDesc::Emitter::Point);
    EXPECT_FLOAT_EQ(first.life, PresetExtensions::MaxParticleLife);
    EXPECT_EQ(first.blend, ParticleSystemDesc::Blend::Additive);
    EXPECT_EQ(first.layer, ParticleSystemDesc::Layer::Feedback);
    EXPECT_TRUE(first.texture.empty());

    const auto& fourth = extensions.particles[1];
    EXPECT_EQ(fourth.index, 3);
    EXPECT_FLOAT_EQ(fourth.life, 2.0f); // NaN is not a number: the default.

    EXPECT_TRUE(HasWarningContaining(extensions, "particles_0_count=999999999 clamped"));
    EXPECT_TRUE(HasWarningContaining(extensions, "emitter=volcano"));
    EXPECT_TRUE(HasWarningContaining(extensions, "particles_0_life clamped"));
    EXPECT_TRUE(HasWarningContaining(extensions, "blend=multiply"));
    EXPECT_TRUE(HasWarningContaining(extensions, "layer=sideways"));
    EXPECT_TRUE(HasWarningContaining(extensions, "particles_0_texture must be"));
    EXPECT_TRUE(HasWarningContaining(extensions, "particles_2_count must be a number from 1 on"));
    EXPECT_TRUE(HasWarningContaining(extensions, "particles_3_life is not a number"));
    EXPECT_TRUE(HasWarningContaining(extensions, "particles_4: particle systems are numbered 0 to 3"));
    EXPECT_TRUE(HasWarningContaining(extensions, "Unknown key \"particles_0_bogus\""));
}

TEST(PresetExtensions, ParticlesNeedACount)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nparticles_0_life=2\n");
    EXPECT_TRUE(extensions.particles.empty());
    EXPECT_TRUE(HasWarningContaining(extensions, "particles_0 has no particles_0_count"));
}

TEST(PresetExtensions, IndicesAreWrittenAsToStringWritesThem)
{
    // "particles_00_count" is not particles_0: GetCodeLines() and the readers build keys with std::to_string().
    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nparticles_00_count=5\nmesh_x_file=a.glb\n");
    EXPECT_TRUE(extensions.particles.empty());
    EXPECT_TRUE(extensions.meshes.empty());
    EXPECT_TRUE(HasWarningContaining(extensions, "Unknown key \"particles_00_count\""));
    EXPECT_TRUE(HasWarningContaining(extensions, "Unknown key \"mesh_x_file\""));
}

// ---- mesh_N_ ---------------------------------------------------------------------------------

TEST(PresetExtensions, MeshLayer)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) +
                                           "[pm_ext]\npm_ext_version=1\n"
                                           "mesh_0_file=Ship-01.GLB\n"
                                           "mesh_0_per_frame_1=ry = time\n"
                                           "mesh_0_material=shader\n"
                                           "mesh_0_shader_1=`shader_body\n"
                                           "mesh_0_shader_2=`{ ret = 1; }\n");
    ASSERT_EQ(extensions.meshes.size(), 1u);
    const auto& mesh = extensions.meshes[0];
    EXPECT_EQ(mesh.file, "Ship-01.GLB");
    EXPECT_EQ(mesh.perFrameCode, "ry = time\n");
    EXPECT_EQ(mesh.material, MeshLayerDesc::Material::Shader);
    EXPECT_EQ(mesh.shader, "shader_body\n{ ret = 1; }\n");
    EXPECT_TRUE(extensions.warnings.empty());
}

TEST(PresetExtensions, MeshFileStaysInThePresetDirectories)
{
    for (const char* file : {"../ship.glb", "/abs/ship.glb", "dir/ship.glb", "dir\\ship.glb", ".hidden.glb",
                             "ship.obj", "ship", "a..b.glb", "c:ship.glb", ""})
    {
        auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nmesh_0_file=" + file + "\n");
        EXPECT_TRUE(extensions.meshes.empty()) << file;
        EXPECT_TRUE(HasWarningContaining(extensions, "mesh_0 needs mesh_0_file")) << file;
    }
    auto const tooLong = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nmesh_0_file=" +
                                        std::string(PresetExtensions::MaxMeshFileNameLength, 'a') + ".glb\n");
    EXPECT_TRUE(tooLong.meshes.empty());
}

TEST(PresetExtensions, MeshShaderMaterialNeedsAShader)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nmesh_2_file=a.gltf\nmesh_2_material=shader\n");
    ASSERT_EQ(extensions.meshes.size(), 1u);
    EXPECT_EQ(extensions.meshes[0].material, MeshLayerDesc::Material::Flat);
    EXPECT_TRUE(HasWarningContaining(extensions, "material=shader without mesh_2_shader_1"));
}

// ---- raymarch_ -------------------------------------------------------------------------------

TEST(PresetExtensions, RaymarchPass)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) +
                                           "[pm_ext]\npm_ext_version=1\n"
                                           "raymarch_shader_1=`shader_body { ret = 0; }\n"
                                           "raymarch_layer=composite\n"
                                           "raymarch_steps=100000\n");
    ASSERT_TRUE(extensions.raymarch.has_value());
    EXPECT_EQ(extensions.raymarch->shader, "shader_body { ret = 0; }\n");
    EXPECT_EQ(extensions.raymarch->layer, RaymarchPassDesc::Layer::Composite);
    EXPECT_EQ(extensions.raymarch->steps, PresetExtensions::MaxRaymarchSteps);
    EXPECT_TRUE(HasWarningContaining(extensions, "raymarch_steps=100000 clamped to 256"));
    EXPECT_EQ(extensions.ShaderOptions().raymarchSteps, PresetExtensions::MaxRaymarchSteps);
    EXPECT_TRUE(extensions.UnrenderedBlocks().empty()); // Rendered by this build.
}

TEST(PresetExtensions, RaymarchWithoutShader)
{
    auto const extensions = ReadExtensions(std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\nraymarch_steps=8\n");
    EXPECT_FALSE(extensions.raymarch.has_value());
    EXPECT_TRUE(HasWarningContaining(extensions, "without raymarch_shader_1"));
}

// ---- Bounds ----------------------------------------------------------------------------------

TEST(PresetExtensions, WarningsAreCapped)
{
    std::string text = std::string(PresetHead) + "[pm_ext]\npm_ext_version=1\n";
    for (int key = 0; key < 1000; key++)
    {
        text += "junk" + std::to_string(key) + "=1\n";
    }
    auto const extensions = ReadExtensions(text);
    ASSERT_EQ(extensions.warnings.size(), PresetExtensions::MaxWarnings + 1);
    EXPECT_NE(extensions.warnings.back().find("and 968 more warnings"), std::string::npos) << extensions.warnings.back();
}
