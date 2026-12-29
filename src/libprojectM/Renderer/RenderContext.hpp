/**
* @file RenderContext.hpp
* @brief A class holding per-frame render values for use in preset rendering.
*/
#pragma once

#include <projectM-4/projectM_cxx_export.h>

#include <cstdint>
#include <map>
#include <string>

namespace libprojectM {

namespace MilkdropPreset {
class AudioTextures;
} // namespace MilkdropPreset

namespace Renderer {

class ShaderCache;
class TextureManager;

/**
 * @brief What a preset's feedback loop is stored in: the image pair the warp shader reads and
 *        writes, its flipped copy, the blur textures and every other target that feeds back or is
 *        read by a preset shader.
 *
 * Shader output is clamped to 0..1 with both, so presets behave alike; the float format only
 * removes the rounding to 1/255 every frame.
 */
enum class FeedbackFormat : uint8_t
{
    RGBA8,  //!< 8 bits per channel, what Milkdrop had.
    RGBA16F //!< 16-bit float. Only where IRenderDevice::CanRenderTo() says the device can.
};

/**
 * @brief How waves, shape outlines and motion vectors are drawn (ProjectM::SetLineMode()).
 */
enum class LineMode : uint8_t
{
    Smooth, //!< Anti-aliased quads as wide as the canvas asks for (LineRenderer).
    Classic //!< The graphics API's lines and points, one pixel wide on every canvas.
};

/**
 * @brief Holds all global data of the current rendering context, which can change from frame to frame.
 */
class PROJECTM_CXX_EXPORT RenderContext
{
public:
    float time{0.0f};          //!< Time since the preset started, in seconds.
    int frame{0};              //!< Frames rendered so far.
    float fps{0.0f};           //!< Frames per second.
    float progress{0.0f};      //!< Preset progress.
    float blendProgress{0.0f}; //!< Preset transition/blending progress.
    int viewportSizeX{0};      //!< Horizontal viewport size in pixels
    int viewportSizeY{0};      //!< Vertical viewport size in pixels
    float aspectX{1.0};        //!< X aspect ratio.
    float aspectY{1.0};        //!< Y aspect ratio.
    float invAspectX{1.0};     //!< Inverse X aspect ratio.
    float invAspectY{1.0};     //!< Inverse Y aspect ratio.

    int perPixelMeshX{64}; //!< Per-pixel/per-vertex mesh X resolution.
    int perPixelMeshY{48}; //!< Per-pixel/per-vertex mesh Y resolution.

    //! What the preset's own render targets hold (ProjectM::SetFeedbackPrecision()). A preset
    //! takes it once, in Initialize(), and keeps it: converting an image mid-preset is visible.
    FeedbackFormat feedbackFormat{FeedbackFormat::RGBA8};

    //! The canvas height up to which lines and dots have the size Milkdrop gave them. On a larger
    //! canvas they grow with it and keep the share of the picture they have on this one.
    static constexpr int LineReferenceHeight{1080};

    LineMode lineMode{LineMode::Smooth}; //!< See ProjectM::SetLineMode().
    float lineScale{1.0f};               //!< Widens (or thins) every line and dot, see ProjectM::SetLineScale().

    //! Governor cap on blur passes: -1 = uncapped, else max BlurTexture::BlurLevel
    //! value (0 = None, 1 = Blur1, 2 = Blur2, 3 = Blur3) presets may render this frame.
    int maxBlurLevel{-1};

    //! Governor's extra downscale for blur texture allocation, independent of the
    //! overall internal render scale. (0, 1.0]; 1.0 = no extra downscale.
    float blurResolutionScale{1.0f};

    //! Governor cap on a preset's feedback buffers ([pm_ext] feedback_count), Milkdrop's own
    //! included: 1 = only that one, 4 = as many as the preset asks for.
    float raymarchResolutionScale{1.0f};  //!< Size of the [pm_ext] raymarch pass relative to the viewport (RaymarchPass), see ProjectM::SetRaymarchResolutionScale().
    int maxFeedbackBuffers{4};

    /**
     * If true, preset shader programs are linked without waiting for the result
     * (KHR_parallel_shader_compile); Preset::ShaderCompilePending() then reports it
     * and Preset::FinishShaderCompile() completes it. Only set for Preset::Initialize().
     */
    bool deferShaderLink{false};

    float texelOffsetX{0.0f}; //!< Horizontal texel offset in the warp shader.
    float texelOffsetY{0.0f}; //!< Vertical texel offset in the warp shader.

    TextureManager* textureManager{nullptr}; //!< Holds all loaded textures for shader access.
    ShaderCache* shaderCache{nullptr}; //!< The shader chace of this projectM instance.

    /**
     * The engine's audio textures (sampler_pm_fft, ...) for presets with audio_tex=1 in [pm_ext].
     * Null: those names resolve like any other texture name.
     */
    MilkdropPreset::AudioTextures* audioTextures{nullptr};

    /**
     * Per-frame variables the host set (projectm_eval_set()), by lower-case name. Each preset loads
     * them over its own starting values before its per-frame code runs. Null outside rendering.
     */
    const std::map<std::string, double>* hostVariables{nullptr};
};

} // namespace Renderer
} // namespace libprojectM
