#include "Renderer/Device/Wgpu/WgpuCommandList.hpp"

#include "Renderer/Device/ResourceStateTracker.hpp"
#include "Renderer/Device/Wgpu/WgpuDevice.hpp"

#include <Logging.hpp>

#include <algorithm>
#include <limits>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

namespace {

auto PassName(const RenderPassDesc& pass) -> std::string
{
    return pass.label != nullptr ? pass.label : "unnamed";
}

auto ToWriteMask(const std::array<bool, 4>& mask) -> wgpu::ColorWriteMask
{
    auto result = wgpu::ColorWriteMask::None;
    result |= mask[0] ? wgpu::ColorWriteMask::Red : wgpu::ColorWriteMask::None;
    result |= mask[1] ? wgpu::ColorWriteMask::Green : wgpu::ColorWriteMask::None;
    result |= mask[2] ? wgpu::ColorWriteMask::Blue : wgpu::ColorWriteMask::None;
    result |= mask[3] ? wgpu::ColorWriteMask::Alpha : wgpu::ColorWriteMask::None;
    return result;
}

/**
 * @brief The indices that draw @a count vertices of a line loop as a strip, or of a triangle fan
 *        as a list. @a source: the index buffer the vertices come from, empty to count from 0.
 */
auto ConvertIndices(PrimitiveType topology, std::span<const uint32_t> source, int count) -> std::vector<uint32_t>
{
    const auto index = [&](int i) {
        return source.empty() ? static_cast<uint32_t>(i) : source[static_cast<size_t>(i)];
    };
    std::vector<uint32_t> indices;
    if (topology == PrimitiveType::LineLoop)
    {
        indices.reserve(static_cast<size_t>(count) + 1);
        for (int i = 0; i < count; i++)
        {
            indices.push_back(index(i));
        }
        if (count > 1)
        {
            indices.push_back(index(0));
        }
        return indices;
    }
    indices.reserve(static_cast<size_t>(std::max(count - 2, 0)) * 3);
    for (int i = 1; i + 1 < count; i++)
    {
        indices.insert(indices.end(), {index(0), index(i), index(i + 1)});
    }
    return indices;
}

} // anonymous namespace

WgpuCommandList::WgpuCommandList(WgpuDevice& device, WgpuContext& context, ResourceStateTracker& tracker)
    : m_device(device)
    , m_context(context)
    , m_tracker(tracker)
{
}

WgpuCommandList::~WgpuCommandList()
{
    // The context outlives its devices and must not call back into this one.
    SuspendPass();
}

void WgpuCommandList::WarnOnce(const std::string& message)
{
    if (m_warnings.insert(message).second)
    {
        LOG_WARN("[RenderDevice] " + message);
    }
}

// ---- Passes ------------------------------------------------------------------------------

void WgpuCommandList::BeginRenderPass(const RenderPassDesc& pass)
{
    if (m_pass)
    {
        m_tracker.OnPassViolation("BeginRenderPass(" + PassName(pass) + ") while pass " + PassName(*m_pass) + " is open");
        EndRenderPass();
    }
    m_tracker.OnBindRenderTarget(TargetBinding::Draw, pass.target);
    m_pass = pass;
    m_tracker.OnBeginRenderPass(pass);
    if (pass.viewport)
    {
        m_viewport = pass.viewport;
    }

    m_attachments.clear();
    m_depthStencil = {};
    m_depthStencilClears = 0;
    m_passArea = {0, 0, std::numeric_limits<int>::max(), std::numeric_limits<int>::max()};
    const auto addArea = [this](const TextureRecord& texture) {
        m_passArea.width = std::min(m_passArea.width, texture.desc.width);
        m_passArea.height = std::min(m_passArea.height, texture.desc.height);
    };
    if (!pass.target.Valid())
    {
        WarnOnce("Drawing to render target 0; skipped. WebGPU has no default framebuffer: render into a target of the context.");
    }
    if (const auto* target = m_context.RenderTarget(pass.target))
    {
        // Fragment output n writes colour slot n. The slots before the last texture that have none
        // are gaps: an invalid handle here, a null attachment in the wgpu pass.
        for (size_t slot = 0; slot < target->desc.color.size(); slot++)
        {
            const auto handle = target->desc.color.at(slot);
            const auto* texture = m_context.Texture(handle);
            if (texture != nullptr && texture->texture != nullptr)
            {
                m_attachments.resize(slot);
                m_attachments.push_back({handle});
                addArea(*texture);
            }
        }
        for (const auto handle : {target->desc.depthStencil, target->desc.depth, target->desc.stencil})
        {
            const auto* texture = m_context.Texture(handle);
            if (texture != nullptr && texture->texture != nullptr && IsDepthOrStencil(texture->desc.format))
            {
                m_depthStencil = handle;
                addArea(*texture);
                break;
            }
        }
    }
    if (m_attachments.empty() && !m_depthStencil.Valid())
    {
        m_passArea = {};
    }
    if (pass.load == LoadOp::Clear)
    {
        Clear(ClearColor, pass.clearColor);
    }
}

