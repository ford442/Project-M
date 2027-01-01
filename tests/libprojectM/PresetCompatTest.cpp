#include "HeadlessGlContext.hpp"
#include "TestGl.hpp"

#include <gtest/gtest.h>

#include <MilkdropPreset/ExperimentalDepthSampler.hpp>
#include <MilkdropPreset/MilkdropShader.hpp>
#include <MilkdropPreset/PresetExtensions.hpp>
#include <MilkdropPreset/PresetFileParser.hpp>
#include <MilkdropPreset/PresetState.hpp>
#include <MilkdropPreset/ShaderTranspiler.hpp>
#include <MilkdropStaticShaders.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/ShaderTranspileCache.hpp>

#include <projectM-4/projectM.h>
#include <projectM-4/projectm_perf.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <atomic>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using libprojectM::MilkdropPreset::MilkdropStaticShaders;
using libprojectM::MilkdropPreset::PresetFileParser;
namespace ShaderTranspiler = libprojectM::MilkdropPreset::ShaderTranspiler;

static constexpr auto presetTestsDir{PROJECTM_PRESET_TESTS_DIR};
// The [pm_ext] fixtures (#398): a subfolder of presets/tests/, which the flat scans skip.
static constexpr auto presetExtTestsDir{PROJECTM_PRESET_TESTS_DIR "/ext"};
static constexpr auto customMilkFixedDir{PROJECTM_CUSTOM_MILK_FIXED_DIR};
// The Weeks on Fire presets: a subfolder of presets/weeks/ (which the corpus scans do not
// descend into), checked by default because every one of them is expected to pass.
static constexpr auto weeksOnFireDir{PROJECTM_WEEKS_PRESETS_DIR "/wof"};
static constexpr auto presetCompatTestDataPath{PROJECTM_TEST_DATA_DIR "/PresetCompat/"};
static constexpr auto presetPrepareTestDataDir{PROJECTM_TEST_DATA_DIR "/PresetPrepare"};

namespace {

/**
 * @brief Finds sampler names that are used via "tex3D(sampler_X, ...)" in the shader code.
 *
 * These samplers need to be declared as "sampler3D" rather than the default "sampler2D",
 * otherwise the HLSL parser rejects the tex3D() call due to a type mismatch.
 */
auto DetectSampler3DNames(const std::string& program) -> std::set<std::string>
{
    static const std::regex tex3DPattern(R"(tex3D\s*\(\s*sampler_([A-Za-z0-9_]+))");

    std::set<std::string> names;
    for (auto it = std::sregex_iterator(program.begin(), program.end(), tex3DPattern);
         it != std::sregex_iterator(); ++it)
    {
        names.insert((*it)[1].str());
    }
    return names;
}

/**
 * @brief Builds generic "sampler_X"/"texsize_X" uniform declarations for the given names.
 *
 * The real shader pipeline pulls these declarations from the texture manager, which requires
 * an OpenGL context. For compatibility testing, generic declarations are sufficient to verify
 * that the shader code parses and transpiles correctly. Samplers referenced via tex3D() are
 * declared as sampler3D, since the HLSL parser checks the sampler type against the texture
 * function used.
 */
void BuildSyntheticDeclarations(const std::set<std::string>& samplerNames,
                                const std::set<std::string>& sampler3DNames,
                                std::set<std::string>& samplerDeclarations,
                                std::set<std::string>& texSizeDeclarations)
{
    for (const auto& name : samplerNames)
    {
        const char* samplerType = sampler3DNames.count(name) > 0 ? "sampler3D" : "sampler2D";
        samplerDeclarations.insert(std::string("uniform ") + samplerType + " sampler_" + name + ";\n");
        texSizeDeclarations.insert("uniform float4 texsize_" + name + ";\n");

        // Random textures may also be referenced via their short "randXX" name, e.g.
        // "sampler_rand00" when "sampler_rand00_smalltiled" was used in the shader.
        if (name.length() > 7 && name.substr(0, 4) == "rand" &&
            std::isdigit(static_cast<unsigned char>(name.at(4))) &&
            std::isdigit(static_cast<unsigned char>(name.at(5))) &&
            name.at(6) == '_')
        {
            std::string shortName = name.substr(0, 6);
            samplerDeclarations.insert("uniform sampler2D sampler_" + shortName + ";\n");
            texSizeDeclarations.insert("uniform float4 texsize_" + shortName + ";\n");
        }
    }
}

/**
 * @brief The shading language a PresetCompat check transpiles to.
 */
enum class TranspileTarget
{
    Glsl, //!< What the engine compiles (the default PresetCompat mode).
    Wgsl  //!< The WebGPU path's WGSL (PresetCompatWgsl, ENABLE_WGSL_EMIT builds only).
};

/**
 * @brief One transpiled preset shader, as a TranspiledShaderSink receives it.
 */
struct TranspiledShader {
    ShaderTranspiler::ShaderType type{ShaderTranspiler::ShaderType::WarpShader};
    int pass{0};             //!< 0 = the stage shader, n = warp_/comp_passn_.
    std::string code;        //!< The target language's code.
    std::string glslEs;      //!< WGSL target only: the same shader as GLSL ES 3.00, for the WebGL 2 side of a parity check.
    std::string reflection;  //!< WGSL target only: the reflection as JSON (see ReflectionJson()).
};

using TranspiledShaderSink = std::function<void(const TranspiledShader&)>;

#ifdef PROJECTM_WGSL_EMIT
auto JsonString(const std::string& text) -> std::string
{
    std::string json = "\"";
    for (char c : text)
    {
        if (c == '"' || c == '\\')
        {
            json += '\\';
        }
        json += c;
    }
    return json + "\"";
}

/**
 * @brief The WGSL reflection as JSON, for tests/webgpu/wgsl_parity.mjs: bindings (with uniform
 *        block layouts), and the GLSL side's names for the same resources.
 */
auto ReflectionJson(const M4::WGSLGenerator::Reflection& reflection) -> std::string
{
    static const char* kinds[] = {"uniform", "texture2d", "texture3d", "sampler"};
    std::string json = "{\"entryPoint\":" + JsonString(reflection.entryPoint) + ",\"bindings\":[";
    for (size_t i = 0; i < reflection.bindings.size(); i++)
    {
        const auto& binding = reflection.bindings[i];
        json += (i > 0 ? "," : "") + std::string("{\"kind\":\"") + kinds[binding.kind] + "\",\"group\":" + std::to_string(binding.group) +
                ",\"binding\":" + std::to_string(binding.binding) + ",\"name\":" + JsonString(binding.wgslName) +
                ",\"source\":" + JsonString(binding.sourceName) + ",\"size\":" + std::to_string(binding.size) + ",\"members\":[";
        for (size_t m = 0; m < binding.members.size(); m++)
        {
            const auto& member = binding.members[m];
            json += (m > 0 ? "," : "") + std::string("{\"name\":") + JsonString(member.name) + ",\"type\":" + JsonString(member.type) +
                    ",\"offset\":" + std::to_string(member.offset) + ",\"size\":" + std::to_string(member.size) + "}";
        }
        json += "]}";
    }
    json += "],\"inputs\":[";
    for (size_t i = 0; i < reflection.inputs.size(); i++)
    {
        json += (i > 0 ? "," : "") + std::string("{\"semantic\":") + JsonString(reflection.inputs[i].semantic) +
                ",\"location\":" + std::to_string(reflection.inputs[i].location) + ",\"type\":" + JsonString(reflection.inputs[i].type) + "}";
    }
    json += "],\"outputs\":[";
    for (size_t i = 0; i < reflection.outputs.size(); i++)
    {
        json += (i > 0 ? "," : "") + std::string("{\"semantic\":") + JsonString(reflection.outputs[i].semantic) +
                ",\"location\":" + std::to_string(reflection.outputs[i].location) + ",\"type\":" + JsonString(reflection.outputs[i].type) + "}";
    }
    return json + "]}";
}
#endif

/**
 * @brief Tries to transpile a single preset shader code block (warp_ or comp_) to GLSL or WGSL.
 * @param type The type of shader the code belongs to.
 * @param code The raw shader code as returned by PresetFileParser::GetCode().
 * @param target The shading language to transpile to.
 * @param sink If set, receives the transpiled code.
 * @param pass Passed to @a sink.
 * @return An empty string on success (or if the preset doesn't define this shader), or an
 *         error message describing the failure.
 */
auto TranspilePresetShader(ShaderTranspiler::ShaderType type, std::string code,
                           TranspileTarget target = TranspileTarget::Glsl,
                           const TranspiledShaderSink& sink = {}, int pass = 0,
                           const ShaderTranspiler::ShaderOptions& options = {}) -> std::string
{
    // Empty shader code means the preset doesn't override this shader, and the built-in
    // default shader is used instead. This is not an error.
    bool hasContent = std::any_of(code.begin(), code.end(), [](char c) {
        return !std::isspace(static_cast<unsigned char>(c));
    });
    if (!hasContent)
    {
        return {};
    }

    ShaderTranspiler::PrefixSamplerNames(code);
    auto samplerNames = ShaderTranspiler::GetReferencedSamplers(code);
    auto sampler3DNames = DetectSampler3DNames(code);

    // The engine declares the blur samplers from the highest GetBlurN() the code calls
    // (MilkdropShader's maxBlurLevelRequired), not from a sampler_blurN reference, so
    // GetReferencedSamplers() never sees them. Mirror that, or every GetBlur preset fails here.
    for (int level = 3; level >= 1; level--)
    {
        if (code.find("GetBlur" + std::to_string(level)) != std::string::npos)
        {
            for (int declared = 1; declared <= level; declared++)
            {
                samplerNames.insert("blur" + std::to_string(declared));
            }
            break;
        }
    }

    try
    {
        ShaderTranspiler::PreprocessPresetShader(type, code, options);
    }
    catch (const std::exception& ex)
    {
        return std::string("Preprocessing failed: ") + ex.what();
    }

    std::set<std::string> samplerDeclarations;
    std::set<std::string> texSizeDeclarations;
    BuildSyntheticDeclarations(samplerNames, sampler3DNames, samplerDeclarations, texSizeDeclarations);

    std::string transpiled;
    std::string errorMessage;
    if (target == TranspileTarget::Wgsl)
    {
#ifdef PROJECTM_WGSL_EMIT
        ShaderTranspiler::WgslShader wgsl;
        if (!ShaderTranspiler::TranspileToWgsl(code, samplerDeclarations, texSizeDeclarations, wgsl, errorMessage))
        {
            return errorMessage;
        }
        if (sink)
        {
            TranspiledShader shader{type, pass, wgsl.code, {}, ReflectionJson(wgsl.reflection)};
            std::string ignored;
            ShaderTranspiler::TranspileToGlsl(code, samplerDeclarations, texSizeDeclarations,
                                              M4::GLSLGenerator::Version_300_ES, shader.glslEs, ignored);
            sink(shader);
        }
        return {};
#else
        return "Built without ENABLE_WGSL_EMIT";
#endif
    }
    else if (!ShaderTranspiler::TranspileToGlsl(code, samplerDeclarations, texSizeDeclarations,
                                                MilkdropStaticShaders::Get()->GetGlslGeneratorVersion(),
                                                transpiled, errorMessage))
    {
        return errorMessage;
    }

    if (sink)
    {
        sink({type, pass, transpiled, {}, {}});
    }
    return {};
}

/**
 * @brief Result of checking a single preset file.
 */
struct PresetCheckResult {
    bool parsed{false};
    std::string warpError;
    std::string compositeError;
    std::string passError; //!< An invalid warp_nPasses/comp_nPasses declaration, or a pass that fails to transpile.

