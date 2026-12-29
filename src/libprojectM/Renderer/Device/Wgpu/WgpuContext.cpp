#include "Renderer/Device/Wgpu/WgpuContext.hpp"

#include <Logging.hpp>
#include <PerfTimers.hpp>

#include <algorithm>
#include <cstring>
#include <string_view>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

namespace {

#ifdef __EMSCRIPTEN__
/// Delivered by the browser between tasks, on the thread that uses the context. The host's device
/// belongs to no instance, so ProcessEvents() would never find its events.
constexpr auto kCallbackMode = wgpu::CallbackMode::AllowSpontaneous;
#else
/// Delivered by Poll() or while waiting for the future, on the thread that uses the context.
constexpr auto kCallbackMode = wgpu::CallbackMode::AllowProcessEvents;
#endif

constexpr uint32_t kCopyRowAlignment = 256; //!< WebGPU's bytesPerRow alignment for texture to buffer copies.
constexpr uint64_t kSmallestBuffer = 256;
constexpr size_t kPooledBuffersPerSize = 64;
constexpr uint64_t kBindGroupLifetime = 120; //!< Submissions a bind group stays cached without being used.

auto ToString(wgpu::StringView text) -> std::string
{
    return std::string(std::string_view(text));
}

template<class T>
auto AlignUp(T value, T alignment) -> T
{
    return (value + alignment - 1) / alignment * alignment;
}

auto Intersection(const Rect& a, const Rect& b) -> Rect
{
    const int left = std::max(a.x, b.x);
    const int bottom = std::max(a.y, b.y);
    const int right = std::min(a.x + a.width, b.x + b.width);
    const int top = std::min(a.y + a.height, b.y + b.height);
    return {left, bottom, std::max(right - left, 0), std::max(top - bottom, 0)};
}

/// The rectangle with positive sizes that covers the same pixels.
auto Normalized(const Rect& rect) -> Rect
{
    return {std::min(rect.x, rect.x + rect.width), std::min(rect.y, rect.y + rect.height), std::abs(rect.width), std::abs(rect.height)};
}

auto FullRect(const TextureRecord& texture) -> Rect
{
    return {0, 0, texture.desc.width, texture.desc.height};
}

constexpr const char* kBlitShader = R"(
struct Blit {
    source: vec4f,      // x, y, width, height in texture coordinates; negative sizes mirror
    hdr: vec4f,         // HdrOutput: peak, 1 for Display P3, 1 for premultiplied alpha
}
@group(0) @binding(0) var<uniform> blit: Blit;
@group(0) @binding(1) var image: texture_2d<f32>;
@group(0) @binding(2) var image_sampler: sampler;

struct Varyings {
    @builtin(position) position: vec4f,
    @location(0) uv: vec2f,
}

// One triangle over the viewport, which is the destination rectangle; (0, 0) is its row 0.
@vertex fn vs_main(@builtin(vertex_index) index: u32) -> Varyings {
    let corner = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return Varyings(vec4f(corner.x * 2.0 - 1.0, 1.0 - corner.y * 2.0, 0.0, 1.0), blit.source.xy + corner * blit.source.zw);
}

@fragment fn fs_main(input: Varyings) -> @location(0) vec4f {
    let color = textureSampleLevel(image, image_sampler, input.uv, 0.0);
    return OUTPUT;
}
)";

// Appended to the blit shader for a canvas that shows more than SDR white (HdrOutput). The image
// is sRGB, 0..1. Its highlights rise smoothly from HIGHLIGHT_KNEE (linear light, sRGB 0.54) up to
// the peak, all three channels by the same factor, so hues stay; everything darker is unchanged.
// The gamut matrix acts on linear light too. Display P3 has the sRGB transfer function, which
// goes on above 1 as it does below.
constexpr const char* kHdrOutputFunctions = R"(
const HIGHLIGHT_KNEE = 0.25;

fn srgb_to_linear(c: vec3f) -> vec3f {
    return select(pow((c + 0.055) / 1.055, vec3f(2.4)), c / 12.92, c <= vec3f(0.04045));
}

fn linear_to_srgb(c: vec3f) -> vec3f {
    return select(1.055 * pow(c, vec3f(1.0 / 2.4)) - 0.055, c * 12.92, c <= vec3f(0.0031308));
}

fn hdr_output(color: vec4f) -> vec4f {
    let alpha = select(1.0, clamp(color.a, 0.0, 1.0), blit.hdr.z > 0.5);
    var c = srgb_to_linear(clamp(color.rgb / max(alpha, 0.001), vec3f(0.0), vec3f(1.0)));
    let brightest = max(c.r, max(c.g, c.b));
    let highlight = clamp((brightest - HIGHLIGHT_KNEE) / (1.0 - HIGHLIGHT_KNEE), 0.0, 1.0);
    c *= 1.0 + (blit.hdr.x - 1.0) * highlight * highlight;
    if (blit.hdr.y > 0.5) {
        // Linear BT.709 to linear Display P3, both D65; the rows sum to 1, so white stays white.
        c = vec3f(dot(c, vec3f(0.8224621, 0.1775380, 0.0)),
                  dot(c, vec3f(0.0331941, 0.9668058, 0.0)),
                  dot(c, vec3f(0.0170827, 0.0723974, 0.9105199)));
    }
    return vec4f(linear_to_srgb(c) * alpha, alpha);
}
)";

constexpr const char* kFillShader = R"(
@group(0) @binding(0) var<uniform> color: vec4f;

@vertex fn vs_main(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let corner = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(corner * 2.0 - 1.0, 0.0, 1.0);
}

@fragment fn fs_main() -> @location(0) vec4f {
    return color;
}
)";

} // anonymous namespace

void WgpuContext::Status::OnError(const char* kind, const std::string& message)
{
    errors++;
    if (reported[message]++ == 0)
    {
        LOG_ERROR(std::string("[RenderDevice] WebGPU ") + kind + ": " + message);
    }
}

