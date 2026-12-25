#include "PresetExtensions.hpp"

#include "PresetFileParser.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <set>
#include <string_view>

namespace libprojectM {
namespace MilkdropPreset {

namespace {

constexpr int NotANumber = std::numeric_limits<int>::min(); //!< GetInt() default that no valid value has.

auto IsAsciiDigit(char chr) -> bool
{
    return chr >= '0' && chr <= '9';
}

auto IsAsciiAlnum(char chr) -> bool
{
    return IsAsciiDigit(chr) || (chr >= 'a' && chr <= 'z') || (chr >= 'A' && chr <= 'Z');
}

auto LowerAscii(std::string text) -> std::string
{
    std::transform(text.begin(), text.end(), text.begin(), [](char chr) {
        return chr >= 'A' && chr <= 'Z' ? static_cast<char>(chr - 'A' + 'a') : chr;
    });
    return text;
}

/// The parts in one string, allocated once (warnings are built in loops).
auto Concat(std::initializer_list<std::string_view> parts) -> std::string
{
    size_t length{};
    for (auto const part : parts)
    {
        length += part.size();
    }
    std::string text;
    text.reserve(length);
    for (auto const part : parts)
    {
        text.append(part);
    }
    return text;
}

/// The first blank-separated word of a value: "point // a comment" is "point".
auto FirstWord(const std::string& value) -> std::string
{
    auto const first = value.find_first_not_of(" \t");
    if (first == std::string::npos)
    {
        return {};
    }
    auto const last = value.find_first_of(" \t", first);
    return value.substr(first, last == std::string::npos ? std::string::npos : last - first);
}

/// A decimal number as std::to_string() writes it, at most 3 digits: "0", "12", not "012".
auto ParseCanonicalIndex(std::string_view digits, int& index) -> bool
{
    if (digits.empty() || digits.size() > 3 || (digits.size() > 1 && digits.front() == '0') ||
        !std::all_of(digits.begin(), digits.end(), IsAsciiDigit))
    {
        return false;
    }
    index = 0;
    for (char const digit : digits)
    {
        index = index * 10 + (digit - '0');
    }
    return true;
}

/// "prefix" + N + "_" + field, e.g. "particles_0_count" is index 0, field "count".
auto SplitIndexedKey(const std::string& key, std::string_view prefix, int& index, std::string& field) -> bool
{
    if (key.compare(0, prefix.size(), prefix) != 0)
    {
        return false;
    }
    auto const separator = key.find('_', prefix.size());
    if (separator == std::string::npos || separator + 1 >= key.size() ||
        !ParseCanonicalIndex(std::string_view(key).substr(prefix.size(), separator - prefix.size()), index))
    {
        return false;
    }
    field = key.substr(separator + 1);
    return true;
}

/// A code line key's field, e.g. "init_3" for the block "init_": the line number as GetCodeLines() reads it.
auto IsCodeLineField(const std::string& field, std::string_view block) -> bool
{
    int line{};
    return field.compare(0, block.size(), block) == 0 &&
           ParseCanonicalIndex(std::string_view(field).substr(block.size()), line) && line > 0;
}

auto IsValidTextureName(const std::string& name) -> bool
{
    return !name.empty() && name.size() <= PresetExtensions::MaxTextureNameLength &&
           std::all_of(name.begin(), name.end(), [](char chr) { return IsAsciiAlnum(chr) || chr == '_'; });
}

/// A file base name the texture search paths can hold: no directory, no "..", a glTF extension.
auto IsValidMeshFileName(const std::string& name) -> bool
{
    if (name.empty() || name.size() > PresetExtensions::MaxMeshFileNameLength || name.front() == '.' ||
        name.find("..") != std::string::npos)
    {
        return false;
    }
    if (!std::all_of(name.begin(), name.end(), [](char chr) { return IsAsciiAlnum(chr) || chr == '_' || chr == '-' || chr == '.'; }))
    {
        return false;
    }
    auto const lower = LowerAscii(name);
    const auto endsWith = [&lower](std::string_view suffix) {
        return lower.size() > suffix.size() && lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    return endsWith(".glb") || endsWith(".gltf");
}


auto IsParticleField(const std::string& field) -> bool
{
    return field == "count" || field == "emitter" || field == "life" || field == "blend" || field == "layer" ||
           field == "texture" || IsCodeLineField(field, "init_") || IsCodeLineField(field, "per_particle_");
}

auto IsMeshField(const std::string& field) -> bool
{
    return field == "file" || field == "material" || IsCodeLineField(field, "per_frame_") || IsCodeLineField(field, "shader_");
}

auto IsRaymarchField(const std::string& field) -> bool
{
    return field == "layer" || field == "steps" || IsCodeLineField(field, "shader_");
}

} // namespace

void PresetExtensions::Warn(std::string message)
{
    if (warnings.size() < MaxWarnings)
    {
        warnings.push_back("[pm_ext] " + std::move(message));
    }
    else
    {
        m_droppedWarnings++;
    }
}

auto PresetExtensions::Read(const PresetFileParser& parsedFile) -> PresetExtensions
{
    // Locals, not namespace-scope constants: a string_view at namespace scope is relocated data.
    constexpr std::string_view ParticlesPrefix = "particles_";
    constexpr std::string_view MeshPrefix = "mesh_";
    constexpr std::string_view RaymarchPrefix = "raymarch_";

    PresetExtensions result;

    // An extension key among the preset's own keys is a mistake worth a line in the log: this
    // build reads it from [pm_ext] only (older projectM builds would read every section).
    {
        const auto& presetValues = parsedFile.PresetValues();
        for (std::string_view const stray : {std::string_view("pm_ext_version"), std::string_view("audio_tex"),
                                             std::string_view("feedback_count"), ParticlesPrefix, MeshPrefix, RaymarchPrefix})
        {
            auto const found = presetValues.lower_bound(std::string(stray));
            if (found != presetValues.end() && found->first.compare(0, stray.size(), stray) == 0)
            {
                result.Warn("Key \"" + found->first + "\" is outside the [pm_ext] section: ignored.");
            }
        }
    }

    const PresetFileParser* const ext = parsedFile.ExtensionSection();
    if (ext == nullptr)
    {
        return result;
    }

    const auto& values = ext->PresetValues();
    const auto has = [&values](const std::string& key) {
        return values.find(key) != values.end();
    };

    if (!has("pm_ext_version"))
    {
        result.Warn("The section has no pm_ext_version: ignored.");
        return result;
    }
    auto const declared = ext->GetInt("pm_ext_version", NotANumber);
    if (declared < 1)
    {
        result.Warn("pm_ext_version must be a number from 1 on: the section is ignored.");
        return result;
    }
    result.version = declared;
    if (declared > SupportedVersion)
    {
        // Versions only add keys, so the ones this build knows still mean the same.
        result.Warn("pm_ext_version=" + std::to_string(declared) + " is newer than this build reads (" +
                    std::to_string(SupportedVersion) + "): only version " + std::to_string(SupportedVersion) + " keys are used.");
    }

    // Sort the keys into blocks. Keys are lower case already.
    std::set<int> particleIndices;
    std::set<int> meshIndices;
    std::set<std::string> outOfRange;
    bool raymarchKeys{false};
    for (const auto& entry : values)
    {
        const std::string& key = entry.first;
        // Comment lines ("// ..." or "; ..."): the parser keys them by their first word.
        if (key == "pm_ext_version" || key == "audio_tex" || key == "feedback_count" ||
            key.compare(0, 2, "//") == 0 || key.front() == ';')
        {
            continue;
        }

        int index{};
        std::string field;
        if (SplitIndexedKey(key, ParticlesPrefix, index, field) && IsParticleField(field))
        {
            if (index < MaxParticleSystems)
            {
                particleIndices.insert(index);
            }
            else if (outOfRange.insert("particles_" + std::to_string(index)).second)
            {
                result.Warn("particles_" + std::to_string(index) + ": particle systems are numbered 0 to " +
                            std::to_string(MaxParticleSystems - 1) + ": ignored.");
            }
            continue;
        }
        if (SplitIndexedKey(key, MeshPrefix, index, field) && IsMeshField(field))
        {
            if (index < MaxMeshLayers)
            {
                meshIndices.insert(index);
            }
            else if (outOfRange.insert("mesh_" + std::to_string(index)).second)
            {
                result.Warn("mesh_" + std::to_string(index) + ": mesh layers are numbered 0 to " +
                            std::to_string(MaxMeshLayers - 1) + ": ignored.");
            }
            continue;
        }
        if (key.compare(0, RaymarchPrefix.size(), RaymarchPrefix) == 0 && IsRaymarchField(key.substr(RaymarchPrefix.size())))
        {
            raymarchKeys = true;
            continue;
        }

        result.Warn("Unknown key \"" + key + "\": ignored.");
    }

    // audio_tex (phase 1).
    result.audioTextures = ext->GetBool("audio_tex", false);

    // feedback_count (phase 5).
    if (has("feedback_count"))
    {
        auto const count = ext->GetInt("feedback_count", NotANumber);
        if (count == NotANumber)
        {
            result.Warn("feedback_count is not a number: ignored.");
        }
        else
        {
            result.feedbackCount = std::clamp(count, 1, int{MaxFeedbackBuffers});
            if (result.feedbackCount != count)
            {
                result.Warn("feedback_count=" + std::to_string(count) + " clamped to " + std::to_string(result.feedbackCount) + ".");
            }
        }
    }

    // particles_N_ (phase 2).
    for (int const index : particleIndices)
    {
        const std::string prefix = std::string(ParticlesPrefix) + std::to_string(index) + "_";
        const std::string name = prefix.substr(0, prefix.size() - 1);
        if (!has(prefix + "count"))
        {
            result.Warn(Concat({name, " has no ", prefix, "count: ignored."}));
            continue;
        }
        auto const count = ext->GetInt(prefix + "count", NotANumber);
        if (count == NotANumber || count < 1)
        {
            result.Warn(Concat({prefix, "count must be a number from 1 on: ", name, " is ignored."}));
            continue;
        }

        ParticleSystemDesc particles;
        particles.index = index;
        particles.count = std::min(count, int{MaxParticleCount});
        if (particles.count != count)
        {
            result.Warn(prefix + "count=" + std::to_string(count) + " clamped to " + std::to_string(particles.count) + ".");
        }

        if (has(prefix + "emitter"))
        {
            auto const emitter = LowerAscii(FirstWord(ext->GetString(prefix + "emitter", {})));
            if (emitter == "ring")
            {
                particles.emitter = ParticleSystemDesc::Emitter::Ring;
            }
            else if (emitter == "screen")
            {
                particles.emitter = ParticleSystemDesc::Emitter::Screen;
            }
            else if (emitter != "point")
            {
                result.Warn(Concat({prefix, "emitter=", emitter, " is not point, ring or screen: point is used."}));
            }
        }

        if (has(prefix + "life"))
        {
            auto const life = ext->GetFloat(prefix + "life", std::numeric_limits<float>::quiet_NaN());
            if (!std::isfinite(life))
            {
                result.Warn(prefix + "life is not a number: " + std::to_string(particles.life) + " s is used.");
            }
            else
            {
                particles.life = std::clamp(life, float{MinParticleLife}, float{MaxParticleLife});
                if (particles.life != life)
                {
                    result.Warn(prefix + "life clamped to " + std::to_string(particles.life) + " s.");
                }
            }
        }

        if (has(prefix + "blend"))
        {
            auto const blend = LowerAscii(FirstWord(ext->GetString(prefix + "blend", {})));
            if (blend == "alpha")
            {
                particles.blend = ParticleSystemDesc::Blend::Alpha;
            }
            else if (blend != "additive")
            {
                result.Warn(Concat({prefix, "blend=", blend, " is not additive or alpha: additive is used."}));
            }
        }

        if (has(prefix + "layer"))
        {
            auto const layer = LowerAscii(FirstWord(ext->GetString(prefix + "layer", {})));
            if (layer == "overlay")
            {
                particles.layer = ParticleSystemDesc::Layer::Overlay;
            }
            else if (layer != "feedback")
            {
                result.Warn(Concat({prefix, "layer=", layer, " is not feedback or overlay: feedback is used."}));
            }
        }

        if (has(prefix + "texture"))
        {
            auto texture = FirstWord(ext->GetString(prefix + "texture", {}));
            if (IsValidTextureName(texture))
            {
                particles.texture = std::move(texture);
            }
            else
            {
                result.Warn(prefix + "texture must be 1 to " + std::to_string(MaxTextureNameLength) +
                            " letters, digits or underscores: no texture is used.");
            }
        }

        particles.initCode = ext->GetEquationCode(prefix + "init_");
        particles.perParticleCode = ext->GetEquationCode(prefix + "per_particle_");
        result.particles.push_back(std::move(particles));
    }

    // mesh_N_ (phase 3).
    for (int const index : meshIndices)
    {
        const std::string prefix = std::string(MeshPrefix) + std::to_string(index) + "_";
        const std::string name = prefix.substr(0, prefix.size() - 1);
        auto file = FirstWord(ext->GetString(prefix + "file", {}));
        if (!IsValidMeshFileName(file))
        {
            result.Warn(Concat({name, " needs ", prefix, "file: a .glb or .gltf file name, no directory, at most ",
                                std::to_string(MaxMeshFileNameLength), " characters: ignored."}));
            continue;
        }

        MeshLayerDesc mesh;
        mesh.index = index;
        mesh.file = std::move(file);
        mesh.perFrameCode = ext->GetEquationCode(prefix + "per_frame_");

        auto const material = LowerAscii(FirstWord(ext->GetString(prefix + "material", "flat")));
        if (material == "shader")
        {
            mesh.shader = ext->GetCode(prefix + "shader_");
            if (mesh.shader.empty())
            {
                result.Warn(Concat({prefix, "material=shader without ", prefix, "shader_1: flat is used."}));
            }
            else
            {
                mesh.material = MeshLayerDesc::Material::Shader;
            }
        }
        else if (material != "flat")
        {
            result.Warn(Concat({prefix, "material=", material, " is not flat or shader: flat is used."}));
        }
        result.meshes.push_back(std::move(mesh));
    }

    // raymarch_ (phase 4).
    if (raymarchKeys)
    {
        auto shader = ext->GetCode("raymarch_shader_");
        if (shader.empty())
        {
            result.Warn("raymarch keys without raymarch_shader_1: ignored.");
        }
        else
        {
            RaymarchPassDesc raymarch;
            raymarch.shader = std::move(shader);

            auto const layer = LowerAscii(FirstWord(ext->GetString("raymarch_layer", "warp")));
            if (layer == "composite")
            {
                raymarch.layer = RaymarchPassDesc::Layer::Composite;
            }
            else if (layer != "warp")
            {
                result.Warn("raymarch_layer=" + layer + " is not warp or composite: warp is used.");
            }

            if (has("raymarch_steps"))
            {
                auto const steps = ext->GetInt("raymarch_steps", NotANumber);
                if (steps == NotANumber)
                {
                    result.Warn("raymarch_steps is not a number: " + std::to_string(raymarch.steps) + " is used.");
                }
                else
                {
                    raymarch.steps = std::clamp(steps, 1, int{MaxRaymarchSteps});
                    if (raymarch.steps != steps)
                    {
                        result.Warn("raymarch_steps=" + std::to_string(steps) + " clamped to " + std::to_string(raymarch.steps) + ".");
                    }
                }
            }
            result.raymarch = std::move(raymarch);
        }
    }

    if (result.m_droppedWarnings > 0)
    {
        result.warnings.push_back("[pm_ext] ... and " + std::to_string(result.m_droppedWarnings) + " more warnings.");
    }

    return result;
}

auto PresetExtensions::Any() const -> bool
{
    return audioTextures || feedbackCount > 1 || !particles.empty() || !meshes.empty() || raymarch.has_value();
}

auto PresetExtensions::ShaderOptions() const -> ShaderTranspiler::ShaderOptions
{
    return {.feedbackCount = feedbackCount, .raymarchSteps = raymarch ? raymarch->steps : ShaderTranspiler::ShaderOptions{}.raymarchSteps};
}

auto PresetExtensions::UnrenderedBlocks() const -> std::vector<std::string>
{
    std::vector<std::string> blocks;
    blocks.reserve(particles.size() + meshes.size());
    for (const auto& system : particles)
    {
        blocks.push_back("particles_" + std::to_string(system.index));
    }
    for (const auto& mesh : meshes)
    {
        blocks.push_back("mesh_" + std::to_string(mesh.index));
    }
    return blocks;
}

} // namespace MilkdropPreset
} // namespace libprojectM
