#pragma once

#include "Renderer/Framebuffer.hpp"
#include "Renderer/Mesh.hpp"
#include "Renderer/ShaderCache.hpp"
#include "Renderer/UniformBlocks.hpp"

#include <cstdint>
#include <functional>
#include <functional>
#include <optional>

namespace libprojectM {
namespace Renderer {

/**
 * @class CopyTexture
 * @brief Copies the given input texture to an output texture or framebuffer.
 *
 * Optionally flips the image horizontally or vertically during the copy operation.
 */
class CopyTexture
{
public:
    CopyTexture();

    ~CopyTexture();

    /**
     * @brief Configures near-black transparency for subsequent Draw() calls.
     */
    void SetTransparencyMode(bool enabled);

    /**
     * @brief Sets the RGB threshold below which pixels become fully transparent.
     */
    void SetTransparencyThreshold(float threshold);

    /**
     * @brief Copies the original texture into the currently bound framebuffer.
     * @param shaderCache The global shader cache instance.
     * @param originalTexture The texture to be copied.
     * @param flipVertical Flip image on the y-axis when copying.
     * @param flipHorizontal Flip image on the x-axis when copying.
     */
    void Draw(ShaderCache& shaderCache,
              const std::shared_ptr<Texture>& originalTexture,
              bool flipVertical = false, bool flipHorizontal = false,
              bool transparencyMode = false, float transparencyThreshold = 0.01f);

    /**
     * @brief How copies into the internal framebuffer are made.
     */
    enum class Path : uint8_t
    {
        Blit,  //!< A framebuffer blit where the source and viewport allow it, else the shader.
        Shader //!< Always the textured quad (PROJECTM_COPY_SHADER_PATH, ?copyPath=shader).
    };

    /**
     * @brief The path the engine's render-path flags ask for.
     */
    [[nodiscard]] static auto DefaultPath() -> Path;

    /**
     * @brief Sets the copy path; a frame graph picks it when it declares the copy.
     */
    void SetPath(Path path)
    {
        m_path = path;
    }

    /**
     * @brief Sets the internal texture's format. Its contents are lost if that changes it.
     *
     * Must match the framebuffer's for the Draw() that swaps attachments with one.
     */
    void SetFormat(Device::TextureFormat format);

    /**
     * @brief Copies the original texture either into the object's internal framebuffer or a given target texture.
     * The original and target textures must not be the same.
     * @param shaderCache The global shader cache instance.
     * @param originalTexture The texture to be copied.
     * @param targetTexture Optional target texture to draw onto.
     * @param flipVertical Flip image on the y-axis when copying.
     * @param flipHorizontal Flip image on the x-axis when copying.
     */
    void Draw(ShaderCache& shaderCache,
              const std::shared_ptr<Texture>& originalTexture,
              const std::shared_ptr<Texture>& targetTexture = {},
              bool flipVertical = false, bool flipHorizontal = false);

    /**
     * @brief Copies the texture bound the given framebuffer's first color attachment.
     * This is done by drawing into a second framebuffer, then swapping the textures, so the original texture
     * can be the current color attachment of targetFramebuffer.
     * @param shaderCache The global shader cache instance.
     * @param originalTexture The texture to be copied.
     * @param targetFramebuffer Optional target texture to draw onto.
     * @param framebufferIndex The index of the framebuffer to use.
     * @param flipVertical Flip image on the y-axis when copying.
     * @param flipHorizontal Flip image on the x-axis when copying.
     */
    void Draw(ShaderCache& shaderCache,
              const std::shared_ptr<Texture>& originalTexture,
              Framebuffer& framebuffer, int framebufferIndex,
              bool flipVertical = false, bool flipHorizontal = false);

    /**
     * @brief Draws the original texture onto the specified target texture, using the provided screen coordinates to position it.
     * @param shaderCache The global shader cache instance.
     * @param originalTexture The texture to be copied.
     * @param targetTexture The target texture to draw onto.
     * @param left Left offset on the target texture in screen coordinates.
     * @param top Top offset on the target texture in screen coordinates.
     * @param width Width on the target texture in screen coordinates. Use a negative value to flip vertically.
     * @param height Height on the target texture in screen coordinates. Use a negative value to flip horizontally.
     */
    void Draw(ShaderCache& shaderCache,
              const std::shared_ptr<Texture>& originalTexture,
              const std::shared_ptr<Texture>& targetTexture,
              int left, int top, int width, int height);

