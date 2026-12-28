#include "Renderer/Device/Wgpu/WgpuEnums.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <glm/gtc/packing.hpp>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

auto Describe(TextureFormat format) -> FormatInfo
{
    switch (format)
    {
        case TextureFormat::R:
            return {wgpu::TextureFormat::R8Unorm, 1, 1};
        case TextureFormat::RG:
            return {wgpu::TextureFormat::RG8Unorm, 2, 2};
        case TextureFormat::RGB:
        case TextureFormat::RGB8:
            return {wgpu::TextureFormat::RGBA8Unorm, 4, 3, true};
        case TextureFormat::RGBA:
        case TextureFormat::RGBA8:
            return {wgpu::TextureFormat::RGBA8Unorm, 4, 4};
        case TextureFormat::SRGB8Alpha8:
            return {wgpu::TextureFormat::RGBA8UnormSrgb, 4, 4};
        case TextureFormat::R16F:
            return {wgpu::TextureFormat::R16Float, 2, 4};
        case TextureFormat::RG16F:
            return {wgpu::TextureFormat::RG16Float, 4, 8};
        case TextureFormat::RGBA16F:
            return {wgpu::TextureFormat::RGBA16Float, 8, 8};
        case TextureFormat::RGBA32F:
            return {wgpu::TextureFormat::RGBA32Float, 16, 16};
        case TextureFormat::Depth24:
            return {wgpu::TextureFormat::Depth24Plus};
        case TextureFormat::Stencil8:
            return {wgpu::TextureFormat::Stencil8};
        case TextureFormat::Depth24Stencil8:
            return {wgpu::TextureFormat::Depth24PlusStencil8};
    }
    return {};
}

auto IsDepthOrStencil(TextureFormat format) -> bool
{
    return format == TextureFormat::Depth24 || format == TextureFormat::Stencil8 || format == TextureFormat::Depth24Stencil8;
}

auto Describe(wgpu::TextureFormat format) -> FormatInfo
{
    switch (format)
    {
        case wgpu::TextureFormat::RGBA8Unorm:
        case wgpu::TextureFormat::RGBA8UnormSrgb:
        case wgpu::TextureFormat::BGRA8Unorm:
        case wgpu::TextureFormat::BGRA8UnormSrgb:
            return {format, 4, 4};
        case wgpu::TextureFormat::RGBA16Float:
            return {format, 8, 8};
        default:
            return {};
    }
}

auto ToTextureLayout(const TextureDesc& desc, const void* data, std::vector<uint8_t>& scratch) -> const void*
{
    const auto info = Describe(desc.format);
    const size_t pixels = static_cast<size_t>(std::max(desc.width, 0)) * static_cast<size_t>(std::max(desc.height, 0)) *
                          static_cast<size_t>(desc.target == TextureTarget::Texture3D ? std::max(desc.depth, 0) : 1);
    const auto* source = static_cast<const uint8_t*>(data);

    if (info.opaque)
    {
        scratch.resize(pixels * 4);
        for (size_t i = 0; i < pixels; i++)
        {
            std::memcpy(&scratch[i * 4], &source[i * 3], 3);
            scratch[i * 4 + 3] = 255;
        }
        return scratch.data();
    }
    if (desc.dataOrder == PixelOrder::Bgra && info.dataBytesPerPixel == 4 && info.bytesPerPixel == 4)
    {
        scratch.assign(source, source + pixels * 4);
        for (size_t i = 0; i < pixels; i++)
        {
            std::swap(scratch[i * 4], scratch[i * 4 + 2]);
        }
        return scratch.data();
    }
    if (desc.format == TextureFormat::R16F || desc.format == TextureFormat::RG16F)
    {
        const size_t values = pixels * (desc.format == TextureFormat::RG16F ? 2 : 1);
        scratch.resize(values * sizeof(uint16_t));
        for (size_t i = 0; i < values; i++)
        {
            float value{};
            std::memcpy(&value, source + i * sizeof(float), sizeof(float));
            const uint16_t half = glm::packHalf1x16(value);
            std::memcpy(&scratch[i * sizeof(uint16_t)], &half, sizeof(half));
        }
        return scratch.data();
    }
    return data;
}

namespace {

auto ToUnorm8(float value) -> uint8_t
{
    // Written so that a NaN gives 0.
    return static_cast<uint8_t>(std::lround((value > 0.0F ? std::min(value, 1.0F) : 0.0F) * 255.0F));
}

} // anonymous namespace

