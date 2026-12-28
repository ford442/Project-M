#include "Renderer/Device/Wgpu/WgpuDevice.hpp"

#include "Renderer/Device/Wgpu/BuiltinShaders.hpp"

#include <algorithm>
#include <cstdlib>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

WgpuDevice::WgpuDevice(std::shared_ptr<WgpuContext> context)
    : m_context(std::move(context))
    , m_commands(*this, *m_context, m_tracker)
{
    const char* const validation = std::getenv("PROJECTM_DEVICE_VALIDATION");
    if (validation != nullptr && validation[0] == '1')
    {
        m_tracker.SetEnabled(true);
    }
}

auto WgpuDevice::Commands() -> ICommandList&
{
    return m_commands;
}

auto WgpuDevice::Validation() -> ResourceStateTracker&
{
    return m_tracker;
}

void WgpuDevice::EndFrame()
{
    m_commands.Reset();
    m_context->Submit();
}

auto WgpuDevice::ShadingLanguage() -> ShaderLanguageVersion
{
    return {ShaderLanguage::Wgsl, 1, 0};
}

auto WgpuDevice::SupportsParallelShaderCompile() -> bool
{
#ifdef __EMSCRIPTEN__
    // Results only arrive between frames, so whoever compiles has to poll for them.
    return true;
#else
    return false;
#endif
}

auto WgpuDevice::MaxTextureAnisotropy() -> float
{
    return 0.0F;
}

auto WgpuDevice::CanRenderTo(TextureFormat format) -> bool
{
    // rgba16float is renderable and blendable in core WebGPU, as are the 8-bit formats.
    return format == TextureFormat::RGBA || format == TextureFormat::RGBA8 || format == TextureFormat::RGBA16F;
}

auto WgpuDevice::UniformBufferOffsetAlignment() -> size_t
{
    // The largest value WebGPU allows for minUniformBufferOffsetAlignment.
    return 256;
}

// ---- Resources ----------------------------------------------------------------------------

auto WgpuDevice::CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle
{
    return m_context->CreateTexture(desc, data);
}

void WgpuDevice::UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data)
{
    m_context->UpdateTexture(texture, desc, data);
}

void WgpuDevice::WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data)
{
    m_context->WriteTexture(texture, desc, data);
}

void WgpuDevice::DestroyTexture(TextureHandle texture)
{
    if (texture.Valid())
    {
        m_tracker.OnDestroyTexture(texture);
        m_context->DestroyTexture(texture);
    }
}

auto WgpuDevice::CreateSampler(const TextureSampling& sampling) -> SamplerHandle
{
    return m_context->CreateSampler(sampling);
}

void WgpuDevice::DestroySampler(SamplerHandle sampler)
{
    m_context->DestroySampler(sampler);
}

auto WgpuDevice::CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle
{
    return m_context->CreateBuffer(desc, data);
}

void WgpuDevice::UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data)
{
    m_context->UpdateBuffer(buffer, desc, data);
}

void WgpuDevice::DestroyBuffer(BufferHandle buffer)
{
    m_context->DestroyBuffer(buffer);
}

void WgpuDevice::WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes)
{
    m_context->WriteBuffer(buffer, offset, data, bytes);
}

void WgpuDevice::ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination)
{
    m_context->ReadBuffer(buffer, offset, bytes, destination);
}

auto WgpuDevice::CreateVertexInput(const VertexInputDesc& desc) -> VertexInputHandle
{
    const uint32_t id = m_nextId++;
    m_vertexInputs.emplace(id, desc);
    return {id};
}

void WgpuDevice::DestroyVertexInput(VertexInputHandle input)
{
    m_commands.OnVertexInputDestroyed(input);
    m_vertexInputs.erase(input.id);
}

auto WgpuDevice::FindVertexInput(VertexInputHandle input) const -> const VertexInputDesc*
{
    const auto found = m_vertexInputs.find(input.id);
    return found == m_vertexInputs.end() ? nullptr : &found->second;
}

// ---- Render targets -------------------------------------------------------------------------

auto WgpuDevice::CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle
{
    const auto target = m_context->CreateRenderTarget(desc);
    m_tracker.OnSetAttachments(target, desc);
    return target;
}

void WgpuDevice::UpdateRenderTarget(RenderTargetHandle target, const RenderTargetDesc& desc)
{
    if (auto* record = m_context->RenderTarget(target))
    {
        m_tracker.OnSetAttachments(target, desc);
        record->desc = desc;
    }
}

