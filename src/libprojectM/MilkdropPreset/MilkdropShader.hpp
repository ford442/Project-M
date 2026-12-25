/**
 * @file MilkdropShader.hpp
 * @brief Holds a warp or composite shader of Milkdrop presets.
 *
 * This class wraps the conversion from HLSL shader code to GLSL and also manages the
 * drawing.
 */
#pragma once

#include "BlurTexture.hpp"
#include "ShaderTranspiler.hpp"

#include <Renderer/Shader.hpp>
#include <Renderer/TextureManager.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace libprojectM {

struct PresetPrepareContext;

namespace MilkdropPreset {

class PerFrameContext;
class PresetState;

/**
 * @brief What LoadCode() derives from a preset shader's code, before any texture or GL object is involved.
 *
 * Computing this is pure CPU work, so background preset preparation can do it off the render thread
 * and hand the result to MilkdropShader::LoadPrepared().
 */
struct MilkdropShaderSource {
    std::string fragmentShaderCode;                                            //!< The original preset fragment shader code.
    std::string preprocessedCode;                                              //!< The preprocessed preset shader code.
    std::set<std::string> samplerNames;                                        //!< All sampler names referenced in the shader code.
    BlurTexture::BlurLevel maxBlurLevelRequired{BlurTexture::BlurLevel::None}; //!< Max blur level of main texture required by this shader.
};

/**
 * @brief A preset shader prepared off the render thread.
 *
 * Besides the analysed source, it carries a speculative HLSL-to-GLSL transpile made with the sampler and
 * texsize declarations the render thread is predicted to generate. MilkdropShader::TranspileHLSLShader()
 * uses that GLSL only if the declarations it actually builds are identical, which makes the result
 * byte-identical to transpiling on the render thread; on any mismatch it transpiles there as before.
 */
struct PreparedMilkdropShader {
    MilkdropShaderSource source;               //!< The analysed shader source.
    bool transpiled{false};                    //!< True if a speculative transpile ran with the declarations below.
    std::set<std::string> samplerDeclarations; //!< Predicted sampler declarations the transpile used.
    std::set<std::string> texSizeDeclarations; //!< Predicted texsize declarations the transpile used.
    bool transpileSucceeded{false};            //!< Result of the speculative transpile.
    std::string glsl;                          //!< Transpiled GLSL, if the transpile succeeded.
    std::string transpileError;                //!< Transpiler error message, if it failed.
#ifdef PROJECTM_WEBGPU
    std::vector<std::string> texSizeMembers; //!< Set when PresetPrepareContext::wgsl asked for WGSL, which `glsl` then holds.
#endif

    std::optional<std::string> transpileCacheKey; //!< PresetPrepareContext::transpileCacheKey; nullopt: read the key at compile time.
    std::optional<std::string> cachedGlsl;        //!< The cached GLSL for this shader when the load began, if any.
    bool audioTextures{false};                    //!< The preset has [pm_ext] audio_tex=1: pm_fft & co. are the engine's audio textures.
    int feedbackCount{1};                         //!< [pm_ext] feedback_count: pm_fb1 & co. are the engine's feedback buffers.
};

/**
 * @brief Prediction of the descriptor TextureManager::GetRandomTexture() returns for a random texture slot.
 */
struct PredictedRandomTexture {
    bool resolved{false};    //!< False if no texture file matches: the descriptor will be empty.
    bool predictable{true};  //!< False if the declaration depends on which file the random pick lands on.
    std::string samplerName; //!< Sampler name of the descriptor.
};

using PredictedRandomTextures = std::map<int, PredictedRandomTexture>; //!< Predictions by random slot, shared by warp and composite.

/**
 * @brief The preset shaders' per-frame inputs: the std140 layout of <tt>cbuffer _milkdrop_frame</tt>
 *        in PresetShaderHeaderGlsl330.inc, member for member.
 *
 * Every member is a vec4 or a mat3x4 (HLSL float4x3: three vec4 columns), so std140 adds no
 * padding and the struct is the block byte for byte.
 */
struct MilkdropFrameUniforms {
    using Vec4 = std::array<float, 4>;
    using Mat3x4 = std::array<float, 12>; //!< Three columns of four floats.

    static constexpr const char* BlockName = "_milkdrop_frame";
    static constexpr int Slot = Renderer::UniformSlot::Frame; //!< The uniform buffer slot the block reads from.

