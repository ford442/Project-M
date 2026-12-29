/**
 * @file GlDevice.hpp
 * @brief The OpenGL 3.3 / GLES 3 / WebGL 2 render device.
 *
 * The renderer draws the pixels it drew before the device seam existed (docs/RENDER_DEVICE.md
 * "Equivalence"). Queries go to the context, and context state the command list skips setting
 * again is forgotten on InvalidateState(), because projectM shares its context with the host.
 */
#pragma once

#include "Renderer/Device/RenderDevice.hpp"
#include "Renderer/Device/ResourceStateTracker.hpp"

#include <atomic>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Gl {

/**
 * @brief Immediate-mode GL command list.
 */
class GlDevice;

class GlCommandList final : public ICommandList, public IGlInterop
{
public:
    GlCommandList(GlDevice& device, ResourceStateTracker& tracker);

    void BeginRenderPass(const RenderPassDesc& pass) override;
    void EndRenderPass() override;
    auto CurrentRenderPass() const -> const RenderPassDesc* override;

    void SetViewport(const Rect& viewport) override;
    auto Viewport() -> Rect override;
    void Clear(uint8_t clearMask, const std::array<float, 4>& color) override;
    void ClearColorAttachment(int drawBuffer, const std::array<float, 4>& color, const std::array<bool, 4>& writeMask) override;

    void SetPipeline(PipelineHandle pipeline) override;
    void BindUniformBuffer(int slot, BufferHandle buffer, size_t offset, size_t size) override;
    void SetBindGroup(BindGroupHandle group, std::span<const uint32_t> dynamicOffsets) override;
    void SetBindGroup(const BindGroupDesc& group, std::span<const uint32_t> dynamicOffsets) override;

    void SetVertexInput(VertexInputHandle input) override;
    void Draw(int first, int count) override;
    void DrawIndexed(int count) override;
    void DrawInstanced(int first, int count, int instances) override;

    void Blit(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& sourceRect,
              RenderTargetHandle destination, const Rect& destinationRect, FilterMode filter) override;
    void CopyRenderTargetToTexture(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                                   TextureHandle destination) override;
    void ReadPixels(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area, void* destination) override;
    void ReadPixelsToBuffer(RenderTargetHandle source, AttachmentPoint sourceAttachment, const Rect& area,
                            BufferHandle buffer, size_t offset) override;

    // IGlInterop
    void BindRenderTarget(TargetBinding binding, RenderTargetHandle target) override;
    auto BoundRenderTarget(TargetBinding binding) -> RenderTargetHandle override;
    auto CaptureState() -> StateSnapshot override;
    void RestoreState(const StateSnapshot& state) override;
    void InvalidateState() override;
    void ResetPipelineState() override;
    void SetNicestQualityHints() override;

    /**
     * @brief Binds a framebuffer (Read, Draw or ReadDraw) and remembers it.
     */
    void BindFramebuffer(TargetBinding binding, uint32_t framebuffer);

    /**
     * @brief The framebuffer bound to Read or Draw (ReadDraw: Draw): remembered, or queried
     *        from the context after InvalidateState().
     */
    auto BoundFramebuffer(TargetBinding binding) -> uint32_t;

    /**
     * @brief The device deleted a framebuffer, which GL unbinds where it was bound.
     */
    void OnFramebufferDeleted(uint32_t framebuffer);

    /**
     * @brief The device destroyed @a program: forget it as the current one.
     */
    void OnProgramDestroyed(ProgramHandle program);

    /**
     * @brief The device bound and unbound a texture on the active unit (texture uploads), or
     *        deleted one: forget what that unit, or every unit holding @a deleted, has bound.
     */
    void OnTextureBindingDisturbed(TextureTarget target);
    void OnTextureDeleted(TextureHandle deleted);
    void OnSamplerDeleted(SamplerHandle deleted);

    /**
     * @brief The device bound vertex array 0 (creating a vertex input or an index buffer), or
     *        destroyed @a input.
     */
    void OnVertexArrayUnbound();
    void OnVertexInputDestroyed(VertexInputHandle input);

private:
    /**
     * @brief Sets the colour glClear() writes (GL state: set before each clear).
     */
    void SetClearColor(const std::array<float, 4>& color);

    /**
     * @brief The fixed-function state the last SetPipeline() put on the context.
     */
    struct AppliedState {
        ProgramHandle program;
        BlendState blend;
        RasterState raster;
        DepthStencilState depthStencil;
        std::array<bool, 4> colorMask{true, true, true, true}; //!< Applied to every draw buffer.
        bool shaderPointSize{false};                           //!< GL_PROGRAM_POINT_SIZE (desktop GL only).
    };

    /**
     * @brief Puts @a desc's state on the context, skipping what is already there.
     */
    void Apply(const PipelineDesc& desc);
    void ApplyProgram(ProgramHandle program, bool known);
    void ApplyColorMask(const std::array<bool, 4>& mask, bool known);
    void ApplyDepthWrite(bool enabled, bool known);