auto WgpuDevice::ValidateRenderTarget(RenderTargetHandle target) -> RenderTargetStatus
{
    const auto* record = m_context->RenderTarget(target);
    if (record == nullptr)
    {
        return {false, 0};
    }
    // What a render pass needs: attachments that exist, of one size, colour in colour slots.
    const TextureRecord* first{nullptr};
    const auto check = [&](TextureHandle handle, bool depthStencil) {
        if (!handle.Valid())
        {
            return true;
        }
        const auto* texture = m_context->Texture(handle);
        if (texture == nullptr || texture->texture == nullptr || texture->desc.target != TextureTarget::Texture2D ||
            IsDepthOrStencil(texture->desc.format) != depthStencil)
        {
            return false;
        }
        first = first == nullptr ? texture : first;
        return texture->desc.width == first->desc.width && texture->desc.height == first->desc.height;
    };
    const auto& desc = record->desc;
    bool complete = std::all_of(desc.color.begin(), desc.color.end(), [&](TextureHandle handle) {
        return check(handle, false);
    });
    for (const auto handle : {desc.depth, desc.stencil, desc.depthStencil})
    {
        complete = complete && check(handle, true);
    }
    return {complete && first != nullptr, 0};
}

auto WgpuDevice::RenderTarget(RenderTargetHandle target) const -> const RenderTargetDesc*
{
    const auto* record = m_context->RenderTarget(target);
    return record == nullptr ? nullptr : &record->desc;
}

void WgpuDevice::DestroyRenderTarget(RenderTargetHandle target)
{
    if (target.Valid())
    {
        m_tracker.OnDestroyRenderTarget(target);
        m_context->DestroyRenderTarget(target);
    }
}

// ---- Programs ----------------------------------------------------------------------------

auto WgpuDevice::CreateProgram() -> ProgramHandle
{
    return m_context->CreateProgram();
}

void WgpuDevice::DestroyProgram(ProgramHandle program)
{
    if (!program.Valid())
    {
        return;
    }
    m_tracker.OnDestroyProgram(program);
    std::erase_if(m_pipelinesByHash, [&](const auto& entry) {
        const auto found = m_pipelines.find(entry.second);
        return found != m_pipelines.end() && found->second.desc.shader == program;
    });
    std::erase_if(m_pipelines, [&](const auto& entry) {
        return entry.second.desc.shader == program;
    });
    m_commands.OnProgramDestroyed();
    m_context->DestroyProgram(program);
}

auto WgpuDevice::BeginCompileProgram(ProgramHandle program, const ShaderModuleDesc& module) -> PendingProgram
{
    PendingProgram pending;
    pending.layout = std::make_shared<const BindGroupLayoutDesc>(module.layout);
    auto* record = m_context->Program(program);
    if (record == nullptr)
    {
        pending.missingSource = "valid program for its";
        return pending;
    }
    record->linked = false;

    // A stage without WGSL of its own is a built-in shader: its GLSL names its twin.
    const auto* wgsl = module.Source(ShaderLanguage::Wgsl);
    const ShaderSource* glsl = module.Source(ShaderLanguage::Glsl330);
    glsl = glsl != nullptr ? glsl : module.Source(ShaderLanguage::GlslEs300);
    const auto compile = [&](std::string ShaderSource::*text, WgslStage stage) -> std::shared_ptr<ProgramRecord::Stage> {
        if (wgsl != nullptr && !(wgsl->*text).empty())
        {
            return m_context->CompileStage(wgsl->*text, stage, module.label);
        }
        const auto twin = glsl != nullptr ? FindBuiltinWgsl(glsl->*text) : std::string_view{};
        if (!twin.empty())
        {
            return m_context->CompileStage(twin, stage, module.label);
        }
        auto missing = std::make_shared<ProgramRecord::Stage>();
        missing->complete = true;
        missing->error = "the shader has no WGSL. If it is a built-in shader that changed, run scripts/generate_builtin_wgsl.py.";
        return missing;
    };
    if (wgsl == nullptr && glsl == nullptr)
    {
        pending.missingSource = "WGSL";
        return pending;
    }
    record->vertex = compile(&ShaderSource::vertex, WgslStage::Vertex);
    record->fragment = compile(&ShaderSource::fragment, WgslStage::Fragment);
    return pending;
}