    auto Passed() const -> bool
    {
        return parsed && warpError.empty() && compositeError.empty() && passError.empty();
    }
};

/**
 * @brief Parses a preset file and transpiles its warp and composite shaders to GLSL or WGSL.
 * @param filePath Path to the .milk preset file.
 * @param target The shading language to transpile to.
 * @param sink If set, receives each transpiled shader.
 * @return The result of the parse and transpile steps.
 */
auto CheckPreset(const std::string& filePath, TranspileTarget target = TranspileTarget::Glsl,
                 const TranspiledShaderSink& sink = {}) -> PresetCheckResult
{
    PresetCheckResult result;

    PresetFileParser parser;
    if (!parser.Read(filePath))
    {
        result.parsed = false;
        return result;
    }
    result.parsed = true;

    // Read like PresetState does, so an experimental preset's pm_depth is declared here too.
    using libprojectM::MilkdropPreset::ExperimentalDepthSampler;
    const auto extensions = libprojectM::MilkdropPreset::PresetExtensions::Read(parser);
    const auto options = extensions.ShaderOptions();
    auto passOptions = options;
    passOptions.writesFeedback = false;
    const auto warpCode = ExperimentalDepthSampler::ShaderCode(parser, "warp_");
    const auto compositeCode = ExperimentalDepthSampler::ShaderCode(parser, "comp_");
    result.warpError = TranspilePresetShader(ShaderTranspiler::ShaderType::WarpShader, warpCode, target, sink, 0, options);
    result.compositeError = TranspilePresetShader(ShaderTranspiler::ShaderType::CompositeShader, compositeCode, target, sink, 0, options);

    // Extra shader passes (warp_nPasses / comp_nPasses, #229), declared and transpiled like the stage shader.
    using libprojectM::MilkdropPreset::PresetState;
    const auto checkPasses = [&](const std::string& stage, ShaderTranspiler::ShaderType type, const std::string& stageCode) {
        try
        {
            const auto passes = PresetState::ReadShaderPasses(parser, stage, !stageCode.empty());
            for (size_t pass = 0; pass < passes.size() && result.passError.empty(); pass++)
            {
                auto error = TranspilePresetShader(type, passes.at(pass), target, sink, static_cast<int>(pass + 1), passOptions);
                if (!error.empty())
                {
                    result.passError = stage + "_pass" + std::to_string(pass + 1) + "_: " + error;
                }
            }
        }
        catch (const std::exception& ex)
        {
            result.passError = ex.what();
        }
    };
    checkPasses("warp", ShaderTranspiler::ShaderType::WarpShader, warpCode);
    if (result.passError.empty())
    {
        checkPasses("comp", ShaderTranspiler::ShaderType::CompositeShader, compositeCode);
    }

    // The shaders of the [pm_ext] blocks (#417).
    if (result.passError.empty() && extensions.raymarch)
    {
        result.passError = TranspilePresetShader(ShaderTranspiler::ShaderType::RaymarchShader, extensions.raymarch->shader, target, sink, 0, options);
        if (!result.passError.empty())
        {
            result.passError = "raymarch_shader_: " + result.passError;
        }
    }
    for (const auto& mesh : extensions.meshes)
    {
        if (!result.passError.empty() || mesh.shader.empty())
        {
            continue;
        }
        result.passError = TranspilePresetShader(ShaderTranspiler::ShaderType::MeshShader, mesh.shader, target, sink, mesh.index, options);
        if (!result.passError.empty())
        {
            result.passError = "mesh_" + std::to_string(mesh.index) + "_shader_: " + result.passError;
        }
    }

    return result;
}

/**
 * @brief Collects all *.milk files directly inside the given directory, sorted by name.
 * @param directory The directory to scan. May not exist, in which case an empty list is returned.
 */
auto CollectPresetFiles(const std::string& directory) -> std::vector<std::string>
{
    std::vector<std::string> files;

    std::error_code errorCode;
    if (directory.empty() || !std::filesystem::is_directory(directory, errorCode))
    {
        return files;
    }

    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".milk")
        {
            files.push_back(entry.path().string());
        }
    }

    std::sort(files.begin(), files.end());
    return files;
}

