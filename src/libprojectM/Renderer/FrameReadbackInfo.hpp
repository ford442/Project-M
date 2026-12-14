/**
 * @file FrameReadbackInfo.hpp
 * @brief The per-frame result of a FrameReadback::Acquire(), on its own so ProjectM.hpp can name it.
 *
 * ProjectM.hpp is an installed header (ENABLE_CXX_INTERFACE), and FrameReadback.hpp pulls in the
 * render-device headers, which are not installed. This header has no dependencies, is installed
 * next to RenderContext.hpp, and lets ProjectM.hpp forward-declare FrameReadback itself.
 */
#pragma once

#include <cstdint>

namespace libprojectM {
namespace Renderer {

struct FrameReadbackInfo {
    uint32_t width{0};
    uint32_t height{0};
    uint64_t tag{0};      //!< The caller's value passed to Submit().
    uint64_t sequence{0}; //!< 0 for the first frame submitted, then counts up.
    uint64_t dropped{0};  //!< Submit() calls refused so far because every slot was busy.
};

} // namespace Renderer
} // namespace libprojectM
