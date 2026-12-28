/**
 * @file RenderDevice.hpp
 * @brief The render-device seam: every GPU call projectM makes goes through these two interfaces.
 *
 * IRenderDevice creates, uploads and destroys resources; ICommandList sets state and records
 * passes and draws. The only implementation today is Gl::GlDevice (OpenGL 3.3 / GLES 3 /
 * WebGL 2), which issues the same GL calls the renderer made before the seam existed. The
 * interface is shaped by what Milkdrop actually draws — fullscreen quads, the warp mesh,
 * waveform lines and points, the blur chain, sprites — not by any one API, so a WebGPU
 * backend can implement it later. See docs/RENDER_DEVICE.md.
 *
 * scripts/check_gl_seam.sh fails the build if a gl* call appears outside
 * Renderer/Device/Gl/ and Renderer/Platform/. scripts/check_gl_shape.sh fails it if code outside
 * Renderer/Device/Gl/ calls one of the GL-shaped methods phase D0 (#396) removed from here.
 */
#pragma once

#include "Renderer/Device/DeviceTypes.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {

class ResourceStateTracker;

/**
 * @brief What a GL backend adds for hosts that share its context: the context's bindings and
 *        state, its redundant-state filter. IRenderDevice::GlInterop(); nullptr on other backends.
 *
 * Everything here is about state that outlives a call, which is what the device interface
 * itself has none of (docs/RENDER_DEVICE.md "No GL shape"). The renderer never needs it to draw.
 */
class IGlInterop
{
public:
    virtual ~IGlInterop() = default;

    /**
     * @brief Binds a framebuffer for the host (e.g. the default one before handing the context
     *        back). Outside passes.
     */
    virtual void BindRenderTarget(TargetBinding binding, RenderTargetHandle target) = 0;

    /**
     * @brief The framebuffer bound to a binding point (ReadDraw reports the draw binding).
     */
    [[nodiscard]] virtual auto BoundRenderTarget(TargetBinding binding) -> RenderTargetHandle = 0;

    /**
     * @brief Reads the context state a host's own GL code depends on (StateSnapshot).
     */
    [[nodiscard]] virtual auto CaptureState() -> StateSnapshot = 0;

    /**
     * @brief Puts back what CaptureState() read, and forgets what the backend last applied.
     */
    virtual void RestoreState(const StateSnapshot& state) = 0;

    /**
     * @brief Forgets which pipeline state the backend last applied, so the next SetPipeline()
     *        applies all of it.
     *
     * Backends that filter redundant state changes (GL) must not trust their record after
     * someone else used the context. ScopedDevice calls it when it installs a GL device and when
     * it hands the context back, so engine entry points and the code around them need not.
     */
    virtual void InvalidateState() = 0;

    /**
     * @brief Puts pipeline state back to its defaults: no program, blending, culling and depth
     *        testing off, depth writes and every colour channel on, no line smoothing, no vertex
     *        input, and no texture or sampler on the units bind groups used since the last reset.
     *
     * The state the renderer left a host's context in before pipelines existed: entry points
     * that draw call it on the way out (ScopedPipelineReset), for the host's GL code.
     */
    virtual void ResetPipelineState() = 0;

    /**
     * @brief Asks for the highest-quality derivatives and mipmap generation (GL hints), for a
     *        host that wants them in its context (the WASM host does).
     */
    virtual void SetNicestQualityHints() = 0;
};

/**
 * @brief State changes, passes, draws, copies and readback.
 *
 * Commands execute in order. On the GL backend they execute immediately, so a query
 * (Viewport()) answers from the context and sees changes a host made outside projectM. No
 * command depends on something an earlier one bound, except the pass encoder's own state
 * (pipeline, bind groups, vertex input) as on WebGPU.
 */
class ICommandList
{
public:
    virtual ~ICommandList() = default;

    // ---- Passes and render targets ------------------------------------------------------

    /**
     * @brief Starts a render pass on its target: sets the viewport and applies the load op.
     *
     * Every draw and clear happens inside a pass, and passes do not nest: EndRenderPass() ends
     * it. Inside a pass the target and its attachments are fixed, its attachments must not be
     * sampled, and copies, blits and readbacks are not allowed (they are WebGPU encoder
     * commands, not pass commands). The validation layer reports each of these as a pass
     * violation; see ResourceStateTracker.
     */
    virtual void BeginRenderPass(const RenderPassDesc& pass) = 0;

