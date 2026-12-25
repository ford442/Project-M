#include "Renderer/Device/Wgpu/WgpuCanvas.hpp"

#include <Logging.hpp>

#include <emscripten/em_js.h>

// clang-format off
EM_JS_DEPS(prjm_webgpu_canvas, "$WebGPU,$findCanvasEventTarget");

// The GPUDevice the page stored on the canvas as a WGPUDevice with one reference, or null.
EM_JS(WGPUDevice, prjm_webgpu_import_canvas_device, (const char* selector), {
    const canvas = findCanvasEventTarget(selector);
    const device = canvas ? canvas[Symbol.for('projectm.webgpuDevice')] : null;
    return device ? WebGPU.importJsDevice(device) : 0;
});
// clang-format on

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

auto WgpuCanvas::Create(const std::string& selector) -> std::unique_ptr<WgpuCanvas>
{
    const auto device = wgpu::Device::Acquire(prjm_webgpu_import_canvas_device(selector.c_str()));
    if (device == nullptr)
    {
        LOG_ERROR("[RenderDevice] The page stored no WebGPU device on the canvas " + selector + ".");
        return nullptr;
    }

    const auto instance = wgpu::CreateInstance();
    wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector source;
    source.selector = wgpu::StringView(selector.data(), selector.size());
    wgpu::SurfaceDescriptor descriptor;
    descriptor.nextInChain = &source;
    auto surface = instance.CreateSurface(&descriptor);
    if (surface == nullptr)
    {
        LOG_ERROR("[RenderDevice] The canvas " + selector + " gives no 'webgpu' context.");
        return nullptr;
    }

    auto context = WgpuContext::Create(instance.Get(), device.Get());
    return context ? std::unique_ptr<WgpuCanvas>(new WgpuCanvas(std::move(context), std::move(surface))) : nullptr;
}

WgpuCanvas::WgpuCanvas(std::shared_ptr<WgpuContext> context, wgpu::Surface surface)
    : m_context(std::move(context))
    , m_surface(std::move(surface))
{
}

void WgpuCanvas::Configure(uint32_t width, uint32_t height, bool premultipliedAlpha)
{
    wgpu::SurfaceCapabilities capabilities;
    m_surface.GetCapabilities(nullptr, &capabilities);

    wgpu::SurfaceConfiguration configuration;
    configuration.device = m_context->Device();
    configuration.format = capabilities.formatCount > 0 ? capabilities.formats[0] : wgpu::TextureFormat::BGRA8Unorm; // The browser's preferred one comes first.
    configuration.width = width;
    configuration.height = height;
    configuration.alphaMode = premultipliedAlpha ? wgpu::CompositeAlphaMode::Premultiplied : wgpu::CompositeAlphaMode::Opaque;
    m_surface.Configure(&configuration);
}

auto WgpuCanvas::Present(TextureRecord& source) -> bool
{
    wgpu::SurfaceTexture texture;
    m_surface.GetCurrentTexture(&texture);
    // The browser shows it once the caller returned to the event loop.
    return texture.texture != nullptr && m_context->Present(source, texture.texture.Get());
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
