/**
 * @file WgpuHostDevice.hpp
 * @brief The WebGPU device for the WASM host's own draws, without WebGPU's headers.
 */
#pragma once

#include "Renderer/Device/RenderDevice.hpp"

#include <projectM-4/render_webgpu.h>

#include <memory>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/// A device on a context of the C API: its handles mean the same as those of the context's instances.
auto CreateHostDevice(projectm_webgpu_context_handle context) -> std::unique_ptr<IRenderDevice>;

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