void WgpuCommandList::EndRenderPass()
{
    if (!m_pass)
    {
        m_tracker.OnPassViolation("EndRenderPass() without an open pass");
        m_tracker.OnEndRenderPass();
        return;
    }
    const bool clears = m_depthStencilClears != 0 || std::any_of(m_attachments.begin(), m_attachments.end(), [](const Attachment& attachment) {
                            return attachment.clear;
                        });
    if (clears)
    {
        // A pass that only clears still has to happen.
        OpenPass();
    }
    SuspendPass();
    m_pass.reset();
    m_attachments.clear();
    m_tracker.OnEndRenderPass();
}

auto WgpuCommandList::CurrentRenderPass() const -> const RenderPassDesc*
{
    return m_pass ? &*m_pass : nullptr;
}

void WgpuCommandList::SuspendPass()
{
    if (m_encoder != nullptr)
    {
        m_encoder.End();
        m_encoder = nullptr;
        m_setPipeline = nullptr;
        m_context.OnPassEnded(*this);
    }
}

auto WgpuCommandList::OpenPass() -> bool
{
    if (m_encoder != nullptr)
    {
        return true;
    }
    if (m_passArea.width <= 0 || m_passArea.height <= 0)
    {
        return false;
    }

    std::array<wgpu::RenderPassColorAttachment, RenderTargetDesc::MaxColorAttachments> colors;
    for (size_t i = 0; i < m_attachments.size(); i++)
    {
        auto& attachment = m_attachments.at(i);
        if (!attachment.texture.Valid())
        {
            continue; // A gap: the descriptor's view stays null.
        }
        auto* texture = m_context.Texture(attachment.texture);
        if (texture == nullptr || texture->texture == nullptr)
        {
            return false;
        }
        auto& color = colors.at(i);
        color.view = texture->view;
        color.loadOp = attachment.clear ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
        color.storeOp = wgpu::StoreOp::Store;
        const auto& value = attachment.clearColor;
        color.clearValue = {value[0], value[1], value[2], texture->info.opaque ? 1.0F : value[3]};
    }

    wgpu::RenderPassDescriptor descriptor;
    descriptor.label = m_pass->label != nullptr ? m_pass->label : "";
    descriptor.colorAttachmentCount = m_attachments.size();
    descriptor.colorAttachments = colors.data();
    wgpu::RenderPassDepthStencilAttachment depthStencil;
    if (auto* texture = m_context.Texture(m_depthStencil))
    {
        depthStencil.view = texture->view;
        if (texture->desc.format != TextureFormat::Stencil8)
        {
            depthStencil.depthLoadOp = (m_depthStencilClears & ClearDepth) != 0 ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
            depthStencil.depthStoreOp = wgpu::StoreOp::Store;
            depthStencil.depthClearValue = 1.0F;
        }
        if (texture->desc.format != TextureFormat::Depth24)
        {
            depthStencil.stencilLoadOp = (m_depthStencilClears & ClearStencil) != 0 ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
            depthStencil.stencilStoreOp = wgpu::StoreOp::Store;
        }
        descriptor.depthStencilAttachment = &depthStencil;
    }

    m_encoder = m_context.BeginPass(*this, descriptor);
    for (auto& attachment : m_attachments)
    {
        attachment.clear = false;
        if (auto* texture = m_context.Texture(attachment.texture))
        {
            m_context.MarkUsed(*texture);
        }
    }
    if (auto* texture = m_context.Texture(m_depthStencil))
    {
        m_context.MarkUsed(*texture);
    }
    m_depthStencilClears = 0;
    return true;
}