    /**
     * @brief Ends the current render pass. Its attachments may be sampled from here on.
     */
    virtual void EndRenderPass() = 0;

    /**
     * @brief The open render pass, or nullptr. Code that has to render elsewhere while its
     *        caller's pass is open ends it and later begins RenderPassDesc::Resumed().
     */
    [[nodiscard]] virtual auto CurrentRenderPass() const -> const RenderPassDesc* = 0;

    // ---- Fixed-function state ---------------------------------------------------------

    virtual void SetViewport(const Rect& viewport) = 0;
    [[nodiscard]] virtual auto Viewport() -> Rect = 0;

    /**
     * @brief Clears the current pass's target: the colour attachments to @a color, depth to 1
     *        and stencil to 0, as @a clearMask says. Clears every channel and the whole depth
     *        buffer, whatever the current pipeline's write masks say.
     */
    virtual void Clear(uint8_t clearMask, const std::array<float, 4>& color = {}) = 0;

    /**
     * @brief Clears one colour output (colour slot n, see RenderTargetDesc) of the current pass's
     *        target to @a color. An empty slot has nothing to clear.
     *
     * Only the channels @a writeMask enables (red, green, blue, alpha) change.
     */
    virtual void ClearColorAttachment(int drawBuffer, const std::array<float, 4>& color,
                                      const std::array<bool, 4>& writeMask = {true, true, true, true}) = 0;

    // ---- Pipelines and bindings -------------------------------------------------------

    /**
     * @brief Makes a pipeline current: its program, blending, culling, depth state, colour
     *        write masks and topology apply to the following draws.
     *
     * An invalid or destroyed handle is ignored (and logged once).
     */
    virtual void SetPipeline(PipelineHandle pipeline) = 0;

    /**
     * @brief Binds @a size bytes of a uniform buffer, starting at @a offset, to uniform block
     *        slot @a slot. Programs read it through the block their layout puts on that slot
     *        (BindGroupLayoutDesc::uniformBlocks).
     *
     * @a offset must be a multiple of IRenderDevice::UniformBufferOffsetAlignment(). An invalid
     * handle unbinds the slot. The binding is not pipeline state and survives SetPipeline();
     * IGlInterop::ResetPipelineState() unbinds every slot bound since the last reset.
     */
    virtual void BindUniformBuffer(int slot, BufferHandle buffer, size_t offset, size_t size) = 0;

    /**
     * @brief Makes a bind group's textures, samplers and uniform buffer ranges current for the
     *        following draws.
     * @param dynamicOffsets One byte offset per uniform buffer binding with dynamicOffset, in
     *                       order; each a multiple of IRenderDevice::UniformBufferOffsetAlignment().
     *
     * An invalid or destroyed handle is ignored.
     */
    virtual void SetBindGroup(BindGroupHandle group, std::span<const uint32_t> dynamicOffsets) = 0;

    /**
     * @brief SetBindGroup() with a group that is not kept: for draws whose textures change from
     *        frame to frame (ping-pong targets, the transition's two presets). A WebGPU backend
     *        creates (and caches) the group.
     *
     * Every texture a draw samples comes from a bind group: there is no other way to bind one.
     * The unit of each binding is the unit the program's BindGroupLayoutDesc gives the sampler.
     */
    virtual void SetBindGroup(const BindGroupDesc& group, std::span<const uint32_t> dynamicOffsets) = 0;

    // ---- Geometry and draws -----------------------------------------------------------

    /**
     * @brief Makes a vertex input's buffers the source of the following draws; the current
     *        pipeline's VertexLayout says how they are read.
     *
     * Every draw needs one: a draw without a valid vertex input is skipped (and logged once). A
     * draw that reads no vertex buffers (gl_VertexID / vertex_index only) uses an input created
     * from an empty VertexInputDesc.
     */
    virtual void SetVertexInput(VertexInputHandle input) = 0;

    /**
     * @brief Draws @a count vertices of the current vertex input, in order, as the current
     *        pipeline's topology. Does nothing without a current pipeline and vertex input.
     */
    virtual void Draw(int first, int count) = 0;