/**
 * @brief Turns a preset file path into a valid Google Test parameter name.
 */
auto PresetFileTestName(const ::testing::TestParamInfo<std::string>& info) -> std::string
{
    std::string name = std::filesystem::path(info.param).stem().string();

    for (auto& c : name)
    {
        if (!std::isalnum(static_cast<unsigned char>(c)))
        {
            c = '_';
        }
    }

    if (name.empty())
    {
        name = "preset";
    }

    // Avoid duplicate test names if the sanitized stem collides between presets.
    return name + "_" + std::to_string(info.index);
}

/**
 * @brief A GL-backed projectM instance that records the GLSL every preset load compiles.
 *
 * The GLSL is captured through the transpiled-GLSL cache's store hook, which the render thread
 * calls with each freshly transpiled shader, whether it came from the transpiler or from a
 * prepared preset's speculative transpile. The lookup hook never hits, so every load transpiles.
 * The cache key tells the two loads of one preset apart.
 */
class PreparedGlslHarness
{
public:
    static auto Get() -> PreparedGlslHarness*
    {
        static std::unique_ptr<PreparedGlslHarness> harness = Create();
        return harness.get();
    }

    ~PreparedGlslHarness()
    {
        libprojectM::Renderer::ClearTranspiledGlslCacheCallbacks();
        libprojectM::Renderer::ClearTranspiledGlslCacheKey();
        if (m_projectM != nullptr)
        {
            projectm_destroy(m_projectM);
        }
        std::error_code ignored;
        std::filesystem::remove_all(m_textureDir, ignored);
    }

    struct LoadResult {
        std::map<int, std::string> glsl; //!< Compiled GLSL by shader type (0 = warp, 1 = composite).
        std::string failure;             //!< Preset switch failed message, if any.
    };

    /**
     * @brief Loads the preset in one go, as projectm_load_preset_file() always has.
     */
    auto LoadInline(const std::string& filePath) -> LoadResult
    {
        return Load("inline", [&]() {
            projectm_load_preset_file(m_projectM, filePath.c_str(), false);
        });
    }

    /**
     * @brief Loads the preset in steps, preparing it on another thread while this one renders.
     */
    auto LoadPrepared(const std::string& filePath) -> LoadResult
    {
        return LoadJob("prepared", [&]() {
            return projectm_preset_prepare_begin_file(m_projectM, filePath.c_str());
        });
    }

    /**
     * @brief Runs @a begin, prepares the job on another thread while rendering frames here, then loads it.
     *
     * @a afterBegin, if set, runs right after @a begin, before the preparation starts.
     */
    template<typename BeginFunction>
    auto LoadJob(const std::string& cacheKey, BeginFunction&& begin, const std::function<void()>& afterBegin = {}) -> LoadResult
    {
        return Load(cacheKey, [&]() {
            auto* job = begin();
            if (afterBegin)
            {
                afterBegin();
            }
            std::atomic<bool> done{false};
            std::thread worker([job, &done]() {
                projectm_preset_prepare_run(job);
                done = true;
            });
            // The render thread keeps drawing the current preset: preparation must not touch GL.
            do
            {
                projectm_opengl_render_frame(m_projectM);
            } while (!done);
            worker.join();
            projectm_load_prepared_preset(m_projectM, job, false);
            // With KHR_parallel_shader_compile the switch waits for the driver's links;
            // finish it so failures reported at that point are part of the result.
            m_lastLoadDeferred = projectm_poll_pending_preset(m_projectM);
            if (m_waitForDeferredLink)
            {
                while (projectm_poll_pending_preset(m_projectM))
                {
                    std::this_thread::yield();
                }
            }
        });
    }

    /**
     * @brief Whether the last LoadJob() left the switch waiting for shader links.
     */
    auto LastLoadDeferred() const -> bool
    {
        return m_lastLoadDeferred;
    }

    /**
     * @brief If false, LoadJob() returns with a deferred switch still pending.
     */
    void SetWaitForDeferredLink(bool wait)
    {
        m_waitForDeferredLink = wait;
    }

    /**
     * @brief Makes the transpiled-GLSL cache serve @a glsl for @a shaderType under @a cacheKey.
     */
    void SetCachedGlsl(const std::string& cacheKey, int shaderType, const std::string& glsl)
    {
        m_cached[cacheKey][shaderType] = glsl;
    }

    auto Instance() const -> projectm_handle
    {
        return m_projectM;
    }