void WgpuCommandList::SetViewport(const Rect& viewport)
{
    m_viewport = viewport;
}

auto WgpuCommandList::Viewport() -> Rect
{
    return m_viewport.value_or(Rect{});
}

void WgpuCommandList::Clear(uint8_t clearMask, const std::array<float, 4>& color)
{
    m_tracker.OnClear();
    if (!m_pass)
    {
        return;
    }
    SuspendPass();
    if ((clearMask & ClearColor) != 0)
    {
        for (auto& attachment : m_attachments)
        {
            if (!attachment.texture.Valid())
            {
                continue;
            }
            if (m_pass->scissor)
            {
                if (attachment.clear)
                {
                    OpenPass();
                }
                m_context.ClearArea(*m_context.Texture(attachment.texture), *m_pass->scissor, color, wgpu::ColorWriteMask::All);
                continue;
            }
            attachment.clear = true;
            attachment.clearColor = color;
        }
    }
    if (m_depthStencil.Valid())
    {
        m_depthStencilClears |= clearMask & (ClearDepth | ClearStencil);
    }
}

void WgpuCommandList::ClearColorAttachment(int drawBuffer, const std::array<float, 4>& color, const std::array<bool, 4>& writeMask)
{
    m_tracker.OnClear();
    if (!m_pass || drawBuffer < 0 || static_cast<size_t>(drawBuffer) >= m_attachments.size())
    {
        return;
    }
    auto& attachment = m_attachments.at(static_cast<size_t>(drawBuffer));
    if (!attachment.texture.Valid())
    {
        return;
    }
    const bool whole = writeMask == std::array<bool, 4>{true, true, true, true} && !m_pass->scissor;
    if (!whole && attachment.clear)
    {
        // An earlier clear of the whole attachment comes first.
        OpenPass();
    }
    SuspendPass();
    if (whole)
    {
        attachment.clear = true;
        attachment.clearColor = color;
        return;
    }
    m_context.ClearArea(*m_context.Texture(attachment.texture), m_pass->scissor.value_or(m_passArea), color, ToWriteMask(writeMask));
}

// ---- Pipelines and bindings -----------------------------------------------------------------

void WgpuCommandList::SetPipeline(PipelineHandle pipeline)
{
    const auto* desc = m_device.Pipeline(pipeline);
    if (desc == nullptr)
    {
        WarnOnce("SetPipeline() with an unknown or destroyed pipeline; the draws that follow are skipped.");
        m_pipeline = {};
        return;
    }
    m_pipeline = pipeline;
    m_tracker.OnSetProgram(desc->shader);
}

void WgpuCommandList::BindUniformBuffer(int slot, BufferHandle buffer, size_t offset, size_t size)
{
    if (slot >= 0 && slot < UniformSlots)
    {
        m_uniforms.at(slot) = {buffer, offset, size};
    }
}

void WgpuCommandList::SetBindGroup(BindGroupHandle group, std::span<const uint32_t> dynamicOffsets)
{
    if (const auto* desc = m_device.BindGroup(group))
    {
        SetBindGroup(*desc, dynamicOffsets);
    }
}

void WgpuCommandList::SetBindGroup(const BindGroupDesc& group, std::span<const uint32_t> dynamicOffsets)
{
    for (uint8_t i = 0; i < group.textureCount; i++)
    {
        const auto& binding = group.textures.at(i);
        if (binding.unit < 0 || binding.unit >= TextureUnits)
        {
            continue;
        }
        auto& unit = m_units.at(binding.unit);
        (binding.target == TextureTarget::Texture3D ? unit.texture3D : unit.texture2D) = binding.texture;
        unit.sampler = binding.sampler;
        m_tracker.OnBindTexture(binding.unit, binding.target, binding.texture);
    }
    size_t dynamic = 0;
    for (uint8_t i = 0; i < group.uniformBufferCount; i++)
    {
        const auto& binding = group.uniformBuffers.at(i);
        size_t offset = binding.offset;
        if (binding.dynamicOffset)
        {
            offset = dynamic < dynamicOffsets.size() ? dynamicOffsets[dynamic] : 0;
            dynamic++;
        }
        BindUniformBuffer(binding.slot, binding.buffer, offset, binding.size);
    }
}