    /**
     * @brief Draws @a count 32-bit indices from the current vertex input's index buffer, as the
     *        current pipeline's topology. Does nothing without a current pipeline and vertex input.
     */
    virtual void DrawIndexed(int count) = 0;

    /**
     * @brief Draws @a count vertices @a instances times. Attributes from instance-step buffers
     *        (VertexLayout::AddInstanceBuffer()) read element n in instance n, which the shader
     *        sees as gl_InstanceID / instance_index.
     *
     * Not for points, line loops and triangle fans: a backend may draw those in ways of its own.
     */
    virtual void DrawInstanced(int first, int count, int instances) = 0;

    // ---- Copies and readback ----------------------------------------------------------

    /**
     * @brief Copies @a source's @a sourceRect, from attachment @a sourceAttachment, into
     *        @a destination's @a destinationRect, scaling and flipping as the rectangles say (a
     *        negative-width or negative-height rectangle mirrors). Ignores blending and scissors.
     *
     * Outside passes. Attachment Back of the default framebuffer (handle 0) is the host's back
     * buffer. On GL, @a source is left the read target and @a destination the draw target.
     */
    virtual void Blit(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& sourceRect,
                      RenderTargetHandle destination, const Rect& destinationRect, FilterMode filter) = 0;

    /**
     * @brief Copies @a area of @a source's attachment @a sourceAttachment into @a destination
     *        (a 2D texture) at its origin, unscaled (WebGPU's copyTextureToTexture). Outside passes.
     */
    virtual void CopyRenderTargetToTexture(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                           TextureHandle destination) = 0;

    /**
     * @brief Reads RGBA8 pixels of @a area from @a source's attachment @a sourceAttachment into
     *        @a destination, rows tightly packed, bottom row first. Waits for the GPU. Outside passes.
     */
    virtual void ReadPixels(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area, void* destination) = 0;

    /**
     * @brief Reads RGBA8 pixels of @a area from @a source's attachment @a sourceAttachment into a
     *        PixelPack buffer at @a offset, rows tightly packed, bottom row first, without waiting:
     *        fence it (IRenderDevice::CreateFence()) and read the buffer back
     *        (IRenderDevice::ReadBuffer()) once it has signalled. Outside passes.
     */
    virtual void ReadPixelsToBuffer(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                    BufferHandle buffer, size_t offset) = 0;
};

/**
 * @brief Creates, uploads and destroys GPU resources; answers capability queries.
 *
 * Methods must be called with the backend's context current (on GL: the context projectM
 * was created in). Destroy*() of an invalid handle is a no-op.
 */
class IRenderDevice
{
public:
    virtual ~IRenderDevice() = default;

    /**
     * @brief The command list commands for this device are recorded into.
     */
    [[nodiscard]] virtual auto Commands() -> ICommandList& = 0;

    /**
     * @brief The validation layer, see ResourceStateTracker.
     */
    [[nodiscard]] virtual auto Validation() -> ResourceStateTracker& = 0;

    /**
     * @brief The GL interop extension, or nullptr on a device that is not GL.
     *
     * For host code that shares a GL context with projectM (the WASM compositor, a GL host's
     * state). The renderer never needs it to draw.
     */
    [[nodiscard]] virtual auto GlInterop() -> IGlInterop*
    {
        return nullptr;
    }

#ifdef PROJECTM_WEBGPU
    /**
     * @brief The end of an entry point that draws: hands the recorded commands to the GPU.
     *        Nothing on GL, whose driver takes them as they come.
     */
    virtual void EndFrame()
    {
    }
#endif

    // ---- Capabilities ----------------------------------------------------------------

    /**
     * @brief The shading language programs are compiled from (the ShaderSource of a
     *        ShaderModuleDesc this device uses) and the version the driver reports.
     */
    [[nodiscard]] virtual auto ShadingLanguage() -> ShaderLanguageVersion = 0;

    /**
     * @brief Whether programs can link on driver threads (KHR_parallel_shader_compile).
     */
    [[nodiscard]] virtual auto SupportsParallelShaderCompile() -> bool = 0;

    /**
     * @brief The largest anisotropic filtering limit, or 0 without anisotropic filtering.
     */
    [[nodiscard]] virtual auto MaxTextureAnisotropy() -> float = 0;