auto WgpuContext::Create(WGPUInstance hostInstance, WGPUDevice hostDevice) -> std::shared_ptr<WgpuContext>
{
    if (hostInstance != nullptr && hostDevice != nullptr)
    {
        return std::shared_ptr<WgpuContext>(new WgpuContext(wgpu::Instance(hostInstance), wgpu::Device(hostDevice), std::make_shared<Status>()));
    }
    if (hostInstance != nullptr || hostDevice != nullptr)
    {
        LOG_ERROR("[RenderDevice] A host's WebGPU device needs the instance it came from.");
        return nullptr;
    }
#ifdef __EMSCRIPTEN__
    LOG_ERROR("[RenderDevice] In a browser the host has to pass a WebGPU device.");
    return nullptr;
#else
    const auto timedWait = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor instanceDescriptor;
    instanceDescriptor.requiredFeatureCount = 1;
    instanceDescriptor.requiredFeatures = &timedWait;
    auto instance = wgpu::CreateInstance(&instanceDescriptor);
    if (instance == nullptr)
    {
        LOG_ERROR("[RenderDevice] Could not create a WebGPU instance.");
        return nullptr;
    }

    std::string reason;
    wgpu::Adapter adapter;
    wgpu::RequestAdapterOptions options;
    options.powerPreference = wgpu::PowerPreference::HighPerformance;
    instance.WaitAny(instance.RequestAdapter(&options, kCallbackMode,
                                             [&](wgpu::RequestAdapterStatus status, wgpu::Adapter found, wgpu::StringView message) {
                                                 if (status == wgpu::RequestAdapterStatus::Success)
                                                 {
                                                     adapter = std::move(found);
                                                 }
                                                 reason = ToString(message);
                                             }),
                     UINT64_MAX);
    if (adapter == nullptr)
    {
        LOG_ERROR("[RenderDevice] No WebGPU adapter: " + reason);
        return nullptr;
    }

    // Presets sample up to 16 textures at the default limits; take what the adapter has.
    wgpu::Limits limits;
    adapter.GetLimits(&limits);
    std::vector<wgpu::FeatureName> features;
    for (const auto feature : {wgpu::FeatureName::Float32Filterable, wgpu::FeatureName::Float32Blendable, wgpu::FeatureName::TimestampQuery})
    {
        if (adapter.HasFeature(feature))
        {
            features.push_back(feature);
        }
    }

    auto status = std::make_shared<Status>();
    wgpu::DeviceDescriptor deviceDescriptor;
    deviceDescriptor.requiredLimits = &limits;
    deviceDescriptor.requiredFeatureCount = features.size();
    deviceDescriptor.requiredFeatures = features.data();
    deviceDescriptor.SetDeviceLostCallback(kCallbackMode, [status](const wgpu::Device&, wgpu::DeviceLostReason why, wgpu::StringView message) {
        if (why != wgpu::DeviceLostReason::Destroyed && why != wgpu::DeviceLostReason::CallbackCancelled)
        {
            LOG_ERROR("[RenderDevice] WebGPU device lost: " + ToString(message));
        }
        status->lost = true;
    });
    // Called any number of times, so it takes a plain pointer.
    deviceDescriptor.SetUncapturedErrorCallback(
        [](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message, Status* target) {
            target->OnError("error", ToString(message));
        },
        status.get());

    wgpu::Device device;
    instance.WaitAny(adapter.RequestDevice(&deviceDescriptor, kCallbackMode,
                                           [&](wgpu::RequestDeviceStatus requestStatus, wgpu::Device created, wgpu::StringView message) {
                                               if (requestStatus == wgpu::RequestDeviceStatus::Success)
                                               {
                                                   device = std::move(created);
                                               }
                                               reason = ToString(message);
                                           }),
                     UINT64_MAX);
    if (device == nullptr)
    {
        LOG_ERROR("[RenderDevice] The WebGPU adapter gave no device: " + reason);
        return nullptr;
    }

    wgpu::AdapterInfo info;
    adapter.GetInfo(&info);
    LOG_INFO("[RenderDevice] WebGPU device: " + ToString(info.device) + " (" + ToString(info.description) + ")");
    return std::shared_ptr<WgpuContext>(new WgpuContext(std::move(instance), std::move(device), std::move(status)));
#endif
}

WgpuContext::WgpuContext(wgpu::Instance instance, wgpu::Device device, std::shared_ptr<Status> status)
    : m_status(std::move(status))
    , m_instance(std::move(instance))
    , m_device(std::move(device))
    , m_queue(m_device.GetQueue())
{
    m_timing.available = m_device.HasFeature(wgpu::FeatureName::TimestampQuery);
}

// ---- Commands -----------------------------------------------------------------------------

auto WgpuContext::Encoder() -> const wgpu::CommandEncoder&
{
    if (m_passOwner != nullptr)
    {
        m_passOwner->SuspendPass();
    }
    if (m_encoder == nullptr)
    {
        m_encoder = m_device.CreateCommandEncoder();
    }
    return m_encoder;
}

auto WgpuContext::BeginPass(IPassOwner& owner, const wgpu::RenderPassDescriptor& descriptor) -> wgpu::RenderPassEncoder
{
    wgpu::RenderPassDescriptor timed = descriptor;
    wgpu::PassTimestampWrites writes;
    TimePass(timed, writes);
    const auto pass = Encoder().BeginRenderPass(&timed);
    m_passOwner = &owner;
    return pass;
}

void WgpuContext::OnPassEnded(IPassOwner& owner)
{
    if (m_passOwner == &owner)
    {
        m_passOwner = nullptr;
    }
}

void WgpuContext::Submit()
{
    if (m_passOwner != nullptr)
    {
        m_passOwner->SuspendPass();
    }
    if (m_encoder != nullptr)
    {
        const auto commands = m_encoder.Finish();
        m_encoder = nullptr;
        m_queue.Submit(1, &commands);
        m_submission++;
    }

    // Queue writes are ordered after this submission, so what its commands read can be rewritten.
    for (auto& buffer : m_retiredBuffers)
    {
        auto& free = m_freeBuffers[{static_cast<uint64_t>(buffer.usage), buffer.capacity}];
        if (free.size() < kPooledBuffersPerSize)
        {
            free.push_back(std::move(buffer));
        }
    }
    m_retiredBuffers.clear();

    for (const auto& read : m_recordedReads)
    {
        StartMap(read);
    }
    m_recordedReads.clear();

    if (m_submission % kBindGroupLifetime == 0)
    {
        std::erase_if(m_bindGroups, [this](const auto& entry) {
            return entry.second.submission + kBindGroupLifetime < m_submission;
        });
    }
    Poll();
}

void WgpuContext::Poll()
{
    m_instance.ProcessEvents();
}

void WgpuContext::Wait(const wgpu::Future& future, const bool& done)
{
#ifdef __EMSCRIPTEN__
    // Nothing can wait for the GPU in a browser: callbacks arrive once the caller returned to the
    // event loop. Whoever needs the result polls for it.
    static_cast<void>(future);
    static_cast<void>(done);
    m_instance.ProcessEvents();
#else
    if (!done && m_instance.WaitAny(future, UINT64_MAX) != wgpu::WaitStatus::Success)
    {
        // A host's instance may not allow timed waits.
        while (!done && !Lost())
        {
            m_instance.ProcessEvents();
        }
    }
#endif
}

// ---- GPU timing ---------------------------------------------------------------------------

void WgpuContext::BeginTimedFrame()
{
    if (!m_timing.available || Lost())
    {
        return;
    }
    if (m_timing.queries == nullptr)
    {
        wgpu::QuerySetDescriptor queries;
        queries.type = wgpu::QueryType::Timestamp;
        queries.count = Timing::MaxPasses * 2;
        m_timing.queries = m_device.CreateQuerySet(&queries);
        wgpu::BufferDescriptor resolved;
        resolved.size = uint64_t{queries.count} * sizeof(uint64_t);
        resolved.usage = wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc;
        m_timing.resolved = m_device.CreateBuffer(&resolved);
    }
    m_timing.open = true;
    m_timing.untimed = 0;
    m_timing.stages.clear();
}

void WgpuContext::TimePass(wgpu::RenderPassDescriptor& descriptor, wgpu::PassTimestampWrites& writes)
{
    if (!m_timing.open)
    {
        return;
    }
    const auto pass = static_cast<uint32_t>(m_timing.stages.size());
    if (pass >= Timing::MaxPasses)
    {
        m_timing.untimed++;
        return;
    }
    const auto stage = static_cast<size_t>(Perf::CurrentGpuStage());
    m_timing.stages.push_back(static_cast<uint8_t>(stage < GpuFrameTimes::Stages ? stage : 0));
    writes.querySet = m_timing.queries;
    writes.beginningOfPassWriteIndex = pass * 2;
    writes.endOfPassWriteIndex = pass * 2 + 1;
    descriptor.timestampWrites = &writes;
}