auto WgpuDevice::IsProgramCompileComplete(ProgramHandle program) -> bool
{
    const auto* record = m_context->Program(program);
    if (record == nullptr || record->vertex == nullptr || record->fragment == nullptr)
    {
        return true;
    }
    m_context->Poll();
    return record->vertex->complete && record->fragment->complete;
}

auto WgpuDevice::FinishCompileProgram(ProgramHandle program, const PendingProgram& pending) -> ProgramCompileResult
{
    ProgramCompileResult result;
    if (!pending.missingSource.empty())
    {
        result.status = ProgramCompileResult::Status::LinkFailed;
        result.log = "the shader module has no " + pending.missingSource + " source";
        return result;
    }
    auto* record = m_context->Program(program);
    if (record == nullptr || record->vertex == nullptr || record->fragment == nullptr)
    {
        result.status = ProgramCompileResult::Status::LinkFailed;
        result.log = "nothing was compiled";
        return result;
    }
    m_context->WaitFor(*record->vertex);
    m_context->WaitFor(*record->fragment);
    if (!record->vertex->error.empty())
    {
        result.status = ProgramCompileResult::Status::VertexCompileFailed;
        result.log = record->vertex->error;
        return result;
    }
    if (!record->fragment->error.empty())
    {
        result.status = ProgramCompileResult::Status::FragmentCompileFailed;
        result.log = record->fragment->error;
        return result;
    }
    const uint32_t missing = record->fragment->interface.inputLocations & ~record->vertex->interface.outputLocations;
    if (missing != 0)
    {
        result.status = ProgramCompileResult::Status::LinkFailed;
        result.log = "the vertex stage does not write every input of the fragment stage";
        return result;
    }
    m_context->Link(*record, pending.layout ? *pending.layout : BindGroupLayoutDesc{});

    if (m_tracker.Enabled())
    {
        // The tracker knows samplers by uniform location; here their unit is as good a name.
        std::vector<int> units;
        for (const auto& group : record->groups)
        {
            for (const auto& binding : group)
            {
                if (binding.declaration.kind == WgslBinding::Kind::Texture2D || binding.declaration.kind == WgslBinding::Kind::Texture3D)
                {
                    units.push_back(binding.index);
                }
            }
        }
        m_tracker.OnProgramLinked(program, units);
        m_tracker.OnSetProgram(program);
        for (const int unit : units)
        {
            m_tracker.OnSetUniformInt(unit, 1, &unit);
        }
    }
    return result;
}

void WgpuDevice::AbandonCompileProgram(ProgramHandle program, const PendingProgram&)
{
    if (auto* record = m_context->Program(program))
    {
        record->vertex = nullptr;
        record->fragment = nullptr;
        record->linked = false;
    }
}

// ---- Pipelines ---------------------------------------------------------------------------

auto WgpuDevice::CreatePipeline(const PipelineDesc& desc) -> PipelineHandle
{
    if (!desc.shader.Valid())
    {
        return {};
    }
    const auto hash = Hash(desc);
    const auto range = m_pipelinesByHash.equal_range(hash);
    for (auto entry = range.first; entry != range.second; ++entry)
    {
        const auto found = m_pipelines.find(entry->second);
        if (found != m_pipelines.end() && found->second.desc == desc)
        {
            return {entry->second};
        }
    }
    const uint32_t id = m_nextId++;
    m_pipelines[id].desc = desc;
    m_pipelinesByHash.emplace(hash, id);
    return {id};
}

auto WgpuDevice::Pipeline(PipelineHandle pipeline) const -> const PipelineDesc*
{
    const auto found = m_pipelines.find(pipeline.id);
    return found == m_pipelines.end() ? nullptr : &found->second.desc;
}

auto WgpuDevice::PipelineCount() const -> size_t
{
    return m_pipelines.size();
}

