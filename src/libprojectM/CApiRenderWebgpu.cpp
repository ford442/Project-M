/**
 * @file CApiRenderWebgpu.cpp
 * @brief The C API of projectM-4/render_webgpu.h (see CApiGuard.hpp for the split).
 */
#include "CApiGuard.hpp"

#include "Renderer/Device/Wgpu/WgpuDevice.hpp"
#ifdef __EMSCRIPTEN__
#include "Renderer/Device/Wgpu/WgpuCanvas.hpp"
#include "Renderer/Device/Wgpu/WgpuHostDevice.hpp"
#endif

#include <projectM-4/render_webgpu.h>

#include <memory>
#include <optional>

using namespace libprojectM::CApi;
using namespace libprojectM::Renderer::Device;

struct projectm_webgpu_context {
    std::shared_ptr<Wgpu::WgpuContext> context;
#ifdef __EMSCRIPTEN__
    std::unique_ptr<Wgpu::WgpuCanvas> canvas{};
#endif
};

namespace {

auto Context(projectm_webgpu_context_handle handle) -> const std::shared_ptr<Wgpu::WgpuContext>&
{
    return Required(handle, "null projectm_webgpu_context_handle")->context;
}

auto CreateInstance(projectm_webgpu_context_handle handle, std::optional<uint32_t> seed) -> projectm_handle
{
    auto* instance = new libprojectM::projectMWrapper(seed, std::make_unique<Wgpu::WgpuDevice>(Context(handle)));
    return reinterpret_cast<projectm_handle>(instance);
}

auto CreateTarget(Wgpu::WgpuContext& context, TextureHandle texture) -> uint32_t
{
    if (!texture.Valid())
    {
        return 0;
    }
    RenderTargetDesc desc;
    desc.color.at(0) = texture;
    return context.CreateRenderTarget(desc).id;
}

auto CreateTarget(Wgpu::WgpuContext& context, uint32_t width, uint32_t height, TextureFormat format) -> uint32_t
{
    constexpr uint32_t largest = 16384;
    if (width == 0 || height == 0 || width > largest || height > largest)
    {
        return 0;
    }
    TextureDesc desc;
    desc.width = static_cast<int>(width);
    desc.height = static_cast<int>(height);
    desc.format = format;
    return CreateTarget(context, context.CreateTexture(desc, nullptr));
}

} // namespace

projectm_webgpu_context_handle projectm_webgpu_context_create(WGPUInstanceImpl* instance, WGPUDeviceImpl* device)
{
    return CApiGuard(__func__, static_cast<projectm_webgpu_context_handle>(nullptr), [&]() -> projectm_webgpu_context_handle {
        auto context = Wgpu::WgpuContext::Create(instance, device);
        return context ? new projectm_webgpu_context{std::move(context)} : nullptr;
    });
}

void projectm_webgpu_context_destroy(projectm_webgpu_context_handle context)
{
    CApiGuard(__func__, [&] {
        delete context;
    });
}

bool projectm_webgpu_context_is_lost(projectm_webgpu_context_handle context)
{
    return CApiGuard(__func__, true, [&]() -> bool {
        Context(context)->Poll();
        return Context(context)->Lost();
    });
}

void projectm_webgpu_context_notify_lost(projectm_webgpu_context_handle context)
{
    CApiGuard(__func__, [&] {
        Context(context)->NotifyLost();
    });
}

projectm_handle projectm_create_webgpu(projectm_webgpu_context_handle context)
{
    return CApiGuard(__func__, static_cast<projectm_handle>(nullptr), [&]() -> projectm_handle {
        return CreateInstance(context, std::nullopt);
    });
}

projectm_handle projectm_create_webgpu_seeded(projectm_webgpu_context_handle context, uint32_t seed)
{
    return CApiGuard(__func__, static_cast<projectm_handle>(nullptr), [&]() -> projectm_handle {
        return CreateInstance(context, seed);
    });
}

uint32_t projectm_webgpu_target_create(projectm_webgpu_context_handle context, uint32_t width, uint32_t height)
{
    return CApiGuard(__func__, 0U, [&]() -> uint32_t {
        return CreateTarget(*Context(context), width, height, TextureFormat::RGBA8);
    });
}

uint32_t projectm_webgpu_target_create_float(projectm_webgpu_context_handle context, uint32_t width, uint32_t height)
{
    return CApiGuard(__func__, 0U, [&]() -> uint32_t {
        return CreateTarget(*Context(context), width, height, TextureFormat::RGBA16F);
    });
}

uint32_t projectm_webgpu_target_import(projectm_webgpu_context_handle context, WGPUTextureImpl* texture)
{
    return CApiGuard(__func__, 0U, [&]() -> uint32_t {
        return CreateTarget(*Context(context), Context(context)->ImportTexture(texture));
    });
}

