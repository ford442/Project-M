#pragma once

#include "Renderer/Framebuffer.hpp"
#include "Renderer/Mesh.hpp"
#include "Renderer/Shader.hpp"
#include "Renderer/TextureSamplerDescriptor.hpp"
#include "Renderer/UniformBlocks.hpp"

#include <Preset.hpp>

#include <glm/glm.hpp>

#include <random>

namespace libprojectM {
namespace Renderer {

/**
 * @brief Easing curve types for transition progress.
 */
enum class EasingType : int
{
    Linear = 0, //!< No easing — raw linear progress.
    Smoothstep, //!< Smoothstep (3t² - 2t³) — recommended default.
    EaseIn,     //!< Quadratic ease-in.
    EaseOut,    //!< Quadratic ease-out.
    Count       //!< Number of easing types (not a valid selection).
};

/**
 * @brief Blending modes for preset transitions.
 */
enum class TransitionBlendMode : int
{
    Alpha = 0,      //!< Default mix (current behavior).
    Additive,       //!< Old + New * progress.
    Multiplicative, //!< Old * (1-progress) + (Old * New) * progress.
    Screen,         //!< Screen blending.
    Masked,         //!< A mask (the host's pm_wipe_mask texture, or procedural noise) turns the blend factor into a dissolve threshold.
    Count           //!< Number of blend modes (not a valid selection).
};

/**
 * @brief Implements the shader and rendering logic to blend two presets into each other.
 */
class PresetTransition
{
public:
    /**
     * @brief Texture the Masked blend mode uses as its mask, if one exists.
     *
     * A grayscale image (luma is used): black regions reveal the new preset first, white
     * ones last. Found like any texture: a live texture of this name, the texture load
     * callback, or a file such as textures/pm_wipe_mask.png. Without one, Masked dissolves
     * along procedural noise.
     */
    static constexpr const char* MaskTextureName = "pm_wipe_mask";

    PresetTransition() = delete;

    /**
     * Constructor.
     * @param transitionShader The transition shader program.
     * @param durationSeconds Transition duration in seconds.
     * @param transitionStartTime The time in seconds since start of projectM.
     */
    explicit PresetTransition(const std::shared_ptr<Shader>& transitionShader,
                              double durationSeconds,
                              double transitionStartTime);

    /**
     * @brief Returns true if the transition is done.
     * @param currentFrameTime The time in seconds since start of the current frame.
     * @return false if the transition is still in progress, true if it's done.
     */
    auto IsDone(double currentFrameTime) const -> bool;

    /**
     * @brief Returns the current linear blending progress according to the given frame time.
     * @param currentFrameTime The time in seconds since start of the current frame.
     * @return The linear blending progress from 0.0 to 1.0.
     */
    auto Progress(double currentFrameTime) const -> double;

    /**
     * @brief Updates the transition variables and renders the shader quad to the current FBO.
     * @param oldPreset A reference to the old (fading out) preset.
     * @param newPreset A reference to the new (fading in) preset.
     * @param context The rendering context used to render the presets.
     * @param audioData Current audio data and beat detection values.
     * @param currentFrameTime The time in seconds since start of the current frame.
     */
    void Draw(const Preset& oldPreset,
              const Preset& newPreset,
              const RenderContext& context,
              const Audio::FrameAudioData& audioData,
              double currentFrameTime);

    /**
     * @brief Sets the number of render passes for this transition.
     *
     * 1 = single-pass (default). 2 = multi-pass (pass 0 renders to an
     * intermediate FBO, pass 1 samples from it via iLastPassTex).
     */
    void SetPassCount(int passCount);

    /**
     * @brief Returns the current pass count.
     */
    auto PassCount() const -> int;

    /**
     * @brief Begins a render pass.
     *
     * Binds the appropriate framebuffer and sets the viewport. The pass's iPass goes in the
     * _pm_transition block Draw() writes before the pass draws. Must be paired with EndPass().
     *
     * @param passNumber The pass index (0 = first pass, 1 = second pass).
     * @param viewportWidth The viewport width in pixels.
     * @param viewportHeight The viewport height in pixels.
     */
    void BeginPass(int passNumber, int viewportWidth, int viewportHeight);

    /**
     * @brief Ends the current render pass.
     *
     * Resets internal pass state. For multi-pass transitions, pass 0
     * will restore the original draw framebuffer so pass 1 can safely
     * sample the intermediate texture.
     */
    void EndPass();