    /**
     * @brief Runs @a load with @a cacheKey armed and returns what it compiled and reported.
     */
    template<typename LoadFunction>
    auto Load(const std::string& cacheKey, LoadFunction&& load) -> LoadResult
    {
        // Other tests in the run create and make current their own contexts.
        EXPECT_TRUE(m_glContext->MakeCurrent());
        m_stored.erase(cacheKey);
        m_failure.clear();
        libprojectM::Renderer::SetTranspiledGlslCacheKey(cacheKey);
        load();
        libprojectM::Renderer::ClearTranspiledGlslCacheKey();
        return {m_stored[cacheKey], m_failure};
    }

private:
    static auto Create() -> std::unique_ptr<PreparedGlslHarness>
    {
        if (!libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            return nullptr;
        }
        auto harness = std::unique_ptr<PreparedGlslHarness>(new PreparedGlslHarness());
        harness->m_glContext = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        if (!harness->m_glContext->Valid())
        {
            return nullptr;
        }
        harness->m_projectM = projectm_create();
        if (harness->m_projectM == nullptr)
        {
            return nullptr;
        }
        projectm_set_window_size(harness->m_projectM, 64, 64);

        // Texture files for random and named texture lookups: two that match the "pm" prefix,
        // one that is also referenced by name.
        harness->m_textureDir = std::filesystem::temp_directory_path() /
                                ("projectm-prepare-textures-" + std::to_string(reinterpret_cast<uintptr_t>(harness.get())));
        std::filesystem::create_directories(harness->m_textureDir);
        for (const char* name : {"pm_one.bmp", "pm_two.bmp", "pmtex.bmp"})
        {
            WriteSolidBmp(harness->m_textureDir / name);
        }
        const std::string textureDir = harness->m_textureDir.string();
        const char* texturePaths[] = {textureDir.c_str()};
        projectm_set_texture_search_paths(harness->m_projectM, texturePaths, 1);

        projectm_set_preset_switch_failed_event_callback(
            harness->m_projectM,
            [](const char*, const char* message, void* userData) {
                static_cast<PreparedGlslHarness*>(userData)->m_failure = message;
            },
            harness.get());

        libprojectM::Renderer::SetTranspiledGlslCacheCallbacks(
            [harness = harness.get()](const std::string& key, int shaderType) -> std::optional<std::string> {
                const auto entry = harness->m_cached.find(key);
                if (entry == harness->m_cached.end() || entry->second.count(shaderType) == 0)
                {
                    return std::nullopt;
                }
                return entry->second.at(shaderType);
            },
            [harness = harness.get()](const std::string& key, int shaderType, const std::string& glsl) {
                harness->m_stored[key][shaderType] = glsl;
            });
        return harness;
    }

    /**
     * @brief Writes a 1x1, 24-bit BMP, which stb_image can decode.
     */
    static void WriteSolidBmp(const std::filesystem::path& path)
    {
        const unsigned char bmp[] = {
            'B', 'M', 58, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,           // File header
            40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0,         // DIB header: 1x1, 24 bpp
            0, 0, 0, 0, 4, 0, 0, 0, 0x13, 0x0B, 0, 0, 0x13, 0x0B, 0, 0, //
            0, 0, 0, 0, 0, 0, 0, 0,                                   //
            0x40, 0x80, 0xC0, 0};                                     // One pixel + row padding
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bmp), sizeof(bmp));
    }

    PreparedGlslHarness() = default;

    std::unique_ptr<libprojectM::Test::HeadlessGlContext> m_glContext;
    projectm_handle m_projectM{nullptr};
    std::filesystem::path m_textureDir;
    std::map<std::string, std::map<int, std::string>> m_stored; //!< GLSL passed to the store hook, by cache key and shader type.
    std::map<std::string, std::map<int, std::string>> m_cached; //!< GLSL the lookup hook serves, by cache key and shader type.
    std::string m_failure;                                      //!< Last preset switch failed message.
    bool m_lastLoadDeferred{false};                             //!< See LastLoadDeferred().
    bool m_waitForDeferredLink{true};                           //!< See SetWaitForDeferredLink().
};

} // namespace

/**
 * @brief Parses each preset file and transpiles its warp/composite shaders from HLSL to GLSL.
 *
 * This does not require an OpenGL context: shader compilation/linking is not performed.
 */
class PresetCompat : public ::testing::TestWithParam<std::string>
{
};

TEST_P(PresetCompat, ParseAndTranspile)
{
    const auto& filePath = GetParam();
    const auto result = CheckPreset(filePath);

    EXPECT_TRUE(result.parsed) << "Could not parse preset file \"" << filePath << "\".";
    EXPECT_TRUE(result.warpError.empty()) << "Warp shader transpile failed for \"" << filePath << "\":\n"
                                          << result.warpError;
    EXPECT_TRUE(result.compositeError.empty()) << "Composite shader transpile failed for \"" << filePath << "\":\n"
                                               << result.compositeError;
    EXPECT_TRUE(result.passError.empty()) << "Shader passes of \"" << filePath << "\" are invalid:\n"
                                          << result.passError;
}

/**
 * @brief Preparing a preset off the render thread compiles byte-identical GLSL to loading it inline.
 *
 * The background preparation transpiles each shader with the sampler/texsize declarations it
 * predicts the render thread will build. The render thread only uses that GLSL if its own
 * declarations are identical; this checks that the prediction holds (no fallback transpile) and
 * that the GLSL, and any failure, match the inline load. Needs a GL context; skipped without one.
 */
class PresetCompatPrepared : public ::testing::TestWithParam<std::string>
{
};

TEST_P(PresetCompatPrepared, GlslMatchesInlineTranspile)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    const auto& filePath = GetParam();
    const auto inlineLoad = harness->LoadInline(filePath);

    const auto usedBefore = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount();
    const auto mismatchedBefore = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslMismatchCount();
    const auto preparedLoad = harness->LoadPrepared(filePath);
    const auto used = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount() - usedBefore;
    const auto mismatched = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslMismatchCount() - mismatchedBefore;

    EXPECT_EQ(mismatched, 0u) << "Predicted declarations differed from the render thread's for \"" << filePath << "\".";
    EXPECT_GE(used, preparedLoad.glsl.size()) << "A shader was transpiled on the render thread for \"" << filePath << "\".";
    EXPECT_EQ(inlineLoad.failure, preparedLoad.failure);
    ASSERT_EQ(inlineLoad.glsl.size(), preparedLoad.glsl.size()) << filePath;
    for (const auto& [shaderType, glsl] : inlineLoad.glsl)
    {
        EXPECT_EQ(glsl, preparedLoad.glsl.at(shaderType)) << (shaderType == 0 ? "Warp" : "Composite")
                                                          << " GLSL differs for \"" << filePath << "\".";
    }
}

INSTANTIATE_TEST_SUITE_P(PresetTests, PresetCompat,
                         ::testing::ValuesIn(CollectPresetFiles(presetTestsDir)),
                         PresetFileTestName);

INSTANTIATE_TEST_SUITE_P(PresetExtTests, PresetCompat,
                         ::testing::ValuesIn(CollectPresetFiles(presetExtTestsDir)),
                         PresetFileTestName);

