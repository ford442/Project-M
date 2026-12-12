/**
 * @file HostKitOutput.cpp
 * @brief projectm_host_output_*(): read back, convert, hand the newest frame to a consumer.
 */
#include <projectM-4/frame_readback.h>
#include <projectM-4/host_kit.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <vector>

namespace {

auto IsKnownFormat(projectm_host_pixel_format format) -> bool
{
    return format == PROJECTM_HOST_PIXEL_RGBA8 || format == PROJECTM_HOST_PIXEL_BGRA8 || format == PROJECTM_HOST_PIXEL_NV12;
}

auto EvenUp(uint32_t value) -> size_t
{
    return (static_cast<size_t>(value) + 1) & ~static_cast<size_t>(1);
}

/// Plane strides and sizes of a format. NV12 rounds both planes' width and the luma height up
/// to even, so every chroma sample covers a full 2x2 block.
struct Layout {
    size_t strides[2]{0, 0};
    size_t sizes[2]{0, 0};
};

auto LayoutOf(projectm_host_pixel_format format, uint32_t width, uint32_t height) -> Layout
{
    Layout layout;
    if (format == PROJECTM_HOST_PIXEL_NV12)
    {
        layout.strides[0] = EvenUp(width);
        layout.strides[1] = EvenUp(width);
        layout.sizes[0] = layout.strides[0] * EvenUp(height);
        layout.sizes[1] = layout.strides[1] * (EvenUp(height) / 2);
    }
    else
    {
        layout.strides[0] = static_cast<size_t>(width) * 4;
        layout.sizes[0] = layout.strides[0] * height;
    }
    return layout;
}

// BT.709, limited range, on the gamma-encoded values (as every encoder expects).
constexpr float kKr = 0.2126f;
constexpr float kKb = 0.0722f;
constexpr float kKg = 1.0f - kKr - kKb;

auto ClampByte(float value) -> uint8_t
{
    return static_cast<uint8_t>(std::clamp(value + 0.5f, 0.0f, 255.0f));
}

void ConvertNv12(const uint8_t* rgba, uint32_t width, uint32_t height, const Layout& layout, uint8_t* luma, uint8_t* chroma)
{
    const size_t stride = static_cast<size_t>(width) * 4;
    const size_t lumaHeight = EvenUp(height);
    for (size_t y = 0; y < lumaHeight; y++)
    {
        const uint8_t* row = rgba + std::min<size_t>(y, height - 1) * stride;
        uint8_t* out = luma + y * layout.strides[0];
        for (size_t x = 0; x < layout.strides[0]; x++)
        {
            const uint8_t* pixel = row + std::min<size_t>(x, width - 1) * 4;
            const float value = kKr * pixel[0] + kKg * pixel[1] + kKb * pixel[2];
            out[x] = ClampByte(16.0f + value * (219.0f / 255.0f));
        }
    }
    for (size_t y = 0; y < lumaHeight / 2; y++)
    {
        uint8_t* out = chroma + y * layout.strides[1];
        for (size_t x = 0; x < layout.strides[1] / 2; x++)
        {
            float r = 0.0f;
            float g = 0.0f;
            float b = 0.0f;
            for (size_t dy = 0; dy < 2; dy++)
            {
                const size_t sourceY = std::min<size_t>(y * 2 + dy, height - 1);
                for (size_t dx = 0; dx < 2; dx++)
                {
                    const size_t sourceX = std::min<size_t>(x * 2 + dx, width - 1);
                    const uint8_t* pixel = rgba + sourceY * stride + sourceX * 4;
                    r += pixel[0];
                    g += pixel[1];
                    b += pixel[2];
                }
            }
            r *= 0.25f;
            g *= 0.25f;
            b *= 0.25f;
            const float value = kKr * r + kKg * g + kKb * b;
            const float cb = (b - value) / (2.0f * (1.0f - kKb));
            const float cr = (r - value) / (2.0f * (1.0f - kKr));
            out[x * 2] = ClampByte(128.0f + cb * (224.0f / 255.0f));
            out[x * 2 + 1] = ClampByte(128.0f + cr * (224.0f / 255.0f));
        }
    }
}

auto Convert(const uint8_t* rgba, uint32_t width, uint32_t height, projectm_host_pixel_format format, uint8_t* destination) -> void
{
    const Layout layout = LayoutOf(format, width, height);
    const size_t pixels = static_cast<size_t>(width) * height;
    switch (format)
    {
        case PROJECTM_HOST_PIXEL_RGBA8:
            std::memcpy(destination, rgba, pixels * 4);
            break;
        case PROJECTM_HOST_PIXEL_BGRA8:
            for (size_t i = 0; i < pixels; i++)
            {
                destination[i * 4] = rgba[i * 4 + 2];
                destination[i * 4 + 1] = rgba[i * 4 + 1];
                destination[i * 4 + 2] = rgba[i * 4];
                destination[i * 4 + 3] = rgba[i * 4 + 3];
            }
            break;
        case PROJECTM_HOST_PIXEL_NV12:
            ConvertNv12(rgba, width, height, layout, destination, destination + layout.sizes[0]);
            break;
    }
}

} // namespace

struct projectm_host_output {
    struct Buffer {
        std::vector<uint8_t> data;
        uint32_t width{0};
        uint32_t height{0};
        uint64_t tag{0};
        uint64_t sequence{0};
        uint64_t droppedByRing{0};
    };

    static constexpr uint8_t Fresh = 0x4; //!< Set in m_middle while it holds a frame not taken yet.