    /**
     * @brief The alignment a uniform buffer range passed to ICommandList::BindUniformBuffer()
     *        must start at, in bytes (GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT; 256 on WebGPU).
     */
    [[nodiscard]] virtual auto UniformBufferOffsetAlignment() -> size_t = 0;

    /**
     * @brief Whether a texture of @a format can be a colour attachment, with blending. Asked
     *        before a float target is picked (Renderer::RenderContext::feedbackFormat): GL ES and
     *        WebGL 2 only promise the 8-bit formats.
     */
    [[nodiscard]] virtual auto CanRenderTo(TextureFormat format) -> bool = 0;

    // ---- Textures and samplers --------------------------------------------------------

    /**
     * @brief Allocates a texture and uploads @a data (may be nullptr) in the format's layout.
     */
    [[nodiscard]] virtual auto CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle = 0;

    /**
     * @brief Re-specifies a texture's storage from @a desc and uploads @a data (may be nullptr).
     */
    virtual void UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data) = 0;

    /**
     * @brief Uploads @a data over a texture's whole image without re-specifying its storage.
     *
     * For textures rewritten every frame (live camera/video slots): unlike UpdateTexture() the
     * driver keeps the allocation. @a desc must match the texture's current size and format, and
     * @a data must hold a full image in that layout.
     */
    virtual void WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data) = 0;

    virtual void DestroyTexture(TextureHandle texture) = 0;

    /**
     * @brief Creates an immutable sampler object (WebGPU samplers cannot change either).
     */
    [[nodiscard]] virtual auto CreateSampler(const TextureSampling& sampling) -> SamplerHandle = 0;
    virtual void DestroySampler(SamplerHandle sampler) = 0;

    // ---- Buffers and vertex inputs ---------------------------------------------------

    /**
     * @brief Creates a buffer of @a desc.bytes for one kind of contents, filled from @a data
     *        (contents undefined if nullptr).
     */
    [[nodiscard]] virtual auto CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle = 0;

    /**
     * @brief Re-specifies a buffer's storage from @a desc (same kind) and fills it from @a data.
     *        The handle stays valid, and vertex inputs that hold it read the new storage.
     */
    virtual void UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data) = 0;

    virtual void DestroyBuffer(BufferHandle buffer) = 0;

    /**
     * @brief Copies @a bytes of @a data into a buffer at @a offset, ordered before the commands
     *        issued after it (WebGPU's queue.writeBuffer()). Leaves no buffer bound for any kind.
     */
    virtual void WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes) = 0;

    /**
     * @brief Copies @a bytes of a buffer, from @a offset, to @a destination: a finished
     *        ICommandList::ReadPixelsToBuffer(), for one.
     */
    virtual void ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination) = 0;

    /**
     * @brief Creates a vertex input: the vertex and index buffers draws read (ICommandList::SetVertexInput()).
     *
     * On GL it is a vertex array object, which belongs to the context it is created in.
     */
    [[nodiscard]] virtual auto CreateVertexInput(const VertexInputDesc& desc) -> VertexInputHandle = 0;
    virtual void DestroyVertexInput(VertexInputHandle input) = 0;

    // ---- Render targets -------------------------------------------------------------

    /**
     * @brief Creates a render target with @a desc's attachments. Check it with
     *        ValidateRenderTarget() before drawing to it.
     */
    [[nodiscard]] virtual auto CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle = 0;

    /**
     * @brief Re-specifies a render target's attachments; the handle stays valid. Not on the
     *        target of the open render pass (a pass violation).
     *
     * For targets whose textures are reallocated (resizes) or that render into one texture after
     * another (the blur chain). A WebGPU backend only keeps the description: its passes name the
     * attachments' views.
     */
    virtual void UpdateRenderTarget(RenderTargetHandle target, const RenderTargetDesc& desc) = 0;

    /**
     * @brief Checks whether the driver can render to @a target with its attachments.
     */
    [[nodiscard]] virtual auto ValidateRenderTarget(RenderTargetHandle target) -> RenderTargetStatus = 0;

    /**
     * @brief The description a target was created or last updated with, or nullptr for an
     *        unknown handle (the default framebuffer, a host's framebuffer).
     */
    [[nodiscard]] virtual auto RenderTarget(RenderTargetHandle target) const -> const RenderTargetDesc* = 0;

    virtual void DestroyRenderTarget(RenderTargetHandle target) = 0;

    // ---- Programs ------------------------------------------------------------------

    [[nodiscard]] virtual auto CreateProgram() -> ProgramHandle = 0;

    /**
     * @brief Destroys a program and every pipeline created with it.
     */
    virtual void DestroyProgram(ProgramHandle program) = 0;

    /**
     * @brief Starts compiling and linking a program from the module's source in this device's
     *        language (ShadingLanguage()) without waiting for the result.
     *
     * Nothing is read back, so with KHR_parallel_shader_compile the driver does the work on
     * its own threads. Call FinishCompileProgram() (or AbandonCompileProgram()) with the result.
     */
    [[nodiscard]] virtual auto BeginCompileProgram(ProgramHandle program, const ShaderModuleDesc& module) -> PendingProgram = 0;

    /**
     * @brief Whether the driver has finished a started compile and link. Does not block.
     *        Only meaningful with SupportsParallelShaderCompile().
     */
    [[nodiscard]] virtual auto IsProgramCompileComplete(ProgramHandle program) -> bool = 0;

    /**
     * @brief Waits for a started compile, checks vertex stage, fragment stage and link in
     *        that order, and releases the stage objects. After a successful link, applies the
     *        module's BindGroupLayoutDesc to the program.
     */
    [[nodiscard]] virtual auto FinishCompileProgram(ProgramHandle program, const PendingProgram& pending) -> ProgramCompileResult = 0;

    /**
     * @brief Releases the stage objects of a started compile without checking it.
     */
    virtual void AbandonCompileProgram(ProgramHandle program, const PendingProgram& pending) = 0;

    // ---- Pipelines -------------------------------------------------------------------

    /**
     * @brief The pipeline for @a desc. Equal descriptions get the same handle (the device
     *        keeps a cache keyed by Hash(desc)), so callers may ask every frame.
     *
     * The pipeline lives until its program is destroyed. An invalid program gives an invalid handle.
     */
    [[nodiscard]] virtual auto CreatePipeline(const PipelineDesc& desc) -> PipelineHandle = 0;

    /**
     * @brief The description a pipeline was created from, or nullptr for an unknown handle.
     */
    [[nodiscard]] virtual auto Pipeline(PipelineHandle pipeline) const -> const PipelineDesc* = 0;

    /**
     * @brief How many pipelines the device holds (for tests and the perf HUD).
     */
    [[nodiscard]] virtual auto PipelineCount() const -> size_t = 0;

    // ---- Bind groups -----------------------------------------------------------------

    /**
     * @brief Creates an immutable bind group. Create them when the resources are known (preset
     *        load) and reuse them; destroying a texture or sampler a group holds leaves the group
     *        binding nothing in its place.
     */
    [[nodiscard]] virtual auto CreateBindGroup(const BindGroupDesc& desc) -> BindGroupHandle = 0;
    virtual void DestroyBindGroup(BindGroupHandle group) = 0;

    /**
     * @brief The description a group was created from, or nullptr for an unknown handle.
     */
    [[nodiscard]] virtual auto BindGroup(BindGroupHandle group) const -> const BindGroupDesc* = 0;

    /**
     * @brief How many bind groups the device holds (for tests and leak checks).
     */
    [[nodiscard]] virtual auto BindGroupCount() const -> size_t = 0;

    // ---- Fences ----------------------------------------------------------------------

    /**
     * @brief Inserts a fence after every command issued so far.
     */
    [[nodiscard]] virtual auto CreateFence() -> FenceHandle = 0;
    [[nodiscard]] virtual auto PollFence(FenceHandle fence) -> FenceStatus = 0;
    virtual void DestroyFence(FenceHandle fence) = 0;
};