// The presets/custom/ collection currently contains some presets with known format
// issues (see AGENTS.md). Testing it is opt-in via PROJECTM_TEST_CUSTOM_MILK_FIXED=1 so
// that the default "projectM-unittest" CTest run (used by the main CI build) is not
// broken by these pre-existing, out-of-scope failures. scripts/test_presets.sh and the
// nightly preset-compat workflow set this variable.
INSTANTIATE_TEST_SUITE_P(CustomMilkFixed, PresetCompat,
                         ::testing::ValuesIn(std::getenv("PROJECTM_TEST_CUSTOM_MILK_FIXED")
                                                  ? CollectPresetFiles(customMilkFixedDir)
                                                  : std::vector<std::string>{}),
                         PresetFileTestName);

INSTANTIATE_TEST_SUITE_P(WeeksOnFire, PresetCompat,
                         ::testing::ValuesIn(CollectPresetFiles(weeksOnFireDir)),
                         PresetFileTestName);

// Allows ad-hoc runs against an arbitrary preset directory, e.g. presets/weeks/, via
// `PROJECTM_PRESET_COMPAT_DIR=<path> ctest -R PresetCompat`. Empty/missing by default.
INSTANTIATE_TEST_SUITE_P(ExtraPresetDir, PresetCompat,
                         ::testing::ValuesIn(CollectPresetFiles(
                             std::getenv("PROJECTM_PRESET_COMPAT_DIR") ? std::getenv("PROJECTM_PRESET_COMPAT_DIR") : "")),
                         PresetFileTestName);

// The prepared-GLSL comparison runs over the same preset sets, plus fixtures exercising the
// declaration prediction: random and named textures, volume textures, blur levels, and shaders
// that fail to transpile.
INSTANTIATE_TEST_SUITE_P(PresetTests, PresetCompatPrepared,
                         ::testing::ValuesIn(CollectPresetFiles(presetTestsDir)),
                         PresetFileTestName);

// The audio textures of [pm_ext] audio_tex=1 presets are declared by the prediction too.
INSTANTIATE_TEST_SUITE_P(PresetExtTests, PresetCompatPrepared,
                         ::testing::ValuesIn(CollectPresetFiles(presetExtTestsDir)),
                         PresetFileTestName);

INSTANTIATE_TEST_SUITE_P(CustomMilkFixed, PresetCompatPrepared,
                         ::testing::ValuesIn(std::getenv("PROJECTM_TEST_CUSTOM_MILK_FIXED")
                                                 ? CollectPresetFiles(customMilkFixedDir)
                                                 : std::vector<std::string>{}),
                         PresetFileTestName);

INSTANTIATE_TEST_SUITE_P(WeeksOnFire, PresetCompatPrepared,
                         ::testing::ValuesIn(CollectPresetFiles(weeksOnFireDir)),
                         PresetFileTestName);

INSTANTIATE_TEST_SUITE_P(ExtraPresetDir, PresetCompatPrepared,
                         ::testing::ValuesIn(CollectPresetFiles(
                             std::getenv("PROJECTM_PRESET_COMPAT_DIR") ? std::getenv("PROJECTM_PRESET_COMPAT_DIR") : "")),
                         PresetFileTestName);

INSTANTIATE_TEST_SUITE_P(PrepareFixtures, PresetCompatPrepared,
                         ::testing::ValuesIn(CollectPresetFiles(presetPrepareTestDataDir)),
                         PresetFileTestName);

// Sanity checks using small, dedicated fixtures to verify the harness itself reports the
// expected outcomes for known-good and known-bad shader code.

TEST(PresetCompatFixtures, ValidWarpAndCompositeShadersTranspile)
{
    const auto result = CheckPreset(std::string(presetCompatTestDataPath) + "valid-warp-comp.milk");

    EXPECT_TRUE(result.parsed);
    EXPECT_TRUE(result.warpError.empty()) << result.warpError;
    EXPECT_TRUE(result.compositeError.empty()) << result.compositeError;
}

TEST(PresetCompatFixtures, MissingShaderBodyIsReportedAsFailure)
{
    const auto result = CheckPreset(std::string(presetCompatTestDataPath) + "broken-missing-shader-body.milk");

    ASSERT_TRUE(result.parsed);
    EXPECT_FALSE(result.warpError.empty());
    EXPECT_NE(result.warpError.find("shader_body"), std::string::npos) << result.warpError;
}

TEST(PresetCompatFixtures, InvalidHlslIsReportedAsFailure)
{
    const auto result = CheckPreset(std::string(presetCompatTestDataPath) + "broken-invalid-hlsl.milk");

    ASSERT_TRUE(result.parsed);
    EXPECT_FALSE(result.warpError.empty());
    EXPECT_NE(result.warpError.find("HLSL parsing failed"), std::string::npos) << result.warpError;
}

// The texsize_* inputs are members of one std140 block (Renderer::TexSizeUniforms), sorted by
// name, and MilkdropShader lays the block's buffer out by the names it reads back from the GLSL.
TEST(PresetCompatFixtures, TexSizeInputsAreOneSortedUniformBlock)
{
    std::string program = "shader_body\n{\n    ret = tex2D(sampler_main, uv).xyz * texsize_noise_lq.x + texsize_main.yyy;\n}\n";
    ShaderTranspiler::PreprocessPresetShader(ShaderTranspiler::ShaderType::CompositeShader, program);

    const std::set<std::string> samplers{"uniform sampler2D sampler_main;\n", "uniform sampler2D sampler_noise_lq;\n"};
    const std::set<std::string> texSizes{"uniform float4 texsize_noise_lq;\n", "uniform float4 texsize_main;\n", ""};
    std::string glsl;
    std::string error;
    ASSERT_TRUE(ShaderTranspiler::TranspileToGlsl(program, samplers, texSizes, MilkdropStaticShaders::Get()->GetGlslGeneratorVersion(), glsl, error)) << error;

    EXPECT_EQ(ShaderTranspiler::TexSizeBlockMembers(glsl), (std::vector<std::string>{"texsize_main", "texsize_noise_lq"})) << glsl;
    EXPECT_EQ(glsl.find("uniform vec4 texsize_"), std::string::npos) << "a texsize input is a plain uniform:\n"
                                                                      << glsl;

    // No texsize input, no block.
    EXPECT_TRUE(ShaderTranspiler::TexSizeBlock({""}).empty());
    EXPECT_TRUE(ShaderTranspiler::TexSizeBlockMembers("uniform vec4 _pm_texsize_not_a_block;\n").empty());
}

// The prepared-GLSL comparison above only proves the two paths agree. These pin down what the
// fixtures are there to exercise, so a fixture that silently stops compiling fails loudly.

namespace {

auto PrepareFixture(const std::string& name) -> std::string
{
    return std::string(presetPrepareTestDataDir) + "/" + name;
}

} // namespace

TEST(PresetCompatPreparedFixtures, TextureFixturesCompileBothShadersFromPreparedGlsl)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    for (const char* name : {"prepare-random-textures.milk", "prepare-named-textures.milk"})
    {
        const auto usedBefore = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount();
        const auto load = harness->LoadPrepared(PrepareFixture(name));
        EXPECT_TRUE(load.failure.empty()) << name << ": " << load.failure;
        EXPECT_EQ(load.glsl.size(), 2u) << name;
        EXPECT_EQ(libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount() - usedBefore, 2u) << name;
    }
}