auto WgpuDevice::RenderPipeline(PipelineHandle pipeline, const PipelineVariant& variant) -> wgpu::RenderPipeline
{
    const auto found = m_pipelines.find(pipeline.id);
    if (found == m_pipelines.end())
    {
        return nullptr;
    }
    for (const auto& [key, created] : found->second.variants)
    {
        if (key == variant)
        {
            return created.error->empty() ? created.pipeline : nullptr;
        }
    }

    const auto& desc = found->second.desc;
    const auto& program = *m_context->Program(desc.shader);

    // Vertex buffers, without the slots nothing reads or that have no buffer (WgpuCommandList
    // sets them in the same order), and one more for the attributes that then have no source.
    std::array<std::vector<wgpu::VertexAttribute>, VertexLayout::MaxBuffers + 1> attributes;
    uint32_t provided{};
    for (int i = 0; i < desc.vertexLayout.attributeCount; i++)
    {
        const auto& attribute = desc.vertexLayout.attributes.at(i);
        if ((variant.vertexSlots & (1U << attribute.buffer)) == 0)
        {
            continue;
        }
        constexpr std::array<wgpu::VertexFormat, 4> formats{wgpu::VertexFormat::Float32, wgpu::VertexFormat::Float32x2,
                                                            wgpu::VertexFormat::Float32x3, wgpu::VertexFormat::Float32x4};
        wgpu::VertexAttribute entry;
        entry.format = formats.at(std::clamp<int>(attribute.components, 1, 4) - 1);
        entry.offset = attribute.offset;
        entry.shaderLocation = attribute.location;
        attributes.at(attribute.buffer).push_back(entry);
        provided |= 1U << attribute.location;
    }
    const uint32_t missing = program.vertex->interface.inputLocations & ~provided;
    for (uint32_t location = 0; location < 32; location++)
    {
        if ((missing & (1U << location)) != 0)
        {
            wgpu::VertexAttribute entry;
            entry.format = wgpu::VertexFormat::Float32x4;
            entry.shaderLocation = location;
            attributes.back().push_back(entry);
        }
    }
    std::vector<wgpu::VertexBufferLayout> buffers;
    for (size_t slot = 0; slot < attributes.size(); slot++)
    {
        if (attributes.at(slot).empty())
        {
            continue;
        }
        const bool fallback = slot == VertexLayout::MaxBuffers;
        const bool instanced = fallback || desc.vertexLayout.stepModes.at(slot) == VertexStepMode::Instance;
        wgpu::VertexBufferLayout buffer;
        buffer.arrayStride = fallback ? 0 : desc.vertexLayout.strides.at(slot);
        buffer.stepMode = instanced ? wgpu::VertexStepMode::Instance : wgpu::VertexStepMode::Vertex;
        if (variant.expandPoints)
        {
            // An instance per point; what was per instance is the same for all of them.
            buffer.arrayStride = instanced ? 0 : buffer.arrayStride;
            buffer.stepMode = wgpu::VertexStepMode::Instance;
        }
        buffer.attributeCount = attributes.at(slot).size();
        buffer.attributes = attributes.at(slot).data();
        buffers.push_back(buffer);
    }
    wgpu::VertexAttribute viewport;
    if (variant.expandPoints)
    {
        viewport.format = wgpu::VertexFormat::Float32x2;
        viewport.shaderLocation = PointsViewportLocation;
        wgpu::VertexBufferLayout buffer;
        buffer.stepMode = wgpu::VertexStepMode::Instance;
        buffer.attributeCount = 1;
        buffer.attributes = &viewport;
        buffers.push_back(buffer);
    }

    std::vector<wgpu::ColorTargetState> targets(variant.colorFormats.size());
    std::vector<wgpu::BlendState> blends(targets.size());
    for (size_t i = 0; i < targets.size(); i++)
    {
        if (variant.colorFormats.at(i) == wgpu::TextureFormat::Undefined)
        {
            continue; // A slot without a texture takes a target state without a format, and nothing else.
        }
        // GL blends every target like the first (GlCommandList::Apply()); projectM never asks for more.
        const auto& state = desc.targets.at(std::min<size_t>(i, desc.targetCount > 0 ? desc.targetCount - 1 : 0));
        const auto& blend = desc.targets[0].blend;
        auto& target = targets.at(i);
        target.format = variant.colorFormats.at(i);
        target.writeMask = wgpu::ColorWriteMask::None;
        if ((program.fragment->interface.outputLocations & (1U << i)) != 0)
        {
            target.writeMask |= state.writeRed ? wgpu::ColorWriteMask::Red : wgpu::ColorWriteMask::None;
            target.writeMask |= state.writeGreen ? wgpu::ColorWriteMask::Green : wgpu::ColorWriteMask::None;
            target.writeMask |= state.writeBlue ? wgpu::ColorWriteMask::Blue : wgpu::ColorWriteMask::None;
            target.writeMask |= state.writeAlpha && (variant.opaqueTargets & (1U << i)) == 0 ? wgpu::ColorWriteMask::Alpha
                                                                                             : wgpu::ColorWriteMask::None;
        }
        if (blend.enabled)
        {
            const auto operation = ToWgpu(blend.function.operation);
            blends.at(i).color = {operation, ToWgpu(blend.function.sourceColor), ToWgpu(blend.function.destinationColor)};
            blends.at(i).alpha = {operation, ToWgpu(blend.function.sourceAlpha), ToWgpu(blend.function.destinationAlpha)};
            target.blend = &blends.at(i);
        }
    }

    wgpu::FragmentState fragment;
    fragment.module = program.fragment->module;
    fragment.entryPoint = program.fragment->interface.entryPoint.c_str();
    fragment.targetCount = targets.size();
    fragment.targets = targets.data();

    wgpu::DepthStencilState depthStencil;
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.layout = program.pipelineLayout;
    descriptor.vertex.module = program.vertex->module;
    descriptor.vertex.entryPoint = variant.expandPoints ? PointsEntryPoint : program.vertex->interface.entryPoint.c_str();
    descriptor.vertex.bufferCount = buffers.size();
    descriptor.vertex.buffers = buffers.data();
    descriptor.fragment = &fragment;
    descriptor.primitive.topology = variant.expandPoints ? wgpu::PrimitiveTopology::TriangleStrip : ToWgpu(desc.topology);
    if (descriptor.primitive.topology == wgpu::PrimitiveTopology::LineStrip || descriptor.primitive.topology == wgpu::PrimitiveTopology::TriangleStrip)
    {
        descriptor.primitive.stripIndexFormat = wgpu::IndexFormat::Uint32;
    }
    // Images are stored bottom row first, so what winds clockwise in GL winds the other way here.
    descriptor.primitive.frontFace = desc.raster.frontFace == FrontFace::Clockwise ? wgpu::FrontFace::CCW : wgpu::FrontFace::CW;
    descriptor.primitive.cullMode = !desc.raster.cullEnabled || variant.expandPoints
                                        ? wgpu::CullMode::None
                                        : (desc.raster.cullFace == CullFace::Back ? wgpu::CullMode::Back : wgpu::CullMode::Front);
    if (variant.depthStencilFormat != wgpu::TextureFormat::Undefined)
    {
        depthStencil.format = variant.depthStencilFormat;
        if (variant.depthStencilFormat != wgpu::TextureFormat::Stencil8)
        {
            // GL writes no depth while the depth test is off.
            depthStencil.depthWriteEnabled = desc.depthStencil.depthTest && desc.depthStencil.depthWrite;
            depthStencil.depthCompare = desc.depthStencil.depthTest ? wgpu::CompareFunction::Less : wgpu::CompareFunction::Always;
        }
        descriptor.depthStencil = &depthStencil;
    }

    // Variants of an earlier link of the program are of no use any more.
    std::erase_if(found->second.variants, [&](const auto& entry) {
        return entry.first.program != variant.program;
    });
    const auto& created = found->second.variants.emplace_back(variant, m_context->CreatePipeline(descriptor)).second;
    return created.error->empty() ? created.pipeline : nullptr;
}

// ---- Bind groups --------------------------------------------------------------------------

auto WgpuDevice::CreateBindGroup(const BindGroupDesc& desc) -> BindGroupHandle
{
    const uint32_t id = m_nextId++;
    m_bindGroups.emplace(id, desc);
    return {id};
}

void WgpuDevice::DestroyBindGroup(BindGroupHandle group)
{
    m_bindGroups.erase(group.id);
}

auto WgpuDevice::BindGroup(BindGroupHandle group) const -> const BindGroupDesc*
{
    const auto found = m_bindGroups.find(group.id);
    return found == m_bindGroups.end() ? nullptr : &found->second;
}

auto WgpuDevice::BindGroupCount() const -> size_t
{
    return m_bindGroups.size();
}

// ---- Fences ------------------------------------------------------------------------------

auto WgpuDevice::CreateFence() -> FenceHandle
{
    return m_context->CreateFence();
}

auto WgpuDevice::PollFence(FenceHandle fence) -> FenceStatus
{
    return m_context->PollFence(fence);
}

void WgpuDevice::DestroyFence(FenceHandle fence)
{
    m_context->DestroyFence(fence);
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
