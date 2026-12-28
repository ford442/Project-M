/**
 * @file PresetState.hpp
 *
 * Declares a class that hold the variable states for a single preset.
 */
#pragma once

#include "Constants.hpp"

#include "BlurTexture.hpp"
#include "FeedbackBuffers.hpp"
#include "PerPixelGlslLowering.hpp"
#include "PresetExtensions.hpp"

#include <Audio/FrameAudioData.hpp>

#include <Renderer/Framebuffer.hpp>
#include <Renderer/RenderContext.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/TextureSamplerDescriptor.hpp>

#include <projectm-eval.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

class PresetFileParser;

using BlendableFloat = float; //!< Currently a placeholder to mark blendable values.

/**
 * @brief Hold the current preset state and initial values.
 *
 * This is the base state class which is filled on preset load and updated between frames
 * to reflect the current state of rendering.
 */
class PresetState
{
public:
    PresetState();

    ~PresetState();

    /**
     * @brief Loads the initial values and code from the preset file.
     * @param parsedFile The file parser with the preset data.
     */
    void Initialize(PresetFileParser& parsedFile);

    /**
     * @brief Reads the preset and shader language versions the way Initialize() does.
     *
     * Static so background preset preparation can decide which shaders a preset uses without
     * constructing a PresetState (which creates GL objects).
     * @param parsedFile The file parser with the preset data.
     * @param presetVersion In: the default preset version. Out: MILKDROP_PRESET_VERSION.
     * @param warpShaderVersion In: the default. Out: the warp shader version, 0 if none.
     * @param compositeShaderVersion In: the default. Out: the composite shader version, 0 if none.
     */
    static void ReadShaderVersions(PresetFileParser& parsedFile, int& presetVersion,
                                   int& warpShaderVersion, int& compositeShaderVersion);

    /**
     * @brief Reads a stage's extra shader passes (#229, docs/MILK_SHADER_PASSES.md).
     *
     * <tt>STAGE_nPasses=N</tt> declares N - 1 passes before the stage's own shader, whose code
     * is in the <tt>STAGE_pass1_</tt> .. <tt>STAGE_pass(N-1)_</tt> blocks. Without the key
     * (or with N == 1) any pass blocks are ignored, so files that only Milkdrop reads are
     * unaffected. Static so background preparation can refuse a preset before GL objects exist.
     *
     * @param parsedFile The file parser with the preset data.
     * @param stage "warp" or "comp".
     * @param stageHasShader Whether the stage has a shader of its own, which the passes feed.
     * @return The code of each extra pass, in order; empty if the preset declares none.
     * @throws MilkdropPresetLoadException if N is outside 1..MaxShaderPasses, a declared pass has
     *         no code, or the stage has no shader.
     */
    static auto ReadShaderPasses(PresetFileParser& parsedFile, const std::string& stage, bool stageHasShader) -> std::vector<std::string>;

    static constexpr int MaxShaderPasses{3}; //!< Most passes per stage, the stage's own shader included.

    static constexpr int DefaultPresetVersion{100}; //!< Preset version if the file does not specify one.
    static constexpr int DefaultShaderVersion{2};   //!< Shader version if the file does not specify one.

    /**
     * @brief Loads or compiles the generic shaders.
     * Call after setting renderContext.
     */
    void LoadShaders();

    BlendableFloat gammaAdj{2.0f};
    BlendableFloat videoEchoZoom{2.0f};
    BlendableFloat videoEchoAlpha{0.0f};
    BlendableFloat videoEchoAlphaOld{0.0f};
    int videoEchoOrientation{0};
    int videoEchoOrientationOld{0};

    BlendableFloat decay{0.98f};