void WgpuCommandList::Reset()
{
    if (m_pass)
    {
        m_tracker.OnPassViolation("frame ended inside pass " + PassName(*m_pass));
        EndRenderPass();
    }
    m_pipeline = {};
    m_vertexInput = {};
    m_units = {};
    m_uniforms = {};
}

void WgpuCommandList::OnProgramDestroyed()
{
    if (m_device.Pipeline(m_pipeline) == nullptr)
    {
        m_pipeline = {};
    }
}

void WgpuCommandList::OnVertexInputDestroyed(VertexInputHandle input)
{
    if (m_vertexInput == input)
    {
        m_vertexInput = {};
    }
}

auto WgpuCommandList::SamplesAttachment(const ProgramRecord& program) -> bool
{
    for (const auto& group : program.groups)
    {
        for (const auto& binding : group)
        {
            if (binding.declaration.kind != WgslBinding::Kind::Texture2D)
            {
                continue;
            }
            const auto texture = m_units.at(binding.index).texture2D;
            for (const auto& attachment : m_attachments)
            {
                if (attachment.texture.Valid() && attachment.texture == texture)
                {
                    return true;
                }
            }
        }
    }
    return false;
}

void WgpuCommandList::SetBindGroups(const ProgramRecord& program)
{
    for (size_t index = 0; index < program.groups.size(); index++)
    {
        const auto& bindings = program.groups.at(index);
        std::vector<wgpu::BindGroupEntry> entries;
        std::vector<uint64_t> key{program.serial, index};
        std::vector<uint32_t> offsets;
        for (const auto& binding : bindings)
        {
            wgpu::BindGroupEntry entry;
            entry.binding = binding.declaration.binding;
            switch (binding.declaration.kind)
            {
                case WgslBinding::Kind::UniformBuffer: {
                    const auto range = binding.index >= 0 && binding.index < UniformSlots ? m_uniforms.at(binding.index) : UniformRange{};
                    auto* record = m_context.Buffer(range.buffer);
                    const GpuBuffer* storage = &m_context.ZeroUniforms();
                    uint64_t size = storage->capacity;
                    uint32_t offset = 0;
                    if (record != nullptr && record->storage.buffer != nullptr && range.offset < record->storage.capacity)
                    {
                        storage = &record->storage;
                        // A WGSL block ends at a multiple of its largest member's alignment, as std140 blocks do.
                        size = std::min<uint64_t>((range.size + 15) / 16 * 16, storage->capacity - range.offset);
                        offset = static_cast<uint32_t>(range.offset);
                        m_context.MarkUsed(*record, range.offset, range.offset + static_cast<size_t>(size));
                    }
                    entry.buffer = storage->buffer;
                    entry.size = size;
                    key.insert(key.end(), {storage->serial, size});
                    offsets.push_back(offset);
                    break;
                }
                case WgslBinding::Kind::Texture2D:
                case WgslBinding::Kind::Texture3D: {
                    const bool volume = binding.declaration.kind == WgslBinding::Kind::Texture3D;
                    const auto& unit = m_units.at(binding.index);
                    auto* record = m_context.Texture(volume ? unit.texture3D : unit.texture2D);
                    const auto target = volume ? TextureTarget::Texture3D : TextureTarget::Texture2D;
                    if (record == nullptr || record->texture == nullptr || record->desc.target != target)
                    {
                        record = &m_context.BlackTexture(target);
                    }
                    m_context.MarkUsed(*record);
                    entry.textureView = record->view;
                    key.push_back(record->serial);
                    break;
                }
                case WgslBinding::Kind::Sampler: {
                    const auto& unit = m_units.at(binding.index);
                    auto sampling = m_context.Sampling(unit.sampler);
                    if (!sampling)
                    {
                        // The texture's own parameters; GL's initial ones filter and repeat.
                        const auto* record = m_context.Texture(unit.texture2D.Valid() ? unit.texture2D : unit.texture3D);
                        sampling = record != nullptr && record->desc.sampling ? *record->desc.sampling : TextureSampling{FilterMode::Linear, WrapMode::Repeat};
                    }
                    entry.sampler = m_context.Sampler(*sampling);
                    key.push_back((sampling->filter == FilterMode::Linear ? 1U : 0U) | (sampling->wrap == WrapMode::Repeat ? 2U : 0U));
                    break;
                }
            }
            entries.push_back(entry);
        }
        m_encoder.SetBindGroup(static_cast<uint32_t>(index), m_context.BindGroup(program.groupLayouts.at(index), entries, std::move(key)),
                               offsets.size(), offsets.data());
    }
}

