/**
 * @file WgpuCommandList.hpp
 * @brief ICommandList on WebGPU: passes, draws and copies recorded into a WgpuContext's encoder.
 */
#pragma once

#include "Renderer/Device/RenderDevice.hpp"
#include "Renderer/Device/Wgpu/WgpuContext.hpp"

#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

class WgpuDevice;

/**
 * @brief Records commands. Coordinates are GL's throughout: y goes up, row 0 of a texture is its
 *        bottom row, so viewports, scissors, copies and reads pass through unchanged. Vertex stages
 *        negate clip-space y to match (docs/RENDER_DEVICE.md "The WebGPU backend").
 */
class WgpuCommandList : public ICommandList
    , private IPassOwner
{
public:
    WgpuCommandList(WgpuDevice& device, WgpuContext& context, ResourceStateTracker& tracker);
    ~WgpuCommandList() override;

    WgpuCommandList(const WgpuCommandList&) = delete;
    auto operator=(const WgpuCommandList&) -> WgpuCommandList& = delete;

    void BeginRenderPass(const RenderPassDesc& pass) override;
    void EndRenderPass() override;
    [[nodiscard]] auto CurrentRenderPass() const -> const RenderPassDesc* override;

    void SetViewport(const Rect& viewport) override;
    [[nodiscard]] auto Viewport() -> Rect override;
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

    /// Forgets every binding, as the end of a frame does on GL, and reports a pass left open.
    void Reset();

    void OnProgramDestroyed();
    void OnVertexInputDestroyed(VertexInputHandle input);

private:
    static constexpr int TextureUnits = 32;
    static constexpr int UniformSlots = 8;

    struct Attachment {
        TextureHandle texture; //!< Invalid: a colour slot without a texture.
        bool clear{false};     //!< Clear when the pass (re)opens.
        std::array<float, 4> clearColor{};
    };

    struct Unit {
        TextureHandle texture2D;
        TextureHandle texture3D;
        SamplerHandle sampler;
    };

    struct UniformRange {
        BufferHandle buffer;
        size_t offset{};
        size_t size{};
    };

    void SuspendPass() override;

    /// Opens the wgpu pass if it is not; false if the target has nothing to draw to.
    auto OpenPass() -> bool;

    void DrawVertices(const char* call, int first, int count, bool indexed, int instances = 1);
    /// Sets the buffers in the order of WgpuDevice::RenderPipeline(). False if the draw reads past the end of one.
    auto SetVertexBuffers(const PipelineDesc& pipeline, const VertexInputDesc& input, const ProgramRecord& program, uint32_t validSlots,
                          int first, int count, bool indexed, int instances) -> bool;
    void SetBindGroups(const ProgramRecord& program);
    auto SamplesAttachment(const ProgramRecord& program) -> bool;
    void WarnOnce(const std::string& message);

    WgpuDevice& m_device;
    WgpuContext& m_context;
    ResourceStateTracker& m_tracker;

    std::optional<RenderPassDesc> m_pass;
    std::vector<Attachment> m_attachments; //!< The open pass's colour attachments: fragment output n writes entry n.
    TextureHandle m_depthStencil;
    uint8_t m_depthStencilClears{};
    Rect m_passArea;
    wgpu::RenderPassEncoder m_encoder;
    wgpu::RenderPipeline m_setPipeline; //!< On m_encoder.
    uint32_t m_nextVertexBuffer{};      //!< The slot after those SetVertexBuffers() set.

    std::optional<Rect> m_viewport;
    PipelineHandle m_pipeline;
    VertexInputHandle m_vertexInput;
    std::array<Unit, TextureUnits> m_units{};
    std::array<UniformRange, UniformSlots> m_uniforms{};
    std::set<std::string> m_warnings;
};

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
