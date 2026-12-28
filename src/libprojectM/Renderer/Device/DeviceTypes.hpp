/**
 * @file DeviceTypes.hpp
 * @brief Backend-neutral value types of the render-device seam: handles, formats, states.
 *
 * Nothing in here names a graphics API. Each backend maps these values onto its own
 * (Renderer/Device/Gl/GlEnums.cpp for OpenGL / WebGL 2). See docs/RENDER_DEVICE.md.
 */
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {

/**
 * @brief A backend object, held by value.
 *
 * The id is backend-defined. On the GL backend it is the GL object name, so a handle and
 * the name a host passes through the C API (e.g. a target framebuffer) are the same number.
 * Id 0 is "no object"; for a RenderTargetHandle it is the default framebuffer.
 */
template<class Tag>
struct Handle {
    uint32_t id{};

    [[nodiscard]] constexpr auto Valid() const -> bool
    {
        return id != 0;
    }

    friend constexpr auto operator==(const Handle& lhs, const Handle& rhs) -> bool
    {
        return lhs.id == rhs.id;
    }

    friend constexpr auto operator!=(const Handle& lhs, const Handle& rhs) -> bool
    {
        return lhs.id != rhs.id;
    }
};

using TextureHandle = Handle<struct TextureTag>;
using SamplerHandle = Handle<struct SamplerTag>;
using BufferHandle = Handle<struct BufferTag>;
using VertexInputHandle = Handle<struct VertexInputTag>; //!< See IRenderDevice::CreateVertexInput().
using RenderTargetHandle = Handle<struct RenderTargetTag>; //!< id 0: the default framebuffer.
using ProgramHandle = Handle<struct ProgramTag>;
using PipelineHandle = Handle<struct PipelineTag>; //!< See IRenderDevice::CreatePipeline().
using BindGroupHandle = Handle<struct BindGroupTag>; //!< See IRenderDevice::CreateBindGroup().

/**
 * @brief A GPU fence, signalled once the commands issued before it have completed.
 */
struct FenceHandle {
    uintptr_t id{};

    [[nodiscard]] constexpr auto Valid() const -> bool
    {
        return id != 0;
    }
};

/**
 * @brief Texture dimensionality.
 */
enum class TextureTarget : uint8_t
{
    Texture2D,
    Texture3D
};

/**
 * @brief Texture storage format.
 *
 * The unsized formats (R, RG, RGB, RGBA) leave the precision to the driver, which picks
 * 8 bits per channel everywhere projectM runs; they are what images and the legacy color
 * attachments have always been allocated with. Every format has one upload layout (see
 * TextureDesc::dataOrder for the only variation).
 */
enum class TextureFormat : uint8_t
{
    R,               //!< Unsized red, 8-bit data.
    RG,              //!< Unsized red/green, 8-bit data.
    RGB,             //!< Unsized RGB, 8-bit data.
    RGBA,            //!< Unsized RGBA, 8-bit data.
    RGB8,            //!< Sized 8-bit RGB (color-renderable, unlike unsized RGB everywhere).
    RGBA8,           //!< Sized 8-bit RGBA.
    SRGB8Alpha8,     //!< 8-bit sRGB-encoded RGB with linear alpha.
    R16F,            //!< 16-bit float red, float data. Filterable on GLES 3 / WebGL 2.
    RG16F,           //!< 16-bit float red/green, float data.
    RGBA16F,         //!< 16-bit float RGBA, half-float data.
    RGBA32F,         //!< 32-bit float RGBA, float data.
    Depth24,         //!< 24-bit depth.
    Stencil8,        //!< 8-bit stencil.
    Depth24Stencil8, //!< Packed 24-bit depth + 8-bit stencil.
};

/**
 * @brief Channel order of texel data handed to a texture upload.
 */
enum class PixelOrder : uint8_t
{
    Rgba, //!< The format's natural order.
    Bgra  //!< Four 8-bit channels stored B, G, R, A (desktop GL only).
};

/**
 * @brief Texture filtering, used for both minification and magnification.
 */
enum class FilterMode : uint8_t
{
    Nearest,
    Linear
};

/**
 * @brief Texture coordinate wrapping, used for both axes.
 */
enum class WrapMode : uint8_t
{
    ClampToEdge,
    Repeat
};

/**
 * @brief Sampling parameters stored with a texture or in a sampler object.
 */
struct TextureSampling {
    FilterMode filter{FilterMode::Nearest};
    WrapMode wrap{WrapMode::ClampToEdge};
};

/**
 * @brief Everything needed to allocate (or re-specify) a texture.
 */
struct TextureDesc {
    TextureTarget target{TextureTarget::Texture2D};
    int width{};
    int height{};
    int depth{}; //!< Only used for 3D textures.
    TextureFormat format{TextureFormat::RGBA};
    PixelOrder dataOrder{PixelOrder::Rgba};
    std::optional<TextureSampling> sampling; //!< Stored with the texture if set.
};

/**
 * @brief How a buffer's contents are expected to change, a hint for the backend.
 */
enum class BufferUsage : uint8_t
{
    StreamDraw,  //!< Modified once and used at most a few times for drawing.
    StreamRead,  //!< Modified once and used at most a few times for reading back.
    StreamCopy,  //!< Modified once and used at most a few times for drawing and reading back.
    StaticDraw,  //!< Modified once and used many times for drawing.
    StaticRead,  //!< Modified once and used many times for reading back.
    StaticCopy,  //!< Modified once and used many times for drawing and reading back.
    DynamicDraw, //!< Modified repeatedly and used many times for drawing.
    DynamicRead, //!< Modified repeatedly and used many times for reading back.
    DynamicCopy  //!< Modified repeatedly and used many times for drawing and reading back.
};

/**
 * @brief What a buffer holds. Fixed when the buffer is created (WebGPU's usage flags; on WebGL 2
 *        an index buffer can never hold anything else).
 */
enum class BufferKind : uint8_t
{
    Vertex,    //!< Vertex attribute data, see VertexInputDesc.
    Index,     //!< 32-bit vertex indices, see VertexInputDesc.
    PixelPack, //!< Destination of ICommandList::ReadPixelsToBuffer() for asynchronous readback.
    Uniform    //!< A uniform block's storage (std140), see ICommandList::BindUniformBuffer().
};

/**
 * @brief Everything needed to allocate (or re-specify) a buffer.
 */
struct BufferDesc {
    BufferKind kind{BufferKind::Vertex};
    size_t bytes{}; //!< 0: no storage yet (IRenderDevice::UpdateBuffer() gives it some).
    BufferUsage usage{BufferUsage::StaticDraw};
};

/**
 * @brief Primitive assembly mode of a draw.
 */
enum class PrimitiveType : uint8_t
{
    Points,
    Lines,
    LineLoop,
    LineStrip,
    Triangles,
    TriangleStrip,
    TriangleFan
};

/**
 * @brief How a blended fragment and the target's colour combine, after their factors.
 */
enum class BlendOperation : uint8_t
{
    Add,
    Min //!< The smaller of the two, channel by channel. The factors must be One (WebGPU; GL ignores them).
};

/**
 * @brief Blend equation factors.
 */
enum class BlendFactor : uint8_t
{
    Zero,
    One,
    SourceColor,
    OneMinusSourceColor,
    DestinationColor,
    OneMinusDestinationColor,
    SourceAlpha,
    OneMinusSourceAlpha,
    DestinationAlpha,
    OneMinusDestinationAlpha,
    ConstantColor,
    OneMinusConstantColor,
    ConstantAlpha,
    OneMinusConstantAlpha,
    SourceAlphaSaturate,
    Source1Color,
    OneMinusSource1Color,
    Source1Alpha,
    OneMinusSource1Alpha
};

/**
 * @brief Separate color and alpha blend factors, and the operation both use.
 */
struct BlendFunction {
    BlendFactor sourceColor{BlendFactor::One};
    BlendFactor destinationColor{BlendFactor::Zero};
    BlendFactor sourceAlpha{BlendFactor::One};
    BlendFactor destinationAlpha{BlendFactor::Zero};
    BlendOperation operation{BlendOperation::Add};

    friend auto operator==(const BlendFunction&, const BlendFunction&) -> bool = default;
};

/**
 * @brief Winding that counts as front-facing.
 */
enum class FrontFace : uint8_t
{
    Clockwise,
    CounterClockwise
};

/**
 * @brief Faces removed when RasterState::cullEnabled is set.
 */
enum class CullFace : uint8_t
{
    Front,
    Back
};

/**
 * @brief A GL framebuffer binding point. GL interop only (IGlInterop::BoundRenderTarget()):
 *        nothing in the device interface is bound for a later call.
 */
enum class TargetBinding : uint8_t
{
    ReadDraw, //!< Both (a query reports the draw binding).
    Read,     //!< GL_READ_FRAMEBUFFER.
    Draw      //!< GL_DRAW_FRAMEBUFFER.
};

/**
 * @brief A render target attachment slot.
 */
enum class AttachmentPoint : uint8_t
{
    Color0 = 0,
    Color1,
    Color2,
    Color3,
    Color4,
    Color5,
    Color6,
    Color7,
    Depth = 16,
    Stencil,
    DepthStencil,
    Back = 32 //!< The default framebuffer's back buffer (read/draw buffer selection only).
};

/**
 * @brief The color attachment slot with the given index (0-7).
 */
constexpr auto ColorAttachment(int index) -> AttachmentPoint
{
    return static_cast<AttachmentPoint>(static_cast<int>(AttachmentPoint::Color0) + index);
}

/**
 * @brief Whether a slot holds a color attachment.
 */
constexpr auto IsColorAttachment(AttachmentPoint point) -> bool
{
    return static_cast<int>(point) <= static_cast<int>(AttachmentPoint::Color7);
}

/**
 * @brief A render target: the attachment set a render pass draws to (WebGPU's colorAttachments
 *        and depthStencilAttachment), created with IRenderDevice::CreateRenderTarget().
 *
 * Fragment output n writes colour slot n. A slot without a texture is not attached, and what a
 * shader writes to its output is dropped: with textures in slots 0 and 2, output 1 goes nowhere.
 * Every texture is used at level 0.
 */
struct RenderTargetDesc {
    static constexpr int MaxColorAttachments = 8;

    std::array<TextureHandle, MaxColorAttachments> color{}; //!< By slot (AttachmentPoint::Color0 + n).
    TextureHandle depth;
    TextureHandle stencil;
    TextureHandle depthStencil;
    const char* label{nullptr}; //!< For validation messages; static storage.

    friend auto operator==(const RenderTargetDesc& lhs, const RenderTargetDesc& rhs) -> bool
    {
        return lhs.color == rhs.color && lhs.depth == rhs.depth && lhs.stencil == rhs.stencil && lhs.depthStencil == rhs.depthStencil;
    }

    /// The texture in slot @a point (an invalid handle for an empty slot or for Back).
    [[nodiscard]] constexpr auto Attachment(AttachmentPoint point) const -> TextureHandle
    {
        if (IsColorAttachment(point))
        {
            return color.at(static_cast<size_t>(point) - static_cast<size_t>(AttachmentPoint::Color0));
        }
        switch (point)
        {
            case AttachmentPoint::Depth:
                return depth;
            case AttachmentPoint::Stencil:
                return stencil;
            case AttachmentPoint::DepthStencil:
                return depthStencil;
            default:
                return {};
        }
    }

    /// Puts @a texture in slot @a point (an invalid handle empties it); Back is ignored.
    constexpr auto SetAttachment(AttachmentPoint point, TextureHandle texture) -> RenderTargetDesc&
    {
        if (IsColorAttachment(point))
        {
            color.at(static_cast<size_t>(point) - static_cast<size_t>(AttachmentPoint::Color0)) = texture;
            return *this;
        }
        switch (point)
        {
            case AttachmentPoint::Depth:
                depth = texture;
                break;
            case AttachmentPoint::Stencil:
                stencil = texture;
                break;
            case AttachmentPoint::DepthStencil:
                depthStencil = texture;
                break;
            default:
                break;
        }
        return *this;
    }

    /// A target with one colour attachment in slot 0.
    static constexpr auto Color(TextureHandle texture, const char* label = nullptr) -> RenderTargetDesc
    {
        RenderTargetDesc desc;
        desc.color[0] = texture;
        desc.label = label;
        return desc;
    }
};

/**
 * @brief Buffers a Clear() call resets, combinable with |.
 */
enum ClearMask : uint8_t
{
    ClearColor = 1,
    ClearDepth = 2,
    ClearStencil = 4
};

/**
 * @brief How a render pass treats the target's previous contents.
 */
enum class LoadOp : uint8_t
{
    Load, //!< Keep them (Milkdrop's feedback passes depend on this).
    Clear //!< Replace them with RenderPassDesc::clearColor.
};

/**
 * @brief What happens to a render pass's attachments when it ends.
 */
enum class StoreOp : uint8_t
{
    Store,  //!< Keep what the pass wrote.
    Discard //!< Nothing reads it afterwards (a backend may skip the write-back; GL keeps it).
};

/**
 * @brief A pixel rectangle, origin bottom-left.
 */
struct Rect {
    int x{};
    int y{};
    int width{};
    int height{};

    friend constexpr auto operator==(const Rect& lhs, const Rect& rhs) -> bool
    {
        return lhs.x == rhs.x && lhs.y == rhs.y && lhs.width == rhs.width && lhs.height == rhs.height;
    }

    friend constexpr auto operator!=(const Rect& lhs, const Rect& rhs) -> bool
    {
        return !(lhs == rhs);
    }
};

/**
 * @brief A render pass: the colour targets it draws to and what happens to them at its start and end.
 *
 * The colour targets are the attachments of @a target (a render target is an attachment set,
 * RenderTargetDesc, which a WebGPU backend turns into the pass's colorAttachments). They are
 * fixed for the pass: IRenderDevice::UpdateRenderTarget() on the pass's target while it is open
 * is a pass violation.
 *
 * Scissor and dither are pass state here, as on WebGPU. sRGB encoding is not state at all: it
 * follows the attachment's format (WebGPU's view format). The engine has no sRGB render targets.
 */
struct RenderPassDesc {
    RenderTargetHandle target;     //!< id 0: the default framebuffer.
    std::optional<Rect> viewport;  //!< Left unchanged if not set.
    std::optional<Rect> scissor{}; //!< Draws and clears outside it are discarded; none if not set.
    LoadOp load{LoadOp::Load};
    std::array<float, 4> clearColor{}; //!< Used with LoadOp::Clear.
    StoreOp store{StoreOp::Store};
    //! GL only: dither colour written to low-precision attachments (GL_DITHER, on by default in GL).
    //! WebGPU never dithers, and neither do browsers for RGBA8 or float attachments.
    bool dither{true};
    const char* label{nullptr}; //!< For validation messages and the render graph; static storage.

    /// The same pass, resumed after an interruption: same target and viewport, contents kept.
    [[nodiscard]] auto Resumed() const -> RenderPassDesc
    {
        RenderPassDesc resumed = *this;
        resumed.load = LoadOp::Load;
        return resumed;
    }
};

/**
 * @brief Result of checking a render target for completeness.
 */
struct RenderTargetStatus {
    bool complete{};
    uint32_t code{}; //!< Backend status code, for logs only.
};

/**
 * @brief State of a fence polled without waiting.
 */
enum class FenceStatus : uint8_t
{
    Signaled,
    Pending,
    Failed
};

// ---- Shader modules -----------------------------------------------------------------------

/**
 * @brief A shading language a backend compiles. Each backend takes one (IRenderDevice::ShadingLanguage()).
 */
enum class ShaderLanguage : uint8_t
{
    Glsl330,   //!< GLSL 3.30 (desktop OpenGL 3.3 core).
    GlslEs300, //!< GLSL ES 3.00 (OpenGL ES 3, WebGL 2).
    Wgsl       //!< WGSL (WebGPU).
};

/**
 * @brief The language a device compiles and the version its driver reports.
 */
struct ShaderLanguageVersion {
    ShaderLanguage language{ShaderLanguage::Glsl330};
    int major{}; //!< 0: the driver reported none (no context).
    int minor{};
};

/**
 * @brief One program's vertex and fragment stages in one language.
 */
struct ShaderSource {
    ShaderLanguage language{ShaderLanguage::Glsl330};
    std::string vertex;
    std::string fragment;
};

/**
 * @brief A texture the program samples and the unit (binding) it reads it from.
 */
struct TextureLayoutEntry {
    std::string name; //!< The sampler's name in the source (GLSL: its uniform).
    int unit{};       //!< TextureBinding::unit of the bind groups drawn with the program.
    TextureTarget target{TextureTarget::Texture2D};

    friend auto operator==(const TextureLayoutEntry&, const TextureLayoutEntry&) -> bool = default;
};

/**
 * @brief A uniform block the program declares and the slot it reads it from.
 */
struct UniformBlockLayoutEntry {
    std::string name; //!< The block's name in the source.
    int slot{};       //!< UniformBufferBinding::slot / ICommandList::BindUniformBuffer().

    friend auto operator==(const UniformBlockLayoutEntry&, const UniformBlockLayoutEntry&) -> bool = default;
};

/**
 * @brief Which unit each of a program's textures and which slot each of its blocks binds to:
 *        the program side of a bind group (WebGPU's GPUBindGroupLayout).
 *
 * The GL backend applies it once, after each link (glUniform1i per sampler, glUniformBlockBinding
 * per block): nothing sets a sampler unit per draw. Names the program does not use are ignored.
 */
struct BindGroupLayoutDesc {
    std::vector<TextureLayoutEntry> textures;
    std::vector<UniformBlockLayoutEntry> uniformBlocks;

    friend auto operator==(const BindGroupLayoutDesc&, const BindGroupLayoutDesc&) -> bool = default;

    auto AddTexture(std::string name, int unit, TextureTarget target = TextureTarget::Texture2D) -> BindGroupLayoutDesc&
    {
        textures.push_back({std::move(name), unit, target});
        return *this;
    }

    auto AddUniformBlock(std::string name, int slot) -> BindGroupLayoutDesc&
    {
        uniformBlocks.push_back({std::move(name), slot});
        return *this;
    }

    /// The unit of the texture called @a name, or -1.
    [[nodiscard]] auto UnitOf(const std::string& name) const -> int
    {
        for (const auto& texture : textures)
        {
            if (texture.name == name)
            {
                return texture.unit;
            }
        }
        return -1;
    }
};

/**
 * @brief A program: its stages in each language it is written in, and its binding layout.
 *
 * A backend compiles the source in its own language (IRenderDevice::ShadingLanguage()); a module without
 * one fails to link with a log that says so.
 */
struct ShaderModuleDesc {
    std::vector<ShaderSource> sources;
    BindGroupLayoutDesc layout;
    const char* label{nullptr}; //!< For logs; static storage.

    /// The source in @a language, or nullptr.
    [[nodiscard]] auto Source(ShaderLanguage language) const -> const ShaderSource*
    {
        for (const auto& source : sources)
        {
            if (source.language == language)
            {
                return &source;
            }
        }
        return nullptr;
    }
};

/**
 * @brief A program compile that has been started (IRenderDevice::BeginCompileProgram()).
 */
struct PendingProgram {
    uint32_t vertexStage{};   //!< Backend stage objects (GL shader names).
    uint32_t fragmentStage{};
    std::shared_ptr<const BindGroupLayoutDesc> layout; //!< Applied when the link succeeds.
    std::string missingSource; //!< Set when the module had no source for the backend: the language's name.
};

/**
 * @brief Outcome of finishing a program compile.
 */
struct ProgramCompileResult {
    enum class Status : uint8_t
    {
        Ok,
        VertexCompileFailed,
        FragmentCompileFailed,
        LinkFailed
    };

    Status status{Status::Ok};
    std::string log; //!< The driver's info log for the failed stage or link.
};

// ---- Pipelines ----------------------------------------------------------------------------

/**
 * @brief Blending of one colour target.
 */
struct BlendState {
    bool enabled{false};
    BlendFunction function;

    friend auto operator==(const BlendState&, const BlendState&) -> bool = default;

    /// No blending: the fragment replaces the target.
    static constexpr auto Replace() -> BlendState
    {
        return {};
    }

    /// Blending on with the same @a source / @a destination factors for colour and alpha.
    static constexpr auto Factors(BlendFactor source, BlendFactor destination) -> BlendState
    {
        return {true, {source, destination, source, destination}};
    }

    /// Classic alpha blending: src * a + dst * (1 - a).
    static constexpr auto Alpha() -> BlendState
    {
        return Factors(BlendFactor::SourceAlpha, BlendFactor::OneMinusSourceAlpha);
    }

    /// Additive alpha blending: src * a + dst.
    static constexpr auto AdditiveAlpha() -> BlendState
    {
        return Factors(BlendFactor::SourceAlpha, BlendFactor::One);
    }

    /// The smaller of source and destination, in every channel.
    static constexpr auto Minimum() -> BlendState
    {
        return {true, {BlendFactor::One, BlendFactor::One, BlendFactor::One, BlendFactor::One, BlendOperation::Min}};
    }
};

/**
 * @brief Rasterizer state.
 */
struct RasterState {
    bool cullEnabled{false};
    FrontFace frontFace{FrontFace::CounterClockwise}; //!< Only applied with culling on.
    CullFace cullFace{CullFace::Back};                //!< Only applied with culling on.
    bool lineSmooth{false};                           //!< Desktop GL only; ignored elsewhere.

    friend auto operator==(const RasterState&, const RasterState&) -> bool = default;
};

/**
 * @brief Depth and stencil state. projectM draws without depth; hosts may attach one.
 */
struct DepthStencilState {
    bool depthTest{false};
    bool depthWrite{true}; //!< GL's default; nothing projectM draws has a depth buffer.

    friend auto operator==(const DepthStencilState&, const DepthStencilState&) -> bool = default;
};

/**
 * @brief How a vertex buffer advances (WebGPU's GPUVertexStepMode).
 */
enum class VertexStepMode : uint8_t
{
    Vertex,  //!< One element per vertex.
    Instance //!< One element per instance: every vertex of a (non-instanced) draw reads element 0.
};

/**
 * @brief One float vertex attribute: where a shader input reads from.
 */
struct VertexAttribute {
    uint8_t location{};   //!< Shader input location.
    uint8_t components{}; //!< 1 to 4 floats.
    uint8_t buffer{};     //!< The vertex buffer slot (VertexInputDesc::vertexBuffers) and its stride.
    uint32_t offset{};    //!< Byte offset in a vertex.

    friend auto operator==(const VertexAttribute&, const VertexAttribute&) -> bool = default;
};

/**
 * @brief The vertex inputs of a pipeline (WebGPU's vertex buffer layouts).
 *
 * Every attribute projectM draws with has a buffer of its own, in the slot numbered like its
 * location. The GL backend sets the vertex array's attribute pointers, divisors and enabled
 * arrays from it at draw time. A value that is the same for a whole draw (a waveform's colour)
 * is an attribute from an instance-step buffer of one element (AddInstanceBuffer()); a shader
 * input the layout does not list has no defined value.
 */
struct VertexLayout {
    static constexpr int MaxAttributes = 8;
    static constexpr int MaxBuffers = 8;

    std::array<VertexAttribute, MaxAttributes> attributes{};
    uint8_t attributeCount{};
    std::array<uint32_t, MaxBuffers> strides{};         //!< Bytes between elements, per buffer slot.
    std::array<VertexStepMode, MaxBuffers> stepModes{}; //!< Per buffer slot.
    uint8_t bufferCount{};                              //!< One past the highest slot used.

    friend auto operator==(const VertexLayout&, const VertexLayout&) -> bool = default;

    /// Appends an attribute that reads @a components floats per vertex from the buffer in slot @a location.
    constexpr auto AddBuffer(uint8_t location, uint8_t components, uint32_t stride, uint32_t offset = 0) -> VertexLayout&
    {
        return Add(location, components, stride, offset, VertexStepMode::Vertex);
    }

    /// Appends an attribute that reads @a components floats per instance from the buffer in slot
    /// @a location: every vertex of a draw reads the buffer's first element.
    constexpr auto AddInstanceBuffer(uint8_t location, uint8_t components, uint32_t stride, uint32_t offset = 0) -> VertexLayout&
    {
        return Add(location, components, stride, offset, VertexStepMode::Instance);
    }

private:
    constexpr auto Add(uint8_t location, uint8_t components, uint32_t stride, uint32_t offset, VertexStepMode stepMode) -> VertexLayout&
    {
        if (attributeCount >= MaxAttributes || location >= MaxBuffers)
        {
            return *this;
        }
        attributes[attributeCount++] = {location, components, location, offset};
        strides[location] = stride;
        stepModes[location] = stepMode;
        bufferCount = std::max<uint8_t>(bufferCount, static_cast<uint8_t>(location + 1));
        return *this;
    }
};

/**
 * @brief The buffers a draw reads its vertices and indices from (WebGPU's setVertexBuffer() and
 *        setIndexBuffer()); the pipeline's VertexLayout says how.
 *
 * On GL a vertex input is a vertex array object, so it belongs to the context it was created in.
 */
struct VertexInputDesc {
    std::array<BufferHandle, VertexLayout::MaxBuffers> vertexBuffers{}; //!< By slot (= attribute location).
    BufferHandle indexBuffer;                                           //!< 32-bit indices for DrawIndexed().

    friend auto operator==(const VertexInputDesc&, const VertexInputDesc&) -> bool = default;
};

/**
 * @brief One colour target of a pipeline.
 */
struct ColorTargetState {
    TextureFormat format{TextureFormat::RGBA8}; //!< GL ignores it; WebGPU pipelines are format-specific.
    bool writeRed{true};
    bool writeGreen{true};
    bool writeBlue{true};
    bool writeAlpha{true};
    BlendState blend;

    friend auto operator==(const ColorTargetState&, const ColorTargetState&) -> bool = default;
};

/**
 * @brief Everything a draw needs besides its resources: program, vertex inputs, topology and
 *        fixed-function state. Created once with IRenderDevice::CreatePipeline(), which
 *        returns the same handle for an equal description.
 */
struct PipelineDesc {
    static constexpr int MaxColorTargets = 4;

    ProgramHandle shader;
    VertexLayout vertexLayout;
    PrimitiveType topology{PrimitiveType::Triangles};
    RasterState raster;
    DepthStencilState depthStencil;
    std::array<ColorTargetState, MaxColorTargets> targets{};
    uint8_t targetCount{1};

    friend auto operator==(const PipelineDesc&, const PipelineDesc&) -> bool = default;

    /// The blend state of every target (projectM blends all targets alike).
    constexpr auto WithBlend(const BlendState& blend) -> PipelineDesc&
    {
        for (auto& target : targets)
        {
            target.blend = blend;
        }
        return *this;
    }

    /// The format of every target.
    constexpr auto WithFormat(TextureFormat format) -> PipelineDesc&
    {
        for (auto& target : targets)
        {
            target.format = format;
        }
        return *this;
    }
};

// ---- Bind groups ---------------------------------------------------------------------------

/**
 * @brief One texture a bind group puts on a texture unit, with the sampler that reads it.
 */
struct TextureBinding {
    int unit{};
    TextureTarget target{TextureTarget::Texture2D};
    TextureHandle texture;
    SamplerHandle sampler; //!< How the draw samples it. Invalid: the texture's own parameters (GL only).

    friend auto operator==(const TextureBinding&, const TextureBinding&) -> bool = default;
};

/**
 * @brief A range of a uniform buffer a bind group puts on a uniform block slot.
 *
 * With @a dynamicOffset the range starts at the offset passed to ICommandList::SetBindGroup()
 * (WebGPU's hasDynamicOffset), so one group serves every draw's block in a ring buffer.
 */
struct UniformBufferBinding {
    int slot{};
    BufferHandle buffer;
    size_t offset{}; //!< Ignored with dynamicOffset.
    size_t size{};
    bool dynamicOffset{false};

    friend auto operator==(const UniformBufferBinding&, const UniformBufferBinding&) -> bool = default;
};

/**
 * @brief The resources a draw reads: textures with their samplers, and uniform buffer ranges.
 *        Immutable once created with IRenderDevice::CreateBindGroup().
 */
struct BindGroupDesc {
    static constexpr int MaxTextures = 32;
    static constexpr int MaxUniformBuffers = 4;

    std::array<TextureBinding, MaxTextures> textures{};
    uint8_t textureCount{};
    std::array<UniformBufferBinding, MaxUniformBuffers> uniformBuffers{};
    uint8_t uniformBufferCount{};

    friend auto operator==(const BindGroupDesc&, const BindGroupDesc&) -> bool = default;

    /// Appends a texture binding; ignored once MaxTextures are set.
    constexpr auto AddTexture(const TextureBinding& binding) -> BindGroupDesc&
    {
        if (textureCount < MaxTextures)
        {
            textures[textureCount++] = binding;
        }
        return *this;
    }

    /// Appends a uniform buffer binding; ignored once MaxUniformBuffers are set.
    constexpr auto AddUniformBuffer(const UniformBufferBinding& binding) -> BindGroupDesc&
    {
        if (uniformBufferCount < MaxUniformBuffers)
        {
            uniformBuffers[uniformBufferCount++] = binding;
        }
        return *this;
    }
};

/**
 * @brief A stable hash of a PipelineDesc, for caches.
 */
auto Hash(const PipelineDesc& desc) -> size_t;

/**
 * @brief The slice of pipeline state a host keeps stable around a render.
 *
 * Captured with IGlInterop::CaptureState() and put back with RestoreState().
 */
struct StateSnapshot {
    bool blendEnabled{false};
    BlendFunction blendFunction;
    bool depthMask{true};
    Rect viewport;
    bool scissorEnabled{false};
    Rect scissorBox;
    int activeTextureUnit{0};       //!< GL only: the unit texture-parameter calls apply to.
    TextureHandle unit0Texture2D;   //!< The 2D texture bound on unit 0.
    RenderTargetHandle drawTarget; //!< The bound draw (and read) target.
};

/**
 * @brief How a texture was last used, as the validation layer sees it.
 *
 * WebGPU forbids sampling a texture in the pass that renders to it; on GL that is a
 * feedback loop with undefined results. ResourceStateTracker records these transitions so
 * a hazard shows up on the GL backend before a second backend exists.
 */
enum class ResourceState : uint8_t
{
    Undefined,      //!< Never used since creation.
    RenderTarget,   //!< Attached to the target of the last draw that touched it.
    ShaderResource, //!< Sampled by the last draw that touched it.
    CopySource,     //!< Read by a blit or copy.
    CopyDestination //!< Written by a blit or copy.
};

} // namespace Device
} // namespace Renderer
} // namespace libprojectM