    Vec4 randFrame{};             //!< rand_frame
    Vec4 randPreset{};            //!< rand_preset
    std::array<Vec4, 18> c{};     //!< _c0 .. _c17
    std::array<Vec4, 8> q{};      //!< _qa .. _qh (q1 .. q32)
    std::array<Mat3x4, 24> rot{}; //!< rot_s1..4, rot_d1..4, rot_f1..4, rot_vf1..4, rot_uf1..4, rot_rand1..4
};
static_assert(sizeof(MilkdropFrameUniforms) == (2 + 18 + 8) * 16 + 24 * 48, "MilkdropFrameUniforms must match the std140 block");

/**
 * @brief Holds a warp or composite shader of Milkdrop presets.
 * Also does the required shader translation from HLSL to GLSL using hlslparser.
 */
class MilkdropShader
{
public:
    using ShaderType = ShaderTranspiler::ShaderType; //!< Type of preset shader, either warp or composite.

    /**
     * constructor.
     * @param type The preset shader type.
     */
    explicit MilkdropShader(ShaderType type);

    ~MilkdropShader();

    MilkdropShader(const MilkdropShader&) = delete;
    MilkdropShader(MilkdropShader&&) = delete;
    auto operator=(const MilkdropShader&) -> MilkdropShader& = delete;
    auto operator=(MilkdropShader&&) -> MilkdropShader& = delete;

    /**
     * @brief Translates and compiles the shader code.
     * @param presetShaderCode The preset shader code.
     * @param options What the preset's extensions add to the shader.
     */
    void LoadCode(const std::string& presetShaderCode, const ShaderTranspiler::ShaderOptions& options = {});

    /**
     * @brief Loads already analysed shader code, as returned by AnalyzeCode().
     * @param source The analysed shader source.
     */
    void LoadSource(MilkdropShaderSource source);

    /**
     * @brief Loads a shader prepared off the render thread, including its speculative GLSL.
     * @param prepared The prepared shader.
     */
    void LoadPrepared(PreparedMilkdropShader prepared);

    /**
     * @brief Analyses preset shader code: referenced samplers, required blur level and preprocessing.
     *
     * Pure CPU work with no dependency on textures or GL; safe to call from any thread.
     * @throws Renderer::ShaderException if preprocessing fails.
     * @param type The shader type.
     * @param presetShaderCode The preset shader code.
     * @param options What the preset's extensions add to the shader.
     * @return The analysed source.
     */
    static auto AnalyzeCode(ShaderType type, const std::string& presetShaderCode, const ShaderTranspiler::ShaderOptions& options = {}) -> MilkdropShaderSource;

    /**
     * @brief Speculatively transpiles a prepared shader to GLSL. Safe to call from any thread.
     *
     * Predicts the sampler and texsize declarations LoadTexturesAndCompile() will generate on the render
     * thread, from the texture snapshot in @a context instead of a TextureManager, and transpiles with them.
     * Leaves @a shader untranspiled if the prediction is not reliable or the context says the transpile
     * cache already holds GLSL for this shader type.
     * @param type The shader type.
     * @param shader The prepared shader. Its source must be filled.
     * @param randomTextures Random texture predictions, shared between the warp and composite shader in
     *                       that order, as PresetState::randomTextureDescriptors is on the render thread.
     * @param context Snapshot of the render thread's texture state.
     */
    static void PrepareTranspile(ShaderType type, PreparedMilkdropShader& shader,
                                 PredictedRandomTextures& randomTextures, const PresetPrepareContext& context);

    /**
     * @brief Loads the required texture references into the shader.
     * Binds the underlying shader program.
     * @param presetState The preset state to pull the values and textures from.
     */
    void LoadTexturesAndCompile(PresetState& presetState);

    /**
     * @brief Whether LoadTexturesAndCompile() left the program linking in the background
     *        (RenderContext::deferShaderLink).
     */
    auto IsCompilePending() const -> bool;

    /**
     * @brief Whether a background link has finished. Does not block.
     */
    auto IsCompileComplete() const -> bool;

    /**
     * @brief Finishes a background link, as LoadTexturesAndCompile() would have without deferral.
     *
     * If the program was cached GLSL that turns out not to compile, the shader is transpiled
     * again and compiled synchronously, as on the non-deferred path.
     * @throws Renderer::ShaderException if the shader does not compile or link.
     * @param presetState The preset state.
     */
    void FinishCompile(PresetState& presetState);