void RowToRgba8(wgpu::TextureFormat format, bool opaque, const uint8_t* source, uint32_t count, uint8_t* destination)
{
    const auto expand = [&](uint32_t channels, bool half) {
        const size_t channelBytes = half ? sizeof(uint16_t) : sizeof(float);
        for (uint32_t i = 0; i < count; i++)
        {
            uint8_t* pixel = destination + static_cast<size_t>(i) * 4;
            pixel[0] = pixel[1] = pixel[2] = 0;
            pixel[3] = 255;
            for (uint32_t channel = 0; channel < channels; channel++)
            {
                const uint8_t* at = source + (static_cast<size_t>(i) * channels + channel) * channelBytes;
                float value{};
                if (half)
                {
                    uint16_t bits{};
                    std::memcpy(&bits, at, sizeof(bits));
                    value = glm::unpackHalf1x16(bits);
                }
                else
                {
                    std::memcpy(&value, at, sizeof(value));
                }
                pixel[channel] = ToUnorm8(value);
            }
        }
    };
    switch (format)
    {
        case wgpu::TextureFormat::RGBA8Unorm:
        case wgpu::TextureFormat::RGBA8UnormSrgb:
            std::memcpy(destination, source, static_cast<size_t>(count) * 4);
            break;
        case wgpu::TextureFormat::BGRA8Unorm:
        case wgpu::TextureFormat::BGRA8UnormSrgb:
            std::memcpy(destination, source, static_cast<size_t>(count) * 4);
            for (uint32_t i = 0; i < count; i++)
            {
                std::swap(destination[static_cast<size_t>(i) * 4], destination[static_cast<size_t>(i) * 4 + 2]);
            }
            break;
        case wgpu::TextureFormat::R8Unorm:
        case wgpu::TextureFormat::RG8Unorm: {
            const uint32_t channels = format == wgpu::TextureFormat::RG8Unorm ? 2 : 1;
            for (uint32_t i = 0; i < count; i++)
            {
                uint8_t* pixel = destination + static_cast<size_t>(i) * 4;
                pixel[0] = source[static_cast<size_t>(i) * channels];
                pixel[1] = channels == 2 ? source[static_cast<size_t>(i) * 2 + 1] : 0;
                pixel[2] = 0;
                pixel[3] = 255;
            }
            break;
        }
        case wgpu::TextureFormat::R16Float:
            expand(1, true);
            break;
        case wgpu::TextureFormat::RG16Float:
            expand(2, true);
            break;
        case wgpu::TextureFormat::RGBA16Float:
            expand(4, true);
            break;
        case wgpu::TextureFormat::RGBA32Float:
            expand(4, false);
            break;
        default:
            std::memset(destination, 0, static_cast<size_t>(count) * 4);
            break;
    }
    if (opaque)
    {
        for (uint32_t i = 0; i < count; i++)
        {
            destination[static_cast<size_t>(i) * 4 + 3] = 255;
        }
    }
}

auto ToWgpu(BlendOperation operation) -> wgpu::BlendOperation
{
    return operation == BlendOperation::Min ? wgpu::BlendOperation::Min : wgpu::BlendOperation::Add;
}

auto ToWgpu(BlendFactor factor) -> wgpu::BlendFactor
{
    switch (factor)
    {
        case BlendFactor::Zero:
            return wgpu::BlendFactor::Zero;
        case BlendFactor::One:
            return wgpu::BlendFactor::One;
        case BlendFactor::SourceColor:
            return wgpu::BlendFactor::Src;
        case BlendFactor::OneMinusSourceColor:
            return wgpu::BlendFactor::OneMinusSrc;
        case BlendFactor::DestinationColor:
            return wgpu::BlendFactor::Dst;
        case BlendFactor::OneMinusDestinationColor:
            return wgpu::BlendFactor::OneMinusDst;
        case BlendFactor::SourceAlpha:
            return wgpu::BlendFactor::SrcAlpha;
        case BlendFactor::OneMinusSourceAlpha:
            return wgpu::BlendFactor::OneMinusSrcAlpha;
        case BlendFactor::DestinationAlpha:
            return wgpu::BlendFactor::DstAlpha;
        case BlendFactor::OneMinusDestinationAlpha:
            return wgpu::BlendFactor::OneMinusDstAlpha;
        // The blend constant is zero, as in GL: nothing sets one.
        case BlendFactor::ConstantColor:
        case BlendFactor::ConstantAlpha:
            return wgpu::BlendFactor::Constant;
        case BlendFactor::OneMinusConstantColor:
        case BlendFactor::OneMinusConstantAlpha:
            return wgpu::BlendFactor::OneMinusConstant;
        case BlendFactor::SourceAlphaSaturate:
            return wgpu::BlendFactor::SrcAlphaSaturated;
        // Dual-source blending is an optional feature and no projectM shader has a second source.
        case BlendFactor::Source1Color:
            return wgpu::BlendFactor::Src1;
        case BlendFactor::OneMinusSource1Color:
            return wgpu::BlendFactor::OneMinusSrc1;
        case BlendFactor::Source1Alpha:
            return wgpu::BlendFactor::Src1Alpha;
        case BlendFactor::OneMinusSource1Alpha:
            return wgpu::BlendFactor::OneMinusSrc1Alpha;
    }
    return wgpu::BlendFactor::One;
}

auto ToWgpu(PrimitiveType type) -> wgpu::PrimitiveTopology
{
    switch (type)
    {
        case PrimitiveType::Points:
            return wgpu::PrimitiveTopology::PointList;
        case PrimitiveType::Lines:
            return wgpu::PrimitiveTopology::LineList;
        case PrimitiveType::LineLoop:
        case PrimitiveType::LineStrip:
            return wgpu::PrimitiveTopology::LineStrip;
        case PrimitiveType::Triangles:
        case PrimitiveType::TriangleFan:
            return wgpu::PrimitiveTopology::TriangleList;
        case PrimitiveType::TriangleStrip:
            return wgpu::PrimitiveTopology::TriangleStrip;
    }
    return wgpu::PrimitiveTopology::TriangleList;
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
