#pragma once

#include <Audio/FrameAudioData.hpp>

#include <Renderer/Device/DeviceTypes.hpp>
#include <Renderer/RenderContext.hpp>
#include <Renderer/Texture.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace libprojectM {

/**
 * @brief A preset's feedback loop: its precision and what its images take.
 */
struct PresetFeedbackStats {
    int bits{0};       //!< Bits per channel, 8 or 16; 0 for a preset without render targets.
    uint64_t bytes{0}; //!< Every image whose format follows it (Renderer::FeedbackFormat).
};

/**
 * @brief What a preset's [pm_ext] blocks use at the moment.
 */
struct PresetExtensionStats {
    int feedbackBuffers{0};    //!< Extra feedback buffers allocated.
    uint64_t feedbackBytes{0}; //!< Their memory.
    int raymarchWidth{0};      //!< What the raymarch pass renders at, 0 without one.
    int raymarchHeight{0};
    int raymarchSteps{0};  //!< The step count its shader is compiled with.
    int particles{0};      //!< Particles simulated.
    int particlesOnGpu{0}; //!< Those whose equations run on the GPU.
    int meshTriangles{0};  //!< Triangles of the mesh layers.
};

class Preset
{
public:
    virtual ~Preset() = default;

    /**
     * @brief Initializes additional preset resources.
     * @param renderContext A render context with the initial data.
     */
    virtual void Initialize(const Renderer::RenderContext& renderContext) = 0;

    /**
     * @brief Renders the preset into the current framebuffer.
     * @param audioData Audio data to be used by the preset.
     * @param renderContext The current render context data.
     */
    virtual void RenderFrame(const libprojectM::Audio::FrameAudioData& audioData,
                             const Renderer::RenderContext& renderContext) = 0;

    /**
     * @brief Returns a pointer to the current rendering output texture.
     * This pointer (the actual texture) may change from frame to frame, so this pointer should not be stored for use
     * across multiple frames. Instead, a new pointer should be requested whenever needed.
     * @return A pointer to the current output texture of the preset.
     */
    virtual auto OutputTexture() const -> std::shared_ptr<Renderer::Texture> = 0;

    /**
     * @brief Draws an initial image into the preset, e.g. the last frame of a previous preset.
     * It's not guaranteed a preset supports using a previously rendered image. If not
     * supported, this call is simply a no-op.
     * @param image The texture to be copied as the initial preset image.
     * @param renderContext The current render context data.
     */
    virtual void DrawInitialImage(const std::shared_ptr<Renderer::Texture>& image,
                                  const Renderer::RenderContext& renderContext) = 0;

    /**
     * @brief The render pass that draws into the preset's internal framebuffer, or nothing if the
     *        framebuffer isn't initialized yet, e.g. before drawing the first frame.
     * This framebuffer contains the image passed on to the next frame, onto which warp effects etc.
     * are then applied.
     *
     * Can be used to draw anything on top of the preset's image, "burning in" additional shapes,
     * images or text. Depending on the preset, it's not guaranteed though that the image actually
     * is used in the next frame, or completely painted over. That said, the effect varies between
     * presets.
     */
    [[nodiscard]] virtual auto FramebufferPass() const -> std::optional<Renderer::Device::RenderPassDesc> = 0;

    /**
     * @brief The render target whose colour attachment 0 is OutputTexture(), for a blit of the
     *        output (ICommandList::Blit()) instead of a fullscreen shader quad.
     *
     * The default, none, is for presets that do not own a dedicated render target: the caller
     * draws OutputTexture() instead.
     */
    [[nodiscard]] virtual auto OutputRenderTarget() const -> std::optional<Renderer::Device::RenderTargetHandle>
    {
        return std::nullopt;
    }

    /**
     * @brief Whether Initialize() left shader programs linking in the background.
     *
     * Only when it was called with RenderContext::deferShaderLink. The preset must not be
     * rendered until FinishShaderCompile() has run.
     */
    virtual auto ShaderCompilePending() const -> bool
    {
        return false;
    }

    /**
     * @brief Whether the background shader links have finished. Does not block.
     */
    virtual auto ShaderCompileComplete() const -> bool
    {
        return true;
    }

    /**
     * @brief Checks the deferred shader programs and applies the same fallbacks Initialize()
     *        applies to shaders that fail to compile. Blocks if they are not complete yet.
     */
    virtual void FinishShaderCompile()
    {
    }

    /**
     * @brief The precision of the preset's feedback loop and the memory of its images
     *        (projectm_get_feedback_stats()).
     */
    [[nodiscard]] virtual auto FeedbackStats() const -> PresetFeedbackStats
    {
        return {};
    }

    /**
     * @brief What the preset's [pm_ext] blocks use now (projectm_get_extension_stats()).
     */
    [[nodiscard]] virtual auto ExtensionStats() const -> PresetExtensionStats
    {
        return {};
    }

    inline void SetFilename(const std::string& filename)
    {
        m_filename = filename;
    }

    inline auto Filename() const -> const std::string&
    {
        return m_filename;
    }

private:
    std::string m_filename;
};

} // namespace libprojectM