void WgpuContext::EndTimedFrame()
{
    if (!m_timing.open)
    {
        return;
    }
    m_timing.open = false;
    const uint64_t frame = ++m_timing.frames;
    const auto passes = static_cast<uint32_t>(m_timing.stages.size());
    if (passes == 0 || Lost())
    {
        return;
    }

    // A frame is skipped while every buffer is still on its way back: results are averaged, so a gap costs nothing.
    std::shared_ptr<Timing::Read> read;
    for (auto& candidate : m_timing.reads)
    {
        if (candidate == nullptr)
        {
            candidate = std::make_shared<Timing::Read>();
            wgpu::BufferDescriptor descriptor;
            descriptor.size = uint64_t{Timing::MaxPasses} * 2 * sizeof(uint64_t);
            descriptor.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
            candidate->buffer = m_device.CreateBuffer(&descriptor);
        }
        if (!candidate->busy)
        {
            read = candidate;
            break;
        }
    }
    if (read == nullptr)
    {
        Submit();
        return;
    }

    const uint64_t bytes = uint64_t{passes} * 2 * sizeof(uint64_t);
    const auto& encoder = Encoder();
    encoder.ResolveQuerySet(m_timing.queries, 0, passes * 2, m_timing.resolved, 0);
    encoder.CopyBufferToBuffer(m_timing.resolved, 0, read->buffer, 0, bytes);
    Submit();

    read->busy = true;
    read->frame = frame;
    read->untimed = m_timing.untimed;
    read->stages = m_timing.stages;
    read->buffer.MapAsync(
        wgpu::MapMode::Read, 0, bytes, kCallbackMode,
        [read, bytes, result = m_timing.result](wgpu::MapAsyncStatus status, wgpu::StringView) {
            read->busy = false;
            if (status != wgpu::MapAsyncStatus::Success)
            {
                return;
            }
            const auto* stamps = static_cast<const uint64_t*>(read->buffer.GetConstMappedRange(0, bytes));
            // Results can come back out of order after a skipped map; an older one never replaces a newer one.
            if (stamps != nullptr && read->frame > result->frame)
            {
                GpuFrameTimes times;
                times.frame = read->frame;
                times.untimedPasses = read->untimed;
                times.totalMs = 0.0;
                for (size_t pass = 0; pass < read->stages.size(); pass++)
                {
                    const uint64_t begin = stamps[pass * 2];
                    const uint64_t end = stamps[pass * 2 + 1];
                    // Timestamps are not guaranteed to increase; such a pass counts as nothing.
                    const double ms = end > begin ? static_cast<double>(end - begin) / 1.0e6 : 0.0;
                    times.stageMs.at(read->stages[pass]) += ms;
                    times.totalMs += ms;
                    times.passes++;
                }
                *result = times;
            }
            read->buffer.Unmap();
        });
}

// ---- Textures and samplers -----------------------------------------------------------------

void WgpuContext::Allocate(TextureRecord& record, const TextureDesc& desc)
{
    const bool volume = desc.target == TextureTarget::Texture3D;
    record.info = Describe(desc.format);
    wgpu::TextureDescriptor descriptor;
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc;
    if (!volume)
    {
        descriptor.usage |= wgpu::TextureUsage::RenderAttachment;
    }
    descriptor.dimension = volume ? wgpu::TextureDimension::e3D : wgpu::TextureDimension::e2D;
    descriptor.size = {static_cast<uint32_t>(desc.width), static_cast<uint32_t>(desc.height), volume ? static_cast<uint32_t>(desc.depth) : 1U};
    descriptor.format = record.info.format;
    record.texture = m_device.CreateTexture(&descriptor);
    record.view = record.texture.CreateView();
    record.serial = m_nextSerial++;
    record.submission = 0;
}

void WgpuContext::Upload(TextureRecord& record, const TextureDesc& desc, const void* data)
{
    if (record.submission == m_submission)
    {
        // The commands so far have to see the old contents.
        Submit();
    }
    const auto* pixels = ToTextureLayout(desc, data, m_scratch);
    const uint32_t bytesPerRow = static_cast<uint32_t>(desc.width) * record.info.bytesPerPixel;
    const uint32_t depth = desc.target == TextureTarget::Texture3D ? static_cast<uint32_t>(desc.depth) : 1U;
    wgpu::TexelCopyTextureInfo destination;
    destination.texture = record.texture;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = bytesPerRow;
    layout.rowsPerImage = static_cast<uint32_t>(desc.height);
    const wgpu::Extent3D size{static_cast<uint32_t>(desc.width), static_cast<uint32_t>(desc.height), depth};
    m_queue.WriteTexture(&destination, pixels, static_cast<size_t>(bytesPerRow) * size.height * depth, &layout, &size);
}

auto WgpuContext::CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle
{
    const TextureHandle texture{m_nextId++};
    m_textures[texture.id] = {};
    UpdateTexture(texture, desc, data);
    return texture;
}

void WgpuContext::UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data)
{
    auto* record = Texture(texture);
    if (record == nullptr)
    {
        return;
    }
    const bool volume = desc.target == TextureTarget::Texture3D;
    const auto sampling = desc.sampling ? desc.sampling : record->desc.sampling;
    if (desc.width <= 0 || desc.height <= 0 || (volume && desc.depth <= 0))
    {
        // GL accepts empty images; there is nothing to sample or draw to.
        *record = {};
        record->desc = desc;
        record->desc.sampling = sampling;
        return;
    }
    const bool sameStorage = record->texture != nullptr && record->desc.target == desc.target && record->desc.format == desc.format &&
                             record->desc.width == desc.width && record->desc.height == desc.height && record->desc.depth == desc.depth;
    if (!sameStorage || record->submission == m_submission)
    {
        Allocate(*record, desc);
    }
    record->desc = desc;
    record->desc.sampling = sampling;
    if (data != nullptr)
    {
        Upload(*record, desc, data);
    }
    else if (record->info.opaque)
    {
        // New textures are zeros, alpha included, and an RGB texture reads as opaque.
        const std::vector<uint8_t> black(static_cast<size_t>(desc.width) * desc.height * (volume ? desc.depth : 1) * 3);
        Upload(*record, desc, black.data());
    }
}

void WgpuContext::WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data)
{
    auto* record = Texture(texture);
    if (record == nullptr || record->texture == nullptr || data == nullptr || desc.width != record->desc.width ||
        desc.height != record->desc.height || desc.depth != record->desc.depth || desc.format != record->desc.format)
    {
        return;
    }
    Upload(*record, desc, data);
}

auto WgpuContext::ImportTexture(WGPUTexture hostTexture) -> TextureHandle
{
    if (hostTexture == nullptr)
    {
        return {};
    }
    const wgpu::Texture texture(hostTexture);
    TextureRecord record;
    record.info = Describe(texture.GetFormat());
    if (record.info.bytesPerPixel == 0 || texture.GetDimension() != wgpu::TextureDimension::e2D)
    {
        LOG_ERROR("[RenderDevice] A host texture must be 2D and RGBA8, BGRA8 or RGBA16F.");
        return {};
    }
    record.desc.width = static_cast<int>(texture.GetWidth());
    record.desc.height = static_cast<int>(texture.GetHeight());
    record.desc.format = record.info.bytesPerPixel == 8 ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
    record.texture = texture;
    record.view = texture.CreateView();
    record.serial = m_nextSerial++;
    const TextureHandle handle{m_nextId++};
    m_textures.emplace(handle.id, std::move(record));
    return handle;
}