TEST(PresetCompatPreparedFixtures, BrokenShadersFallBackAsInline)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    // The warp shader fails to transpile, so the preset runs without one; the composite shader
    // fails too and is replaced by the default one, which is transpiled on the render thread.
    const auto broken = harness->LoadPrepared(PrepareFixture("prepare-broken-shaders.milk"));
    EXPECT_TRUE(broken.failure.empty()) << broken.failure;
    EXPECT_EQ(broken.glsl.count(0), 0u);
    EXPECT_EQ(broken.glsl.count(1), 1u);

}

TEST(PresetCompatPreparedFixtures, UnresolvedRandomTextureKeepsTheShader)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    // No file matches the random texture: its sampler gets the placeholder texture and the shader
    // compiles, from the GLSL the preparation predicted for that.
    const auto usedBefore = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount();
    const auto unresolved = harness->LoadPrepared(PrepareFixture("prepare-random-unresolved.milk"));
    EXPECT_TRUE(unresolved.failure.empty()) << unresolved.failure;
    EXPECT_EQ(unresolved.glsl.count(0), 1u);
    EXPECT_EQ(unresolved.glsl.count(1), 1u);
    EXPECT_EQ(libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount() - usedBefore, 2u);
}

TEST(PresetCompatPreparedJobs, CachedShaderIsNotTranspiledAhead)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    const auto preset = PrepareFixture("prepare-named-textures.milk");
    const auto inlineLoad = harness->LoadInline(preset);
    ASSERT_EQ(inlineLoad.glsl.count(0), 1u);

    // With the warp shader in the transpile cache, the render thread compiles the cached GLSL,
    // so preparation only transpiles the composite shader.
    harness->SetCachedGlsl("cached-warp", 0, inlineLoad.glsl.at(0));
    const auto usedBefore = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount();
    const auto load = harness->LoadJob("cached-warp", [&]() {
        return projectm_preset_prepare_begin_file(harness->Instance(), preset.c_str());
    });
    EXPECT_EQ(libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount() - usedBefore, 1u);
    EXPECT_EQ(load.glsl.count(0), 0u) << "The cached warp shader was transpiled again.";
    ASSERT_EQ(load.glsl.count(1), 1u);
    EXPECT_EQ(load.glsl.at(1), inlineLoad.glsl.at(1));
}

TEST(PresetCompatPreparedJobs, FailedPrepareReportsTheInlineError)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    const auto missing = PrepareFixture("does-not-exist.milk");
    const auto inlineLoad = harness->LoadInline(missing);
    ASSERT_FALSE(inlineLoad.failure.empty());

    projectm_preset_prepare_job_handle job = nullptr;
    const auto load = harness->LoadJob("failed", [&]() {
        job = projectm_preset_prepare_begin_file(harness->Instance(), missing.c_str());
        return job;
    });
    EXPECT_EQ(load.failure, inlineLoad.failure);
}

// The host's preset library ends its shader-cache load (shader_cache_end_load(), which clears the
// key) as soon as load_preset_file() returns, unless it waits for the transition. The prepared load
// is activated later, on the render thread: it must still compile the GLSL the cache held when it
// began instead of transpiling there, which would be slower than having no cache at all.
TEST(PresetCompatPreparedJobs, CacheKeyClearedBeforeActivationStillUsesCachedGlsl)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    const auto preset = PrepareFixture("prepare-named-textures.milk");
    const auto inlineLoad = harness->LoadInline(preset);
    ASSERT_EQ(inlineLoad.glsl.count(0), 1u);
    ASSERT_EQ(inlineLoad.glsl.count(1), 1u);

    harness->SetCachedGlsl("cached-then-ended", 0, inlineLoad.glsl.at(0));
    harness->SetCachedGlsl("cached-then-ended", 1, inlineLoad.glsl.at(1));
    const auto transpilesBefore = libprojectM::MilkdropPreset::MilkdropShader::RenderThreadTranspileCount();
    const auto usedBefore = libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount();
    const auto load = harness->LoadJob(
        "cached-then-ended",
        [&]() {
            return projectm_preset_prepare_begin_file(harness->Instance(), preset.c_str());
        },
        []() {
            libprojectM::Renderer::ClearTranspiledGlslCacheKey();
        });
    EXPECT_TRUE(load.failure.empty()) << load.failure;
    EXPECT_EQ(libprojectM::MilkdropPreset::MilkdropShader::RenderThreadTranspileCount() - transpilesBefore, 0u)
        << "The render thread transpiled a shader the cache held when the load began.";
    // Both types were cached, so preparation transpiled neither.
    EXPECT_EQ(libprojectM::MilkdropPreset::MilkdropShader::PreparedGlslUseCount() - usedBefore, 0u);
    EXPECT_TRUE(load.glsl.empty()) << "A cached shader was transpiled and stored again.";
}

TEST(PresetCompatPreparedJobs, DataJobMatchesInlineData)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    std::ifstream file(PrepareFixture("prepare-named-textures.milk"));
    const std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

    const auto inlineLoad = harness->Load("inline-data", [&]() {
        projectm_load_preset_data(harness->Instance(), data.c_str(), false);
    });
    const auto load = harness->LoadJob("prepared-data", [&]() {
        return projectm_preset_prepare_begin_data(harness->Instance(), data.c_str());
    });
    EXPECT_TRUE(load.failure.empty()) << load.failure;
    EXPECT_EQ(load.glsl.size(), 2u);
    EXPECT_EQ(load.glsl, inlineLoad.glsl);
}

TEST(PresetCompatPreparedJobs, JobOutlivesTheInstanceThatBeganIt)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    // A host can be torn down while its preparation is in flight; the job must stay runnable,
    // freeable, and loadable into another instance.
    const auto preset = PrepareFixture("prepare-random-textures.milk");
    auto* other = projectm_create();
    ASSERT_NE(other, nullptr);
    // A load records its GLSL under the cache key armed when it begins, not when it is activated.
    libprojectM::Renderer::SetTranspiledGlslCacheKey("adopted");
    auto* orphan = projectm_preset_prepare_begin_file(other, preset.c_str());
    auto* adopted = projectm_preset_prepare_begin_file(other, preset.c_str());
    libprojectM::Renderer::ClearTranspiledGlslCacheKey();
    projectm_destroy(other);

    std::thread worker([orphan, adopted]() {
        projectm_preset_prepare_run(orphan);
        projectm_preset_prepare_run(adopted);
    });
    worker.join();
    EXPECT_FALSE(projectm_preset_prepare_failed(orphan));
    projectm_preset_prepare_free(orphan);

    const auto load = harness->Load("adopted", [&]() {
        projectm_load_prepared_preset(harness->Instance(), adopted, false);
    });
    EXPECT_TRUE(load.failure.empty()) << load.failure;
    EXPECT_EQ(load.glsl.size(), 2u);
}

