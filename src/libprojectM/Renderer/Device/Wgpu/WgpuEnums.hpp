/**
 * @file WgpuEnums.hpp
 * @brief Maps the device's types to WebGPU's, and pixel data to the layouts WebGPU has.
 */
#pragma once

#include "Renderer/Device/DeviceTypes.hpp"

#include <webgpu/webgpu_cpp.h>

#include <cstdint>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/**
 * @brief How a TextureFormat is stored.
 *
 * WebGPU has no three-channel formats: RGB textures are RGBA with an alpha of 1 that nothing may
 * change (@a opaque), which is what sampling or blending with one reads in GL.
 */
struct FormatInfo {
    wgpu::TextureFormat format{wgpu::TextureFormat::Undefined};
    uint32_t bytesPerPixel{};     //!< In the texture; 0 for depth and stencil formats.
    uint32_t dataBytesPerPixel{}; //!< In the data a caller uploads.
    bool opaque{false};
};

auto Describe(TextureFormat format) -> FormatInfo;
auto IsDepthOrStencil(TextureFormat format) -> bool;

/// How a wgpu texture a host created is stored (ImportTexture()); bytesPerPixel 0 if projectM cannot use it.
auto Describe(wgpu::TextureFormat format) -> FormatInfo;

/**
 * @brief A caller's image (@a desc says its size, format and channel order) in the texture's
 *        layout: RGB expanded, BGRA swizzled, floats packed to halves. Returns @a data itself when
 *        nothing changes, else @a scratch.
 */
auto ToTextureLayout(const TextureDesc& desc, const void* data, std::vector<uint8_t>& scratch) -> const void*;

/**
 * @brief Converts one row of @a count pixels in @a format to RGBA8, as glReadPixels() would.
 */
void RowToRgba8(wgpu::TextureFormat format, bool opaque, const uint8_t* source, uint32_t count, uint8_t* destination);

auto ToWgpu(BlendFactor factor) -> wgpu::BlendFactor;
auto ToWgpu(BlendOperation operation) -> wgpu::BlendOperation;

/// The topology a pipeline draws with; line loops and triangle fans are drawn through an index buffer.
auto ToWgpu(PrimitiveType type) -> wgpu::PrimitiveTopology;

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
