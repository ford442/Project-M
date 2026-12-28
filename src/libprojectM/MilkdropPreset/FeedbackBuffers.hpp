/**
 * @file FeedbackBuffers.hpp
 * @brief The extra feedback buffers of a preset with [pm_ext] feedback_count=2..4 (#398 phase 5).
 *
 * The preset's warp shader writes them (ret1..ret3) as extra render targets next to the main image,
 * and every shader reads the previous frame's as sampler_pm_fb1..sampler_pm_fb3
 * (docs/MILK_PRESET_GUIDE.md "Feedback buffers").
 */
#pragma once

#include <Renderer/CopyTexture.hpp>
#include <Renderer/FeedbackFormat.hpp>
#include <Renderer/Framebuffer.hpp>
#include <Renderer/TextureSamplerDescriptor.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>

namespace libprojectM {
namespace Renderer {
class ShaderCache;
class TextureManager;
} // namespace Renderer

namespace MilkdropPreset {

/**
 * @brief The images behind sampler_pm_fbN, one full-size pair each.
 *
 * Buffer N's first image is attached to the preset's framebuffer while the warp draws. At the start
 * of the next frame it is copied, flipped like the main image, into the second one, which is what
 * the shaders of that whole frame sample: a buffer is never read while it is written, and all
 * shaders see the previous frame.
 */
class FeedbackBuffers
{
public:
    static constexpr int MaxExtraBuffers{3}; //!< feedback_count=4, Milkdrop's own buffer not counted.

    using Textures = std::array<std::shared_ptr<Renderer::Texture>, MaxExtraBuffers>; //!< By buffer number - 1.

    /**
     * @brief The buffer a sampler name means in a preset with @a feedbackCount buffers.
     * @param samplerName The name after "sampler_", with or without a Milkdrop filter/wrap prefix.
     * @return 1 to feedbackCount - 1, or nothing: then it is an ordinary texture name.
     */
    static auto Find(const std::string& samplerName, int feedbackCount) -> std::optional<int>;

    /**
     * @brief The buffer's name without a prefix, "pm_fb1" to "pm_fb3".
     */
    static auto Name(int buffer) -> std::string;

    /**
     * @brief The warp shader's fragment output that writes ret1; ret2 and ret3 follow it.
     *
     * Output 0 is the main image and output 1 the motion vectors' warp coordinates, except with four
     * buffers: they take all the render targets WebGL 2 guarantees, and motion vectors are off.
     */
    static constexpr auto FirstOutput(int feedbackCount) -> int
    {
        return HasMotionVectorOutput(feedbackCount) ? 2 : 1;
    }

    /**
     * @brief Whether the warp still writes the motion vectors' coordinates (FirstOutput()).
     */
    static constexpr auto HasMotionVectorOutput(int feedbackCount) -> bool
    {
        return feedbackCount <= MaxExtraBuffers;
    }

    /**
     * @brief The descriptor for a sampler name Find() knows, reading @a texture.
     */
    static auto Descriptor(const std::string& samplerName, int buffer, const std::shared_ptr<Renderer::Texture>& texture,
                           Renderer::TextureManager& textureManager) -> Renderer::TextureSamplerDescriptor;

    /**
     * @brief Allocates or frees the buffers for this frame. Call outside a render pass.
     *
     * New buffers, and all of them after a size change, start black.
     * @param feedbackCount The preset's feedback_count: which fragment outputs its shader has.
     * @param extraBuffers How many of them to keep, 0 to feedbackCount - 1. The governor may ask for fewer than the preset.
     * @param format The main image's format, which does not change during a preset.
     */
    void Update(int feedbackCount, int extraBuffers, int width, int height, Renderer::FeedbackFormat format);

    /**
     * @brief Copies what the last warp wrote to the images the shaders sample.
     */
    void Flip(Renderer::ShaderCache& shaderCache, Renderer::CopyTexture::Path path);

    /**
     * @brief Attaches the buffers to the framebuffer the warp draws into.
     */
    void Attach(Renderer::Framebuffer& framebuffer, int framebufferIndex) const;

    /**
     * @brief Removes what Attach() attached.
     */
    void Detach(Renderer::Framebuffer& framebuffer, int framebufferIndex) const;

    /**
     * @brief What sampler_pm_fbN reads this frame: the flipped images, black for a buffer that is not allocated.
     */
    auto SampledTextures() -> Textures;

    /**
     * @brief Buffers allocated now.
     */
    [[nodiscard]] auto Count() const -> int;

    /**
     * @brief The memory they use, both images of each.
     */
    [[nodiscard]] auto MemoryBytes() const -> size_t;

private:
    struct Buffer {
        std::shared_ptr<Renderer::TextureAttachment> written; //!< The warp's render target.
        std::unique_ptr<Renderer::CopyTexture> sampled;       //!< Its flipped copy from the start of the frame.
    };

    void ClearWrittenImages();

    std::array<Buffer, MaxExtraBuffers> m_buffers;
    int m_count{0};
    int m_firstOutput{2};
    int m_width{0};
    int m_height{0};
    Renderer::FeedbackFormat m_format{Renderer::FeedbackFormat::RGBA8};
    std::shared_ptr<Renderer::Texture> m_black; //!< One black texel, for buffers that are not allocated.
};

} // namespace MilkdropPreset
} // namespace libprojectM
