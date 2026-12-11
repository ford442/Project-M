/**
 * @file CApiFrameReadback.cpp
 * @brief The C API of projectM-4/frame_readback.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include <projectM-4/frame_readback.h>

#include <algorithm>
#include <cstring>

using namespace libprojectM::CApi;

bool projectm_readback_set_depth(projectm_handle instance, uint32_t depth)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Instance(instance).SetReadbackDepth(depth);
    });
}

uint32_t projectm_readback_get_depth(projectm_handle instance)
{
    return CApiGuard(__func__, 0U, [&]() -> uint32_t {
        return Instance(instance).ReadbackDepth();
    });
}

bool projectm_readback_submit(projectm_handle instance, uint32_t framebuffer, uint32_t width, uint32_t height, uint64_t tag)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Instance(instance).SubmitReadback(framebuffer, width, height, tag);
    });
}

uint32_t projectm_readback_pending(projectm_handle instance)
{
    return CApiGuard(__func__, 0U, [&]() -> uint32_t {
        return Instance(instance).PendingReadbacks();
    });
}

size_t projectm_readback_next_size(projectm_handle instance)
{
    return CApiGuard(__func__, static_cast<size_t>(0), [&]() -> size_t {
        return Instance(instance).NextReadbackBytes();
    });
}

bool projectm_readback_acquire(projectm_handle instance, void* destination, size_t destination_size,
                               uint32_t flags, projectm_readback_frame_info* info)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        if (destination == nullptr)
        {
            return false;
        }
        if (info != nullptr && info->struct_size < sizeof(info->struct_size))
        {
            return false;
        }
        libprojectM::Renderer::FrameReadback::FrameInfo frame;
        if (!Instance(instance).AcquireReadback(destination, destination_size,
                                                (flags & PROJECTM_READBACK_TOP_ROW_FIRST) != 0,
                                                (flags & PROJECTM_READBACK_WAIT) != 0, frame))
        {
            return false;
        }
        if (info != nullptr)
        {
            projectm_readback_frame_info full{};
            full.struct_size = static_cast<uint32_t>(std::min<size_t>(info->struct_size, sizeof(full)));
            full.width = frame.width;
            full.height = frame.height;
            full.tag = frame.tag;
            full.sequence = frame.sequence;
            full.dropped = frame.dropped;
            std::memcpy(info, &full, full.struct_size);
        }
        return true;
    });
}