    /**
     * @brief Loads all required shader variables into the uniforms, and sets the bind group of
     *        this shader's textures and frame block. Binds the underlying shader program.
     * @param presetState The preset state to pull the values from.
     * @param perFrameContext The per-frame context with dynamically calculated values.
     * @param unit0 What texture unit 0 holds instead of the shader's own first texture: the warp
     *              mesh draws the main texture there with its per-pixel sampler (PerPixelMesh).
     */
    void LoadVariables(const PresetState& presetState, const PerFrameContext& perFrameContext,
                       const std::optional<Renderer::Device::TextureBinding>& unit0 = std::nullopt);

    /**
     * @brief The unit each of the shader's samplers reads (its program's layout): the main
     *        texture's samplers, sampler_lastpass, sampler_blur1 to the shader's blur level, the
     *        feedback buffers, then the preset's own textures, one unit each, in that order.
     */
    [[nodiscard]] auto TextureLayout() const -> Renderer::Device::BindGroupLayoutDesc;

    /**
     * @brief Number of shaders compiled from a prepared shader's speculative GLSL (diagnostics/tests).
     */
    static auto PreparedGlslUseCount() -> uint64_t;

    /**
     * @brief Number of prepared shaders whose predicted declarations did not match (diagnostics/tests).
     */
    static auto PreparedGlslMismatchCount() -> uint64_t;

    /**
     * @brief Number of HLSL-to-GLSL transpiles TranspileHLSLShader() ran itself, on the render thread (diagnostics/tests).
     */
    static auto RenderThreadTranspileCount() -> uint64_t;

    /**
     * @brief Returns the contained shader.
     * @return The shader program wrapper.
     */
    auto Shader() -> Renderer::Shader&;

    /**
     * @brief Makes this shader one of a preset's extra passes (#229, see ShaderPassChain).
     *
     * An extra pass renders Y-flipped, so its output has the orientation sampler_main has and
     * the next pass can sample it with the same uv. It is not looked up in or stored to the
     * transpiled-GLSL cache, which holds one shader per preset and type. Call before
     * LoadTexturesAndCompile().
     */
    void SetExtraPass();

    /**
     * @brief The warp mesh's vertex_transformation for this shader (WarpUniforms): flipped for
     *        an extra pass. The composite vertex shader has none.
     */
    [[nodiscard]] auto VertexTransformation() const -> const glm::mat4&;

    /**
     * @brief Whether the shader samples <tt>sampler_lastpass</tt> (any prefix), i.e. uses the
     *        output of extra passes before it. Valid once code is loaded.
     */
    auto ReferencesLastPass() const -> bool;

    /**
     * @brief Sets the pass number the shader sees as <tt>iPass</tt> (0 for the first pass).
     */
    void SetPassIndex(int passIndex);

    /**
     * @brief Sets the image <tt>sampler_lastpass</tt> shows: the previous pass's output, or
     *        nullptr for the first pass, which sees the main texture there.
     */
    void SetLastPassTexture(std::shared_ptr<Renderer::Texture> texture);

private:
    Renderer::UniformBlockWriter m_uniforms; //!< Writes this object's uniform blocks (UniformBlocks.hpp).
    /**
     * @brief Prepares the shader code to be translated into GLSL.
     * @param type The shader type.
     * @param program The program code to work on.
     * @param options What the preset's extensions add to the shader.
     */
    static void PreprocessPresetShader(ShaderType type, std::string& program, const ShaderTranspiler::ShaderOptions& options);

    /**
     * @brief Searches for sampler references in the program and stores them in source.samplerNames.
     * @param program The program code to work on.
     * @param source The source to store the sampler names and required blur level in.
     */
    static void GetReferencedSamplers(const std::string& program, MilkdropShaderSource& source);

    /**
     * @brief Translates the HLSL shader into GLSL.
     * @param presetState The preset state to pull the blur textures from.
     * @param program The shader to transpile.
     * @param deferLink Start the program link without waiting for it (see FinishCompile()).
     * @param useTranspileCache Try the transpiled-GLSL cache first.
     */
    void TranspileHLSLShader(const PresetState& presetState, std::string& program, bool deferLink, bool useTranspileCache);

    /**
     * @brief Updates the requested blur level if higher than before.
     * Also adds the required samplers.
     * @param requestedLevel The requested blur level.
     * @param source The source to update.
     */
    static void UpdateMaxBlurLevel(BlurTexture::BlurLevel requestedLevel, MilkdropShaderSource& source);

