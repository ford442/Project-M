/**
 * @file WgpuDevice.hpp
 * @brief IRenderDevice on WebGPU (Dawn natively, emdawnwebgpu in a browser).
 */
#pragma once

#include "Renderer/Device/RenderDevice.hpp"
#include "Renderer/Device/ResourceStateTracker.hpp"
#include "Renderer/Device/Wgpu/WgpuCommandList.hpp"
#include "Renderer/Device/Wgpu/WgpuContext.hpp"

#include <memory>
#include <unordered_map>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/**
 * @brief The WebGPU backend. Resources live in the WgpuContext, pipelines, bind groups and
 *        vertex inputs in the device, as with GlDevice and its GL context.
 */
class WgpuDevice : public IRenderDevice
{
public:
    explicit WgpuDevice(std::shared_ptr<WgpuContext> context);

    WgpuDevice(const WgpuDevice&) = delete;
    auto operator=(const WgpuDevice&) -> WgpuDevice& = delete;

    auto Context() -> WgpuContext&
    {
        return *m_context;
    }

    [[nodiscard]] auto Commands() -> ICommandList& override;
    [[nodiscard]] auto Validation() -> ResourceStateTracker& override;
    void EndFrame() override;

    [[nodiscard]] auto ShadingLanguage() -> ShaderLanguageVersion override;
    [[nodiscard]] auto SupportsParallelShaderCompile() -> bool override;
    [[nodiscard]] auto MaxTextureAnisotropy() -> float override;
    [[nodiscard]] auto UniformBufferOffsetAlignment() -> size_t override;
    [[nodiscard]] auto CanRenderTo(TextureFormat format) -> bool override;

    [[nodiscard]] auto CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle override;
    void UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data) override;
    void WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data) override;
    void DestroyTexture(TextureHandle texture) override;
    [[nodiscard]] auto CreateSampler(const TextureSampling& sampling) -> SamplerHandle override;
    void DestroySampler(SamplerHandle sampler) override;

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle override;
    void UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data) override;
    void DestroyBuffer(BufferHandle buffer) override;
    void WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes) override;
    void ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination) override;
    [[nodiscard]] auto CreateVertexInput(const VertexInputDesc& desc) -> VertexInputHandle override;
    void DestroyVertexInput(VertexInputHandle input) override;

    [[nodiscard]] auto CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle override;
    void UpdateRenderTarget(RenderTargetHandle target, const RenderTargetDesc& desc) override;
    [[nodiscard]] auto ValidateRenderTarget(RenderTargetHandle target) -> RenderTargetStatus override;
    [[nodiscard]] auto RenderTarget(RenderTargetHandle target) const -> const RenderTargetDesc* override;
    void DestroyRenderTarget(RenderTargetHandle target) override;

    [[nodiscard]] auto CreateProgram() -> ProgramHandle override;
    void DestroyProgram(ProgramHandle program) override;
    [[nodiscard]] auto BeginCompileProgram(ProgramHandle program, const ShaderModuleDesc& module) -> PendingProgram override;
    [[nodiscard]] auto IsProgramCompileComplete(ProgramHandle program) -> bool override;
    [[nodiscard]] auto FinishCompileProgram(ProgramHandle program, const PendingProgram& pending) -> ProgramCompileResult override;
    void AbandonCompileProgram(ProgramHandle program, const PendingProgram& pending) override;

    [[nodiscard]] auto CreatePipeline(const PipelineDesc& desc) -> PipelineHandle override;
    [[nodiscard]] auto Pipeline(PipelineHandle pipeline) const -> const PipelineDesc* override;
    [[nodiscard]] auto PipelineCount() const -> size_t override;

    [[nodiscard]] auto CreateBindGroup(const BindGroupDesc& desc) -> BindGroupHandle override;
    void DestroyBindGroup(BindGroupHandle group) override;
    [[nodiscard]] auto BindGroup(BindGroupHandle group) const -> const BindGroupDesc* override;
    [[nodiscard]] auto BindGroupCount() const -> size_t override;

    [[nodiscard]] auto CreateFence() -> FenceHandle override;
    [[nodiscard]] auto PollFence(FenceHandle fence) -> FenceStatus override;
    void DestroyFence(FenceHandle fence) override;

    [[nodiscard]] auto FindVertexInput(VertexInputHandle input) const -> const VertexInputDesc*;

    /**
     * @brief What a PipelineDesc leaves to the draw: the attachments' formats and which vertex
     *        buffers exist. GL looks at both when it draws; a wgpu::RenderPipeline is made for them.
     */
    struct PipelineVariant {
        std::vector<wgpu::TextureFormat> colorFormats; //!< By fragment output; Undefined for a slot without a texture.
        uint32_t opaqueTargets{}; //!< Bit n: attachment n's alpha stays 1.
        wgpu::TextureFormat depthStencilFormat{wgpu::TextureFormat::Undefined};
        uint32_t vertexSlots{}; //!< Bit n: the vertex input has a buffer in slot n.
        uint64_t program{};     //!< ProgramRecord::serial.
        bool expandPoints{};    //!< Points drawn as squares, see WgslInterface::expandsPoints.

        friend auto operator==(const PipelineVariant&, const PipelineVariant&) -> bool = default;
    };

    /// The wgpu pipeline for a variant, created on first use; nullptr if it is not valid.
    auto RenderPipeline(PipelineHandle pipeline, const PipelineVariant& variant) -> wgpu::RenderPipeline;

private:
    struct PipelineRecord {
        PipelineDesc desc;
        std::vector<std::pair<PipelineVariant, WgpuContext::CheckedPipeline>> variants;
    };

    std::shared_ptr<WgpuContext> m_context;
    ResourceStateTracker m_tracker;
    WgpuCommandList m_commands;

    std::unordered_map<uint32_t, PipelineRecord> m_pipelines;
    std::unordered_multimap<size_t, uint32_t> m_pipelinesByHash;
    std::unordered_map<uint32_t, BindGroupDesc> m_bindGroups;
    std::unordered_map<uint32_t, VertexInputDesc> m_vertexInputs;
    uint32_t m_nextId{1};
};

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