// ---- Draws ------------------------------------------------------------------------------

void WgpuCommandList::SetVertexInput(VertexInputHandle input)
{
    m_vertexInput = input;
}

void WgpuCommandList::Draw(int first, int count)
{
    DrawVertices("Draw", first, count, false);
}

void WgpuCommandList::DrawIndexed(int count)
{
    DrawVertices("DrawIndexed", 0, count, true);
}

void WgpuCommandList::DrawInstanced(int first, int count, int instances)
{
    DrawVertices("DrawInstanced", first, count, false, instances);
}

auto WgpuCommandList::SetVertexBuffers(const PipelineDesc& pipeline, const VertexInputDesc& input, const ProgramRecord& program,
                                       uint32_t validSlots, int first, int count, bool indexed, int instances) -> bool
{
    uint32_t slot = 0;
    uint32_t provided = 0;
    uint32_t usedSlots = 0;
    for (int i = 0; i < pipeline.vertexLayout.attributeCount; i++)
    {
        const auto& attribute = pipeline.vertexLayout.attributes.at(i);
        if ((validSlots & (1U << attribute.buffer)) != 0)
        {
            provided |= 1U << attribute.location;
            usedSlots |= 1U << attribute.buffer;
        }
    }
    for (int buffer = 0; buffer < VertexLayout::MaxBuffers; buffer++)
    {
        if ((usedSlots & (1U << static_cast<uint32_t>(buffer))) == 0)
        {
            continue;
        }
        auto& record = *m_context.Buffer(input.vertexBuffers.at(buffer));
        const bool instanced = pipeline.vertexLayout.stepModes.at(buffer) == VertexStepMode::Instance;
        const size_t stride = pipeline.vertexLayout.strides.at(buffer);
        const size_t elements = instanced ? static_cast<size_t>(instances) : static_cast<size_t>(first) + count;
        if ((instanced ? instances > 1 : !indexed) && elements * stride > record.bytes)
        {
            WarnOnce("Draw past the end of a vertex buffer; skipped.");
            return false;
        }
        m_encoder.SetVertexBuffer(slot++, record.storage.buffer, 0, record.storage.capacity);
        m_context.MarkUsed(record, 0, record.bytes);
    }
    if ((program.vertex->interface.inputLocations & ~provided) != 0)
    {
        m_encoder.SetVertexBuffer(slot++, m_context.DefaultAttribute().buffer);
    }
    m_nextVertexBuffer = slot;
    return true;
}

