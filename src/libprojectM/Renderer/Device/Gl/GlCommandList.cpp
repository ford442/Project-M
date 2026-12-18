#include "Renderer/Device/Gl/GlDevice.hpp"

#include "Renderer/Device/Gl/GlEnums.hpp"

#include <Logging.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Gl {

// ==== GlCommandList ===================================================================

GlCommandList::GlCommandList(GlDevice& device, ResourceStateTracker& tracker)
    : m_device(device)
    , m_tracker(tracker)
{
}

void GlCommandList::BeginRenderPass(const RenderPassDesc& pass)
{
    if (m_pass)
    {
        m_tracker.OnPassViolation(std::string("BeginRenderPass(") + (pass.label ? pass.label : "unnamed") + ") while pass " +
                                  (m_pass->label ? m_pass->label : "unnamed") + " is open");
        EndRenderPass();
    }
    BindFramebuffer(TargetBinding::Draw, pass.target.id);
    m_tracker.OnBindRenderTarget(TargetBinding::Draw, pass.target);
#ifdef USE_GLES
    if (!pass.target.Valid())
    {
        // ES only takes GL_BACK (or GL_NONE) for the default framebuffer, and on WebGL 2 /
        // ANGLE a host (or a driver leaking per-FBO draw-buffer state) may leave it at GL_NONE.
        const GLenum back = GL_BACK;
        glDrawBuffers(1, &back);
    }
#endif
    ApplyPassState(pass);
    m_pass = pass;
    m_tracker.OnBeginRenderPass(pass);
    if (pass.viewport)
    {
        SetViewport(*pass.viewport);
    }
    if (pass.load == LoadOp::Clear)
    {
        SetClearColor(pass.clearColor);
        Clear(ClearColor);
    }
}

void GlCommandList::EndRenderPass()
{
    if (!m_pass)
    {
        m_tracker.OnPassViolation("EndRenderPass() without an open pass");
    }
    // A vertex array stays bound for the pass's draws only: nothing outside a pass, the host
    // included, binds an index buffer into one of projectM's.
    UnbindVertexArray();
    m_pass.reset();
    m_tracker.OnEndRenderPass();
    ReportGlErrors("EndRenderPass");
}

auto GlCommandList::CurrentRenderPass() const -> const RenderPassDesc*
{
    return m_pass ? &*m_pass : nullptr;
}

void GlCommandList::ApplyPassState(const RenderPassDesc& pass)
{
    SetScissorTest(pass.scissor.has_value());
    if (pass.scissor)
    {
        glScissor(pass.scissor->x, pass.scissor->y, pass.scissor->width, pass.scissor->height);
    }
    SetDither(pass.dither);

#if defined(PROJECTM_SRGB_FRAMEBUFFER) && !defined(USE_GLES)
    // The render targets have sRGB colour attachments (Framebuffer); the default framebuffer
    // is the host's, written as it is.
    pass.target.Valid() ? glEnable(GL_FRAMEBUFFER_SRGB) : glDisable(GL_FRAMEBUFFER_SRGB);
#endif
}

void GlCommandList::ForgetPassSwitchesIfInvalidated()
{
    // exchange() first, like Apply(): an InvalidateState() meanwhile leaves the flag cleared.
    if (!m_passSwitchesKnown.exchange(true))
    {
        m_passSwitches = {};
    }
}

void GlCommandList::SetScissorTest(bool enabled)
{
    ForgetPassSwitchesIfInvalidated();
    if (m_passSwitches.scissor != enabled)
    {
        enabled ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
        m_passSwitches.scissor = enabled;
    }
}

void GlCommandList::SetDither(bool enabled)
{
    ForgetPassSwitchesIfInvalidated();
    if (m_passSwitches.dither != enabled)
    {
        enabled ? glEnable(GL_DITHER) : glDisable(GL_DITHER);
        m_passSwitches.dither = enabled;
    }
}

