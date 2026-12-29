/**
 * @file WgpuContext.hpp
 * @brief A WebGPU device and everything created on it: what a GL context is to GlDevice.
 */
#pragma once

#include "Renderer/Device/DeviceTypes.hpp"
#include "Renderer/Device/Wgpu/WgpuEnums.hpp"
#include "Renderer/Device/Wgpu/WgslInterface.hpp"

#include <webgpu/webgpu_cpp.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/// A pooled buffer. Every one has its own serial, so caches never mistake a new one for an old one.
struct GpuBuffer {
    wgpu::Buffer buffer;
    uint64_t capacity{};
    uint64_t serial{};
    wgpu::BufferUsage usage{};
};

/**
 * @brief A copy of texture pixels on its way back to the CPU.
 */
struct PixelRead {
    enum class State : uint8_t
    {
        Recorded, //!< The copy is in the pending commands.
        Mapping,
        Mapped,
        Failed, //!< Nothing to read (the device is lost): reads as zeros.
        Taken
    };

    State state{State::Recorded};
    GpuBuffer staging;
    wgpu::Future future{};
    wgpu::TextureFormat format{wgpu::TextureFormat::Undefined};
    bool opaque{false};
    uint32_t bytesPerPixel{};
    uint32_t bytesPerRow{};
    Rect requested; //!< What the caller asked for; pixels outside the texture read as zeros.
    Rect copied;    //!< The part of it inside the texture.
};

struct TextureRecord {
    TextureDesc desc;
    FormatInfo info;
    wgpu::Texture texture;
    wgpu::TextureView view;
    uint64_t serial{};     //!< Changes with the storage.
    uint64_t submission{}; //!< The last submission whose commands use it.
};

struct BufferRecord {
    BufferKind kind{BufferKind::Vertex};
    size_t bytes{};
    GpuBuffer storage;
    uint64_t submission{}; //!< The last submission whose commands read it.
    size_t usedBegin{};    //!< The range those commands read.
    size_t usedEnd{};
    std::vector<uint32_t> indices; //!< Index buffers: a copy, to convert loops and fans from.
    std::vector<uint8_t> pixels;   //!< PixelPack buffers live on the CPU...
    std::vector<std::pair<size_t, std::shared_ptr<PixelRead>>> reads; //!< ...and these are on their way into them.
};

struct RenderTargetRecord {
    RenderTargetDesc desc;
};

/// A linked program: its stages, their interfaces and the pipeline layout they need.
struct ProgramRecord {
    struct Stage {
        wgpu::ShaderModule module;
        WgslInterface interface;
        std::string error; //!< Set when it did not compile.
        bool complete{false};
        wgpu::Future future{};
    };

    /// A binding with the unit or slot its layout gives it.
    struct Binding {
        WgslBinding declaration;
        int index{};
    };

    std::shared_ptr<Stage> vertex;
    std::shared_ptr<Stage> fragment;
    bool linked{false};
    uint64_t serial{};
    std::vector<std::vector<Binding>> groups; //!< By group, sorted by binding.
    std::vector<wgpu::BindGroupLayout> groupLayouts;
    wgpu::PipelineLayout pipelineLayout;
};

struct FenceRecord {
    bool done{false};
    bool failed{false};
    std::vector<std::shared_ptr<PixelRead>> reads; //!< Mapped before the fence counts as signalled.
};

/**
 * @brief How WgpuContext::Present() writes an image to a surface that shows more than SDR white.
 *
 * The surface has a 16-bit float format and is tone mapped with "extended": 1.0 is the white of the
 * page around it, and the display shows what is above as far as it can.
 */
struct HdrOutput {
    float peak{1.0F};               //!< What white (1.0) becomes, in linear light. 1 leaves the picture as it is.
    bool displayP3{false};          //!< The surface's colour space is Display P3 instead of sRGB.
    bool premultipliedAlpha{false}; //!< The surface has an alpha channel. Without one, alpha is written as 1.
};

/**
 * @brief How long the GPU spent in the render passes of one frame, measured with timestamp queries.
 *
 * Only passes are timed: WebGPU writes timestamps at the start and the end of a pass and nowhere
 * else, so copies between passes are not in it. Each pass counts for the GPU stage
 * (Perf::CurrentGpuStage()) it was opened in. Browsers round timestamps (Chrome to 100 microseconds),
 * so one frame's numbers are coarse: average over many.
 */
struct GpuFrameTimes {
    static constexpr size_t Stages = 7; //!< Perf::GpuStage's values.