    explicit projectm_host_output(projectm_host_pixel_format pixelFormat)
        : format(pixelFormat)
    {
    }

    projectm_host_pixel_format format;
    std::vector<uint8_t> rgba; //!< Render-thread scratch: the acquired frame.
    std::array<Buffer, 3> buffers;
    // Triple buffer: the render thread owns `back`, the consumer owns `front`, and the third
    // index sits in `middle` (with the Fresh bit while it holds an untaken frame).
    uint8_t back{0};
    uint8_t front{2};
    std::atomic<uint8_t> middle{1};
    std::atomic<uint64_t> replaced{0};
};

projectm_host_output* projectm_host_output_create(projectm_host_pixel_format format)
{
    if (!IsKnownFormat(format))
    {
        return nullptr;
    }
    try
    {
        return new projectm_host_output(format);
    }
    catch (...)
    {
        return nullptr;
    }
}

void projectm_host_output_destroy(projectm_host_output* output)
{
    delete output;
}

bool projectm_host_output_submit(projectm_host_output* output, projectm_handle instance, uint32_t framebuffer,
                                 uint32_t width, uint32_t height, uint64_t tag)
{
    if (output == nullptr || instance == nullptr)
    {
        return false;
    }
    return projectm_readback_submit(instance, framebuffer, width, height, tag);
}

uint32_t projectm_host_output_pump(projectm_host_output* output, projectm_handle instance, bool wait)
{
    if (output == nullptr || instance == nullptr)
    {
        return 0;
    }
    try
    {
        // Take every finished frame; only the newest is converted and published.
        uint32_t collected = 0;
        projectm_readback_frame_info newest{};
        while (true)
        {
            const size_t bytes = projectm_readback_next_size(instance);
            if (bytes == 0)
            {
                break;
            }
            if (output->rgba.size() < bytes)
            {
                output->rgba.resize(bytes);
            }
            projectm_readback_frame_info info{};
            info.struct_size = sizeof(info);
            const uint32_t flags = PROJECTM_READBACK_TOP_ROW_FIRST | (wait ? PROJECTM_READBACK_WAIT : 0U);
            if (!projectm_readback_acquire(instance, output->rgba.data(), output->rgba.size(), flags, &info))
            {
                break;
            }
            newest = info;
            collected++;
        }
        if (collected == 0)
        {
            return 0;
        }
        output->replaced.fetch_add(collected - 1, std::memory_order_relaxed);

        auto& buffer = output->buffers[output->back];
        buffer.data.resize(projectm_host_converted_size(output->format, newest.width, newest.height));
        Convert(output->rgba.data(), newest.width, newest.height, output->format, buffer.data.data());
        buffer.width = newest.width;
        buffer.height = newest.height;
        buffer.tag = newest.tag;
        buffer.sequence = newest.sequence;
        buffer.droppedByRing = newest.dropped;

        const uint8_t previous = output->middle.exchange(static_cast<uint8_t>(output->back | projectm_host_output::Fresh), std::memory_order_acq_rel);
        if ((previous & projectm_host_output::Fresh) != 0)
        {
            output->replaced.fetch_add(1, std::memory_order_relaxed);
        }
        output->back = static_cast<uint8_t>(previous & 0x3);
        return collected;
    }
    catch (...)
    {
        return 0;
    }
}

bool projectm_host_output_take(projectm_host_output* output, projectm_host_frame* frame)
{
    if (output == nullptr || frame == nullptr || frame->struct_size < sizeof(frame->struct_size))
    {
        return false;
    }
    if ((output->middle.load(std::memory_order_acquire) & projectm_host_output::Fresh) == 0)
    {
        return false;
    }
    const uint8_t previous = output->middle.exchange(output->front, std::memory_order_acq_rel);
    output->front = static_cast<uint8_t>(previous & 0x3);

    const auto& buffer = output->buffers[output->front];
    const Layout layout = LayoutOf(output->format, buffer.width, buffer.height);
    projectm_host_frame full{};
    full.struct_size = static_cast<uint32_t>(std::min<size_t>(frame->struct_size, sizeof(full)));
    full.width = buffer.width;
    full.height = buffer.height;
    full.format = output->format;
    full.planes[0] = buffer.data.data();
    full.planes[1] = output->format == PROJECTM_HOST_PIXEL_NV12 ? buffer.data.data() + layout.sizes[0] : nullptr;
    full.strides[0] = static_cast<uint32_t>(layout.strides[0]);
    full.strides[1] = static_cast<uint32_t>(layout.strides[1]);
    full.tag = buffer.tag;
    full.sequence = buffer.sequence;
    full.dropped_by_ring = buffer.droppedByRing;
    full.replaced = output->replaced.load(std::memory_order_relaxed);
    std::memcpy(frame, &full, full.struct_size);
    return true;
}

size_t projectm_host_converted_size(projectm_host_pixel_format format, uint32_t width, uint32_t height)
{
    if (!IsKnownFormat(format) || width == 0 || height == 0 || width > 16384 || height > 16384)
    {
        return 0;
    }
    const Layout layout = LayoutOf(format, width, height);
    return layout.sizes[0] + layout.sizes[1];
}

bool projectm_host_convert_rgba(const uint8_t* rgba, uint32_t width, uint32_t height, projectm_host_pixel_format format,
                                uint8_t* destination, size_t destination_size)
{
    const size_t needed = projectm_host_converted_size(format, width, height);
    if (rgba == nullptr || destination == nullptr || needed == 0 || destination_size < needed)
    {
        return false;
    }
    Convert(rgba, width, height, format, destination);
    return true;
}