void WgpuContext::DestroyTexture(TextureHandle texture)
{
    // Commands and bind groups that use it keep it alive as long as they need it.
    m_textures.erase(texture.id);
}

auto WgpuContext::Texture(TextureHandle texture) -> TextureRecord*
{
    const auto found = m_textures.find(texture.id);
    return found == m_textures.end() ? nullptr : &found->second;
}

void WgpuContext::MarkUsed(TextureRecord& texture)
{
    texture.submission = m_submission;
}

auto WgpuContext::CreateSampler(const TextureSampling& sampling) -> SamplerHandle
{
    const SamplerHandle sampler{m_nextId++};
    m_samplers.emplace(sampler.id, sampling);
    return sampler;
}

void WgpuContext::DestroySampler(SamplerHandle sampler)
{
    m_samplers.erase(sampler.id);
}

auto WgpuContext::Sampling(SamplerHandle sampler) const -> std::optional<TextureSampling>
{
    const auto found = m_samplers.find(sampler.id);
    return found == m_samplers.end() ? std::nullopt : std::optional(found->second);
}

auto WgpuContext::Sampler(const TextureSampling& sampling) -> const wgpu::Sampler&
{
    const bool linear = sampling.filter == FilterMode::Linear;
    const bool repeat = sampling.wrap == WrapMode::Repeat;
    auto& sampler = m_samplerObjects.at((linear ? 1 : 0) + (repeat ? 2 : 0));
    if (sampler == nullptr)
    {
        wgpu::SamplerDescriptor descriptor;
        descriptor.addressModeU = descriptor.addressModeV = repeat ? wgpu::AddressMode::Repeat : wgpu::AddressMode::ClampToEdge;
        // Nobody sets GL's wrap mode for the third axis, whose default this is.
        descriptor.addressModeW = wgpu::AddressMode::Repeat;
        descriptor.magFilter = descriptor.minFilter = linear ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
        descriptor.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
        sampler = m_device.CreateSampler(&descriptor);
    }
    return sampler;
}

auto WgpuContext::BlackTexture(TextureTarget target) -> TextureRecord&
{
    auto& texture = m_blackTextures.at(target == TextureTarget::Texture3D ? 1 : 0);
    if (!texture.Valid())
    {
        constexpr std::array<uint8_t, 4> black{0, 0, 0, 255};
        TextureDesc desc;
        desc.target = target;
        desc.width = desc.height = 1;
        desc.depth = target == TextureTarget::Texture3D ? 1 : 0;
        desc.format = TextureFormat::RGBA8;
        texture = CreateTexture(desc, black.data());
    }
    return m_textures.at(texture.id);
}

// ---- Buffers -------------------------------------------------------------------------------

auto WgpuContext::Acquire(wgpu::BufferUsage usage, uint64_t bytes) -> GpuBuffer
{
    uint64_t capacity = kSmallestBuffer;
    while (capacity < bytes)
    {
        capacity *= 2;
    }
    auto& free = m_freeBuffers[{static_cast<uint64_t>(usage), capacity}];
    if (!free.empty())
    {
        auto buffer = std::move(free.back());
        free.pop_back();
        return buffer;
    }
    wgpu::BufferDescriptor descriptor;
    descriptor.usage = usage;
    descriptor.size = capacity;
    return {m_device.CreateBuffer(&descriptor), capacity, m_nextSerial++, usage};
}

void WgpuContext::Retire(GpuBuffer buffer)
{
    if (buffer.buffer != nullptr)
    {
        m_retiredBuffers.push_back(std::move(buffer));
    }
}

void WgpuContext::Fill(const GpuBuffer& buffer, uint64_t offset, const void* data, size_t bytes)
{
    // Queue writes come in multiples of four bytes. Everything projectM uploads does too; the
    // tail of anything else is padded with zeros.
    const size_t whole = bytes / 4 * 4;
    if (whole > 0)
    {
        m_queue.WriteBuffer(buffer.buffer, offset, data, whole);
    }
    if (whole < bytes)
    {
        std::array<uint8_t, 4> tail{};
        std::memcpy(tail.data(), static_cast<const uint8_t*>(data) + whole, bytes - whole);
        m_queue.WriteBuffer(buffer.buffer, offset + whole, tail.data(), tail.size());
    }
}

namespace {

auto UsageOf(BufferKind kind) -> wgpu::BufferUsage
{
    const auto copies = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc;
    switch (kind)
    {
        case BufferKind::Vertex:
            return copies | wgpu::BufferUsage::Vertex;
        case BufferKind::Index:
            return copies | wgpu::BufferUsage::Index;
        case BufferKind::Uniform:
            return copies | wgpu::BufferUsage::Uniform;
        case BufferKind::PixelPack:
            break;
    }
    return copies;
}

} // anonymous namespace

auto WgpuContext::CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle
{
    const BufferHandle buffer{m_nextId++};
    m_buffers[buffer.id].kind = desc.kind;
    UpdateBuffer(buffer, desc, data);
    return buffer;
}

void WgpuContext::UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data)
{
    auto* record = Buffer(buffer);
    if (record == nullptr)
    {
        return;
    }
    record->bytes = desc.bytes;
    if (record->kind == BufferKind::PixelPack)
    {
        record->reads.clear();
        record->pixels.assign(desc.bytes, 0);
        if (data != nullptr)
        {
            std::memcpy(record->pixels.data(), data, desc.bytes);
        }
        return;
    }
    if (desc.bytes == 0)
    {
        Retire(std::move(record->storage));
        record->storage = {};
        record->indices.clear();
        return;
    }
    // Commands already recorded read the old contents: they keep the old storage.
    if (record->submission == m_submission || record->storage.capacity < desc.bytes)
    {
        Retire(std::move(record->storage));
        record->storage = Acquire(UsageOf(record->kind), desc.bytes);
        record->submission = 0;
    }
    if (record->kind == BufferKind::Index)
    {
        record->indices.assign(desc.bytes / sizeof(uint32_t), 0);
    }
    if (data != nullptr)
    {
        Fill(record->storage, 0, data, desc.bytes);
        if (record->kind == BufferKind::Index)
        {
            std::memcpy(record->indices.data(), data, record->indices.size() * sizeof(uint32_t));
        }
    }
}

void WgpuContext::WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes)
{
    auto* record = Buffer(buffer);
    if (record == nullptr || data == nullptr || bytes == 0 || offset + bytes > record->bytes)
    {
        return;
    }
    if (record->kind == BufferKind::PixelPack)
    {
        std::memcpy(record->pixels.data() + offset, data, bytes);
        return;
    }
    if (record->submission == m_submission && offset < record->usedEnd && offset + bytes > record->usedBegin)
    {
        if (offset == 0 && bytes == record->bytes)
        {
            UpdateBuffer(buffer, {record->kind, bytes}, data);
            return;
        }
        Submit();
    }
    Fill(record->storage, offset, data, bytes);
    if (record->kind == BufferKind::Index)
    {
        std::memcpy(reinterpret_cast<uint8_t*>(record->indices.data()) + offset, data,
                    std::min(bytes, record->indices.size() * sizeof(uint32_t) - offset));
    }
}