    uint64_t frame{};                     //!< Counts measured frames; 0 while there is no result.
    double totalMs{-1.0};                 //!< The sum of stageMs, -1 without a result.
    std::array<double, Stages> stageMs{}; //!< By Perf::GpuStage.
    uint32_t passes{};                    //!< Passes measured.
    uint32_t untimedPasses{};             //!< Passes past the query set's size, which were not.
};

/**
 * @brief Whoever has a render pass open in the pending commands. The context ends it when other
 *        commands have to go in between; the owner opens it again, loading its contents.
 */
class IPassOwner
{
public:
    virtual ~IPassOwner() = default;
    virtual void SuspendPass() = 0;
};

/**
 * @brief A wgpu::Device, its resources by handle id, and the commands not submitted yet.
 *
 * Several WgpuDevices can share one, as several GlDevices share a GL context: handles, texture and
 * render target ids included, mean the same on all of them. Use it from one thread at a time.
 *
 * Submission: commands collect in one encoder. They go to the queue at the end of a frame, when a
 * fence or a readback needs them to have run, and when an upload would overtake them: WebGPU orders
 * queue writes before the commands of the next submission, while projectM writes a buffer or a
 * texture between two draws and expects the first draw to see the old contents. Buffers that are
 * rewritten whole get new storage instead, which costs nothing.
 */
class WgpuContext
{
public:
    /**
     * @brief Uses a device the host created, or with null pointers one of the default adapter.
     *
     * A host reports its device's errors and its loss (NotifyLost()) itself: those callbacks can
     * only be set when a device is created. In a browser there has to be a host's device, because
     * nothing can wait there for one of our own.
     *
     * @return nullptr, with the reason logged, if there is no device.
     */
    static auto Create(WGPUInstance instance, WGPUDevice device) -> std::shared_ptr<WgpuContext>;

    WgpuContext(const WgpuContext&) = delete;
    auto operator=(const WgpuContext&) -> WgpuContext& = delete;

    auto Device() const -> const wgpu::Device&
    {
        return m_device;
    }

    /// Whether the device is gone. Everything keeps working and does nothing; reads give zeros.
    auto Lost() const -> bool
    {
        return m_status->lost;
    }

    void NotifyLost()
    {
        m_status->lost = true;
    }

    /// Validation and out-of-memory errors the device reported so far. Each distinct one is logged once.
    auto ErrorCount() const -> uint64_t
    {
        return m_status->errors;
    }

    // ---- Commands ---------------------------------------------------------------------

    /// The encoder for commands outside passes. Suspends the open pass, if any.
    auto Encoder() -> const wgpu::CommandEncoder&;

    /// Starts a pass for @a owner, after suspending the open one.
    auto BeginPass(IPassOwner& owner, const wgpu::RenderPassDescriptor& descriptor) -> wgpu::RenderPassEncoder;
    void OnPassEnded(IPassOwner& owner);

    /// Sends the commands recorded so far to the GPU and delivers finished callbacks.
    void Submit();

    /// Delivers the callbacks of finished work (maps, fences, compilations).
    void Poll();

    /// The submission the commands recorded now will be part of.
    auto CurrentSubmission() const -> uint64_t
    {
        return m_submission;
    }

    // ---- GPU timing --------------------------------------------------------------------

    /// Whether the device has the "timestamp-query" feature. Without it the calls below do nothing.
    auto TimingAvailable() const -> bool
    {
        return m_timing.available;
    }

    /// Starts timing the passes that follow, up to EndTimedFrame().
    void BeginTimedFrame();

    /// Submits, and reads the frame's timestamps back. The result arrives a frame or more later.
    void EndTimedFrame();

    /// The last frame whose timestamps came back.
    auto FrameTimes() const -> const GpuFrameTimes&
    {
        return *m_timing.result;
    }

    // ---- Textures and samplers ----------------------------------------------------------

