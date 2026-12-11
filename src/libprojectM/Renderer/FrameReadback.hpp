/**
 * @file FrameReadback.hpp
 * @brief Asynchronous readback of finished frames into a ring of pixel-pack buffers.
 *
 * The engine half of projectM-4/frame_readback.h: Submit() starts copying a framebuffer into
 * the next free slot's pack buffer and puts a fence behind it, Acquire() hands back the
 * oldest slot once its fence has signalled. Neither waits for the GPU (unless asked to), so a
 * host that reads every frame back (a video encoder, a network sender, a virtual camera)
 * costs the frame no stall as long as it keeps up within the ring's depth.
 */
#pragma once

#include "Renderer/Device/RenderDevice.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace libprojectM {
namespace Renderer {

class FrameReadback
{
public:
    static constexpr uint32_t DefaultDepth = 3; //!< Slots: two frames of latency plus the one being read.
    static constexpr uint32_t MaxDepth = 8;
    static constexpr int MaxDimension = 16384;

    struct FrameInfo {
        uint32_t width{0};
        uint32_t height{0};
        uint64_t tag{0};      //!< The caller's value passed to Submit().
        uint64_t sequence{0}; //!< 0 for the first frame submitted, then counts up.
        uint64_t dropped{0};  //!< Submit() calls refused so far because every slot was busy.
    };

    FrameReadback();
    ~FrameReadback();

    FrameReadback(const FrameReadback&) = delete;
    auto operator=(const FrameReadback&) -> FrameReadback& = delete;
    FrameReadback(FrameReadback&&) = delete;
    auto operator=(FrameReadback&&) -> FrameReadback& = delete;

    /**
     * @brief Changes the number of slots. Frames in flight are discarded.
     * @return false if @a depth is outside 1..MaxDepth (nothing changes then).
     */
    auto SetDepth(uint32_t depth) -> bool;

    auto Depth() const -> uint32_t;

    /**
     * @brief Starts reading @a width x @a height RGBA8 pixels from the bottom-left corner of
     *        @a framebuffer (0 = the default framebuffer's back buffer) into a free slot.
     * @return false if the size is invalid or every slot is busy (the frame is dropped and
     *         counted, nothing waits).
     */
    auto Submit(uint32_t framebuffer, int width, int height, uint64_t tag) -> bool;

    /**
     * @brief Number of submitted frames not acquired yet.
     */
    auto Pending() const -> uint32_t;

    /**
     * @brief Size in bytes of the oldest pending frame (width * height * 4), 0 if none.
     */
    auto OldestBytes() const -> size_t;

    /**
     * @brief Copies the oldest pending frame into @a destination once its fence has signalled.
     *
     * Frames come out in submission order. Without @a wait an unsignalled oldest frame makes
     * this return false at once; with it, the copy waits for the GPU.
     * @param topRowFirst Copy rows top row first (a flip); otherwise bottom row first, as read.
     * @return false if nothing is pending, the oldest frame is not ready (and @a wait is
     *         false), or @a bytes is smaller than the frame (the frame stays pending then).
     */
    auto Acquire(void* destination, size_t bytes, bool topRowFirst, bool wait, FrameInfo& info) -> bool;

private:
    struct Slot {
        Device::BufferHandle buffer;
        size_t capacity{0};
        Device::FenceHandle fence;
        int width{0};
        int height{0};
        uint64_t tag{0};
        uint64_t sequence{0};
        bool busy{false};
    };

    void ReleaseSlots();
    auto OldestIndex() const -> int; //!< Index of the busy slot submitted first, -1 if none.

    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the buffers.
    std::vector<Slot> m_slots;
    std::vector<uint8_t> m_flipScratch; //!< Bottom-up staging for a top-row-first copy.
    uint64_t m_nextSequence{0};
    uint64_t m_dropped{0};
};

} // namespace Renderer
} // namespace libprojectM