void WgpuContext::DestroyBuffer(BufferHandle buffer)
{
    const auto found = m_buffers.find(buffer.id);
    if (found != m_buffers.end())
    {
        Retire(std::move(found->second.storage));
        m_buffers.erase(found);
    }
}

auto WgpuContext::Buffer(BufferHandle buffer) -> BufferRecord*
{
    const auto found = m_buffers.find(buffer.id);
    return found == m_buffers.end() ? nullptr : &found->second;
}

void WgpuContext::MarkUsed(BufferRecord& buffer, size_t begin, size_t end)
{
    if (buffer.submission != m_submission)
    {
        buffer.submission = m_submission;
        buffer.usedBegin = begin;
        buffer.usedEnd = end;
        return;
    }
    buffer.usedBegin = std::min(buffer.usedBegin, begin);
    buffer.usedEnd = std::max(buffer.usedEnd, end);
}

auto WgpuContext::Transient(wgpu::BufferUsage usage, const void* data, size_t bytes) -> GpuBuffer
{
    auto buffer = Acquire(usage | wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc, bytes);
    Fill(buffer, 0, data, bytes);
    Retire(buffer);
    return buffer;
}

auto WgpuContext::ZeroUniforms() -> const GpuBuffer&
{
    if (m_zeroUniforms.buffer == nullptr)
    {
        // The largest uniform binding there is by default; new buffers are zeros.
        m_zeroUniforms = Acquire(UsageOf(BufferKind::Uniform), 65536);
        const std::vector<uint8_t> zeros(m_zeroUniforms.capacity);
        Fill(m_zeroUniforms, 0, zeros.data(), zeros.size());
    }
    return m_zeroUniforms;
}

auto WgpuContext::DefaultAttribute() -> const GpuBuffer&
{
    if (m_defaultAttribute.buffer == nullptr)
    {
        constexpr std::array<float, 4> value{0.0F, 0.0F, 0.0F, 1.0F};
        m_defaultAttribute = Acquire(UsageOf(BufferKind::Vertex), sizeof(value));
        Fill(m_defaultAttribute, 0, value.data(), sizeof(value));
    }
    return m_defaultAttribute;
}

// ---- Readback -----------------------------------------------------------------------------

auto WgpuContext::RecordRead(TextureRecord& source, const Rect& area) -> std::shared_ptr<PixelRead>
{
    auto read = std::make_shared<PixelRead>();
    read->requested = area;
    read->format = source.info.format;
    read->opaque = source.info.opaque;
    read->bytesPerPixel = source.info.bytesPerPixel;
    read->copied = Intersection(area, FullRect(source));
    if (source.texture == nullptr || read->bytesPerPixel == 0 || read->copied.width == 0 || read->copied.height == 0)
    {
        read->state = PixelRead::State::Failed;
        return read;
    }
    read->bytesPerRow = AlignUp(static_cast<uint32_t>(read->copied.width) * read->bytesPerPixel, kCopyRowAlignment);
    read->staging = Acquire(wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst,
                            static_cast<uint64_t>(read->bytesPerRow) * read->copied.height);

    wgpu::TexelCopyTextureInfo from;
    from.texture = source.texture;
    from.origin = {static_cast<uint32_t>(read->copied.x), static_cast<uint32_t>(read->copied.y), 0};
    wgpu::TexelCopyBufferInfo to;
    to.buffer = read->staging.buffer;
    to.layout.bytesPerRow = read->bytesPerRow;
    to.layout.rowsPerImage = static_cast<uint32_t>(read->copied.height);
    const wgpu::Extent3D size{static_cast<uint32_t>(read->copied.width), static_cast<uint32_t>(read->copied.height), 1};
    Encoder().CopyTextureToBuffer(&from, &to, &size);
    MarkUsed(source);
    m_recordedReads.push_back(read);
    return read;
}

#ifdef __EMSCRIPTEN__
void WgpuContext::PollRead(TextureRecord& source, const Rect& area, uint8_t* destination)
{
    auto& polled = m_polledReads[{area.x, area.y, area.width, area.height}];
    polled.pixels.resize(static_cast<size_t>(std::max(area.width, 0)) * static_cast<size_t>(std::max(area.height, 0)) * 4);
    if (polled.read != nullptr && (polled.read->state == PixelRead::State::Mapped || polled.read->state == PixelRead::State::Failed))
    {
        FinishRead(*polled.read, polled.pixels.data());
        polled.read = nullptr;
    }
    if (polled.read == nullptr)
    {
        polled.read = RecordRead(source, area);
    }
    std::memcpy(destination, polled.pixels.data(), polled.pixels.size());
}
#endif

void WgpuContext::StartMap(const std::shared_ptr<PixelRead>& read)
{
    read->state = PixelRead::State::Mapping;
    read->future = read->staging.buffer.MapAsync(
        wgpu::MapMode::Read, 0, static_cast<size_t>(read->staging.capacity), kCallbackMode,
        [read](wgpu::MapAsyncStatus status, wgpu::StringView) {
            read->state = status == wgpu::MapAsyncStatus::Success ? PixelRead::State::Mapped : PixelRead::State::Failed;
        });
}

void WgpuContext::WaitFor(PixelRead& read)
{
    if (read.state == PixelRead::State::Recorded)
    {
        Submit();
    }
    if (read.state == PixelRead::State::Mapping)
    {
#ifdef __EMSCRIPTEN__
        Poll();
#else
        if (m_instance.WaitAny(read.future, UINT64_MAX) != wgpu::WaitStatus::Success)
        {
            while (read.state == PixelRead::State::Mapping && !Lost())
            {
                Poll();
            }
        }
#endif
    }
}

auto WgpuContext::FinishRead(PixelRead& read, uint8_t* destination) -> bool
{
    WaitFor(read);
    const size_t rowBytes = static_cast<size_t>(std::max(read.requested.width, 0)) * 4;
    std::memset(destination, 0, rowBytes * static_cast<size_t>(std::max(read.requested.height, 0)));
    const auto* mapped = read.state == PixelRead::State::Mapped && !Lost()
                             ? static_cast<const uint8_t*>(read.staging.buffer.GetConstMappedRange(0, static_cast<size_t>(read.staging.capacity)))
                             : nullptr;
    if (mapped == nullptr)
    {
        return false;
    }
    const size_t firstRow = static_cast<size_t>(read.copied.y - read.requested.y);
    const size_t firstPixel = static_cast<size_t>(read.copied.x - read.requested.x) * 4;
    for (int row = 0; row < read.copied.height; row++)
    {
        RowToRgba8(read.format, read.opaque, mapped + static_cast<size_t>(row) * read.bytesPerRow, static_cast<uint32_t>(read.copied.width),
                   destination + (firstRow + row) * rowBytes + firstPixel);
    }
    read.staging.buffer.Unmap();
    read.state = PixelRead::State::Taken;
    Retire(std::move(read.staging));
    return true;
}