    auto CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle;
    void UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data);
    void WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data);

    /// Gives a texture the host created a handle. RGBA8, BGRA8 (sRGB or not) or RGBA16F; an invalid handle otherwise.
    auto ImportTexture(WGPUTexture texture) -> TextureHandle;
    void DestroyTexture(TextureHandle texture);
    auto Texture(TextureHandle texture) -> TextureRecord*;
    void MarkUsed(TextureRecord& texture);

    auto CreateSampler(const TextureSampling& sampling) -> SamplerHandle;
    void DestroySampler(SamplerHandle sampler);

    /// The sampling a sampler was created with, or nothing for an unknown handle.
    auto Sampling(SamplerHandle sampler) const -> std::optional<TextureSampling>;
    auto Sampler(const TextureSampling& sampling) -> const wgpu::Sampler&;

    /// What an empty unit reads: opaque black, like GL's incomplete textures.
    auto BlackTexture(TextureTarget target) -> TextureRecord&;

    // ---- Buffers ------------------------------------------------------------------------

    auto CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle;
    void UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data);
    void WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes);
    void ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination);
    void DestroyBuffer(BufferHandle buffer);
    auto Buffer(BufferHandle buffer) -> BufferRecord*;
    void MarkUsed(BufferRecord& buffer, size_t begin, size_t end);

    /// A buffer with @a data in it for commands of the current submission only.
    auto Transient(wgpu::BufferUsage usage, const void* data, size_t bytes) -> GpuBuffer;

    /// Zeros, for a uniform block or a vertex attribute nothing is bound to.
    auto ZeroUniforms() -> const GpuBuffer&;
    /// (0, 0, 0, 1), GL's value for an attribute without a buffer.
    auto DefaultAttribute() -> const GpuBuffer&;

    // ---- Render targets -----------------------------------------------------------------

    auto CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle;
    auto RenderTarget(RenderTargetHandle target) -> RenderTargetRecord*;
    void DestroyRenderTarget(RenderTargetHandle target);

    /// The texture in a render target's attachment, for copies and reads, or nullptr.
    auto Attachment(RenderTargetHandle target, AttachmentPoint point) -> TextureRecord*;

    // ---- Copies ------------------------------------------------------------------------

    /// Copies pixels, scaling and mirroring (negative sizes) as the rectangles say.
    void Blit(TextureRecord& source, const Rect& sourceRect, TextureRecord& destination, const Rect& destinationRect, FilterMode filter);

    /**
     * @brief Draws a texture over the whole of a surface's texture, the right way up, and submits:
     *        the one place where GL's bottom row first becomes WebGPU's top row first.
     */
    auto Present(TextureRecord& source, WGPUTexture surface, const std::optional<HdrOutput>& hdr = std::nullopt) -> bool;

    /// Fills @a area of an attachment with @a color in the channels of @a mask, inside a pass of its own.
    void ClearArea(TextureRecord& target, const Rect& area, const std::array<float, 4>& color, wgpu::ColorWriteMask mask);

    /// Records a copy of @a area to the CPU.
    auto RecordRead(TextureRecord& source, const Rect& area) -> std::shared_ptr<PixelRead>;

    /// Waits for a recorded read (natively) and stores its RGBA8 pixels, tightly packed, row 0
    /// first. Zeros and false if there are none.
    auto FinishRead(PixelRead& read, uint8_t* destination) -> bool;

#ifdef __EMSCRIPTEN__
    /// A synchronous read where nothing can wait: starts reading @a area, and stores what the
    /// previous call for the same area started, zeros the first time. For values polled now and then.
    void PollRead(TextureRecord& source, const Rect& area, uint8_t* destination);
#endif

    // ---- Programs -----------------------------------------------------------------------

    auto CreateProgram() -> ProgramHandle;
    void DestroyProgram(ProgramHandle program);
    auto Program(ProgramHandle program) -> ProgramRecord*;
    auto CompileStage(std::string_view wgsl, WgslStage stage, const char* label) -> std::shared_ptr<ProgramRecord::Stage>;
    void WaitFor(ProgramRecord::Stage& stage);

    /// Builds the pipeline layout of a program whose stages compiled.
    void Link(ProgramRecord& program, const BindGroupLayoutDesc& layout);

    /// A bind group for @a entries, whose resources have the serials in @a key. Groups are cached and reused.
    auto BindGroup(const wgpu::BindGroupLayout& layout, const std::vector<wgpu::BindGroupEntry>& entries, std::vector<uint64_t> key)
        -> const wgpu::BindGroup&;

    /**
     * @brief Creates a pipeline and finds out whether it is valid: a draw with an invalid one
     *        would invalidate the whole frame's commands.
     */
    struct CheckedPipeline {
        wgpu::RenderPipeline pipeline;
        std::shared_ptr<std::string> error; //!< Not empty once the device refused it.
    };
    auto CreatePipeline(const wgpu::RenderPipelineDescriptor& descriptor) -> CheckedPipeline;

    // ---- Fences -------------------------------------------------------------------------

    auto CreateFence() -> FenceHandle;
    auto PollFence(FenceHandle fence) -> FenceStatus;
    void DestroyFence(FenceHandle fence);