void WgpuCommandList::DrawVertices(const char* call, int first, int count, bool indexed, int instances)
{
    const auto* pipeline = m_device.Pipeline(m_pipeline);
    if (pipeline == nullptr)
    {
        WarnOnce(std::string(call) + "() without a pipeline; skipped.");
        return;
    }
    const auto* input = m_device.FindVertexInput(m_vertexInput);
    if (input == nullptr)
    {
        WarnOnce("Draw without a vertex input; skipped.");
        return;
    }
    m_tracker.OnDraw();
    const auto* program = m_context.Program(pipeline->shader);
    if (!m_pass || count <= 0 || instances <= 0 || program == nullptr || !program->linked || m_passArea.width <= 0 || m_passArea.height <= 0)
    {
        return;
    }
    if (SamplesAttachment(*program))
    {
        // Undefined in GL; WebGPU would drop every command of the frame.
        WarnOnce("Draw samples a texture of the target it draws to; skipped.");
        return;
    }

    // Line loops and triangle fans do not exist: they are drawn as strips and lists, indexed.
    const bool converted = pipeline->topology == PrimitiveType::LineLoop || pipeline->topology == PrimitiveType::TriangleFan;
    auto* indexBuffer = indexed ? m_context.Buffer(input->indexBuffer) : nullptr;
    if (indexed && (indexBuffer == nullptr || indexBuffer->storage.buffer == nullptr || static_cast<size_t>(count) > indexBuffer->indices.size()))
    {
        WarnOnce("DrawIndexed() past the end of the index buffer; skipped.");
        return;
    }
    bool expandPoints = pipeline->topology == PrimitiveType::Points && program->vertex->interface.expandsPoints;
    if (expandPoints && indexed)
    {
        // Instances have no index buffer. projectM's meshes index their vertices in order; points
        // that are not are drawn a pixel large.
        const auto& order = indexBuffer->indices;
        for (int i = 1; i < count && expandPoints; i++)
        {
            expandPoints = order.at(static_cast<size_t>(i)) == order.front() + static_cast<uint32_t>(i);
        }
        if (expandPoints)
        {
            first = static_cast<int>(order.front());
            indexed = false;
        }
    }
    GpuBuffer indices;
    auto indexCount = static_cast<uint32_t>(count);
    if (converted)
    {
        const auto list = ConvertIndices(pipeline->topology, indexed ? std::span<const uint32_t>(indexBuffer->indices) : std::span<const uint32_t>{}, count);
        if (list.empty())
        {
            return;
        }
        indices = m_context.Transient(wgpu::BufferUsage::Index, list.data(), list.size() * sizeof(uint32_t));
        indexCount = static_cast<uint32_t>(list.size());
    }
    else if (indexed)
    {
        indices = indexBuffer->storage;
        m_context.MarkUsed(*indexBuffer, 0, indexBuffer->bytes);
    }

    WgpuDevice::PipelineVariant variant;
    variant.program = program->serial;
    variant.expandPoints = expandPoints;
    for (size_t i = 0; i < m_attachments.size(); i++)
    {
        const auto attachment = m_attachments.at(i).texture;
        if (!attachment.Valid())
        {
            variant.colorFormats.push_back(wgpu::TextureFormat::Undefined);
            continue;
        }
        const auto* texture = m_context.Texture(attachment);
        if (texture == nullptr)
        {
            return;
        }
        variant.colorFormats.push_back(texture->info.format);
        variant.opaqueTargets |= texture->info.opaque ? 1U << i : 0U;
    }
    if (const auto* texture = m_context.Texture(m_depthStencil))
    {
        variant.depthStencilFormat = texture->info.format;
    }
    for (int slot = 0; slot < VertexLayout::MaxBuffers; slot++)
    {
        const auto* record = m_context.Buffer(input->vertexBuffers.at(slot));
        if (record != nullptr && record->storage.buffer != nullptr)
        {
            variant.vertexSlots |= 1U << static_cast<uint32_t>(slot);
        }
    }
    const auto renderPipeline = m_device.RenderPipeline(m_pipeline, variant);
    if (renderPipeline == nullptr || !OpenPass())
    {
        return;
    }

    if (m_setPipeline.Get() != renderPipeline.Get())
    {
        m_encoder.SetPipeline(renderPipeline);
        m_setPipeline = renderPipeline;
    }
    if (!SetVertexBuffers(*pipeline, *input, *program, variant.vertexSlots, first, count, indexed, instances))
    {
        return;
    }
    SetBindGroups(*program);

    const auto viewport = m_viewport.value_or(m_passArea);
    m_encoder.SetViewport(static_cast<float>(viewport.x), static_cast<float>(viewport.y), static_cast<float>(viewport.width),
                          static_cast<float>(viewport.height), 0.0F, 1.0F);
    const auto scissor = m_pass->scissor.value_or(m_passArea);
    const int left = std::clamp(scissor.x, 0, m_passArea.width);
    const int bottom = std::clamp(scissor.y, 0, m_passArea.height);
    const int right = std::clamp(scissor.x + scissor.width, left, m_passArea.width);
    const int top = std::clamp(scissor.y + scissor.height, bottom, m_passArea.height);
    m_encoder.SetScissorRect(static_cast<uint32_t>(left), static_cast<uint32_t>(bottom), static_cast<uint32_t>(right - left),
                             static_cast<uint32_t>(top - bottom));

    if (expandPoints)
    {
        const std::array<float, 2> pixel{1.0F / static_cast<float>(viewport.width), 1.0F / static_cast<float>(viewport.height)};
        const auto buffer = m_context.Transient(wgpu::BufferUsage::Vertex, pixel.data(), sizeof(pixel));
        m_encoder.SetVertexBuffer(m_nextVertexBuffer, buffer.buffer, 0, sizeof(pixel));
        m_encoder.Draw(4, static_cast<uint32_t>(count), 0, static_cast<uint32_t>(first));
        return;
    }
    if (indexed || converted)
    {
        m_encoder.SetIndexBuffer(indices.buffer, wgpu::IndexFormat::Uint32, 0, indices.capacity);
        m_encoder.DrawIndexed(indexCount, 1, 0, indexed ? 0 : first);
        return;
    }
    m_encoder.Draw(static_cast<uint32_t>(count), static_cast<uint32_t>(instances), static_cast<uint32_t>(first));
}

