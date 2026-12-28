// WasmWebGpu.cpp
//
// A host's WebGPU context, in the webgpu flavor only (see WasmWebGpu.hpp).
//
// Nothing in C++ can wait for requestAdapter() or requestDevice() without ASYNCIFY or JSPI, and
// this bundle links neither. So the page requests the device before it creates the host and stores
// it on the canvas (html/projectm-webgpu.ts); creating a host stays one synchronous call, like on
// WebGL. A lost device is the page's to notice too: device.lost resolves, the page calls
// pm_context_lost(host), stores a new device on the canvas and re-inits the host.
#include "WasmHost.hpp"
#include "WasmLog.hpp"

#include <Renderer/Device/Wgpu/WgpuHostDevice.hpp>

// "webgpu" in the backend field's values (cmake/WasmContextManifest.json).
constexpr int kContextBackendWebgpu = 1;

// How bright white gets on an HDR canvas, in linear light: one stop above the page's own white.
constexpr float kHdrPeak = 2.0f;

// What get_context_snapshot() and get_context_limit() report, read from the device the page stored
// on the canvas. WebGPU has no optional float render targets, so only 32-bit blending and filtering
// depend on the device's features.
static void ReadDeviceCaps(WasmHost& H)
{
    // Bit 0: float32-blendable, bit 1: float32-filterable; the largest 2D texture above them.
    // clang-format off
    const double packed = EM_ASM_DOUBLE({
        const canvas = findCanvasEventTarget($0);
        const device = canvas ? canvas[Symbol.for('projectm.webgpuDevice')] : null;
        if (!device) { return 0; }
        return (device.features.has('float32-blendable') ? 1 : 0) + (device.features.has('float32-filterable') ? 2 : 0)
            + 4 * device.limits.maxTextureDimension2D;
    }, H.primarySelector);
    // clang-format on
    const int features = static_cast<int>(packed) & 3;

    WasmContextCaps& caps = H.contextCaps;
    caps = WasmContextCaps{};
    caps.floatColorBuffer = true;
    caps.halfFloatColorBuffer = true;
    caps.floatBlend = (features & 1) != 0;
    caps.floatLinear = (features & 2) != 0;
    // Shader modules report their errors a task later, which the prepared-preset switch waits for.
    caps.parallelShaderCompile = true;
    caps.maxTextureSize = static_cast<int>(packed) >> 2;
    caps.maxRenderbufferSize = caps.maxTextureSize;
    caps.maxSamples = 1;
    // A canvas context has no depth, stencil or MSAA of its own, and its alpha is premultiplied.
    caps.attributeFlags = (WasmContextConfigFlags(H.contextConfig) & kContextFlagAlpha) | kContextFlagPremultipliedAlpha;
    caps.powerPreference = H.contextConfig.powerPreference;
    caps.attributesKnown = true;
}

int WasmWebGpuCreateContext(WasmHost& H)
{
    const bool wasLost = H.webgpu.lost;
    H.webgpu.context = projectm_webgpu_context_create_for_canvas(H.primarySelector);
    if (H.webgpu.context == nullptr)
    {
        if (wasLost)
        {
            WASM_LOG_WARN("init: refused – the WebGPU device was lost and the page has not stored a new one on the canvas.");
            ReportInitError(H, kInitContextLost, "The WebGPU device was lost; waiting for a new one");
            return kInitContextLost;
        }
        WASM_LOG_ERROR("No WebGPU context on %s", H.primarySelector);
        ReportInitError(H, kInitWebGpuUnavailable, "The canvas has no WebGPU device");
        return kInitWebGpuUnavailable;
    }
    H.webgpu.lost = false;
    H.webgpu.device = RenderDevice::Wgpu::CreateHostDevice(H.webgpu.context);
    H.contextConfig.backend = kContextBackendWebgpu;
    ReadDeviceCaps(H);
    BindHost(H);

    int width = 0;
    int height = 0;
    emscripten_get_canvas_element_size(H.primarySelector, &width, &height);
    WasmWebGpuResizeCanvas(H, std::max(width, 1), std::max(height, 1));
    return 0;
}

void WasmWebGpuDestroyContext(WasmHost& H)
{
    if (H.webgpu.context == nullptr)
    {
        return;
    }
    RenderDevice::MakeCurrent(nullptr);
    H.webgpu.device.reset();
    projectm_webgpu_target_destroy(H.webgpu.context, H.webgpu.canvas.id);
    projectm_webgpu_context_destroy(H.webgpu.context);
    H.webgpu = WasmWebGpuContext{};
    H.contextCaps = WasmContextCaps{};
}

void WasmWebGpuResizeCanvas(WasmHost& H, int width, int height)
{
    WasmWebGpuContext& gpu = H.webgpu;
    if (gpu.context == nullptr || width <= 0 || height <= 0)
    {
        return;
    }
    const auto pixelsWide = static_cast<uint32_t>(width);
    const auto pixelsHigh = static_cast<uint32_t>(height);
    const bool alpha = H.contextConfig.alpha != 0;
    // The canvas first: whether the browser has HDR ones decides the format of the target.
    if (H.contextConfig.hdrOutput != 0)
    {
        gpu.hdr = projectm_webgpu_canvas_configure_hdr(gpu.context, pixelsWide, pixelsHigh, alpha);
    }
    else
    {
        projectm_webgpu_canvas_configure(gpu.context, pixelsWide, pixelsHigh, alpha);
    }
    if (!gpu.canvas.Valid() || gpu.width != width || gpu.height != height)
    {
        projectm_webgpu_target_destroy(gpu.context, gpu.canvas.id);
        // The highlight curve would make the steps of an 8-bit frame visible.
        gpu.canvas = {gpu.hdr ? projectm_webgpu_target_create_float(gpu.context, pixelsWide, pixelsHigh)
                              : projectm_webgpu_target_create(gpu.context, pixelsWide, pixelsHigh)};
        gpu.width = width;
        gpu.height = height;
    }
    const int hdrFlag = gpu.hdr ? static_cast<int>(kContextFlagHdrOutput) : 0;
    H.contextCaps.attributeFlags = (H.contextCaps.attributeFlags & ~kContextFlagHdrOutput) | hdrFlag;
}

void WasmWebGpuPresent(WasmHost& H)
{
    // The highlight curve comes after the flash limiter and would widen the changes of brightness
    // it lets through, so a viewer who needs the limiter sees the picture an SDR canvas shows.
    projectm_handle pm = H.appData.projectm_engine;
    const bool limited = pm != nullptr && projectm_get_flash_limit_enabled(pm);
    projectm_webgpu_canvas_present_hdr(H.webgpu.context, H.webgpu.canvas.id, limited ? 1.0f : kHdrPeak);
}