// KHR_parallel_shader_compile: projectm_load_prepared_preset() starts the new preset's links
// without waiting, the current preset keeps rendering, and the switch happens once they are
// done. Mesa's llvmpipe supports the extension; the tests skip where the context does not.

namespace {

/**
 * @brief Forces Shader::IsCompileComplete() for the lifetime of the object.
 */
class ForcedCompileStatus
{
public:
    explicit ForcedCompileStatus(bool complete)
    {
        libprojectM::Renderer::Shader::OverrideCompileCompleteForTesting(complete);
    }

    ~ForcedCompileStatus()
    {
        libprojectM::Renderer::Shader::OverrideCompileCompleteForTesting(std::nullopt);
    }

    ForcedCompileStatus(const ForcedCompileStatus&) = delete;
    auto operator=(const ForcedCompileStatus&) -> ForcedCompileStatus& = delete;
};

/**
 * @brief Restores the harness's defaults when a test is done with them.
 */
class HarnessSettings
{
public:
    explicit HarnessSettings(PreparedGlslHarness& harness)
        : m_harness(harness)
    {
    }

    ~HarnessSettings()
    {
        m_harness.SetWaitForDeferredLink(true);
        projectm_set_parallel_shader_compile(m_harness.Instance(), true);
        projectm_perf_set_enabled(false);
    }

    HarnessSettings(const HarnessSettings&) = delete;
    auto operator=(const HarnessSettings&) -> HarnessSettings& = delete;

private:
    PreparedGlslHarness& m_harness;
};

} // namespace

TEST(PresetCompatPreparedLink, SwitchWaitsForTheLinkWhileTheCurrentPresetRenders)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }
    if (!projectm_get_parallel_shader_compile(harness->Instance()))
    {
        GTEST_SKIP() << "The GL context does not support KHR_parallel_shader_compile.";
    }
    HarnessSettings restore(*harness);
    harness->SetWaitForDeferredLink(false);
    projectm_perf_set_enabled(true);

    const auto preset = PrepareFixture("prepare-named-textures.milk");
    const auto inlineLoad = harness->LoadInline(preset);

    {
        ForcedCompileStatus stillLinking(false);
        const auto load = harness->LoadPrepared(preset);
        ASSERT_TRUE(harness->LastLoadDeferred()) << "The switch did not wait for the shader links.";
        EXPECT_TRUE(load.failure.empty()) << load.failure;

        // Frames keep rendering (the previous preset) and report the pending link.
        for (int frame = 0; frame < 3; frame++)
        {
            projectm_opengl_render_frame(harness->Instance());
            projectm_perf_frame_timings timings{};
            projectm_perf_get_frame_timings(&timings);
            EXPECT_EQ(timings.shader_link_pending, 1) << "frame " << frame;
        }
        EXPECT_TRUE(projectm_poll_pending_preset(harness->Instance()));
    }

    // Once the driver reports the links complete, the next poll makes the switch.
    EXPECT_FALSE(projectm_poll_pending_preset(harness->Instance()));
    projectm_opengl_render_frame(harness->Instance());
    projectm_perf_frame_timings timings{};
    projectm_perf_get_frame_timings(&timings);
    EXPECT_EQ(timings.shader_link_pending, 0);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    (void) inlineLoad;
}

TEST(PresetCompatPreparedLink, NewerLoadSupersedesAPendingSwitch)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }
    if (!projectm_get_parallel_shader_compile(harness->Instance()))
    {
        GTEST_SKIP() << "The GL context does not support KHR_parallel_shader_compile.";
    }
    HarnessSettings restore(*harness);
    harness->SetWaitForDeferredLink(false);

    {
        ForcedCompileStatus stillLinking(false);
        harness->LoadPrepared(PrepareFixture("prepare-random-textures.milk"));
        ASSERT_TRUE(harness->LastLoadDeferred());
    }
    // A synchronous load replaces the pending one outright; nothing is left waiting.
    const auto load = harness->LoadInline(PrepareFixture("prepare-named-textures.milk"));
    EXPECT_TRUE(load.failure.empty()) << load.failure;
    EXPECT_FALSE(projectm_poll_pending_preset(harness->Instance()));
}

TEST(PresetCompatPreparedLink, DisabledOrUnsupportedLinksBeforeReturning)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }
    HarnessSettings restore(*harness);
    harness->SetWaitForDeferredLink(false);

    // Without the extension (or with it switched off) the load links synchronously, as
    // projectm_load_preset_file() does, even if the driver would claim to be still linking.
    projectm_set_parallel_shader_compile(harness->Instance(), false);
    EXPECT_FALSE(projectm_get_parallel_shader_compile(harness->Instance()));
    ForcedCompileStatus stillLinking(false);

    const auto preset = PrepareFixture("prepare-named-textures.milk");
    const auto load = harness->LoadPrepared(preset);
    EXPECT_FALSE(harness->LastLoadDeferred());
    EXPECT_TRUE(load.failure.empty()) << load.failure;
    EXPECT_EQ(load.glsl.size(), 2u);
    EXPECT_FALSE(projectm_poll_pending_preset(harness->Instance()));
}

TEST(PresetCompatPreparedLink, StaleCachedGlslIsTranspiledAgainAfterADeferredLink)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }
    if (!projectm_get_parallel_shader_compile(harness->Instance()))
    {
        GTEST_SKIP() << "The GL context does not support KHR_parallel_shader_compile.";
    }

    const auto preset = PrepareFixture("prepare-named-textures.milk");
    const auto inlineLoad = harness->LoadInline(preset);
    ASSERT_EQ(inlineLoad.glsl.count(0), 1u);

    // Cached GLSL that no longer compiles is only discovered when the deferred link is
    // checked; the shader is then transpiled again, as on the synchronous path.
    harness->SetCachedGlsl("stale-warp", 0, "#version 330\nthis is not GLSL;\n");
    const auto load = harness->LoadJob("stale-warp", [&]() {
        return projectm_preset_prepare_begin_file(harness->Instance(), preset.c_str());
    });
    EXPECT_TRUE(load.failure.empty()) << load.failure;
    ASSERT_EQ(load.glsl.count(0), 1u) << "The warp shader was not transpiled again.";
    EXPECT_EQ(load.glsl.at(0), inlineLoad.glsl.at(0));
}