void GlCommandList::ReportGlErrors(const char* operation)
{
    if (!m_tracker.Enabled())
    {
        return;
    }
    // Bounded: a lost context can report GL_CONTEXT_LOST on every call.
    for (int drained = 0; drained < 8; ++drained)
    {
        const GLenum error = glGetError();
        if (error == GL_NO_ERROR)
        {
            return;
        }
        char code[16];
        std::snprintf(code, sizeof(code), "0x%04X", static_cast<unsigned>(error));
        if (m_reportedGlErrors.insert(std::string(operation) + ":" + code).second)
        {
            LOG_WARN(std::string("[RenderDevice] GL error ") + code + " after " + operation);
        }
    }
}

void GlCommandList::BindRenderTarget(TargetBinding binding, RenderTargetHandle target)
{
    BindFramebuffer(binding, target.id);
    m_tracker.OnBindRenderTarget(binding, target);
}

auto GlCommandList::BoundRenderTarget(TargetBinding binding) -> RenderTargetHandle
{
    return {BoundFramebuffer(binding)};
}

void GlCommandList::BindFramebuffer(TargetBinding binding, uint32_t framebuffer)
{
    ForgetUnitBindingsIfInvalidated();
    glBindFramebuffer(ToGl(binding), framebuffer);
    if (binding != TargetBinding::Draw)
    {
        m_readFramebuffer = framebuffer;
    }
    if (binding != TargetBinding::Read)
    {
        m_drawFramebuffer = framebuffer;
    }
}

auto GlCommandList::BoundFramebuffer(TargetBinding binding) -> uint32_t
{
    ForgetUnitBindingsIfInvalidated();
    auto& known = binding == TargetBinding::Read ? m_readFramebuffer : m_drawFramebuffer;
    if (!known)
    {
        GLint framebuffer{};
        glGetIntegerv(BindingQuery(binding), &framebuffer);
        known = static_cast<uint32_t>(framebuffer);
    }
    return *known;
}

void GlCommandList::OnFramebufferDeleted(uint32_t framebuffer)
{
    ForgetUnitBindingsIfInvalidated();
    for (auto* known : {&m_readFramebuffer, &m_drawFramebuffer})
    {
        if (*known == framebuffer)
        {
            *known = 0U;
        }
    }
}

void GlCommandList::SetViewport(const Rect& viewport)
{
    glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
}

