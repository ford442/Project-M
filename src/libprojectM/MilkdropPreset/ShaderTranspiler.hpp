/**
 * @file ShaderTranspiler.hpp
 * @brief GPU-free helpers to turn a Milkdrop preset shader body into GLSL.
 *
 * These functions implement the preprocessing and HLSL-to-GLSL transpiling steps used by
 * MilkdropShader, without requiring an OpenGL context or texture manager. This allows
 * verifying that preset shader code parses and transpiles correctly, e.g. in unit tests.
 */
#pragma once

#include <GLSLGenerator.h>

#ifdef PROJECTM_WGSL_EMIT
#include <WGSLGenerator.h>
#endif

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {
namespace ShaderTranspiler {

/**
 * @brief Type of preset shader being processed.
 */
enum class ShaderType
{
    WarpShader,      //!< Warp shader
    CompositeShader, //!< Composite shader
    RaymarchShader,  //!< [pm_ext] raymarch_shader_: a full-screen pass with a blend factor (RaymarchPass)
    MeshShader       //!< [pm_ext] mesh_N_shader_: the surface of a glTF mesh (MeshLayers)
};

/**
 * @brief How a shader type is named in messages: "warp", "composite", "raymarch", "mesh".
 */
auto ShaderTypeName(ShaderType type) -> const char*;

/**
 * @brief Whether shader code can read the main texture: any spelling, macros included.
 *
 * For passes that run where the image is not in the orientation shaders read, and have it copied
 * only if this says so. A wrong yes costs that copy.
 */
auto MentionsMainTexture(const std::string& code) -> bool;

/**
 * @brief What a preset's [pm_ext] section changes about how its shaders are wrapped and compiled.
 */
struct ShaderOptions {
    //! feedback_count. Above 1, shaders see it as the macro PM_FEEDBACK_COUNT and the warp shader
    //! writes ret1..ret(N-1) (FeedbackBuffers).
    int feedbackCount{1};
    //! False for an extra warp pass, which can read the buffers but not write them.
    bool writesFeedback{true};
    //! raymarch_steps: the constant RAYMARCH_STEPS of a raymarch shader.
    int raymarchSteps{64};
};

/**
 * @brief Tone curve of the HDR composite output (see HdrOutputFunctions()).
 */
enum class ToneMap
{
    None,    //!< Linear light is clamped to [0, 1], nothing else.
    Reinhard //!< Luminance Reinhard, c * 1 / (1 + L).
};

/**
 * @brief Colour space the HDR composite output is encoded for.
 */
enum class OutputGamut
{
    Srgb,     //!< BT.709 primaries, sRGB transfer function.
    DisplayP3 //!< Display P3 primaries, sRGB transfer function.
};

/**
 * @brief The HLSL helper functions an HDR build appends to the composite shader.
 *
 * Defines `float3 _prjm_hdr_out(float3 linearBt709)`, which turns linear BT.709 light
 * into display-encoded output: tone map, then (for Display P3) the gamut matrix, both in
 * linear light, then the sRGB transfer function. Independent of the build's
 * PROJECTM_HDR_* switches, so the conversion can be tested in any build.
 *
 * @param toneMap The tone curve applied first.
 * @param gamut The output colour space.
 * @return HLSL source to place before the shader body that calls _prjm_hdr_out().
 */
auto HdrOutputFunctions(ToneMap toneMap, OutputGamut gamut) -> std::string;

/**
 * @brief Searches for "sampler_*" and "texsize_*" references in a preset shader.
 * @param program The raw (unprocessed) preset shader code.
 * @return The set of referenced texture sampler names. Always contains "main".
 */
auto GetReferencedSamplers(const std::string& program) -> std::set<std::string>;

/**
 * @brief The uniform block the texsize_* inputs are members of (Renderer::TexSizeUniforms).
 */
constexpr std::string_view TexSizeBlockName = "_pm_texsize";

/**
 * @brief The HLSL cbuffer that declares the texsize_* names of @a texSizeDeclarations.
 *
 * Each declaration names one texsize_ uniform ("uniform float4 texsize_main;\n", as
 * Renderer::TextureSamplerDescriptor::TexSizeDeclarationFor() writes it); empty ones are
 * skipped. The block has one float4 member per distinct name, sorted by name, so member n is at
 * byte offset 16 n (std140 and WGSL). Empty if no declaration names a texsize.
 */
auto TexSizeBlock(const std::set<std::string>& texSizeDeclarations) -> std::string;

/**
 * @brief The members of the texsize block in transpiled GLSL, in block order: the names a
 *        buffer for it is laid out by (16 bytes each). Empty if the shader has no such block.
 *
 * Read from the GLSL text, so GLSL from the transpile cache gets the order it was made with.
 */
auto TexSizeBlockMembers(const std::string& glsl) -> std::vector<std::string>;

/**
 * @brief Wraps a preset shader body ("shader_body { ... }") into a full HLSL shader,
 * adding the standard preset shader header and entry point signature.
 * @param type The type of shader being processed.
 * @param program The preset shader code. Modified in place.
 * @param options What the preset's extensions add.
 * @throws Renderer::ShaderException if the shader code is empty or missing required markers.
 */
void PreprocessPresetShader(ShaderType type, std::string& program, const ShaderOptions& options = {});

/**
 * @brief Whether transpiled GLSL has the fragment outputs of a warp shader with these options.
 *
 * For GLSL from the transpile cache: an engine that did not know feedback_count stored a shader
 * without the extra outputs.
 */
auto HasFeedbackOutputs(const std::string& glsl, const ShaderOptions& options) -> bool;

/**
 * @brief Transpiles a preprocessed HLSL preset shader into GLSL.
 *
 * Inserts the given sampler declarations and the texsize block (TexSizeBlock()), then runs the preset shader
 * through the HLSL preprocessor, parser and GLSL generator. Does not require an OpenGL
 * context, GL function loader or texture manager.
 *
 * @param preprocessedProgram The shader code as returned by PreprocessPresetShader().
 * @param samplerDeclarations HLSL "uniform sampler2D/3D sampler_..." declarations to insert.
 * @param texSizeDeclarations HLSL "uniform float4 texsize_..." declarations: the members of the texsize block.
 * @param generatorVersion The target GLSL version.
 * @param glslOut Receives the transpiled GLSL fragment shader code on success.
 * @param errorOut Receives a human-readable error message on failure.
 * @return true if transpiling succeeded, false otherwise.
 */
auto TranspileToGlsl(const std::string& preprocessedProgram,
                     const std::set<std::string>& samplerDeclarations,
                     const std::set<std::string>& texSizeDeclarations,
                     M4::GLSLGenerator::Version generatorVersion,
                     std::string& glslOut,
                     std::string& errorOut) -> bool;

#ifdef PROJECTM_WGSL_EMIT
/**
 * @brief A preset shader transpiled to WGSL, with the bindings and uniform layout the
 *        generator assigned (docs/adr/0002-wgsl-shader-path.md).
 */
struct WgslShader {
    std::string code;                         //!< The WGSL module, entry point reflection.entryPoint.
    M4::WGSLGenerator::Reflection reflection; //!< Bind groups, uniform block layouts, stage inputs/outputs.
};

/**
 * @brief Transpiles a preprocessed HLSL preset shader into WGSL.
 *
 * Takes the same inputs as TranspileToGlsl() and runs the same preprocessing and parse, so
 * a shader means the same thing on both paths; only the generator differs. Requires
 * ENABLE_WGSL_EMIT (off in the Emscripten build).
 *
 * @param preprocessedProgram The shader code as returned by PreprocessPresetShader().
 * @param samplerDeclarations HLSL "uniform sampler2D/3D sampler_..." declarations to insert.
 * @param texSizeDeclarations HLSL "uniform float4 texsize_..." declarations: the members of the texsize block.
 * @param wgslOut Receives the WGSL module and its reflection on success.
 * @param errorOut Receives a human-readable error message on failure.
 * @return true if transpiling succeeded, false otherwise.
 */
auto TranspileToWgsl(const std::string& preprocessedProgram,
                     const std::set<std::string>& samplerDeclarations,
                     const std::set<std::string>& texSizeDeclarations,
                     WgslShader& wgslOut,
                     std::string& errorOut) -> bool;
#endif

} // namespace ShaderTranspiler
} // namespace MilkdropPreset
} // namespace libprojectM
