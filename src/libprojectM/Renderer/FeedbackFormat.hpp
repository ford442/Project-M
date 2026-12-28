/**
 * @file FeedbackFormat.hpp
 * @brief The texture formats behind RenderContext::feedbackFormat.
 */
#pragma once

#include "Renderer/Device/DeviceTypes.hpp"
#include "Renderer/RenderContext.hpp"

#include <cstddef>
#include <cstdint>

namespace libprojectM {
namespace Renderer {

/**
 * @brief The format the preset's own render targets are allocated with.
 *
 * The 8-bit one stays the unsized RGBA they have always had.
 */
constexpr auto FeedbackTextureFormat(FeedbackFormat format) -> Device::TextureFormat
{
    return format == FeedbackFormat::RGBA16F ? Device::TextureFormat::RGBA16F : Device::TextureFormat::RGBA;
}

/**
 * @brief The blur textures' format: sized, because they are attached straight to a render target.
 */
constexpr auto BlurTextureFormat(FeedbackFormat format) -> Device::TextureFormat
{
    return format == FeedbackFormat::RGBA16F ? Device::TextureFormat::RGBA16F : Device::TextureFormat::RGB8;
}

/**
 * @brief Memory of one image in a feedback format. The 8-bit blur textures count four bytes a
 *        pixel too: drivers store RGB8 as RGBX8.
 */
constexpr auto FeedbackImageBytes(FeedbackFormat format, int width, int height) -> uint64_t
{
    const uint64_t bytesPerPixel = format == FeedbackFormat::RGBA16F ? 8 : 4;
    return width > 0 && height > 0 ? bytesPerPixel * static_cast<uint64_t>(width) * static_cast<uint64_t>(height) : 0;
}

/**
 * @brief How strongly the default warp shader dithers what it writes back, in colour units.
 *
 * One step of an 8-bit target, which turns its rounding error into noise. Nothing on a float one:
 * a half float's steps shrink with the value, so a fading trail never gets stuck on one, while a
 * fixed pattern added every frame would add up in a preset that does not decay.
 */
constexpr auto WarpDitherAmplitude(FeedbackFormat format) -> float
{
    return format == FeedbackFormat::RGBA16F ? 0.0f : 1.0f / 255.0f;
}

} // namespace Renderer
} // namespace libprojectM