    /**
     * @brief Draws a raw texture into the currently bound framebuffer, using the provided screen coordinates to position it.
     * @param shaderCache The global shader cache instance.
     * @param originalTexture The texture to be copied, e.g. a host's GL texture name.
     * @param viewportWidth The target surface width.
     * @param viewportHeight The target surface height.
     * @param left Left offset on the target texture in screen coordinates.
     * @param top Top offset on the target texture in screen coordinates.
     * @param width Width on the target texture in screen coordinates. Use a negative value to flip vertically.
     * @param height Height on the target texture in screen coordinates. Use a negative value to flip horizontally.
     */
    void Draw(ShaderCache& shaderCache,
              Device::TextureHandle originalTexture,
              int viewportWidth, int viewportHeight,
              int left, int top, int width, int height);

    /**
     * @brief Blends a texture with premultiplied alpha over the open render pass's whole target,
     *        scaled to it bilinearly. The target's own alpha stays as it is.
     * @param shaderCache The global shader cache instance.
     * @param source The texture, of any size.
     * @param flipVertical Flip the image on the y-axis.
     */
    void DrawPremultiplied(ShaderCache& shaderCache, const std::shared_ptr<class Texture>& source, bool flipVertical);

    /**
     * @brief Draws onto the internal texture, the last copy made into it, in a render pass of its own.
     * @param label The pass's debug label.
     * @param draw Called inside the pass.
     */
    void DrawOnto(const char* label, const std::function<void()>& draw);

    /**
     * @brief Returns the flipped texture.
     *
     * @return The flipped texture.
     */
    auto Texture() -> std::shared_ptr<Texture>;

private:
    UniformBlockWriter m_uniforms; //!< Writes this object's uniform blocks (UniformBlocks.hpp).
    /**
     * Updates the mesh
     */
    void UpdateTextureSize(int width, int height);

    void Copy(ShaderCache& shaderCache, Device::TextureHandle source,
              bool flipVertical, bool flipHorizontal,
              bool transparencyMode, float transparencyThreshold);

    void Copy(ShaderCache& shaderCache, Device::TextureHandle source,
              int left, int top, int width, int height);

    /**
     * @brief Binds @a source on texture_sampler's unit with a sampler.
     */
    void BindSource(Device::TextureHandle source, const Sampler& sampler);

    /**
     * @brief Attempts to resolve the copy with a framebuffer blit instead of a fullscreen quad.
     *
     * Only used for plain (optionally flipped) copies into the internal framebuffer, where the
     * blit is equivalent to the shader draw: the sampler is nearest-filtered, no transparency keying is
     * applied and blending is off. Falls back to the shader path whenever any of that does not
     * hold, or when the temporary read framebuffer is incomplete for the source texture.
     *
     * Requires GL ES 3.0 / OpenGL 3.0 (WebGL2), which is already the minimum for this renderer.
     *
     * @param originalTexture The source texture. Must not be the internal target texture.
     * @param flipVertical Flip the image on the y-axis while blitting.
     * @param flipHorizontal Flip the image on the x-axis while blitting.
     * @return true if the copy was performed via a blit, false if the caller must
     *         fall back to the shader path. On false, no device state has been changed.
     */
    auto TryBlit(const std::shared_ptr<class Texture>& originalTexture,
                 bool flipVertical, bool flipHorizontal) -> bool;

    Mesh m_mesh;
    std::weak_ptr<Shader> m_shader;                  //!< Simple textured shader
    Framebuffer m_framebuffer{1};                    //!< Framebuffer for drawing the flipped texture
    Sampler m_sampler{Device::WrapMode::ClampToEdge, Device::FilterMode::Nearest}; //!< Texture sampler settings
    std::optional<Sampler> m_linearSampler; //!< For DrawPremultiplied(), created on first use.

    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the blit read target.
    Device::RenderTargetHandle m_blitReadFramebuffer;    //!< Lazily created read FBO used by TryBlit().
    std::optional<Path> m_path;                         //!< SetPath(); unset: DefaultPath().
    int m_width{};                        //!< Last known framebuffer/texture width
    int m_height{};                       //!< Last known framebuffer/texture height
    bool m_transparencyMode{false};       //!< Near-black transparency for final blit.
    float m_transparencyThreshold{0.01f}; //!< RGB max-component threshold.
    std::shared_ptr<Shader> BindShader(ShaderCache& shaderCache, const Device::BlendState& blend = Device::BlendState::Replace());
};

} // namespace Renderer
} // namespace libprojectM