private:
    /// What callbacks write to.
    struct Status {
        bool lost{false};
        uint64_t errors{};
        std::map<std::string, int> reported;
        void OnError(const char* kind, const std::string& message);
    };

    WgpuContext(wgpu::Instance instance, wgpu::Device device, std::shared_ptr<Status> status);

    void Wait(const wgpu::Future& future, const bool& done);
    void Allocate(TextureRecord& record, const TextureDesc& desc);
    void Upload(TextureRecord& record, const TextureDesc& desc, const void* data);
    auto Acquire(wgpu::BufferUsage usage, uint64_t bytes) -> GpuBuffer;
    void Retire(GpuBuffer buffer);
    void Fill(const GpuBuffer& buffer, uint64_t offset, const void* data, size_t bytes);
    void StartMap(const std::shared_ptr<PixelRead>& read);
    void WaitFor(PixelRead& read);

    enum class UtilityShader : uint8_t
    {
        Blit,
        BlitOpaque, //!< Writes alpha 1.
        Hdr,        //!< Present() with an HdrOutput.
        Fill
    };
    struct UtilityPipeline {
        wgpu::RenderPipeline pipeline;
        wgpu::BindGroupLayout layout;
    };
    auto Utility(UtilityShader shader, wgpu::TextureFormat format, wgpu::ColorWriteMask mask) -> const UtilityPipeline&;
    void DrawBlit(TextureRecord& source, const Rect& sourceRect, const wgpu::TextureView& view, wgpu::TextureFormat format, UtilityShader shader,
                  const Rect& destinationRect, const Rect& bounds, FilterMode filter, wgpu::LoadOp load, const std::array<float, 4>& hdr = {});

    /// Adds timestamp writes to a pass of a timed frame. @a writes has to outlive the BeginRenderPass() call.
    void TimePass(wgpu::RenderPassDescriptor& descriptor, wgpu::PassTimestampWrites& writes);

    struct Timing {
        static constexpr uint32_t MaxPasses = 256;
        static constexpr size_t ReadBuffers = 4;

        /// One frame's timestamps on their way back.
        struct Read {
            wgpu::Buffer buffer;
            bool busy{false};
            uint64_t frame{};
            uint32_t untimed{};
            std::vector<uint8_t> stages; //!< The stage of each pass.
        };

        bool available{false};
        bool open{false};
        uint64_t frames{};
        uint32_t untimed{};
        std::vector<uint8_t> stages; //!< Of the open frame's passes, in order.
        wgpu::QuerySet queries;
        wgpu::Buffer resolved;
        std::array<std::shared_ptr<Read>, ReadBuffers> reads;
        std::shared_ptr<GpuFrameTimes> result{std::make_shared<GpuFrameTimes>()};
    };

    std::shared_ptr<Status> m_status; //!< First, so last to go: the device's error callback points to it.
    wgpu::Instance m_instance;
    wgpu::Device m_device;
    wgpu::Queue m_queue;

    wgpu::CommandEncoder m_encoder;
    IPassOwner* m_passOwner{nullptr};
    Timing m_timing;
    uint64_t m_submission{1};
    uint64_t m_nextSerial{1};
    uint32_t m_nextId{1}; //!< One sequence for every kind of handle.

    std::unordered_map<uint32_t, TextureRecord> m_textures;
    std::unordered_map<uint32_t, TextureSampling> m_samplers;
    std::array<wgpu::Sampler, 4> m_samplerObjects;
    std::array<TextureHandle, 2> m_blackTextures{};
    std::unordered_map<uint32_t, BufferRecord> m_buffers;
    std::unordered_map<uint32_t, RenderTargetRecord> m_renderTargets;
    std::unordered_map<uint32_t, ProgramRecord> m_programs;
    std::unordered_map<uintptr_t, std::shared_ptr<FenceRecord>> m_fences;
    GpuBuffer m_zeroUniforms;
    GpuBuffer m_defaultAttribute;

    std::map<std::pair<uint64_t, uint64_t>, std::vector<GpuBuffer>> m_freeBuffers; //!< By usage and capacity.
    std::vector<GpuBuffer> m_retiredBuffers;                                        //!< Free after the next submission.
    std::vector<std::shared_ptr<PixelRead>> m_recordedReads;                        //!< To map after the next submission.
#ifdef __EMSCRIPTEN__
    struct PolledRead {
        std::shared_ptr<PixelRead> read;
        std::vector<uint8_t> pixels; //!< Of the last read that finished.
    };
    std::map<std::array<int, 4>, PolledRead> m_polledReads; //!< By area, see PollRead().
#endif

    struct CachedBindGroup {
        wgpu::BindGroup group;
        uint64_t submission{};
    };
    std::map<std::vector<uint64_t>, CachedBindGroup> m_bindGroups;
    std::map<std::tuple<uint8_t, uint32_t, uint64_t>, UtilityPipeline> m_utilityPipelines;
    std::vector<uint8_t> m_scratch;
};

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
