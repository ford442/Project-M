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

// Whether the canvas really is configured as asked: a browser ignores the members of a
// configuration it does not know, and getConfiguration() only returns those it does.
EM_JS(int, prjm_webgpu_canvas_is_hdr, (const char* selector), {
    const canvas = findCanvasEventTarget(selector);
    const context = canvas ? canvas.getContext('webgpu') : null;
    const active = context && context.getConfiguration ? context.getConfiguration() : null;
    return active && active.format === 'rgba16float' && active.colorSpace === 'display-p3'
        && active.toneMapping && active.toneMapping.mode === 'extended' ? 1 : 0;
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
    return context ? std::unique_ptr<WgpuCanvas>(new WgpuCanvas(std::move(context), std::move(surface), selector)) : nullptr;
}

WgpuCanvas::WgpuCanvas(std::shared_ptr<WgpuContext> context, wgpu::Surface surface, std::string selector)
    : m_context(std::move(context))
    , m_surface(std::move(surface))
    , m_selector(std::move(selector))
{
}

auto WgpuCanvas::Configure(uint32_t width, uint32_t height, bool premultipliedAlpha, bool hdr) -> bool
{
    wgpu::SurfaceConfiguration configuration;
    configuration.device = m_context->Device();
    configuration.width = width;
    configuration.height = height;
    configuration.alphaMode = premultipliedAlpha ? wgpu::CompositeAlphaMode::Premultiplied : wgpu::CompositeAlphaMode::Opaque;

    m_hdr.reset();
    if (hdr && !m_hdrRefused)
    {
        wgpu::SurfaceColorManagement color;
        color.colorSpace = wgpu::PredefinedColorSpace::DisplayP3;
        color.toneMappingMode = wgpu::ToneMappingMode::Extended;
        configuration.nextInChain = &color;
        configuration.format = wgpu::TextureFormat::RGBA16Float;
        m_surface.Configure(&configuration);
        if (prjm_webgpu_canvas_is_hdr(m_selector.c_str()) != 0)
        {
            m_hdr = HdrOutput{1.0F, true, premultipliedAlpha};
            return true;
        }
        LOG_INFO("[RenderDevice] This browser has no HDR canvas: " + m_selector + " stays at 8 bits.");
        m_hdrRefused = true;
        configuration.nextInChain = nullptr;
    }

    wgpu::SurfaceCapabilities capabilities;
    m_surface.GetCapabilities(nullptr, &capabilities);
    configuration.format = capabilities.formatCount > 0 ? capabilities.formats[0] : wgpu::TextureFormat::BGRA8Unorm; // The browser's preferred one comes first.
    m_surface.Configure(&configuration);
    return false;
}

auto WgpuCanvas::Present(TextureRecord& source, float peak) -> bool
{
    wgpu::SurfaceTexture texture;
    m_surface.GetCurrentTexture(&texture);
    // The browser shows it once the caller returned to the event loop.
    if (m_hdr)
    {
        m_hdr->peak = peak;
    }
    return texture.texture != nullptr && m_context->Present(source, texture.texture.Get(), m_hdr);
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