auto GlCommandList::Viewport() -> Rect
{
    GLint viewport[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    return {viewport[0], viewport[1], viewport[2], viewport[3]};
}

void GlCommandList::SetNicestQualityHints()
{
    glHint(GL_FRAGMENT_SHADER_DERIVATIVE_HINT, GL_NICEST);
#ifdef USE_GLES
    // Removed from desktop core profiles.
    glHint(GL_GENERATE_MIPMAP_HINT, GL_NICEST);
#endif
}

void GlCommandList::SetClearColor(const std::array<float, 4>& color)
{
    glClearColor(color[0], color[1], color[2], color[3]);
}

void GlCommandList::Clear(uint8_t clearMask)
{
    // A clear writes everything, whatever the current pipeline's masks say; they are put back
    // afterwards, so the pipeline still holds for the next draw.
    const bool known = m_stateKnown.load();
    const auto colorMask = m_applied.colorMask;
    const bool depthWrite = m_applied.depthStencil.depthWrite;
    GLbitfield bits{};
    if ((clearMask & ClearColor) != 0)
    {
        ApplyColorMask({true, true, true, true}, known);
        bits |= GL_COLOR_BUFFER_BIT;
    }
    if ((clearMask & ClearDepth) != 0)
    {
        ApplyDepthWrite(true, known);
        bits |= GL_DEPTH_BUFFER_BIT;
    }
    if ((clearMask & ClearStencil) != 0)
    {
        bits |= GL_STENCIL_BUFFER_BIT;
    }
    m_tracker.OnClear();
    glClear(bits);
    if (known)
    {
        ApplyColorMask(colorMask, true);
        ApplyDepthWrite(depthWrite, true);
    }
}

void GlCommandList::ClearColorAttachment(int drawBuffer, const std::array<float, 4>& color, const std::array<bool, 4>& writeMask)
{
    const bool known = m_stateKnown.load();
    const auto colorMask = m_applied.colorMask;
    ApplyColorMask(writeMask, known);
    m_tracker.OnClear();
    glClearBufferfv(GL_COLOR, drawBuffer, color.data());
    if (known)
    {
        ApplyColorMask(colorMask, true);
    }
}

void GlCommandList::ApplyProgram(ProgramHandle program, bool known)
{
    if (!known || m_applied.program != program)
    {
        glUseProgram(program.id);
        m_applied.program = program;
    }
    m_tracker.OnSetProgram(program);
}

void GlCommandList::ApplyColorMask(const std::array<bool, 4>& mask, bool known)
{
    if (!known || m_applied.colorMask != mask)
    {
        glColorMask(mask[0] ? GL_TRUE : GL_FALSE, mask[1] ? GL_TRUE : GL_FALSE, mask[2] ? GL_TRUE : GL_FALSE, mask[3] ? GL_TRUE : GL_FALSE);
        m_applied.colorMask = mask;
    }
}

void GlCommandList::ApplyDepthWrite(bool enabled, bool known)
{
    if (!known || m_applied.depthStencil.depthWrite != enabled)
    {
        glDepthMask(enabled ? GL_TRUE : GL_FALSE);
        m_applied.depthStencil.depthWrite = enabled;
    }
}

void GlCommandList::Apply(const PipelineDesc& desc)
{
    // exchange() first: an InvalidateState() from another thread while this runs leaves the
    // flag cleared, so the next pipeline applies everything again.
    const bool known = m_stateKnown.exchange(true);

    ApplyProgram(desc.shader, known);
    if (!known)
    {
        // Every line projectM draws is one pixel wide (Milkdrop's thick lines are drawn as
        // several offset ones), and WebGPU has no other width.
        glLineWidth(1.0F);
    }

    // GL 3.3 / GLES 3.0 blend all draw buffers alike; projectM never blends them differently.
    const auto& blend = desc.targets[0].blend;
    if (!known || m_applied.blend.enabled != blend.enabled)
    {
        blend.enabled ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
    }
    if (blend.enabled && (!known || !m_applied.blend.enabled || m_applied.blend.function != blend.function))
    {
        glBlendFuncSeparate(ToGl(blend.function.sourceColor), ToGl(blend.function.destinationColor),
                            ToGl(blend.function.sourceAlpha), ToGl(blend.function.destinationAlpha));
        m_applied.blend.function = blend.function;
    }
    m_applied.blend.enabled = blend.enabled;

    const auto& raster = desc.raster;
    if (!known || m_applied.raster.cullEnabled != raster.cullEnabled)
    {
        raster.cullEnabled ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
    }
    if (raster.cullEnabled && (!known || !m_applied.raster.cullEnabled || m_applied.raster.frontFace != raster.frontFace ||
                               m_applied.raster.cullFace != raster.cullFace))
    {
        glFrontFace(raster.frontFace == FrontFace::Clockwise ? GL_CW : GL_CCW);
        glCullFace(raster.cullFace == CullFace::Back ? GL_BACK : GL_FRONT);
        m_applied.raster.frontFace = raster.frontFace;
        m_applied.raster.cullFace = raster.cullFace;
    }
    m_applied.raster.cullEnabled = raster.cullEnabled;
#ifndef USE_GLES
    if (!known || m_applied.raster.lineSmooth != raster.lineSmooth)
    {
        raster.lineSmooth ? glEnable(GL_LINE_SMOOTH) : glDisable(GL_LINE_SMOOTH);
    }
#endif
    m_applied.raster.lineSmooth = raster.lineSmooth;

    if (!known || m_applied.depthStencil.depthTest != desc.depthStencil.depthTest)
    {
        desc.depthStencil.depthTest ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
        m_applied.depthStencil.depthTest = desc.depthStencil.depthTest;
    }
    ApplyDepthWrite(desc.depthStencil.depthWrite, known);

    // Write masks: one glColorMask when every target agrees (always, in projectM).
    const auto maskOf = [](const ColorTargetState& target) -> std::array<bool, 4> {
        return {target.writeRed, target.writeGreen, target.writeBlue, target.writeAlpha};
    };
    const auto first = maskOf(desc.targets[0]);
    bool uniformMask = true;
    for (int target = 1; target < desc.targetCount; ++target)
    {
        uniformMask = uniformMask && maskOf(desc.targets.at(target)) == first;
    }
    if (uniformMask)
    {
        ApplyColorMask(first, known);
    }
    else
    {
#ifdef USE_GLES
        // glColorMaski needs GLES 3.2; every buffer gets the first target's mask.
        ApplyColorMask(first, known);
#else
        for (int target = 0; target < desc.targetCount; ++target)
        {
            const auto mask = maskOf(desc.targets.at(target));
            glColorMaski(target, mask[0], mask[1], mask[2], mask[3]);
        }
        // No single mask describes the context now: the next pipeline applies everything.
        m_stateKnown.store(false);
#endif
    }
}

void GlCommandList::SetPipeline(PipelineHandle pipeline)
{
    const PipelineDesc* desc = m_device.Pipeline(pipeline);
    if (desc == nullptr)
    {
        if (!m_reportedUnknownPipeline)
        {
            m_reportedUnknownPipeline = true;
            LOG_WARN("[RenderDevice] SetPipeline() with an unknown or destroyed pipeline; the draws that follow are skipped.");
        }
        m_hasPipeline = false;
        return;
    }
    Apply(*desc);
    m_topology = desc->topology;
    m_vertexLayout = desc->vertexLayout;
    m_hasPipeline = true;
}

void GlCommandList::SetProgram(ProgramHandle program)
{
    // Rebinding the current pipeline's program (uniform uploads) keeps the pipeline. Only the
    // program is applied here, so unknown state stays unknown until the next pipeline.
    const bool known = m_stateKnown.load();
    if (!known || m_applied.program != program)
    {
        m_hasPipeline = false;
    }
    ApplyProgram(program, known);
}

void GlCommandList::InvalidateState()
{
    m_stateKnown.store(false);
    m_unitsKnown.store(false);
    m_passSwitchesKnown.store(false);
}

void GlCommandList::ForgetUnitBindingsIfInvalidated()
{
    if (!m_unitsKnown.exchange(true))
    {
        m_units = {};
        m_activeUnit = -1;
        m_boundVertexArray.reset();
        m_readFramebuffer.reset();
        m_drawFramebuffer.reset();
    }
}

void GlCommandList::OnVertexArrayUnbound()
{
    ForgetUnitBindingsIfInvalidated();
    m_boundVertexArray = 0;
}

void GlCommandList::OnVertexInputDestroyed(VertexInputHandle input)
{
    ForgetUnitBindingsIfInvalidated();
    const auto* record = m_device.FindVertexInput(input);
    if (record != nullptr && m_boundVertexArray == record->vertexArray)
    {
        // GL unbinds a deleted vertex array; the name may be reused.
        m_boundVertexArray = 0;
    }
    if (m_vertexInput == input)
    {
        m_vertexInput = {};
    }
}

void GlCommandList::UnbindVertexArray()
{
    ForgetUnitBindingsIfInvalidated();
    if (m_boundVertexArray != 0U)
    {
        glBindVertexArray(0);
        m_boundVertexArray = 0;
    }
}

void GlCommandList::OnTextureBindingDisturbed(TextureTarget target)
{
    ForgetUnitBindingsIfInvalidated();
    if (m_activeUnit < 0 || m_activeUnit >= TrackedUnits)
    {
        m_units = {};
        return;
    }
    auto& unit = m_units.at(m_activeUnit);
    (target == TextureTarget::Texture3D ? unit.texture3D : unit.texture2D).reset();
}

void GlCommandList::OnTextureDeleted(TextureHandle deleted)
{
    // GL unbinds a deleted texture from every unit of the current context.
    ForgetUnitBindingsIfInvalidated();
    for (auto& unit : m_units)
    {
        for (auto* binding : {&unit.texture2D, &unit.texture3D})
        {
            if (*binding == deleted)
            {
                *binding = TextureHandle{};
            }
        }
    }
}

void GlCommandList::OnSamplerDeleted(SamplerHandle deleted)
{
    ForgetUnitBindingsIfInvalidated();
    for (auto& unit : m_units)
    {
        if (unit.sampler == deleted)
        {
            unit.sampler = SamplerHandle{};
        }
    }
}

void GlCommandList::ActivateUnit(int unit)
{
    if (m_activeUnit != unit)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        m_activeUnit = unit;
    }
}