    /**
     * @brief A render pass's scissor and dither switches.
     */
    void ApplyPassState(const RenderPassDesc& pass);
    void ForgetPassSwitchesIfInvalidated();
    void SetScissorTest(bool enabled);
    void SetDither(bool enabled);

    /**
     * @brief Binds a texture and its sampler on a unit, skipping what the unit already has.
     */
    void BindUnit(const TextureBinding& binding);
    void ActivateUnit(int unit);

    /**
     * @brief Binds the current vertex input's vertex array and points its attributes at its
     *        buffers as the current pipeline's layout says. False without a vertex input.
     */
    auto PrepareVertexInput() -> bool;
    void UnbindVertexArray();

    /**
     * @brief Draws need a pipeline: logs once and returns false without one.
     */
    auto CheckPipeline(const char* draw) -> bool;

    /**
     * @brief With validation on, drains glGetError() and logs each distinct error once,
     *        as "[RenderDevice] GL error ... after <operation>". A no-op otherwise, so
     *        release paths never pay for the round trip (a sync point under WebGL).
     */
    void ReportGlErrors(const char* operation);

    GlDevice& m_device;
    ResourceStateTracker& m_tracker;
    std::set<std::string> m_reportedGlErrors; //!< "<operation>:<code>" pairs already logged.

    AppliedState m_applied;                 //!< Valid while m_stateKnown.
    std::atomic<bool> m_stateKnown{false};  //!< Cleared from any thread by InvalidateState().
    bool m_hasPipeline{false};              //!< A draw has a pipeline (topology) to use.
    PrimitiveType m_topology{PrimitiveType::Triangles};
    VertexLayout m_vertexLayout; //!< The current pipeline's.
    bool m_reportedMissingPipeline{false};
    bool m_reportedMissingVertexInput{false};
    bool m_reportedUnknownPipeline{false};
    uint32_t m_boundUniformSlots{}; //!< Bit n: slot n had a buffer bound since the last reset.

    /**
     * @brief What a texture unit has bound, as far as this command list knows; SetBindGroup()
     *        skips bindings that are already there.
     */
    struct UnitBinding {
        std::optional<TextureHandle> texture2D;
        std::optional<TextureHandle> texture3D;
        std::optional<SamplerHandle> sampler;
    };
    static constexpr int TrackedUnits = 32;
    /**
     * @brief After InvalidateState(): forgets the units' bindings, the active unit and the bound
     *        vertex array.
     */
    void ForgetUnitBindingsIfInvalidated();
    std::array<UnitBinding, TrackedUnits> m_units{};
    int m_activeUnit{-1};                  //!< -1: unknown.
    std::atomic<bool> m_unitsKnown{false}; //!< Cleared from any thread by InvalidateState().
    uint32_t m_usedUnits{};                //!< Bit n: a bind group used unit n since the last reset.
    std::optional<RenderPassDesc> m_pass; //!< The open render pass.

    VertexInputHandle m_vertexInput; //!< SetVertexInput().
    //! The vertex array bound on the context (0 or a vertex input's); unknown after InvalidateState().
    std::optional<uint32_t> m_boundVertexArray;
    //! The framebuffers bound for reading and drawing; unknown after InvalidateState().
    std::optional<uint32_t> m_readFramebuffer;
    std::optional<uint32_t> m_drawFramebuffer;

    //! The scissor test and dither switches on the context; each unknown until set, and after InvalidateState().
    struct PassSwitches {
        std::optional<bool> scissor;
        std::optional<bool> dither;
    };
    PassSwitches m_passSwitches;
    std::atomic<bool> m_passSwitchesKnown{false}; //!< Cleared from any thread by InvalidateState().
};

/**
 * @brief The GL render device. Holds records of the objects GL has no counterpart for (pipelines,
 *        bind groups, vertex inputs' layouts) and the (optional) validation tracker.
 */
class GlDevice : public IRenderDevice
{
public:
    /**
     * @brief Creates the device. PROJECTM_DEVICE_VALIDATION=1 starts it with validation on.
     */
    GlDevice();

    auto Commands() -> ICommandList& override;
    auto Validation() -> ResourceStateTracker& override;
    auto GlInterop() -> IGlInterop* override;

    auto ShadingLanguage() -> ShaderLanguageVersion override;
    auto SupportsParallelShaderCompile() -> bool override;
    auto MaxTextureAnisotropy() -> float override;
    auto UniformBufferOffsetAlignment() -> size_t override;
    auto CanRenderTo(TextureFormat format) -> bool override;

