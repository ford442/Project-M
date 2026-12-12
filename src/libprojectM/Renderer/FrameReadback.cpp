#include "Renderer/FrameReadback.hpp"

#include <cstring>

namespace libprojectM {
namespace Renderer {

using Device::BufferKind;
using Device::FenceStatus;
using Device::TargetBinding;

FrameReadback::FrameReadback()
    : m_slots(DefaultDepth)
{
}

FrameReadback::~FrameReadback()
{
    ReleaseSlots();
}

void FrameReadback::ReleaseSlots()
{
    for (auto& slot : m_slots)
    {
        if (slot.fence.Valid())
        {
            m_device->DestroyFence(slot.fence);
        }
        if (slot.buffer.Valid())
        {
            m_device->DestroyBuffer(slot.buffer);
        }
        slot = Slot{};
    }
}

auto FrameReadback::SetDepth(uint32_t depth) -> bool
{
    if (depth < 1 || depth > MaxDepth)
    {
        return false;
    }
    ReleaseSlots();
    m_slots.assign(depth, Slot{});
    return true;
}

auto FrameReadback::Depth() const -> uint32_t
{
    return static_cast<uint32_t>(m_slots.size());
}

auto FrameReadback::Submit(uint32_t framebuffer, int width, int height, uint64_t tag) -> bool
{
    if (width <= 0 || height <= 0 || width > MaxDimension || height > MaxDimension)
    {
        return false;
    }

    Slot* free = nullptr;
    for (auto& slot : m_slots)
    {
        if (!slot.busy)
        {
            free = &slot;
            break;
        }
    }
    if (free == nullptr)
    {
        m_dropped++;
        return false;
    }

    const size_t bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    auto& commands = m_device->Commands();
    if (!free->buffer.Valid())
    {
        free->buffer = m_device->CreateBuffer();
    }

    const auto previousRead = commands.BoundRenderTarget(TargetBinding::Read);
    commands.BindRenderTarget(TargetBinding::Read, Device::RenderTargetHandle{framebuffer});
    commands.SetReadBuffer(framebuffer == 0 ? Device::AttachmentPoint::Back : Device::AttachmentPoint::Color0);

    commands.BindBuffer(BufferKind::PixelPack, free->buffer);
    if (free->capacity != bytes)
    {
        commands.UploadBoundBuffer(BufferKind::PixelPack, nullptr, bytes, Device::BufferUsage::StreamRead, true);
        free->capacity = bytes;
    }
    // With a pack buffer bound the destination is an offset into it: the copy is queued, not waited for.
    commands.ReadPixels(Device::Rect{0, 0, width, height}, nullptr);
    commands.BindBuffer(BufferKind::PixelPack, {});
    commands.BindRenderTarget(TargetBinding::Read, previousRead);

    free->fence = m_device->CreateFence();
    free->width = width;
    free->height = height;
    free->tag = tag;
    free->sequence = m_nextSequence++;
    free->busy = true;
    return true;
}

auto FrameReadback::Pending() const -> uint32_t
{
    uint32_t count = 0;
    for (const auto& slot : m_slots)
    {
        count += slot.busy ? 1 : 0;
    }
    return count;
}

auto FrameReadback::OldestIndex() const -> int
{
    int oldest = -1;
    for (size_t index = 0; index < m_slots.size(); index++)
    {
        const auto& slot = m_slots[index];
        if (slot.busy && (oldest < 0 || slot.sequence < m_slots[static_cast<size_t>(oldest)].sequence))
        {
            oldest = static_cast<int>(index);
        }
    }
    return oldest;
}

auto FrameReadback::OldestBytes() const -> size_t
{
    const int oldest = OldestIndex();
    if (oldest < 0)
    {
        return 0;
    }
    const auto& slot = m_slots[static_cast<size_t>(oldest)];
    return static_cast<size_t>(slot.width) * static_cast<size_t>(slot.height) * 4;
}

auto FrameReadback::Acquire(void* destination, size_t bytes, bool topRowFirst, bool wait, FrameInfo& info) -> bool
{
    const int oldest = OldestIndex();
    if (oldest < 0 || destination == nullptr)
    {
        return false;
    }
    Slot* slot = &m_slots[static_cast<size_t>(oldest)];
    const size_t stride = static_cast<size_t>(slot->width) * 4;
    const size_t frameBytes = stride * static_cast<size_t>(slot->height);
    if (bytes < frameBytes)
    {
        return false;
    }
    if (!wait && slot->fence.Valid() && m_device->PollFence(slot->fence) == FenceStatus::Pending)
    {
        return false;
    }

    auto& commands = m_device->Commands();
    commands.BindBuffer(BufferKind::PixelPack, slot->buffer);
    if (topRowFirst)
    {
        m_flipScratch.resize(frameBytes);
        m_device->ReadBoundBuffer(BufferKind::PixelPack, frameBytes, m_flipScratch.data());
        auto* out = static_cast<uint8_t*>(destination);
        for (int row = 0; row < slot->height; row++)
        {
            std::memcpy(out + static_cast<size_t>(row) * stride,
                        m_flipScratch.data() + static_cast<size_t>(slot->height - 1 - row) * stride, stride);
        }
    }
    else
    {
        m_device->ReadBoundBuffer(BufferKind::PixelPack, frameBytes, destination);
    }
    commands.BindBuffer(BufferKind::PixelPack, {});

    if (slot->fence.Valid())
    {
        m_device->DestroyFence(slot->fence);
        slot->fence = {};
    }
    info.width = static_cast<uint32_t>(slot->width);
    info.height = static_cast<uint32_t>(slot->height);
    info.tag = slot->tag;
    info.sequence = slot->sequence;
    info.dropped = m_dropped;
    slot->busy = false;
    return true;
}

} // namespace Renderer
} // namespace libprojectM