void WgpuContext::ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination)
{
    auto* record = Buffer(buffer);
    if (record == nullptr || destination == nullptr || bytes == 0 || offset + bytes > record->bytes)
    {
        return;
    }
    if (record->kind == BufferKind::PixelPack)
    {
        for (auto& [at, read] : record->reads)
        {
            FinishRead(*read, record->pixels.data() + at);
        }
        record->reads.clear();
        std::memcpy(destination, record->pixels.data() + offset, bytes);
        return;
    }

    auto read = std::make_shared<PixelRead>();
    const size_t begin = offset / 4 * 4;
    const size_t end = AlignUp<size_t>(offset + bytes, 4);
    read->staging = Acquire(wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst, end - begin);
    Encoder().CopyBufferToBuffer(record->storage.buffer, begin, read->staging.buffer, 0, end - begin);
    MarkUsed(*record, begin, end);
    m_recordedReads.push_back(read);
    WaitFor(*read);
    const auto* mapped = read->state == PixelRead::State::Mapped
                             ? static_cast<const uint8_t*>(read->staging.buffer.GetConstMappedRange(0, end - begin))
                             : nullptr;
    if (mapped == nullptr)
    {
        std::memset(destination, 0, bytes);
        return;
    }
    std::memcpy(destination, mapped + (offset - begin), bytes);
    read->staging.buffer.Unmap();
    Retire(std::move(read->staging));
}

// ---- Render targets -------------------------------------------------------------------------

auto WgpuContext::CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle
{
    const RenderTargetHandle target{m_nextId++};
    m_renderTargets[target.id].desc = desc;
    return target;
}

auto WgpuContext::RenderTarget(RenderTargetHandle target) -> RenderTargetRecord*
{
    const auto found = m_renderTargets.find(target.id);
    return found == m_renderTargets.end() ? nullptr : &found->second;
}

void WgpuContext::DestroyRenderTarget(RenderTargetHandle target)
{
    m_renderTargets.erase(target.id);
}

auto WgpuContext::Attachment(RenderTargetHandle target, AttachmentPoint point) -> TextureRecord*
{
    const auto* record = RenderTarget(target);
    auto* texture = record == nullptr ? nullptr : Texture(record->desc.Attachment(point));
    return texture != nullptr && texture->texture != nullptr ? texture : nullptr;
}

// ---- Copies ------------------------------------------------------------------------------

auto WgpuContext::Utility(UtilityShader shader, wgpu::TextureFormat format, wgpu::ColorWriteMask mask) -> const UtilityPipeline&
{
    auto& cached = m_utilityPipelines[{static_cast<uint8_t>(shader), static_cast<uint32_t>(format), static_cast<uint64_t>(mask)}];
    if (cached.pipeline != nullptr)
    {
        return cached;
    }

    std::string code = shader == UtilityShader::Fill ? kFillShader : kBlitShader;
    const char* output = "color";
    if (shader == UtilityShader::BlitOpaque)
    {
        output = "vec4f(color.rgb, 1.0)";
    }
    else if (shader == UtilityShader::Hdr)
    {
        output = "hdr_output(color)";
        code += kHdrOutputFunctions;
    }
    if (const auto placeholder = code.find("OUTPUT"); placeholder != std::string::npos)
    {
        code.replace(placeholder, 6, output);
    }
    wgpu::ShaderSourceWGSL source;
    source.code = code.c_str();
    wgpu::ShaderModuleDescriptor moduleDescriptor;
    moduleDescriptor.nextInChain = &source;
    const auto module = m_device.CreateShaderModule(&moduleDescriptor);

    std::array<wgpu::BindGroupLayoutEntry, 3> entries;
    for (uint32_t i = 0; i < entries.size(); i++)
    {
        entries.at(i).binding = i;
        entries.at(i).visibility = wgpu::ShaderStage::Fragment | (i == 0 ? wgpu::ShaderStage::Vertex : wgpu::ShaderStage::None);
    }
    entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
    entries[1].texture.sampleType = wgpu::TextureSampleType::Float;
    entries[1].texture.viewDimension = wgpu::TextureViewDimension::e2D;
    entries[2].sampler.type = wgpu::SamplerBindingType::Filtering;
    wgpu::BindGroupLayoutDescriptor layoutDescriptor;
    layoutDescriptor.entryCount = shader == UtilityShader::Fill ? 1 : entries.size();
    layoutDescriptor.entries = entries.data();
    cached.layout = m_device.CreateBindGroupLayout(&layoutDescriptor);
    wgpu::PipelineLayoutDescriptor pipelineLayoutDescriptor;
    pipelineLayoutDescriptor.bindGroupLayoutCount = 1;
    pipelineLayoutDescriptor.bindGroupLayouts = &cached.layout;

    wgpu::ColorTargetState target;
    target.format = format;
    target.writeMask = mask;
    wgpu::FragmentState fragment;
    fragment.module = module;
    fragment.entryPoint = "fs_main";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.layout = m_device.CreatePipelineLayout(&pipelineLayoutDescriptor);
    descriptor.vertex.module = module;
    descriptor.vertex.entryPoint = "vs_main";
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.fragment = &fragment;
    cached.pipeline = m_device.CreateRenderPipeline(&descriptor);
    return cached;
}

void WgpuContext::DrawBlit(TextureRecord& source, const Rect& sourceRect, const wgpu::TextureView& view, wgpu::TextureFormat format, UtilityShader shader,
                           const Rect& destinationRect, const Rect& bounds, FilterMode filter, wgpu::LoadOp load, const std::array<float, 4>& hdr)
{
    const auto& pipeline = Utility(shader, format, wgpu::ColorWriteMask::All);

    // Mirroring the destination is mirroring the source.
    std::array<float, 4> area{static_cast<float>(sourceRect.x), static_cast<float>(sourceRect.y),
                              static_cast<float>(sourceRect.width), static_cast<float>(sourceRect.height)};
    if (destinationRect.width < 0)
    {
        area[0] += area[2];
        area[2] = -area[2];
    }
    if (destinationRect.height < 0)
    {
        area[1] += area[3];
        area[3] = -area[3];
    }
    const auto width = static_cast<float>(source.desc.width);
    const auto height = static_cast<float>(source.desc.height);
    area = {area[0] / width, area[1] / height, area[2] / width, area[3] / height};
    const std::array<std::array<float, 4>, 2> values{area, hdr};
    const auto uniforms = Transient(wgpu::BufferUsage::Uniform, values.data(), sizeof(values));

    std::array<wgpu::BindGroupEntry, 3> entries;
    entries[0].binding = 0;
    entries[0].buffer = uniforms.buffer;
    entries[0].size = sizeof(values);
    entries[1].binding = 1;
    entries[1].textureView = source.view;
    entries[2].binding = 2;
    entries[2].sampler = Sampler({filter, WrapMode::ClampToEdge});
    wgpu::BindGroupDescriptor groupDescriptor;
    groupDescriptor.layout = pipeline.layout;
    groupDescriptor.entryCount = entries.size();
    groupDescriptor.entries = entries.data();
    const auto group = m_device.CreateBindGroup(&groupDescriptor);

    wgpu::RenderPassColorAttachment attachment;
    attachment.view = view;
    attachment.loadOp = load;
    attachment.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor passDescriptor;
    passDescriptor.colorAttachmentCount = 1;
    passDescriptor.colorAttachments = &attachment;

    const auto covered = Normalized(destinationRect);
    const auto visible = Intersection(covered, bounds);
    wgpu::PassTimestampWrites writes;
    TimePass(passDescriptor, writes);
    const auto pass = Encoder().BeginRenderPass(&passDescriptor);
    pass.SetPipeline(pipeline.pipeline);
    pass.SetBindGroup(0, group);
    pass.SetViewport(static_cast<float>(covered.x), static_cast<float>(covered.y), static_cast<float>(covered.width),
                     static_cast<float>(covered.height), 0.0F, 1.0F);
    pass.SetScissorRect(static_cast<uint32_t>(visible.x), static_cast<uint32_t>(visible.y), static_cast<uint32_t>(visible.width),
                        static_cast<uint32_t>(visible.height));
    pass.Draw(3);
    pass.End();
    MarkUsed(source);
}