void projectm_webgpu_target_destroy(projectm_webgpu_context_handle context, uint32_t target)
{
    CApiGuard(__func__, [&] {
        if (const auto* record = Context(context)->RenderTarget(RenderTargetHandle{target}))
        {
            Context(context)->DestroyTexture(record->desc.color.at(0));
            Context(context)->DestroyRenderTarget(RenderTargetHandle{target});
        }
    });
}

bool projectm_webgpu_target_read(projectm_webgpu_context_handle context, uint32_t target, uint8_t* pixels, size_t size)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* image = Context(context)->Attachment(RenderTargetHandle{target}, AttachmentPoint::Color0);
        if (image == nullptr || pixels == nullptr || size < static_cast<size_t>(image->desc.width) * static_cast<size_t>(image->desc.height) * 4)
        {
            return false;
        }
        const auto read = Context(context)->RecordRead(*image, {0, 0, image->desc.width, image->desc.height});
        return Context(context)->FinishRead(*read, pixels);
    });
}

bool projectm_webgpu_present(projectm_webgpu_context_handle context, uint32_t target, WGPUTextureImpl* texture)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* image = Context(context)->Attachment(RenderTargetHandle{target}, AttachmentPoint::Color0);
        return image != nullptr && Context(context)->Present(*image, texture);
    });
}

bool projectm_webgpu_present_hdr(projectm_webgpu_context_handle context, uint32_t target, WGPUTextureImpl* texture, bool display_p3, bool premultiplied_alpha, float peak)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* image = Context(context)->Attachment(RenderTargetHandle{target}, AttachmentPoint::Color0);
        return image != nullptr && Context(context)->Present(*image, texture, Wgpu::HdrOutput{peak, display_p3, premultiplied_alpha});
    });
}

bool projectm_webgpu_gpu_timing_available(projectm_webgpu_context_handle context)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Context(context)->TimingAvailable();
    });
}

void projectm_webgpu_gpu_timing_begin_frame(projectm_webgpu_context_handle context)
{
    CApiGuard(__func__, [&] {
        Context(context)->BeginTimedFrame();
    });
}

void projectm_webgpu_gpu_timing_end_frame(projectm_webgpu_context_handle context)
{
    CApiGuard(__func__, [&] {
        Context(context)->EndTimedFrame();
    });
}

uint64_t projectm_webgpu_gpu_timing_result(projectm_webgpu_context_handle context, double* total_ms, double* stage_ms, size_t stage_count)
{
    return CApiGuard(__func__, uint64_t{0}, [&]() -> uint64_t {
        const auto& times = Context(context)->FrameTimes();
        if (total_ms != nullptr)
        {
            *total_ms = times.totalMs;
        }
        if (stage_ms != nullptr)
        {
            for (size_t stage = 0; stage < stage_count && stage < times.stageMs.size(); stage++)
            {
                stage_ms[stage] = times.stageMs.at(stage);
            }
        }
        return times.frame;
    });
}

#ifdef __EMSCRIPTEN__

projectm_webgpu_context_handle projectm_webgpu_context_create_for_canvas(const char* selector)
{
    return CApiGuard(__func__, static_cast<projectm_webgpu_context_handle>(nullptr), [&]() -> projectm_webgpu_context_handle {
        auto canvas = Wgpu::WgpuCanvas::Create(Required(selector, "null canvas selector"));
        if (!canvas)
        {
            return nullptr;
        }
        auto context = canvas->Context();
        return new projectm_webgpu_context{std::move(context), std::move(canvas)};
    });
}

void projectm_webgpu_canvas_configure(projectm_webgpu_context_handle context, uint32_t width, uint32_t height, bool premultiplied_alpha)
{
    CApiGuard(__func__, [&] {
        if (Context(context) && context->canvas && width > 0 && height > 0)
        {
            context->canvas->Configure(width, height, premultiplied_alpha, false);
        }
    });
}

bool projectm_webgpu_canvas_configure_hdr(projectm_webgpu_context_handle context, uint32_t width, uint32_t height, bool premultiplied_alpha)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        return Context(context) && context->canvas && width > 0 && height > 0 &&
               context->canvas->Configure(width, height, premultiplied_alpha, true);
    });
}

bool projectm_webgpu_canvas_present(projectm_webgpu_context_handle context, uint32_t target)
{
    return projectm_webgpu_canvas_present_hdr(context, target, 1.0F);
}

bool projectm_webgpu_canvas_present_hdr(projectm_webgpu_context_handle context, uint32_t target, float peak)
{
    return CApiGuard(__func__, false, [&]() -> bool {
        auto* image = Context(context)->Attachment(RenderTargetHandle{target}, AttachmentPoint::Color0);
        return image != nullptr && context->canvas && context->canvas->Present(*image, peak);
    });
}

auto libprojectM::Renderer::Device::Wgpu::CreateHostDevice(projectm_webgpu_context_handle context) -> std::unique_ptr<IRenderDevice>
{
    return std::make_unique<WgpuDevice>(Context(context));
}

#endif