    auto CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle override;
    void UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data) override;
    void WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data) override;
    void DestroyTexture(TextureHandle texture) override;

    auto CreateSampler(const TextureSampling& sampling) -> SamplerHandle override;
    void DestroySampler(SamplerHandle sampler) override;

    auto CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle override;
    void UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data) override;
    void DestroyBuffer(BufferHandle buffer) override;
    void WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes) override;
    void ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination) override;

    auto CreateVertexInput(const VertexInputDesc& desc) -> VertexInputHandle override;
    void DestroyVertexInput(VertexInputHandle input) override;

    auto CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle override;
    void UpdateRenderTarget(RenderTargetHandle target, const RenderTargetDesc& desc) override;
    auto ValidateRenderTarget(RenderTargetHandle target) -> RenderTargetStatus override;
    auto RenderTarget(RenderTargetHandle target) const -> const RenderTargetDesc* override;
    void DestroyRenderTarget(RenderTargetHandle target) override;

    auto CreateProgram() -> ProgramHandle override;
    void DestroyProgram(ProgramHandle program) override;
    auto BeginCompileProgram(ProgramHandle program, const ShaderModuleDesc& module) -> PendingProgram override;
    auto IsProgramCompileComplete(ProgramHandle program) -> bool override;
    auto FinishCompileProgram(ProgramHandle program, const PendingProgram& pending) -> ProgramCompileResult override;
    void AbandonCompileProgram(ProgramHandle program, const PendingProgram& pending) override;

    auto CreatePipeline(const PipelineDesc& desc) -> PipelineHandle override;
    auto Pipeline(PipelineHandle pipeline) const -> const PipelineDesc* override;
    auto PipelineCount() const -> size_t override;

    auto CreateBindGroup(const BindGroupDesc& desc) -> BindGroupHandle override;
    void DestroyBindGroup(BindGroupHandle group) override;
    auto BindGroup(BindGroupHandle group) const -> const BindGroupDesc* override;
    auto BindGroupCount() const -> size_t override;

    auto CreateFence() -> FenceHandle override;
    auto PollFence(FenceHandle fence) -> FenceStatus override;
    void DestroyFence(FenceHandle fence) override;

    /**
     * @brief A vertex input: its vertex array and buffers, and the layout its attribute pointers
     *        were last set from (by GlCommandList at draw time).
     */
    struct VertexInputRecord {
        uint32_t vertexArray{};
        VertexInputDesc desc;
        std::optional<VertexLayout> appliedLayout;
        uint32_t enabledLocations{};   //!< Bit n: attribute array n is enabled.
        uint32_t instancedLocations{}; //!< Bit n: attribute n has divisor 1 (VertexStepMode::Instance).
    };

    /**
     * @brief The record of a vertex input, or nullptr for an unknown handle.
     */
    auto FindVertexInput(VertexInputHandle input) -> VertexInputRecord*;

private:
    /**
     * @brief Tells the tracker which uniform locations of a linked program are samplers.
     */
    void RegisterSamplerUniforms(ProgramHandle program);

    /**
     * @brief Points a linked program's samplers at their units and its blocks at their slots.
     */
    void ApplyBindGroupLayout(ProgramHandle program, const BindGroupLayoutDesc& layout);

    /**
     * @brief Makes a linked program's uniform block @a name read from uniform buffer slot @a slot.
     *        GLSL 3.30 / ESSL 3.00 cannot say layout(binding = n), so each link does this for the
     *        blocks of the module's layout. False if the program has no such active block.
     */
    auto BindUniformBlock(ProgramHandle program, const char* name, int slot) -> bool;

    ResourceStateTracker m_tracker;
    GlCommandList m_commands{*this, m_tracker};

    //! Pipelines by id. Ids are never reused, so a stale handle finds nothing. Render thread only,
    //! like the programs they belong to (a prepare job holds no GL objects, see preset_prepare.h).
    std::unordered_map<uint32_t, PipelineDesc> m_pipelines;
    std::unordered_multimap<size_t, uint32_t> m_pipelinesByHash; //!< Hash(desc) to ids.
    uint32_t m_nextPipelineId{1};

    std::unordered_map<TextureFormat, bool> m_renderableFormats; //!< CanRenderTo()'s answers, probed once per format.

    std::unordered_map<uint32_t, BindGroupDesc> m_bindGroups; //!< By id; ids are never reused.
    uint32_t m_nextBindGroupId{1};

    //! Vertex inputs by id; ids are never reused. A vertex array belongs to the context it was
    //! created in, like every other GL object projectM creates, so the record holds no context.
    std::unordered_map<uint32_t, VertexInputRecord> m_vertexInputs;
    uint32_t m_nextVertexInputId{1};

    /**
     * @brief A render target: what is attached, which slots may hold a deleted texture, and the
     *        draw buffers set on the framebuffer.
     */
    struct RenderTargetRecord {
        RenderTargetDesc desc;
        uint32_t staleSlots{};  //!< Bit n: slot n's texture was deleted (attach again even if the name is reused).
        uint32_t outputSlots{}; //!< Bit n: glDrawBuffers() has fragment output n write slot n.
    };
    std::unordered_map<uint32_t, RenderTargetRecord> m_renderTargets; //!< By framebuffer name.
};

} // namespace Gl
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