void WgpuContext::Blit(TextureRecord& source, const Rect& sourceRect, TextureRecord& destination, const Rect& destinationRect, FilterMode filter)
{
    if (sourceRect.width == 0 || sourceRect.height == 0 || destinationRect.width == 0 || destinationRect.height == 0)
    {
        return;
    }
    const auto within = [](const Rect& rect, const TextureRecord& texture) {
        return rect.x >= 0 && rect.y >= 0 && rect.width > 0 && rect.height > 0 && rect.x + rect.width <= texture.desc.width &&
               rect.y + rect.height <= texture.desc.height;
    };
    const bool sameSize = std::abs(sourceRect.width) == std::abs(destinationRect.width) &&
                          std::abs(sourceRect.height) == std::abs(destinationRect.height);
    const bool sameTexture = source.serial == destination.serial;

    if (sameSize && !sameTexture && within(sourceRect, source) && within(destinationRect, destination) &&
        source.info.format == destination.info.format && (source.info.opaque || !destination.info.opaque))
    {
        wgpu::TexelCopyTextureInfo from;
        from.texture = source.texture;
        from.origin = {static_cast<uint32_t>(sourceRect.x), static_cast<uint32_t>(sourceRect.y), 0};
        wgpu::TexelCopyTextureInfo to;
        to.texture = destination.texture;
        to.origin = {static_cast<uint32_t>(destinationRect.x), static_cast<uint32_t>(destinationRect.y), 0};
        const wgpu::Extent3D size{static_cast<uint32_t>(sourceRect.width), static_cast<uint32_t>(sourceRect.height), 1};
        Encoder().CopyTextureToTexture(&from, &to, &size);
        MarkUsed(source);
        MarkUsed(destination);
        return;
    }

    if (sameTexture)
    {
        // Undefined in GL and invalid here: read from a copy.
        TextureRecord copy;
        Allocate(copy, source.desc);
        copy.desc = source.desc;
        Blit(source, FullRect(source), copy, FullRect(source), FilterMode::Nearest);
        Blit(copy, sourceRect, destination, destinationRect, filter);
        return;
    }
    // At the same size every pixel centre is a texel centre, and filtering could only add rounding.
    DrawBlit(source, sourceRect, destination.view, destination.info.format,
             destination.info.opaque ? UtilityShader::BlitOpaque : UtilityShader::Blit, destinationRect, FullRect(destination),
             sameSize ? FilterMode::Nearest : filter, wgpu::LoadOp::Load);
    MarkUsed(destination);
}

auto WgpuContext::Present(TextureRecord& source, WGPUTexture surface, const std::optional<HdrOutput>& hdr) -> bool
{
    if (source.texture == nullptr || surface == nullptr)
    {
        return false;
    }
    const wgpu::Texture texture(surface);
    const Rect from = FullRect(source);
    const Rect to{0, 0, static_cast<int>(texture.GetWidth()), static_cast<int>(texture.GetHeight())};
    const auto parameters = hdr ? std::array<float, 4>{std::max(hdr->peak, 1.0F), hdr->displayP3 ? 1.0F : 0.0F, hdr->premultipliedAlpha ? 1.0F : 0.0F, 0.0F}
                                : std::array<float, 4>{};
    DrawBlit(source, from, texture.CreateView(), texture.GetFormat(), hdr ? UtilityShader::Hdr : UtilityShader::Blit,
             {0, to.height, to.width, -to.height}, to, from == to ? FilterMode::Nearest : FilterMode::Linear, wgpu::LoadOp::Clear, parameters);
    Submit();
    return !Lost();
}

void WgpuContext::ClearArea(TextureRecord& target, const Rect& area, const std::array<float, 4>& color, wgpu::ColorWriteMask mask)
{
    const auto visible = Intersection(area, FullRect(target));
    if (target.info.opaque)
    {
        mask &= ~wgpu::ColorWriteMask::Alpha;
    }
    if (visible.width == 0 || visible.height == 0 || mask == wgpu::ColorWriteMask::None)
    {
        return;
    }
    const auto& pipeline = Utility(UtilityShader::Fill, target.info.format, mask);
    const auto uniforms = Transient(wgpu::BufferUsage::Uniform, color.data(), sizeof(color));
    wgpu::BindGroupEntry entry;
    entry.binding = 0;
    entry.buffer = uniforms.buffer;
    entry.size = sizeof(color);
    wgpu::BindGroupDescriptor groupDescriptor;
    groupDescriptor.layout = pipeline.layout;
    groupDescriptor.entryCount = 1;
    groupDescriptor.entries = &entry;
    const auto group = m_device.CreateBindGroup(&groupDescriptor);

    wgpu::RenderPassColorAttachment attachment;
    attachment.view = target.view;
    attachment.loadOp = wgpu::LoadOp::Load;
    attachment.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor passDescriptor;
    passDescriptor.colorAttachmentCount = 1;
    passDescriptor.colorAttachments = &attachment;
    wgpu::PassTimestampWrites writes;
    TimePass(passDescriptor, writes);
    const auto pass = Encoder().BeginRenderPass(&passDescriptor);
    pass.SetPipeline(pipeline.pipeline);
    pass.SetBindGroup(0, group);
    pass.SetScissorRect(static_cast<uint32_t>(visible.x), static_cast<uint32_t>(visible.y), static_cast<uint32_t>(visible.width),
                        static_cast<uint32_t>(visible.height));
    pass.Draw(3);
    pass.End();
    MarkUsed(target);
}

// ---- Programs ----------------------------------------------------------------------------

auto WgpuContext::CreateProgram() -> ProgramHandle
{
    const ProgramHandle program{m_nextId++};
    m_programs[program.id].serial = m_nextSerial++;
    return program;
}

void WgpuContext::DestroyProgram(ProgramHandle program)
{
    m_programs.erase(program.id);
}

auto WgpuContext::Program(ProgramHandle program) -> ProgramRecord*
{
    const auto found = m_programs.find(program.id);
    return found == m_programs.end() ? nullptr : &found->second;
}