    /**
     * @brief Returns the current pass index, or -1 if no pass is active.
     */
    auto GetCurrentPass() const -> int;

    /**
     * @brief Returns the output texture of a completed pass.
     *
     * Only valid for pass 0 of a multi-pass transition after EndPass().
     *
     * @param passNumber The pass index to query.
     * @return The pass output texture, or nullptr if unavailable.
     */
    auto GetPassTexture(int passNumber) const -> std::shared_ptr<class Texture>;

    /**
     * @brief Sets the blending mode used by this transition.
     */
    void SetBlendMode(TransitionBlendMode mode);

    /**
     * @brief Returns the current blending mode.
     */
    auto GetBlendMode() const -> TransitionBlendMode;

    /**
     * @brief Sets the easing curve applied to linear progress in the shader.
     */
    void SetEasingType(EasingType easingType);

    /**
     * @brief Returns the easing curve selected for this transition.
     */
    auto GetEasingType() const -> EasingType;

    /**
    * @brief Enables or disables transparency mode for the final transition output.
    */
    void SetTransparencyMode(bool enabled);

    /**
     * @brief Returns whether transparency mode is enabled.
     */
    auto TransparencyMode() const -> bool;

    /**
     * @brief Sets the RGB threshold below which pixels become transparent.
     */
    void SetTransparencyThreshold(float threshold);

    /**
     * @brief Returns the current transparency threshold.
     */
    auto TransparencyThreshold() const -> float;

private:
    UniformBlockWriter m_uniforms; //!< Writes this object's uniform blocks (UniformBlocks.hpp).
    std::vector<std::string> m_noiseTextureNames{"noise_lq",
                                                 "pw_noise_lq",
                                                 "noise_mq",
                                                 "pw_noise_mq",
                                                 "noise_hq",
                                                 "pw_noise_hq",
                                                 "noisevol_lq",
                                                 "pw_noisevol_lq",
                                                 "noisevol_hq",
                                                 "pw_noisevol_hq"}; //!< Names of noise textures to retrieve from TextureManager.
    std::vector<TextureSamplerDescriptor> m_noiseDescriptors; //!< One per noise texture, resolved on the first Draw().

    Mesh m_mesh;                                                                                      //!< The mesh used to draw the transition effect.
    std::shared_ptr<Shader> m_transitionShader;                                                       //!< The compiled shader used for this transition.
    std::shared_ptr<Sampler> m_presetSampler{std::make_shared<Sampler>(Device::WrapMode::ClampToEdge, Device::FilterMode::Linear)}; //!< Sampler for preset textures. Uses bilinear interpolation and no repeat.

    double m_durationSeconds{3.0};  //!< Transition duration in seconds.
    double m_transitionStartTime{}; //!< Start time of this transition. Duration is measured from this point.
    double m_lastFrameTime{};       //!< Time when the previous frame was rendered.

    EasingType m_easingType{EasingType::Smoothstep}; //!< Easing curve applied to linear progress in GLSL.

    int m_passCount{1};    //!< Number of render passes (1 = single-pass, 2 = multi-pass).
    int m_currentPass{-1}; //!< Currently active pass index (-1 = none).

    TransitionBlendMode m_blendMode{TransitionBlendMode::Alpha}; //!< Blending mode for this transition.

    bool m_transparencyMode{false};       //!< If true, near-black final-output pixels are written with alpha = 0.
    float m_transparencyThreshold{0.01f}; //!< RGB max-component threshold for transparency mode.

    bool m_maskLookedUp{false};             //!< True once MaskTextureName was looked up for this transition.
    std::shared_ptr<Texture> m_maskTexture; //!< The host's wipe mask, if Masked mode found one.

    std::shared_ptr<Framebuffer> m_passFramebuffer; //!< Intermediate FBO for multi-pass transitions (pass 0 output).
    Device::RenderTargetHandle m_originalDrawFbo;   //!< Original draw framebuffer saved before pass 0 binds the intermediate FBO.
    std::optional<Device::RenderPassDesc> m_resumePass; //!< The caller's output pass, which pass 0 interrupts.

    glm::ivec4 m_staticRandomValues{}; //!< Four random integers, remaining static during the whole transition.

};

} // namespace Renderer
} // namespace libprojectM