void GlCommandList::BindUnit(const TextureBinding& binding)
{
    if (binding.unit < 0 || binding.unit >= TrackedUnits)
    {
        return;
    }
    auto& unit = m_units.at(binding.unit);
    auto& bound = binding.target == TextureTarget::Texture3D ? unit.texture3D : unit.texture2D;
    if (bound != binding.texture)
    {
        ActivateUnit(binding.unit);
        glBindTexture(ToGl(binding.target), binding.texture.id);
        bound = binding.texture;
    }
    m_tracker.OnBindTexture(binding.unit, binding.target, binding.texture);
    // An invalid sampler unbinds the unit's sampler object: the texture's own parameters apply.
    if (unit.sampler != binding.sampler)
    {
        glBindSampler(static_cast<GLuint>(binding.unit), binding.sampler.id);
        unit.sampler = binding.sampler;
    }
    m_usedUnits |= 1U << static_cast<uint32_t>(binding.unit);
}

void GlCommandList::SetBindGroup(BindGroupHandle group, std::span<const uint32_t> dynamicOffsets)
{
    const auto* desc = m_device.BindGroup(group);
    if (desc == nullptr)
    {
        return;
    }
    SetBindGroup(*desc, dynamicOffsets);
}

void GlCommandList::SetBindGroup(const BindGroupDesc& group, std::span<const uint32_t> dynamicOffsets)
{
    ForgetUnitBindingsIfInvalidated();
    for (uint8_t i = 0; i < group.textureCount; i++)
    {
        BindUnit(group.textures.at(i));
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

void GlCommandList::ResetPipelineState()
{
    if (m_pass)
    {
        m_tracker.OnPassViolation(std::string("frame ended inside pass ") + (m_pass->label ? m_pass->label : "unnamed"));
        EndRenderPass();
    }
    Apply(PipelineDesc{});
    m_hasPipeline = false;
    m_vertexLayout = {};
    m_vertexInput = {};
    UnbindVertexArray();

    // The units bind groups used get their texture and sampler unbound, unit 0 is made
    // active, so the host finds the texture state it would find if projectM drew nothing.
    ForgetUnitBindingsIfInvalidated();
    for (int unit = 0; m_usedUnits != 0; unit++)
    {
        const uint32_t bit = 1U << static_cast<uint32_t>(unit);
        if ((m_usedUnits & bit) == 0)
        {
            continue;
        }
        m_usedUnits &= ~bit;
        auto& bound = m_units.at(unit);
        if (bound.texture2D != TextureHandle{})
        {
            ActivateUnit(unit);
            glBindTexture(GL_TEXTURE_2D, 0);
            bound.texture2D = TextureHandle{};
        }
        if (bound.texture3D != TextureHandle{})
        {
            ActivateUnit(unit);
            glBindTexture(GL_TEXTURE_3D, 0);
            bound.texture3D = TextureHandle{};
        }
        if (bound.sampler != SamplerHandle{})
        {
            glBindSampler(static_cast<GLuint>(unit), 0);
            bound.sampler = SamplerHandle{};
        }
    }
    ActivateUnit(0);

    for (int slot = 0; m_boundUniformSlots != 0; slot++)
    {
        if ((m_boundUniformSlots & (1u << slot)) != 0)
        {
            glBindBufferBase(GL_UNIFORM_BUFFER, static_cast<GLuint>(slot), 0);
            m_boundUniformSlots &= ~(1u << slot);
        }
    }
}

void GlCommandList::BindUniformBuffer(int slot, BufferHandle buffer, size_t offset, size_t size)
{
    if (slot < 0 || slot >= 32)
    {
        return;
    }
    if (!buffer.Valid())
    {
        glBindBufferBase(GL_UNIFORM_BUFFER, static_cast<GLuint>(slot), 0);
        m_boundUniformSlots &= ~(1u << slot);
        return;
    }
    glBindBufferRange(GL_UNIFORM_BUFFER, static_cast<GLuint>(slot), buffer.id,
                      static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size));
    m_boundUniformSlots |= 1u << slot;
}

void GlCommandList::OnProgramDestroyed(ProgramHandle program)
{
    if (m_applied.program == program)
    {
        // GL keeps a deleted program alive while it is current; the name may be reused.
        m_applied.program = {};
        m_stateKnown.store(false);
        m_hasPipeline = false;
    }
}

void GlCommandList::SetUniform(int location, UniformType type, int count, const void* data)
{
    if (location < 0 || count <= 0)
    {
        return;
    }

    const auto* floats = static_cast<const GLfloat*>(data);
    const auto* ints = static_cast<const GLint*>(data);
    switch (type)
    {
        case UniformType::Float:
            glUniform1fv(location, count, floats);
            break;
        case UniformType::Float2:
            glUniform2fv(location, count, floats);
            break;
        case UniformType::Float3:
            glUniform3fv(location, count, floats);
            break;
        case UniformType::Float4:
            glUniform4fv(location, count, floats);
            break;
        case UniformType::Int:
            glUniform1iv(location, count, ints);
            m_tracker.OnSetUniformInt(location, count, ints);
            break;
        case UniformType::Int2:
            glUniform2iv(location, count, ints);
            break;
        case UniformType::Int3:
            glUniform3iv(location, count, ints);
            break;
        case UniformType::Int4:
            glUniform4iv(location, count, ints);
            break;
        case UniformType::Mat3x4:
            glUniformMatrix3x4fv(location, count, GL_FALSE, floats);
            break;
        case UniformType::Mat4x4:
            glUniformMatrix4fv(location, count, GL_FALSE, floats);
            break;
    }
}

void GlCommandList::SetVertexInput(VertexInputHandle input)
{
    m_vertexInput = input;
}

auto GlCommandList::PrepareVertexInput() -> bool
{
    ForgetUnitBindingsIfInvalidated();
    auto* record = m_device.FindVertexInput(m_vertexInput);
    if (record == nullptr)
    {
        if (!m_reportedMissingVertexInput)
        {
            m_reportedMissingVertexInput = true;
            LOG_WARN("[RenderDevice] Draw without a vertex input; skipped.");
        }
        return false;
    }
    if (m_boundVertexArray != record->vertexArray)
    {
        glBindVertexArray(record->vertexArray);
        m_boundVertexArray = record->vertexArray;
    }
    if (record->appliedLayout == m_vertexLayout)
    {
        return true;
    }

    // Points each of the layout's attributes at its slot's buffer; a location the layout does
    // not feed from a buffer reads its constant value (SetConstantVertexAttribute()).
    uint32_t enabled{};
    GLuint arrayBuffer{};
    for (int i = 0; i < m_vertexLayout.attributeCount; i++)
    {
        const auto& attribute = m_vertexLayout.attributes.at(i);
        if (attribute.location >= 32 || attribute.buffer >= VertexLayout::MaxBuffers)
        {
            continue;
        }
        const auto buffer = record->desc.vertexBuffers.at(attribute.buffer);
        if (!buffer.Valid())
        {
            continue;
        }
        if (arrayBuffer != buffer.id)
        {
            glBindBuffer(GL_ARRAY_BUFFER, buffer.id);
            arrayBuffer = buffer.id;
        }
        glVertexAttribPointer(attribute.location, attribute.components, GL_FLOAT, GL_FALSE, m_vertexLayout.strides.at(attribute.buffer),
                              reinterpret_cast<const void*>(attribute.offset)); // NOLINT(performance-no-int-to-ptr): GL takes buffer offsets as pointers.
        enabled |= 1U << static_cast<uint32_t>(attribute.location);
    }
    if (arrayBuffer != 0)
    {
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    for (int location = 0; location < 32; location++)
    {
        const uint32_t bit = 1U << static_cast<uint32_t>(location);
        const bool wanted = (enabled & bit) != 0;
        const bool was = (record->enabledLocations & bit) != 0;
        if (wanted && !was)
        {
            glEnableVertexAttribArray(location);
        }
        else if (!wanted && was)
        {
            glDisableVertexAttribArray(location);
        }
    }
    record->enabledLocations = enabled;
    record->appliedLayout = m_vertexLayout;
    return true;
}

auto GlCommandList::CheckPipeline(const char* draw) -> bool
{
    if (m_hasPipeline)
    {
        return true;
    }
    if (!m_reportedMissingPipeline)
    {
        m_reportedMissingPipeline = true;
        LOG_WARN(std::string("[RenderDevice] ") + draw + "() without a pipeline; skipped.");
    }
    return false;
}

void GlCommandList::SetConstantVertexAttribute(int index, const std::array<float, 4>& value)
{
    glVertexAttrib4f(index, value[0], value[1], value[2], value[3]);
}

void GlCommandList::Draw(int first, int count)
{
    if (!CheckPipeline("Draw") || !PrepareVertexInput())
    {
        return;
    }
    glDrawArrays(ToGl(m_topology), first, count);
    m_tracker.OnDraw();
    ReportGlErrors("Draw");
}

void GlCommandList::DrawIndexed(int count)
{
    if (!CheckPipeline("DrawIndexed") || !PrepareVertexInput())
    {
        return;
    }
    glDrawElements(ToGl(m_topology), count, GL_UNSIGNED_INT, nullptr);
    m_tracker.OnDraw();
    ReportGlErrors("DrawIndexed");
}

void GlCommandList::Blit(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& sourceRect,
                         RenderTargetHandle destination, const Rect& destinationRect, FilterMode filter)
{
    BindFramebuffer(TargetBinding::Read, source.id);
    glReadBuffer(ToGl(sourceAttachment));
    BindFramebuffer(TargetBinding::Draw, destination.id);
    // A copy: the whole destination rectangle, as on backends with no scissor outside a pass.
    SetScissorTest(false);
#if defined(PROJECTM_SRGB_FRAMEBUFFER) && !defined(USE_GLES)
    // As in passes: sRGB encoding into the render targets, none into the host's framebuffer.
    destination.Valid() ? glEnable(GL_FRAMEBUFFER_SRGB) : glDisable(GL_FRAMEBUFFER_SRGB);
#endif
#ifdef USE_GLES
    if (!destination.Valid())
    {
        // ES only takes GL_BACK (or GL_NONE) for the default framebuffer, and a host may have
        // left it at GL_NONE.
        const GLenum back = GL_BACK;
        glDrawBuffers(1, &back);
    }
#endif
    glBlitFramebuffer(sourceRect.x, sourceRect.y, sourceRect.x + sourceRect.width, sourceRect.y + sourceRect.height,
                      destinationRect.x, destinationRect.y, destinationRect.x + destinationRect.width, destinationRect.y + destinationRect.height,
                      GL_COLOR_BUFFER_BIT, static_cast<GLenum>(ToGl(filter)));
    m_tracker.OnBlit(source, destination);
    ReportGlErrors("Blit");
}

void GlCommandList::CopyRenderTargetToTexture(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                              TextureHandle destination)
{
    BindFramebuffer(TargetBinding::Read, source.id);
    glReadBuffer(ToGl(sourceAttachment));
    ForgetUnitBindingsIfInvalidated();
    if (m_activeUnit < 0)
    {
        ActivateUnit(0);
    }
    glBindTexture(GL_TEXTURE_2D, destination.id);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, area.x, area.y, area.width, area.height);
    glBindTexture(GL_TEXTURE_2D, 0);
    OnTextureBindingDisturbed(TextureTarget::Texture2D);
    m_tracker.OnCopyToTexture(source, destination);
    ReportGlErrors("CopyRenderTargetToTexture");
}

void GlCommandList::ReadPixels(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area, void* destination)
{
    m_tracker.OnReadPixels(source);
    const uint32_t previous = BoundFramebuffer(TargetBinding::Read);
    BindFramebuffer(TargetBinding::Read, source.id);
    glReadBuffer(ToGl(sourceAttachment));
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(area.x, area.y, area.width, area.height, GL_RGBA, GL_UNSIGNED_BYTE, destination);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    BindFramebuffer(TargetBinding::Read, previous);
}

void GlCommandList::ReadPixelsToBuffer(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                       BufferHandle buffer, size_t offset)
{
    m_tracker.OnReadPixels(source);
    const uint32_t previous = BoundFramebuffer(TargetBinding::Read);
    BindFramebuffer(TargetBinding::Read, source.id);
    glReadBuffer(ToGl(sourceAttachment));
    glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer.id);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(area.x, area.y, area.width, area.height, GL_RGBA, GL_UNSIGNED_BYTE,
                 reinterpret_cast<void*>(offset)); // NOLINT(performance-no-int-to-ptr): GL takes buffer offsets as pointers.
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    BindFramebuffer(TargetBinding::Read, previous);
}