// ---- Copies and readback --------------------------------------------------------------------

void WgpuCommandList::Blit(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& sourceRect,
                           RenderTargetHandle destination, const Rect& destinationRect, FilterMode filter)
{
    m_tracker.OnBlit(source, destination);
    auto* from = m_context.Attachment(source, sourceAttachment);
    if (from == nullptr)
    {
        return;
    }
    // Every colour attachment of the destination, as on GL.
    for (int slot = 0; slot < RenderTargetDesc::MaxColorAttachments; slot++)
    {
        auto* to = m_context.Attachment(destination, ColorAttachment(slot));
        if (to != nullptr)
        {
            m_context.Blit(*from, sourceRect, *to, destinationRect, filter);
        }
    }
}

void WgpuCommandList::CopyRenderTargetToTexture(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                                TextureHandle destination)
{
    m_tracker.OnCopyToTexture(source, destination);
    auto* from = m_context.Attachment(source, sourceAttachment);
    auto* to = m_context.Texture(destination);
    if (from == nullptr || to == nullptr || to->texture == nullptr)
    {
        return;
    }
    m_context.Blit(*from, area, *to, {0, 0, area.width, area.height}, FilterMode::Nearest);
}

void WgpuCommandList::ReadPixels(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area, void* destination)
{
    m_tracker.OnReadPixels(source);
    auto* from = m_context.Attachment(source, sourceAttachment);
    if (from == nullptr || destination == nullptr)
    {
        return;
    }
#ifdef __EMSCRIPTEN__
    m_context.PollRead(*from, area, static_cast<uint8_t*>(destination));
#else
    const auto read = m_context.RecordRead(*from, area);
    m_context.FinishRead(*read, static_cast<uint8_t*>(destination));
#endif
}

void WgpuCommandList::ReadPixelsToBuffer(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                         BufferHandle buffer, size_t offset)
{
    m_tracker.OnReadPixels(source);
    auto* from = m_context.Attachment(source, sourceAttachment);
    auto* to = m_context.Buffer(buffer);
    const size_t bytes = static_cast<size_t>(std::max(area.width, 0)) * static_cast<size_t>(std::max(area.height, 0)) * 4;
    if (from == nullptr || to == nullptr || to->kind != BufferKind::PixelPack || offset + bytes > to->bytes)
    {
        return;
    }
    // A read into a place an earlier one has not been fetched from replaces it.
    std::erase_if(to->reads, [offset](const auto& read) {
        return read.first == offset;
    });
    to->reads.emplace_back(offset, m_context.RecordRead(*from, area));
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