    int waveMode{0};
    int oldWaveMode{-1};
    bool additiveWaves{false};
    BlendableFloat waveAlpha{0.8f};
    BlendableFloat waveScale{1.0f};
    BlendableFloat waveSmoothing{0.75f};
    bool waveDots{false};
    bool waveThick{false};
    BlendableFloat waveParam{0.0f};
    bool modWaveAlphaByvolume{false};
    BlendableFloat modWaveAlphaStart{0.75f};
    BlendableFloat modWaveAlphaEnd{0.95f};
    float warpAnimSpeed{1.0f};
    BlendableFloat warpScale{1.0f};
    BlendableFloat zoomExponent{1.0f};
    BlendableFloat shader{0.0f};
    bool maximizeWaveColor{true};
    bool texWrap{true};
    bool darkenCenter{false};
    bool redBlueStereo{false};
    bool brighten{false};
    bool darken{false};
    bool solarize{false};
    bool invert{false};

    BlendableFloat zoom{1.0f};
    BlendableFloat rot{0.0f};
    BlendableFloat rotCX{0.5f};
    BlendableFloat rotCY{0.5f};
    BlendableFloat xPush{0.0f};
    BlendableFloat yPush{0.0f};
    BlendableFloat warpAmount{1.0f};
    BlendableFloat stretchX{1.0f};
    BlendableFloat stretchY{1.0f};
    BlendableFloat waveR{1.0f};
    BlendableFloat waveG{1.0f};
    BlendableFloat waveB{1.0f};
    BlendableFloat waveX{0.5f};
    BlendableFloat waveY{0.5f};
    BlendableFloat outerBorderSize{0.01f};
    BlendableFloat outerBorderR{0.0f};
    BlendableFloat outerBorderG{0.0f};
    BlendableFloat outerBorderB{0.0f};
    BlendableFloat outerBorderA{0.0f};
    BlendableFloat innerBorderSize{0.01f};
    BlendableFloat innerBorderR{0.25f};
    BlendableFloat innerBorderG{0.25f};
    BlendableFloat innerBorderB{0.25f};
    BlendableFloat innerBorderA{0.0f};
    BlendableFloat mvX{12.0f};
    BlendableFloat mvY{9.0f};
    BlendableFloat mvDX{0.0f};
    BlendableFloat mvDY{0.0f};
    BlendableFloat mvL{0.9f};
    BlendableFloat mvR{1.0f};
    BlendableFloat mvG{1.0f};
    BlendableFloat mvB{1.0f};
    BlendableFloat mvA{0.0f};
    BlendableFloat blur1Min{0.0f};
    BlendableFloat blur2Min{0.0f};
    BlendableFloat blur3Min{0.0f};
    BlendableFloat blur1Max{1.0f};
    BlendableFloat blur2Max{1.0f};
    BlendableFloat blur3Max{1.0f};
    BlendableFloat blur1EdgeDarken{0.25f};

    int presetVersion{DefaultPresetVersion};          //!< Value of MILKDROP_PRESET_VERSION in preset files.
    int warpShaderVersion{DefaultShaderVersion};      //!< PSVERSION or PSVERSION_WARP.
    int compositeShaderVersion{DefaultShaderVersion}; //!< PSVERSION or PSVERSION_COMP.

    std::array<float, 4> hueRandomOffsets; //!< Per-preset constant offsets for the hue animation

    projectm_eval_mem_buffer globalMemory{nullptr};  //!< gmegabuf data. Using per-frame buffers in projectM to reduce interference.
    double globalRegisters[100]{};                   //!< Global reg00-reg99 variables.
    std::array<double, QVarCount> frameQVariables{}; //!< Q variables after per-frame code evaluation.

    libprojectM::Audio::FrameAudioData audioData; //!< Holds audio/spectrum data and values for beat detection.
    Renderer::RenderContext renderContext;        //!< Current renderer state data like viewport size and generic shaders.

    std::string perFrameInitCode; //!< Preset init code, run once on load.
    std::string perFrameCode;     //!< Preset per-frame code, run once at the start of each frame.
    std::string perPixelCode;     //!< Preset per-pixel/per-vertex code, run once per warp mesh vertex.

    std::array<std::string, CustomWaveformCount> customWaveInitCode;     //!< Custom wave init code, run once on load.
    std::array<std::string, CustomWaveformCount> customWavePerFrameCode; //!< Custom wave per-frame code, run once after the per-frame code.
    std::array<std::string, CustomWaveformCount> customWavePerPointCode; //!< Custom wave per-point code, run once per waveform vertex.