auto GlCommandList::CaptureState() -> StateSnapshot
{
    StateSnapshot state;
    state.blendEnabled = glIsEnabled(GL_BLEND) == GL_TRUE;
    GLint sourceColor{GL_ONE};
    GLint destinationColor{GL_ZERO};
    GLint sourceAlpha{GL_ONE};
    GLint destinationAlpha{GL_ZERO};
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceColor);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationColor);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    state.blendFunction = {BlendFactorFromGl(static_cast<GLenum>(sourceColor)), BlendFactorFromGl(static_cast<GLenum>(destinationColor)),
                           BlendFactorFromGl(static_cast<GLenum>(sourceAlpha)), BlendFactorFromGl(static_cast<GLenum>(destinationAlpha))};
    GLboolean depthMask{GL_TRUE};
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    state.depthMask = depthMask == GL_TRUE;
    state.viewport = Viewport();
    state.scissorEnabled = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
    GLint scissorBox[4]{};
    glGetIntegerv(GL_SCISSOR_BOX, scissorBox);
    state.scissorBox = {scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]};
    GLint activeTexture{GL_TEXTURE0};
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    state.activeTextureUnit = activeTexture - GL_TEXTURE0;
    glActiveTexture(GL_TEXTURE0);
    GLint unit0Texture{};
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &unit0Texture);
    state.unit0Texture2D = {static_cast<uint32_t>(unit0Texture)};
    glActiveTexture(GL_TEXTURE0 + state.activeTextureUnit);
    // From the context, not the record: this captures what a host left bound.
    GLint drawFramebuffer{};
    glGetIntegerv(BindingQuery(TargetBinding::ReadDraw), &drawFramebuffer);
    state.drawTarget = {static_cast<uint32_t>(drawFramebuffer)};
    return state;
}

void GlCommandList::RestoreState(const StateSnapshot& state)
{
    BindRenderTarget(TargetBinding::ReadDraw, state.drawTarget);
    state.blendEnabled ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
    glBlendFuncSeparate(ToGl(state.blendFunction.sourceColor), ToGl(state.blendFunction.destinationColor),
                        ToGl(state.blendFunction.sourceAlpha), ToGl(state.blendFunction.destinationAlpha));
    glDepthMask(state.depthMask ? GL_TRUE : GL_FALSE);
    // Pipeline state changed behind the record.
    InvalidateState();
    m_hasPipeline = false;
    SetViewport(state.viewport);
    state.scissorEnabled ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
    glScissor(state.scissorBox.x, state.scissorBox.y, state.scissorBox.width, state.scissorBox.height);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, state.unit0Texture2D.id);
    m_tracker.OnBindTexture(0, TextureTarget::Texture2D, state.unit0Texture2D);
    glActiveTexture(GL_TEXTURE0 + state.activeTextureUnit);
}

} // namespace Gl
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