TEST(PresetCompatPreparedJobs, FileContentsJobMatchesFileJob)
{
    auto* harness = PreparedGlslHarness::Get();
    if (harness == nullptr)
    {
        GTEST_SKIP() << "No OpenGL context available.";
    }

    const auto preset = PrepareFixture("prepare-random-textures.milk");
    std::ifstream file(preset, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

    const auto fileLoad = harness->LoadPrepared(preset);
    const auto contentsLoad = harness->LoadJob("contents", [&]() {
        return projectm_preset_prepare_begin_file_contents(harness->Instance(), preset.c_str(),
                                                           contents.data(), contents.size());
    });
    EXPECT_TRUE(contentsLoad.failure.empty()) << contentsLoad.failure;
    EXPECT_EQ(contentsLoad.glsl.size(), 2u);
    EXPECT_EQ(contentsLoad.glsl, fileLoad.glsl);

    // Unparseable contents fail like an unreadable file, naming the file.
    const auto missing = PrepareFixture("does-not-exist.milk");
    const auto inlineFailure = harness->LoadInline(missing);
    const auto contentsFailure = harness->LoadJob("contents-bad", [&]() {
        return projectm_preset_prepare_begin_file_contents(harness->Instance(), missing.c_str(), "", 0);
    });
    EXPECT_EQ(contentsFailure.failure, inlineFailure.failure);
}

#ifdef PROJECTM_WGSL_EMIT

// PresetCompatWgsl: the WGSL mode of the harness (WebGPU backend, Phase C;
// docs/adr/0002-wgsl-shader-path.md). Every preset whose shaders transpile to GLSL must
// transpile to WGSL too, except the ones tests/libprojectM/data/PresetCompat/wgsl_known_failures.txt
// lists with a reason. With PROJECTM_WGSL_OUT_DIR set, the WGSL is written there for
// scripts/check_wgsl_corpus.sh, which validates it with naga.

namespace {

struct WgslLedger {
    std::set<std::string> transpile; //!< "transpile <id>" lines: expected to fail TranspileToWgsl().
};

auto ReadWgslLedger() -> WgslLedger
{
    WgslLedger ledger;
    std::ifstream file(std::string(presetCompatTestDataPath) + "wgsl_known_failures.txt");
    std::string line;
    while (std::getline(file, line))
    {
        const auto comment = line.find('#');
        if (comment != std::string::npos)
        {
            line.resize(comment);
        }
        // "<kind> <id>", where the id (a preset file name) may contain spaces.
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos)
        {
            continue;
        }
        const auto kindEnd = line.find_first_of(" \t", first);
        if (kindEnd == std::string::npos)
        {
            continue;
        }
        const std::string kind = line.substr(first, kindEnd - first);
        const auto idStart = line.find_first_not_of(" \t", kindEnd);
        const auto idEnd = line.find_last_not_of(" \t\r");
        if (idStart == std::string::npos || idEnd < idStart)
        {
            continue;
        }
        if (kind == "transpile")
        {
            ledger.transpile.insert(line.substr(idStart, idEnd - idStart + 1));
        }
    }
    return ledger;
}

auto FirstLine(const std::string& text) -> std::string
{
    return text.substr(0, text.find('\n'));
}

} // namespace

TEST(PresetCompatWgsl, CorporaTranspileExceptTheLedger)
{
    struct Corpus {
        const char* name;
        std::string directory;
    };
    const std::vector<Corpus> corpora = {
        {"tests", presetTestsDir},
        {"tests/ext", presetExtTestsDir},
        {"custom", customMilkFixedDir},
        {"weeks", PROJECTM_WEEKS_PRESETS_DIR},
        {"weeks/wof", weeksOnFireDir},
    };

    const char* outDirValue = std::getenv("PROJECTM_WGSL_OUT_DIR");
    const std::filesystem::path outDir = outDirValue != nullptr ? outDirValue : "";
    const auto ledger = ReadWgslLedger();

    std::map<std::string, std::string> failures; // id -> error
    std::set<std::string> glslPassing;
    std::ofstream report;
    if (!outDir.empty())
    {
        std::filesystem::create_directories(outDir);
        report.open(outDir / "report.tsv");
        report << "id\tglsl\twgsl\terror\n";
    }

    for (const auto& corpus : corpora)
    {
        size_t presets = 0;
        size_t glslOk = 0;
        size_t wgslOk = 0;
        for (const auto& file : CollectPresetFiles(corpus.directory))
        {
            presets++;
            const auto stem = std::filesystem::path(file).stem().string();
            const std::string id = std::string(corpus.name) + "/" + std::filesystem::path(file).filename().string();

            // A preset GLSL cannot transpile either is not a WGSL failure; PresetCompat reports it.
            if (!CheckPreset(file).Passed())
            {
                if (report.is_open())
                {
                    report << id << "\tfail\t-\t\n";
                }
                continue;
            }
            glslOk++;
            glslPassing.insert(id);

            TranspiledShaderSink sink;
            if (!outDir.empty())
            {
                const auto corpusDir = outDir / corpus.name;
                std::filesystem::create_directories(corpusDir);
                sink = [corpusDir, stem](const TranspiledShader& shader) {
                    std::string name = stem + (shader.type == ShaderTranspiler::ShaderType::CompositeShader ? std::string(".comp") : "." + std::string(ShaderTranspiler::ShaderTypeName(shader.type)));
                    if (shader.type == ShaderTranspiler::ShaderType::MeshShader)
                    {
                        name += std::to_string(shader.pass); // mesh0: the block's number.
                    }
                    else if (shader.pass > 0)
                    {
                        name += ".pass" + std::to_string(shader.pass);
                    }
                    std::ofstream(corpusDir / (name + ".wgsl")) << shader.code;
                    std::ofstream(corpusDir / (name + ".glsl")) << shader.glslEs;
                    std::ofstream(corpusDir / (name + ".json")) << shader.reflection;
                };
            }

            const auto result = CheckPreset(file, TranspileTarget::Wgsl, sink);
            if (result.Passed())
            {
                wgslOk++;
                if (report.is_open())
                {
                    report << id << "\tok\tok\t\n";
                }
                continue;
            }
            std::string error = !result.warpError.empty() ? "warp: " + FirstLine(result.warpError)
                                : !result.compositeError.empty() ? "comp: " + FirstLine(result.compositeError)
                                                                  : FirstLine(result.passError);
            failures[id] = error;
            if (report.is_open())
            {
                report << id << "\tok\tfail\t" << error << "\n";
            }
        }
        std::cout << "[PresetCompatWgsl] " << corpus.name << ": " << presets << " presets, " << glslOk
                  << " transpile to GLSL, " << wgslOk << " of those to WGSL" << std::endl;
        if (std::string(corpus.name) == "custom" && glslOk > 0)
        {
            // The issue's bar (WebGPU backend acceptance): 95% of presets/custom.
            EXPECT_GE(static_cast<double>(wgslOk) / static_cast<double>(glslOk), 0.95) << "presets/custom WGSL transpile rate";
        }
    }

    for (const auto& [id, error] : failures)
    {
        if (ledger.transpile.count(id) == 0)
        {
            ADD_FAILURE() << id << " no longer transpiles to WGSL (not in wgsl_known_failures.txt): " << error;
        }
    }
    for (const auto& id : ledger.transpile)
    {
        if (failures.count(id) == 0)
        {
            ADD_FAILURE() << id << " is listed in wgsl_known_failures.txt but "
                          << (glslPassing.count(id) > 0 ? "now transpiles to WGSL" : "is not a GLSL-passing preset of the corpora")
                          << ": delete its line";
        }
    }
}

#endif