auto WgpuContext::CompileStage(std::string_view wgsl, WgslStage stage, const char* label) -> std::shared_ptr<ProgramRecord::Stage>
{
    auto result = std::make_shared<ProgramRecord::Stage>();
    result->interface = ReadWgslInterface(wgsl, stage);
    if (result->interface.entryPoint.empty())
    {
        result->error = stage == WgslStage::Vertex ? "the WGSL has no @vertex function" : "the WGSL has no @fragment function";
        result->complete = true;
        return result;
    }
    wgpu::ShaderSourceWGSL source;
    source.code = wgpu::StringView(wgsl.data(), wgsl.size());
    wgpu::ShaderModuleDescriptor descriptor;
    descriptor.nextInChain = &source;
    descriptor.label = label != nullptr ? label : "";
    // The compilation info has the errors; the scope keeps them out of the device's error callback.
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    result->module = m_device.CreateShaderModule(&descriptor);
    m_device.PopErrorScope(kCallbackMode, [](wgpu::PopErrorScopeStatus, wgpu::ErrorType, wgpu::StringView) {});
    result->future = result->module.GetCompilationInfo(kCallbackMode, [result](wgpu::CompilationInfoRequestStatus status, const wgpu::CompilationInfo* info) {
        for (size_t i = 0; status == wgpu::CompilationInfoRequestStatus::Success && i < info->messageCount; i++)
        {
            const auto& message = info->messages[i];
            if (message.type == wgpu::CompilationMessageType::Error)
            {
                result->error += std::to_string(message.lineNum) + ":" + std::to_string(message.linePos) + ": " + ToString(message.message) + "\n";
            }
        }
        result->complete = true;
    });
    return result;
}

void WgpuContext::WaitFor(ProgramRecord::Stage& stage)
{
    Wait(stage.future, stage.complete);
}

void WgpuContext::Link(ProgramRecord& program, const BindGroupLayoutDesc& layout)
{
    program.groups.clear();
    const auto add = [&](const ProgramRecord::Stage& stage) {
        for (const auto& declaration : stage.interface.bindings)
        {
            ProgramRecord::Binding binding{declaration, 0};
            if (declaration.kind == WgslBinding::Kind::UniformBuffer)
            {
                binding.index = -1;
                for (const auto& block : layout.uniformBlocks)
                {
                    if (block.name == declaration.name)
                    {
                        binding.index = block.slot;
                    }
                }
            }
            else
            {
                // A sampler no layout names reads unit 0, GL's initial value.
                binding.index = std::max(layout.UnitOf(declaration.name), 0);
            }
            if (program.groups.size() <= declaration.group)
            {
                program.groups.resize(declaration.group + 1);
            }
            program.groups.at(declaration.group).push_back(std::move(binding));
        }
    };
    add(*program.vertex);
    add(*program.fragment);

    const auto isFragment = [&](const ProgramRecord::Binding& binding) {
        const auto& bindings = program.fragment->interface.bindings;
        return std::any_of(bindings.begin(), bindings.end(), [&](const WgslBinding& other) {
            return other.group == binding.declaration.group && other.binding == binding.declaration.binding;
        });
    };
    program.groupLayouts.clear();
    for (auto& group : program.groups)
    {
        std::sort(group.begin(), group.end(), [](const auto& a, const auto& b) {
            return a.declaration.binding < b.declaration.binding;
        });
        std::vector<wgpu::BindGroupLayoutEntry> entries;
        for (const auto& binding : group)
        {
            wgpu::BindGroupLayoutEntry entry;
            entry.binding = binding.declaration.binding;
            entry.visibility = isFragment(binding) ? wgpu::ShaderStage::Fragment : wgpu::ShaderStage::Vertex;
            switch (binding.declaration.kind)
            {
                case WgslBinding::Kind::UniformBuffer:
                    entry.buffer.type = wgpu::BufferBindingType::Uniform;
                    entry.buffer.hasDynamicOffset = true;
                    break;
                case WgslBinding::Kind::Texture2D:
                case WgslBinding::Kind::Texture3D:
                    entry.texture.sampleType = wgpu::TextureSampleType::Float;
                    entry.texture.viewDimension = binding.declaration.kind == WgslBinding::Kind::Texture3D ? wgpu::TextureViewDimension::e3D
                                                                                                          : wgpu::TextureViewDimension::e2D;
                    break;
                case WgslBinding::Kind::Sampler:
                    entry.sampler.type = wgpu::SamplerBindingType::Filtering;
                    break;
            }
            entries.push_back(entry);
        }
        wgpu::BindGroupLayoutDescriptor descriptor;
        descriptor.entryCount = entries.size();
        descriptor.entries = entries.data();
        program.groupLayouts.push_back(m_device.CreateBindGroupLayout(&descriptor));
    }
    wgpu::PipelineLayoutDescriptor descriptor;
    descriptor.bindGroupLayoutCount = program.groupLayouts.size();
    descriptor.bindGroupLayouts = program.groupLayouts.data();
    program.pipelineLayout = m_device.CreatePipelineLayout(&descriptor);
    // Pipelines and bind groups made for an earlier link do not fit this one.
    program.serial = m_nextSerial++;
    program.linked = true;
}

auto WgpuContext::BindGroup(const wgpu::BindGroupLayout& layout, const std::vector<wgpu::BindGroupEntry>& entries, std::vector<uint64_t> key)
    -> const wgpu::BindGroup&
{
    auto& cached = m_bindGroups[std::move(key)];
    if (cached.group == nullptr)
    {
        wgpu::BindGroupDescriptor descriptor;
        descriptor.layout = layout;
        descriptor.entryCount = entries.size();
        descriptor.entries = entries.data();
        cached.group = m_device.CreateBindGroup(&descriptor);
    }
    cached.submission = m_submission;
    return cached.group;
}

auto WgpuContext::CreatePipeline(const wgpu::RenderPipelineDescriptor& descriptor) -> CheckedPipeline
{
    CheckedPipeline result;
    result.error = std::make_shared<std::string>();
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    result.pipeline = m_device.CreateRenderPipeline(&descriptor);
    auto done = std::make_shared<bool>(false);
    const auto future = m_device.PopErrorScope(kCallbackMode, [error = result.error, done, status = m_status](wgpu::PopErrorScopeStatus, wgpu::ErrorType type, wgpu::StringView message) {
        if (type != wgpu::ErrorType::NoError)
        {
            *error = ToString(message);
            status->OnError("pipeline error", *error);
        }
        *done = true;
    });
    Wait(future, *done);
    return result;
}

// ---- Fences ------------------------------------------------------------------------------

auto WgpuContext::CreateFence() -> FenceHandle
{
    auto fence = std::make_shared<FenceRecord>();
    fence->reads = m_recordedReads;
    Submit();
    m_queue.OnSubmittedWorkDone(kCallbackMode, [fence](wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
        fence->failed = status != wgpu::QueueWorkDoneStatus::Success;
        fence->done = true;
    });
    const uintptr_t id = m_nextId++;
    m_fences.emplace(id, std::move(fence));
    return {id};
}

auto WgpuContext::PollFence(FenceHandle fence) -> FenceStatus
{
    const auto found = m_fences.find(fence.id);
    if (found == m_fences.end())
    {
        return FenceStatus::Failed;
    }
    Poll();
    const auto& record = *found->second;
    if (record.failed || Lost())
    {
        return FenceStatus::Failed;
    }
    const bool mapped = std::none_of(record.reads.begin(), record.reads.end(), [](const auto& read) {
        return read->state == PixelRead::State::Recorded || read->state == PixelRead::State::Mapping;
    });
    return record.done && mapped ? FenceStatus::Signaled : FenceStatus::Pending;
}

void WgpuContext::DestroyFence(FenceHandle fence)
{
    m_fences.erase(fence.id);
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