    ShaderType m_type{ShaderType::WarpShader}; //!< Type of this shader.
    MilkdropShaderSource m_source;             //!< The analysed shader code.

    std::unique_ptr<PreparedMilkdropShader> m_prepared; //!< Speculative transpile from background preparation, until compiled.
    bool m_deferredLinkUsesCachedGlsl{false};           //!< The pending link is of cached GLSL, which may be stale.

    bool m_extraPass{false};                              //!< One of a preset's extra passes (SetExtraPass()).
    int m_passIndex{0};                                   //!< iPass.
    std::shared_ptr<Renderer::Texture> m_lastPassTexture; //!< What sampler_lastpass shows; nullptr: the main texture.

    std::vector<Renderer::TextureSamplerDescriptor> m_mainTextureDescriptors;    //!< Descriptors for all main texture references.
    std::vector<Renderer::TextureSamplerDescriptor> m_lastPassDescriptors;       //!< Descriptors for all sampler_lastpass references.
    std::vector<Renderer::TextureSamplerDescriptor> m_textureSamplerDescriptors; //!< Descriptors of all referenced samplers in the shader code.

    /**
     * @brief A sampler_pm_fbN reference, whose texture PresetState::feedbackTextures holds.
     */
    struct FeedbackDescriptor {
        int buffer{1}; //!< N.
        Renderer::TextureSamplerDescriptor descriptor;
    };
    std::vector<FeedbackDescriptor> m_feedbackDescriptors; //!< Descriptors for all feedback buffer references.

    std::array<float, 4> m_randValues{};               //!< Random values which don't change every frame.
    std::array<glm::vec3, 20> m_randTranslation{};     //!< Random translation vectors which don't change every frame.
    std::array<glm::vec3, 20> m_randRotationCenters{}; //!< Random rotation center vectors which don't change every frame.
    std::array<glm::vec3, 20> m_randRotationSpeeds{};  //!< Random rotation speeds which don't change every frame.

    /**
     * @brief A bind group of this shader's textures, samplers, frame block (B1.4) and texsize
     *        block, with what it was made from: the group's textures and their sizes.
     */
    struct CachedBindGroup {
        Renderer::Device::BindGroupDesc desc; //!< Without the texsize block, which the sizes decide.
        std::array<std::array<int, 2>, Renderer::Device::BindGroupDesc::MaxTextures> sizes{};
        Renderer::Device::BindGroupHandle group;
        Renderer::Device::BufferHandle texSizeBuffer; //!< The group's _pm_texsize block, if the shader has one.
        uint64_t lastUse{};
    };

    /**
     * @brief The group for this draw's bindings, created (with its texsize block) on first use.
     */
    auto FindOrCreateBindGroup(const Renderer::Device::BindGroupDesc& desc,
                               const std::array<std::array<int, 2>, Renderer::Device::BindGroupDesc::MaxTextures>& sizes) -> Renderer::Device::BindGroupHandle;
    void DestroyBindGroups();

    //! Groups by the textures they hold: the main texture alternates between two, so a few cover a
    //! preset; a resize replaces them. Never allocates after the first frames.
    static constexpr size_t BindGroupCacheSize = 4;
    std::array<CachedBindGroup, BindGroupCacheSize> m_bindGroups{};
    uint64_t m_bindGroupUses{};
    uint64_t m_bindGroupLinkCount{}; //!< Renderer::Shader::LinkCount() the cached groups belong to.

    //! The members of the program's _pm_texsize block, in block order (ShaderTranspiler::TexSizeBlockMembers()).
    std::vector<std::string> m_texSizeMembers;
    //! Their values, updated from the descriptors each time a group is created. A texture without a
    //! size keeps the value it had (a plain uniform nothing set again); a relink resets them to 0.
    std::vector<glm::vec4> m_texSizeValues;
    Renderer::Device::IRenderDevice* m_device{&Renderer::Device::Current()};

    MilkdropFrameUniforms m_frameUniforms{}; //!< Filled by LoadVariables(), then copied to the ring.
    std::vector<int> m_emptyUnits;           //!< LoadVariables()'s units without a texture; kept to not allocate.

    Renderer::Shader m_shader;
};

} // namespace MilkdropPreset
} // namespace libprojectM