    std::array<std::string, CustomShapeCount> customShapeInitCode;     //!< Custom shape init code, run once on load.
    std::array<std::string, CustomShapeCount> customShapePerFrameCode; //!< Custom shape per-frame code, run once per shape instance.

    std::string warpShader;      //!< Warp shader code.
    std::string compositeShader; //!< Composite shader code.

    bool byteFeedback{false};    //!< "// feedback: 8bit": the preset depends on 8-bit rounding (PresetFileParser::ByteFeedback()).
    PresetExtensions extensions; //!< The [pm_ext] section (#398): audio textures and the blocks read for later phases.

    /**
     * @brief What the extensions change about the preset's shaders.
     */
    [[nodiscard]] auto ShaderOptions() const -> ShaderTranspiler::ShaderOptions
    {
        return extensions.ShaderOptions();
    }

    std::vector<std::string> warpPassShaders;      //!< Extra warp passes before warpShader (warp_nPasses), in order.
    std::vector<std::string> compositePassShaders; //!< Extra composite passes before compositeShader (comp_nPasses), in order.

    //! This frame's targets for the extra passes (transients of the frame graph, which the warp
    //! and composite passes share), set by MilkdropPreset::RenderFrame(). Null: the chain's own.
    std::array<Renderer::Framebuffer*, 2> warpPassTargets{};
    std::array<Renderer::Framebuffer*, 2> compositePassTargets{};

    //! Per-pixel equations compiled to GLSL, injected into the warp vertex shader.
    //! Empty when the preset stays on the CPU evaluation path. See PerPixelGlslLowering.
    std::string perPixelGpuGlsl;
    //! Why the GPU per-pixel path was not used. Reported by the HUD and the logs.
    std::string perPixelGpuReason;
    std::uint32_t perPixelGpuUniforms{}; //!< PerPixelGlslLowering::UniformFlags actually read.
    std::uint32_t perPixelGpuQVectors{}; //!< Bit N set if the emitted code reads q[4N..4N+3].
    //! Statements of the GPU-path program the CPU still runs, in vertex order. Null when every
    //! vertex is independent. Points into the per-pixel context's compiled program.
    std::shared_ptr<const PerPixelGlslLowering::CpuSlice> perPixelGpuCpuSlice;

    //! The CPU evaluation loop may spread the per-pixel program's vertices over threads
    //! (PerPixelGlslLowering::ClassifyEvaluationOrder()). False: one thread, vertex order.
    bool perPixelCpuParallel{false};
    std::string perPixelCpuSerialReason; //!< Why not, when perPixelCpuParallel is false.

    std::weak_ptr<Renderer::Shader> untexturedShader; //!< Shader used to draw untextured primitives, e.g. waveforms.
    std::weak_ptr<Renderer::Shader> texturedShader;   //!< Shader used to draw textured primitives, e.g. textured shapes and the warp mesh.

    std::weak_ptr<Renderer::Texture> mainTexture; //!< A weak reference to the main texture in the preset framebuffer.
    //! What sampler_pm_fb1.. read this frame ([pm_ext] feedback_count); set by MilkdropPreset.
    FeedbackBuffers::Textures feedbackTextures;
    BlurTexture blurTexture; //!< The blur textures used in this preset. Contents depend on the shader code using GetBlurX().

    std::map<int, Renderer::TextureSamplerDescriptor> randomTextureDescriptors; //!< Descriptors for random texture IDs. Should be the same across both warp and comp shaders.

    static const glm::mat4 orthogonalProjection;        //!< Projection matrix that transforms DirectX screen-space coordinates into the OpenGL coordinate frame.
    static const glm::mat4 orthogonalProjectionFlipped; //!< Projection matrix that transforms DirectX screen-space coordinates into the OpenGL coordinate frame.
};

} // namespace MilkdropPreset
} // namespace libprojectM