/**
 * @brief The device this thread renders with.
 *
 * A device installed with ScopedDevice, else the process-wide GL device. Resource wrappers
 * (Texture, Shader, Framebuffer, ...) remember the device that created them.
 */
auto Current() -> IRenderDevice&;

#ifdef PROJECTM_WEBGPU
/**
 * @brief Makes @a device this thread's current device outside every ScopedDevice, nullptr the GL
 *        device again: for a host that draws with a WebGPU context itself, where a GL host makes
 *        its GL context current.
 */
void MakeCurrent(IRenderDevice* device);
#endif

/**
 * @brief Makes @a device this thread's current device until destroyed.
 */
class ScopedDevice
{
public:
    explicit ScopedDevice(IRenderDevice& device);
    ~ScopedDevice();

    ScopedDevice(const ScopedDevice&) = delete;
    auto operator=(const ScopedDevice&) -> ScopedDevice& = delete;
    ScopedDevice(ScopedDevice&&) = delete;
    auto operator=(ScopedDevice&&) -> ScopedDevice& = delete;

private:
    IRenderDevice* m_previous;
};

/**
 * @brief Shorthand for Current().Commands().
 */
inline auto Commands() -> ICommandList&
{
    return Current().Commands();
}

/**
 * @brief GL hosts: binds @a target for drawing, the framebuffer a host finds bound when an entry
 *        point returns (the default one after a preset load or a burn-in, the output after a
 *        frame). Does nothing on other backends, which have no bound framebuffer.
 */
