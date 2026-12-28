// fuzz_preset_ext: the [pm_ext] section (#398) end to end (docs/FUZZING.md).
//
// Input: a whole .milk file. PresetFileParser splits off the [pm_ext] section, and
// PresetExtensions::Read() reads it into typed blocks the way PresetState does. Reading never
// throws, so any exception is a finding; so is a result outside the documented clamps
// (docs/FUZZING.md "[pm_ext] clamps"): the harness checks each one and aborts if it does not hold,
// because a renderer sizes buffers and loops from these values. The audio-texture name lookup runs
// on every sampler the stage shaders reference, as MilkdropShader does for an audio_tex=1 preset, and
// the rand() rewrite on every particle program, as ParticleSystem does before it compiles one.
// Seeds: presets/tests/ext/ and tests/fuzz/seeds/fuzz_preset_ext/. Dictionary: dictionaries/ext.dict.

#include <MilkdropPreset/AudioTextures.hpp>
#include <MilkdropPreset/ParticleSystem.hpp>
#include <MilkdropPreset/PresetExtensions.hpp>
#include <MilkdropPreset/PresetFileParser.hpp>
#include <MilkdropPreset/ShaderTranspiler.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>
#include <string>

namespace {

using libprojectM::MilkdropPreset::AudioTextures;
using libprojectM::MilkdropPreset::MeshLayerDesc;
using libprojectM::MilkdropPreset::ParticleSystem;
using libprojectM::MilkdropPreset::PresetExtensions;
using libprojectM::MilkdropPreset::PresetFileParser;

void Require(bool condition, const char* what)
{
    if (!condition)
    {
        std::fprintf(stderr, "fuzz_preset_ext: clamp violated: %s\n", what);
        std::abort();
    }
}

auto EndsWith(const std::string& text, const std::string& suffix) -> bool
{
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

auto OnlyCharacters(const std::string& text, const char* extra) -> bool
{
    for (char const c : text)
    {
        auto const u = static_cast<unsigned char>(c);
        if (!((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || c == '_' ||
              (c != '\0' && std::string(extra).find(c) != std::string::npos)))
        {
            return false;
        }
    }
    return true;
}

void CheckClamps(const PresetExtensions& ext)
{
    Require(ext.version >= 0, "version >= 0");
    Require(ext.feedbackCount >= 1 && ext.feedbackCount <= PresetExtensions::MaxFeedbackBuffers, "feedback_count in 1..4");
    Require(ext.warnings.size() <= PresetExtensions::MaxWarnings + 1, "at most MaxWarnings + 1 warnings");
    if (ext.version == 0)
    {
        Require(!ext.Any(), "no usable section enables nothing");
    }

    Require(ext.particles.size() <= static_cast<size_t>(PresetExtensions::MaxParticleSystems), "at most 4 particle systems");
    std::set<int> particleIndices;
    for (const auto& particles : ext.particles)
    {
        Require(particles.index >= 0 && particles.index < PresetExtensions::MaxParticleSystems, "particle index 0..3");
        Require(particleIndices.insert(particles.index).second, "each particle index once");
        Require(particles.count >= 1 && particles.count <= PresetExtensions::MaxParticleCount, "particle count 1..2^20");
        Require(std::isfinite(particles.life) && particles.life >= PresetExtensions::MinParticleLife &&
                    particles.life <= PresetExtensions::MaxParticleLife,
                "particle life 0.01..60 s");
        Require(particles.texture.size() <= PresetExtensions::MaxTextureNameLength && OnlyCharacters(particles.texture, ""),
                "particle texture [A-Za-z0-9_]{0,64}");
    }

    Require(ext.meshes.size() <= static_cast<size_t>(PresetExtensions::MaxMeshLayers), "at most 4 mesh layers");
    std::set<int> meshIndices;
    for (const auto& mesh : ext.meshes)
    {
        Require(mesh.index >= 0 && mesh.index < PresetExtensions::MaxMeshLayers, "mesh index 0..3");
        Require(meshIndices.insert(mesh.index).second, "each mesh index once");
        Require(!mesh.file.empty() && mesh.file.size() <= PresetExtensions::MaxMeshFileNameLength, "mesh file 1..128 characters");
        Require(OnlyCharacters(mesh.file, ".-") && mesh.file.front() != '.' && mesh.file.find("..") == std::string::npos,
                "mesh file is a base name");
        std::string lower = mesh.file;
        for (char& c : lower)
        {
            c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }
        Require(EndsWith(lower, ".glb") || EndsWith(lower, ".gltf"), "mesh file is .glb or .gltf, any case");
        Require(mesh.material != MeshLayerDesc::Material::Shader || !mesh.shader.empty(), "material=shader has a shader");
    }

    if (ext.raymarch)
    {
        Require(!ext.raymarch->shader.empty(), "raymarch has a shader");
        Require(ext.raymarch->steps >= 1 && ext.raymarch->steps <= PresetExtensions::MaxRaymarchSteps, "raymarch steps 1..256");
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    namespace ShaderTranspiler = libprojectM::MilkdropPreset::ShaderTranspiler;

    if (size > 64 * 1024)
    {
        return 0;
    }

    std::istringstream stream(std::string(reinterpret_cast<const char*>(data), size), std::ios_base::in | std::ios_base::binary);
    PresetFileParser parser;
    if (!parser.Read(stream))
    {
        return 0;
    }

    auto const extensions = PresetExtensions::Read(parser);
    CheckClamps(extensions);

    size_t total = extensions.warnings.size();
    for (const auto& particles : extensions.particles)
    {
        for (const auto* code : {&particles.initCode, &particles.perParticleCode})
        {
            int calls{};
            total += ParticleSystem::ReplaceRandCalls(*code, calls).size();
            Require(calls >= 0 && static_cast<size_t>(calls) <= code->size(), "at most one rand() call per character");
        }
    }
    if (const auto* section = parser.ExtensionSection())
    {
        total += section->PresetValues().size();
        Require(section->ExtensionSection() == nullptr, "the section has no section of its own");
    }

    // The sampler lookup MilkdropShader does for an audio_tex=1 preset, on every referenced name.
    if (extensions.audioTextures)
    {
        for (const char* stage : {"warp_", "comp_"})
        {
            for (const auto& name : ShaderTranspiler::GetReferencedSamplers(parser.GetCode(stage)))
            {
                if (auto const kind = AudioTextures::Find(name))
                {
                    total += AudioTextures::Name(*kind).size() + static_cast<size_t>(AudioTextures::Rows(*kind));
                }
            }
        }
    }

    // Keep the work observable so the optimizer cannot drop it.
    volatile size_t sink = total;
    (void) sink;
    return 0;
}