inline void HandBackRenderTarget(IRenderDevice& device, RenderTargetHandle target)
{
    if (auto* gl = device.GlInterop())
    {
        gl->BindRenderTarget(TargetBinding::Draw, target);
    }
}

/**
 * @brief Makes the pipeline for @a desc current on @a device (created on first use, cached after).
 */
inline void SetPipeline(IRenderDevice& device, const PipelineDesc& desc)
{
    device.Commands().SetPipeline(device.CreatePipeline(desc));
}

/**
 * @brief SetPipeline() on the current device.
 */
inline void SetPipeline(const PipelineDesc& desc)
{
    SetPipeline(Current(), desc);
}

/**
 * @brief Ends the open render pass for its lifetime and resumes it (RenderPassDesc::Resumed())
 *        when it goes out of scope. Does nothing if no pass is open.
 *
 * For code that renders into targets of its own in the middle of its caller's pass, such as a
 * preset's extra shader passes: on WebGPU that is ending the pass encoder and beginning a new
 * one that loads the contents.
 */
class ScopedPassInterruption
{
public:
    explicit ScopedPassInterruption(ICommandList& commands)
        : m_commands(commands)
    {
        if (const auto* pass = commands.CurrentRenderPass())
        {
            m_resume = pass->Resumed();
            commands.EndRenderPass();
        }
    }

    ~ScopedPassInterruption()
    {
        if (m_resume)
        {
            m_commands.BeginRenderPass(*m_resume);
        }
    }

    ScopedPassInterruption(const ScopedPassInterruption&) = delete;
    ScopedPassInterruption(ScopedPassInterruption&&) = delete;
    auto operator=(const ScopedPassInterruption&) -> ScopedPassInterruption& = delete;
    auto operator=(ScopedPassInterruption&&) -> ScopedPassInterruption& = delete;

private:
    ICommandList& m_commands;
    std::optional<RenderPassDesc> m_resume;
};

/**
 * @brief Calls IGlInterop::ResetPipelineState() on the current device when it goes out of
 *        scope; on a device that is not GL, EndFrame().
 *
 * Entry points that draw hold one, so the host's GL code finds GL's default blend, depth and
 * cull state afterwards, whatever pipeline drew last.
 */
class ScopedPipelineReset
{
public:
    ScopedPipelineReset()
        : m_gl(Current().GlInterop())
    {
    }

    ~ScopedPipelineReset()
    {
#ifdef PROJECTM_WEBGPU
        Current().EndFrame();
#endif
        if (m_gl != nullptr)
        {
            m_gl->ResetPipelineState();
        }
    }

    ScopedPipelineReset(const ScopedPipelineReset&) = delete;
    ScopedPipelineReset(ScopedPipelineReset&&) = delete;
    auto operator=(const ScopedPipelineReset&) -> ScopedPipelineReset& = delete;
    auto operator=(ScopedPipelineReset&&) -> ScopedPipelineReset& = delete;

private:
    IGlInterop* m_gl;
};

} // namespace Device
} // namespace Renderer
} // namespace libprojectM
