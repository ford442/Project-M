#include "Renderer/Device/Gl/GlDevice.hpp"

#include "Renderer/Device/Gl/GlEnums.hpp"

#include <Logging.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef GL_COMPLETION_STATUS_KHR
#define GL_COMPLETION_STATUS_KHR 0x91B1
#endif

#ifdef __EMSCRIPTEN__
// WebGL 2 readback; glad's GLES loader has no glGetBufferSubData.
extern "C" void emscripten_glGetBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, void* data);
#endif

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Gl {

namespace {

auto IsSamplerType(GLenum type) -> bool
{
    switch (type)
    {
        case GL_SAMPLER_2D:
        case GL_SAMPLER_3D:
        case GL_SAMPLER_CUBE:
        case GL_SAMPLER_2D_SHADOW:
        case GL_SAMPLER_2D_ARRAY:
        case GL_SAMPLER_2D_ARRAY_SHADOW:
        case GL_SAMPLER_CUBE_SHADOW:
        case GL_INT_SAMPLER_2D:
        case GL_INT_SAMPLER_3D:
        case GL_INT_SAMPLER_CUBE:
        case GL_INT_SAMPLER_2D_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_2D:
        case GL_UNSIGNED_INT_SAMPLER_3D:
        case GL_UNSIGNED_INT_SAMPLER_CUBE:
        case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
            return true;
        default:
            return false;
    }
}

/**
 * @brief The info log of a shader stage that failed to compile, or nothing if it compiled.
 */
auto StageCompileError(GLuint shader, std::string& log) -> bool
{
    GLint shaderCompiled{};
    glGetShaderiv(shader, GL_COMPILE_STATUS, &shaderCompiled);
    if (shaderCompiled == GL_TRUE)
    {
        return false;
    }

    GLint infoLogLength{};
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &infoLogLength);
    std::vector<char> message(infoLogLength + 1);
    glGetShaderInfoLog(shader, infoLogLength, nullptr, message.data());
    log = message.data();
    return true;
}

auto CreateStage(GLenum type, const std::string& source) -> GLuint
{
    auto shader = glCreateShader(type);
    const auto* shaderSourceCStr = source.c_str();
    glShaderSource(shader, 1, &shaderSourceCStr, nullptr);

    glCompileShader(shader);

    return shader;
}

/**
 * @brief Tells GL that the rows of an upload follow each other without padding, while it lives.
 *
 * By default GL reads rows from addresses that are multiples of four. Rows of three (or one, or two)
 * bytes per pixel are not, unless the width happens to fit, and the image came out skewed.
 */
class ScopedTightRows
{
public:
    ScopedTightRows(const TextureDesc& desc, const GlTextureFormat& format, const void* data)
    {
        const int channels = format.format == GL_RGB ? 3 : format.format == GL_RG ? 2 : 1;
        // Anything but these is a multiple of four bytes per pixel, or has no client data.
        if (data == nullptr || format.type != GL_UNSIGNED_BYTE || (format.format != GL_RGB && format.format != GL_RG && format.format != GL_RED) ||
            desc.width * channels % 4 == 0)
        {
            return;
        }
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &m_previous);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    }

    ~ScopedTightRows()
    {
        if (m_previous != 0)
        {
            glPixelStorei(GL_UNPACK_ALIGNMENT, m_previous);
        }
    }

    ScopedTightRows(const ScopedTightRows&) = delete;
    auto operator=(const ScopedTightRows&) -> ScopedTightRows& = delete;

private:
    GLint m_previous{0}; //!< 0: nothing was changed.
};

void TexImage(GLenum target, const TextureDesc& desc, const void* data)
{
    const auto format = ToGl(desc.format, desc.dataOrder);
    const ScopedTightRows tightRows(desc, format, data);
    switch (desc.target)
    {
        case TextureTarget::Texture2D:
            glTexImage2D(target, 0, format.internalFormat, desc.width, desc.height, 0, format.format, format.type, data);
            break;
        case TextureTarget::Texture3D:
            glTexImage3D(target, 0, format.internalFormat, desc.width, desc.height, desc.depth, 0, format.format, format.type, data);
            break;
    }
}

void TexSubImage(GLenum target, const TextureDesc& desc, const void* data)
{
    const auto format = ToGl(desc.format, desc.dataOrder);
    const ScopedTightRows tightRows(desc, format, data);
    switch (desc.target)
    {
        case TextureTarget::Texture2D:
            glTexSubImage2D(target, 0, 0, 0, desc.width, desc.height, format.format, format.type, data);
            break;
        case TextureTarget::Texture3D:
            glTexSubImage3D(target, 0, 0, 0, 0, desc.width, desc.height, desc.depth, format.format, format.type, data);
            break;
    }
}

auto ShadingLanguageOfBuild() -> ShaderLanguage
{
#ifdef USE_GLES
    return ShaderLanguage::GlslEs300;
#else
    return ShaderLanguage::Glsl330;
#endif
}

/// The attachment slots a render target has, in the order they are attached.
constexpr std::array<AttachmentPoint, RenderTargetDesc::MaxColorAttachments + 3> RenderTargetSlots{
    AttachmentPoint::Color0, AttachmentPoint::Color1, AttachmentPoint::Color2, AttachmentPoint::Color3,
    AttachmentPoint::Color4, AttachmentPoint::Color5, AttachmentPoint::Color6, AttachmentPoint::Color7,
    AttachmentPoint::Depth, AttachmentPoint::Stencil, AttachmentPoint::DepthStencil};

} // anonymous namespace

// ==== GlDevice ========================================================================

GlDevice::GlDevice()
{
    const char* const validation = std::getenv("PROJECTM_DEVICE_VALIDATION");
    if (validation != nullptr && validation[0] == '1')
    {
        m_tracker.SetEnabled(true);
    }
}

auto GlDevice::Commands() -> ICommandList&
{
    return m_commands;
}

auto GlDevice::Validation() -> ResourceStateTracker&
{
    return m_tracker;
}

auto GlDevice::GlInterop() -> IGlInterop*
{
    return &m_commands;
}

auto GlDevice::ShadingLanguage() -> ShaderLanguageVersion
{
    ShaderLanguageVersion result;
    result.language = ShadingLanguageOfBuild();

    const auto* reported = reinterpret_cast<const char*>(glGetString(GL_SHADING_LANGUAGE_VERSION));
    std::string version = reported == nullptr ? std::string() : std::string(reported);

    // Some implementations put text in front, e.g. WebGL's "OpenGL ES GLSL ES 3.00 ...":
    // start at the first digit, and cut off the vendor-specific information after it.
    const auto firstDigit = version.find_first_of("0123456789");
    if (firstDigit == std::string::npos)
    {
        return result;
    }
    version = version.substr(firstDigit);
    const auto space = version.find(' ');
    if (space != std::string::npos)
    {
        version.resize(space);
    }
    const auto dot = version.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= version.size())
    {
        return result;
    }
    result.major = std::atoi(version.substr(0, dot).c_str());
    result.minor = std::atoi(version.substr(dot + 1).c_str());
    return result;
}

auto GlDevice::SupportsParallelShaderCompile() -> bool
{
    GLint extensionCount{};
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);
    for (GLint index = 0; index < extensionCount; index++)
    {
        const auto* extension = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(index)));
        if (extension == nullptr)
        {
            continue;
        }
        // WebGL reports it without the GL_ prefix through some bindings.
        const std::string name(extension);
        if (name == "GL_KHR_parallel_shader_compile" || name == "KHR_parallel_shader_compile" ||
            name == "GL_ARB_parallel_shader_compile")
        {
            return true;
        }
    }
    return false;
}

auto GlDevice::MaxTextureAnisotropy() -> float
{
#ifdef GL_EXT_texture_filter_anisotropic
    GLfloat maxAnisotropy = 0.0f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAnisotropy);
    return maxAnisotropy;
#else
    return 0.0f;
#endif
}

auto GlDevice::UniformBufferOffsetAlignment() -> size_t
{
    GLint alignment{};
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &alignment);
    return alignment > 0 ? static_cast<size_t>(alignment) : 256;
}

auto GlDevice::CanRenderTo(TextureFormat format) -> bool
{
    if (const auto known = m_renderableFormats.find(format); known != m_renderableFormats.end())
    {
        return known->second;
    }
    // Asked of the driver, not of the extension list: which extension (or version) makes a float
    // format renderable differs between desktop GL, GL ES and WebGL 2, and drivers get it wrong.
    TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.format = format;
    const auto texture = CreateTexture(desc, nullptr);
    const auto target = CreateRenderTarget(RenderTargetDesc::Color(texture, "format probe"));
    const bool renderable = ValidateRenderTarget(target).complete;
    DestroyRenderTarget(target);
    DestroyTexture(texture);
    m_renderableFormats.emplace(format, renderable);
    return renderable;
}

auto GlDevice::CreateTexture(const TextureDesc& desc, const void* data) -> TextureHandle
{
    GLuint texture{};
    glGenTextures(1, &texture);
    UpdateTexture({texture}, desc, data);
    return {texture};
}

void GlDevice::UpdateTexture(TextureHandle texture, const TextureDesc& desc, const void* data)
{
    const GLenum target = ToGl(desc.target);
    glBindTexture(target, texture.id);
    TexImage(target, desc, data);
    if (desc.sampling)
    {
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, ToGl(desc.sampling->filter));
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, ToGl(desc.sampling->filter));
        glTexParameteri(target, GL_TEXTURE_WRAP_S, ToGl(desc.sampling->wrap));
        glTexParameteri(target, GL_TEXTURE_WRAP_T, ToGl(desc.sampling->wrap));
    }
    glBindTexture(target, 0);
    m_commands.OnTextureBindingDisturbed(desc.target);
}

void GlDevice::WriteTexture(TextureHandle texture, const TextureDesc& desc, const void* data)
{
    if (!texture.Valid() || data == nullptr)
    {
        return;
    }
    const GLenum target = ToGl(desc.target);
    glBindTexture(target, texture.id);
    TexSubImage(target, desc, data);
    glBindTexture(target, 0);
    m_commands.OnTextureBindingDisturbed(desc.target);
}

void GlDevice::DestroyTexture(TextureHandle texture)
{
    if (!texture.Valid())
    {
        return;
    }
    m_tracker.OnDestroyTexture(texture);
    glDeleteTextures(1, &texture.id);
    m_commands.OnTextureDeleted(texture);
    for (auto& [id, record] : m_renderTargets)
    {
        for (size_t slot = 0; slot < RenderTargetSlots.size(); slot++)
        {
            if (record.desc.Attachment(RenderTargetSlots.at(slot)) == texture)
            {
                record.staleSlots |= 1U << slot;
            }
        }
    }
}

auto GlDevice::CreateSampler(const TextureSampling& sampling) -> SamplerHandle
{
    GLuint sampler{};
    glGenSamplers(1, &sampler);
    glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, ToGl(sampling.filter));
    glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, ToGl(sampling.filter));
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, ToGl(sampling.wrap));
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, ToGl(sampling.wrap));
    return {sampler};
}

void GlDevice::DestroySampler(SamplerHandle sampler)
{
    if (sampler.Valid())
    {
        glDeleteSamplers(1, &sampler.id);
        m_commands.OnSamplerDeleted(sampler);
    }
}

auto GlDevice::CreateBuffer(const BufferDesc& desc, const void* data) -> BufferHandle
{
    GLuint buffer{};
    glGenBuffers(1, &buffer);
    if (desc.kind == BufferKind::Index)
    {
        // WebGL 2 types a buffer on its first binding, and an index buffer can only ever be
        // bound as one (or to the copy targets). It is bound as one first, inside a vertex array
        // of its own, so no binding the renderer or the host uses changes.
        GLuint scratch{};
        glGenVertexArrays(1, &scratch);
        glBindVertexArray(scratch);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(desc.bytes), data, ToGl(desc.usage));
        glBindVertexArray(0);
        glDeleteVertexArrays(1, &scratch);
        m_commands.OnVertexArrayUnbound();
        return {buffer};
    }
    if (desc.bytes > 0 || data != nullptr)
    {
        UpdateBuffer({buffer}, desc, data);
    }
    return {buffer};
}

void GlDevice::UpdateBuffer(BufferHandle buffer, const BufferDesc& desc, const void* data)
{
    if (!buffer.Valid())
    {
        return;
    }
    // The copy-write binding point, so no binding the renderer or the host uses changes. It
    // takes any buffer, an index buffer included (and types a new one as "other data" on WebGL 2,
    // which is what every kind but Index is).
    glBindBuffer(GL_COPY_WRITE_BUFFER, buffer.id);
    glBufferData(GL_COPY_WRITE_BUFFER, static_cast<GLsizeiptr>(desc.bytes), data, ToGl(desc.usage));
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
}

void GlDevice::DestroyBuffer(BufferHandle buffer)
{
    if (buffer.Valid())
    {
        glDeleteBuffers(1, &buffer.id);
    }
}

void GlDevice::WriteBuffer(BufferHandle buffer, size_t offset, const void* data, size_t bytes)
{
    if (!buffer.Valid() || bytes == 0)
    {
        return;
    }
    glBindBuffer(GL_COPY_WRITE_BUFFER, buffer.id);
    glBufferSubData(GL_COPY_WRITE_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes), data);
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
}

void GlDevice::ReadBuffer(BufferHandle buffer, size_t offset, size_t bytes, void* destination)
{
    if (!buffer.Valid() || bytes == 0 || destination == nullptr)
    {
        return;
    }
    glBindBuffer(GL_COPY_READ_BUFFER, buffer.id);
#if defined(__EMSCRIPTEN__)
    emscripten_glGetBufferSubData(GL_COPY_READ_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes), destination);
#elif defined(USE_GLES)
    const void* mapped = glMapBufferRange(GL_COPY_READ_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes), GL_MAP_READ_BIT);
    if (mapped != nullptr)
    {
        std::memcpy(destination, mapped, bytes);
        glUnmapBuffer(GL_COPY_READ_BUFFER);
    }
#else
    glGetBufferSubData(GL_COPY_READ_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes), destination);
#endif
    glBindBuffer(GL_COPY_READ_BUFFER, 0);
}

auto GlDevice::CreateVertexInput(const VertexInputDesc& desc) -> VertexInputHandle
{
    VertexInputRecord record;
    record.desc = desc;
    glGenVertexArrays(1, &record.vertexArray);
    // The index buffer is vertex array state. The attribute pointers are set at draw time, from
    // the pipeline's layout (GlCommandList::PrepareVertexInput()).
    glBindVertexArray(record.vertexArray);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, desc.indexBuffer.id);
    glBindVertexArray(0);
    m_commands.OnVertexArrayUnbound();

    const uint32_t id = m_nextVertexInputId++;
    m_vertexInputs.emplace(id, record);
    return {id};
}

void GlDevice::DestroyVertexInput(VertexInputHandle input)
{
    const auto found = m_vertexInputs.find(input.id);
    if (found == m_vertexInputs.end())
    {
        return;
    }
    m_commands.OnVertexInputDestroyed(input);
    glDeleteVertexArrays(1, &found->second.vertexArray);
    m_vertexInputs.erase(found);
}

auto GlDevice::FindVertexInput(VertexInputHandle input) -> VertexInputRecord*
{
    const auto found = m_vertexInputs.find(input.id);
    return found == m_vertexInputs.end() ? nullptr : &found->second;
}

auto GlDevice::CreateRenderTarget(const RenderTargetDesc& desc) -> RenderTargetHandle
{
    GLuint framebuffer{};
    glGenFramebuffers(1, &framebuffer);
    if (framebuffer == 0)
    {
        return {};
    }
    // A new framebuffer has nothing attached and draws to GL_COLOR_ATTACHMENT0.
    auto& record = m_renderTargets[framebuffer];
    record = {};
    record.outputSlots = 1U;
    UpdateRenderTarget({framebuffer}, desc);
    return {framebuffer};
}

void GlDevice::UpdateRenderTarget(RenderTargetHandle target, const RenderTargetDesc& desc)
{
    const auto found = m_renderTargets.find(target.id);
    if (!target.Valid() || found == m_renderTargets.end())
    {
        return;
    }
    auto& record = found->second;
    m_tracker.OnSetAttachments(target, desc);

    const uint32_t previous = m_commands.BoundFramebuffer(TargetBinding::Draw);
    m_commands.BindFramebuffer(TargetBinding::Draw, target.id);
    for (size_t slot = 0; slot < RenderTargetSlots.size(); slot++)
    {
        const auto point = RenderTargetSlots.at(slot);
        const auto texture = desc.Attachment(point);
        const uint32_t bit = 1U << slot;
        // A slot whose texture was deleted is attached again even if a new texture got the same
        // name: the framebuffer may still hold the deleted object.
        if (record.desc.Attachment(point) != texture || (record.staleSlots & bit) != 0)
        {
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, ToGl(point), GL_TEXTURE_2D, texture.id, 0);
        }
    }
    record.staleSlots = 0;

    // Fragment output n writes colour slot n, and an empty slot is GL_NONE. OpenGL ES and WebGL 2
    // accept nothing else: there, draw buffer n is GL_COLOR_ATTACHMENTn or GL_NONE.
    std::array<GLenum, RenderTargetDesc::MaxColorAttachments> buffers{};
    uint32_t outputSlots{};
    GLsizei bufferCount{};
    for (int slot = 0; slot < RenderTargetDesc::MaxColorAttachments; slot++)
    {
        buffers.at(slot) = GL_NONE;
        if (desc.color.at(slot).Valid())
        {
            buffers.at(slot) = ToGl(ColorAttachment(slot));
            outputSlots |= 1U << static_cast<uint32_t>(slot);
            bufferCount = slot + 1;
        }
    }
    if (outputSlots != record.outputSlots)
    {
        glDrawBuffers(bufferCount, buffers.data());
        record.outputSlots = outputSlots;
    }
    record.desc = desc;
    m_commands.BindFramebuffer(TargetBinding::Draw, previous);
}

auto GlDevice::ValidateRenderTarget(RenderTargetHandle target) -> RenderTargetStatus
{
    const uint32_t previous = m_commands.BoundFramebuffer(TargetBinding::Draw);
    m_commands.BindFramebuffer(TargetBinding::Draw, target.id);
    const GLenum status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    m_commands.BindFramebuffer(TargetBinding::Draw, previous);
    return {status == GL_FRAMEBUFFER_COMPLETE, static_cast<uint32_t>(status)};
}

auto GlDevice::RenderTarget(RenderTargetHandle target) const -> const RenderTargetDesc*
{
    const auto found = m_renderTargets.find(target.id);
    return found == m_renderTargets.end() ? nullptr : &found->second.desc;
}

void GlDevice::DestroyRenderTarget(RenderTargetHandle target)
{
    if (!target.Valid())
    {
        return;
    }
    m_tracker.OnDestroyRenderTarget(target);
    glDeleteFramebuffers(1, &target.id);
    m_renderTargets.erase(target.id);
    m_commands.OnFramebufferDeleted(target.id);
}

auto GlDevice::CreateProgram() -> ProgramHandle
{
    return {glCreateProgram()};
}

void GlDevice::DestroyProgram(ProgramHandle program)
{
    if (!program.Valid())
    {
        return;
    }
    m_tracker.OnDestroyProgram(program);
    for (auto it = m_pipelines.begin(); it != m_pipelines.end();)
    {
        if (it->second.shader == program)
        {
            const auto hash = Hash(it->second);
            const auto range = m_pipelinesByHash.equal_range(hash);
            for (auto entry = range.first; entry != range.second; ++entry)
            {
                if (entry->second == it->first)
                {
                    m_pipelinesByHash.erase(entry);
                    break;
                }
            }
            it = m_pipelines.erase(it);
        }
        else
        {
            ++it;
        }
    }
    m_commands.OnProgramDestroyed(program);
    glDeleteProgram(program.id);
}

auto GlDevice::CreatePipeline(const PipelineDesc& desc) -> PipelineHandle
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
        if (found != m_pipelines.end() && found->second == desc)
        {
            return {entry->second};
        }
    }
    const uint32_t id = m_nextPipelineId++;
    m_pipelines.emplace(id, desc);
    m_pipelinesByHash.emplace(hash, id);
    return {id};
}

auto GlDevice::Pipeline(PipelineHandle pipeline) const -> const PipelineDesc*
{
    const auto found = m_pipelines.find(pipeline.id);
    return found == m_pipelines.end() ? nullptr : &found->second;
}

auto GlDevice::PipelineCount() const -> size_t
{
    return m_pipelines.size();
}

auto GlDevice::CreateBindGroup(const BindGroupDesc& desc) -> BindGroupHandle
{
    const uint32_t id = m_nextBindGroupId++;
    m_bindGroups.emplace(id, desc);
    return {id};
}

void GlDevice::DestroyBindGroup(BindGroupHandle group)
{
    m_bindGroups.erase(group.id);
}

auto GlDevice::BindGroup(BindGroupHandle group) const -> const BindGroupDesc*
{
    const auto found = m_bindGroups.find(group.id);
    return found == m_bindGroups.end() ? nullptr : &found->second;
}

auto GlDevice::BindGroupCount() const -> size_t
{
    return m_bindGroups.size();
}

auto GlDevice::BeginCompileProgram(ProgramHandle program, const ShaderModuleDesc& module) -> PendingProgram
{
    PendingProgram pending;
    pending.layout = std::make_shared<const BindGroupLayoutDesc>(module.layout);

    const auto language = ShadingLanguageOfBuild();
    const auto* source = module.Source(language);
    if (source == nullptr)
    {
        pending.missingSource = language == ShaderLanguage::GlslEs300 ? "GLSL ES 3.00" : "GLSL 3.30";
        return pending;
    }

    // Issue everything without reading any status back: reading the compile or link
    // status is what makes the driver finish the work. With KHR_parallel_shader_compile
    // it then runs on driver threads, and IsProgramCompileComplete() can poll for it.
    pending.vertexStage = CreateStage(GL_VERTEX_SHADER, source->vertex);
    pending.fragmentStage = CreateStage(GL_FRAGMENT_SHADER, source->fragment);

    glAttachShader(program.id, pending.vertexStage);
    glAttachShader(program.id, pending.fragmentStage);

    glLinkProgram(program.id);
    return pending;
}

auto GlDevice::IsProgramCompileComplete(ProgramHandle program) -> bool
{
    if (!program.Valid())
    {
        return true;
    }
    GLint completed{GL_TRUE};
    glGetProgramiv(program.id, GL_COMPLETION_STATUS_KHR, &completed);
    return completed == GL_TRUE;
}

auto GlDevice::FinishCompileProgram(ProgramHandle program, const PendingProgram& pending) -> ProgramCompileResult
{
    ProgramCompileResult result;

    if (!pending.missingSource.empty())
    {
        result.status = ProgramCompileResult::Status::LinkFailed;
        result.log = "the shader module has no " + pending.missingSource + " source";
        return result;
    }

    // Vertex stage first, as compiling synchronously reported it.
    if (StageCompileError(pending.vertexStage, result.log))
    {
        AbandonCompileProgram(program, pending);
        result.status = ProgramCompileResult::Status::VertexCompileFailed;
        return result;
    }
    if (StageCompileError(pending.fragmentStage, result.log))
    {
        AbandonCompileProgram(program, pending);
        result.status = ProgramCompileResult::Status::FragmentCompileFailed;
        return result;
    }

    // Shader objects are no longer needed after linking, free the memory.
    AbandonCompileProgram(program, pending);

    GLint programLinked{};
    glGetProgramiv(program.id, GL_LINK_STATUS, &programLinked);
    if (programLinked == GL_TRUE)
    {
        if (m_tracker.Enabled())
        {
            RegisterSamplerUniforms(program);
        }
        if (pending.layout)
        {
            ApplyBindGroupLayout(program, *pending.layout);
        }
        return result;
    }

    GLint infoLogLength{};
    glGetProgramiv(program.id, GL_INFO_LOG_LENGTH, &infoLogLength);
    std::vector<char> message(infoLogLength + 1);
    glGetProgramInfoLog(program.id, infoLogLength, nullptr, message.data());
    result.status = ProgramCompileResult::Status::LinkFailed;
    result.log = message.data();
    return result;
}

void GlDevice::AbandonCompileProgram(ProgramHandle program, const PendingProgram& pending)
{
    if (pending.vertexStage == 0 && pending.fragmentStage == 0)
    {
        return;
    }
    glDetachShader(program.id, pending.vertexStage);
    glDetachShader(program.id, pending.fragmentStage);
    glDeleteShader(pending.vertexStage);
    glDeleteShader(pending.fragmentStage);
}

auto GlDevice::BindUniformBlock(ProgramHandle program, const char* name, int slot) -> bool
{
    if (!program.Valid() || slot < 0)
    {
        return false;
    }
    const GLuint index = glGetUniformBlockIndex(program.id, name);
    if (index == GL_INVALID_INDEX)
    {
        return false;
    }
    glUniformBlockBinding(program.id, index, static_cast<GLuint>(slot));
    return true;
}

auto GlDevice::CreateFence() -> FenceHandle
{
    return {reinterpret_cast<uintptr_t>(glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0))};
}

auto GlDevice::PollFence(FenceHandle fence) -> FenceStatus
{
    // The flush bit sends the fence to the GPU if nothing else has yet; without it a host that
    // issues no more commands between polls (a readback loop) could wait on it forever.
    const GLenum result = glClientWaitSync(reinterpret_cast<GLsync>(fence.id), GL_SYNC_FLUSH_COMMANDS_BIT, 0); // NOLINT(performance-no-int-to-ptr): the handle stores the GLsync.
    if (result == GL_ALREADY_SIGNALED || result == GL_CONDITION_SATISFIED)
    {
        return FenceStatus::Signaled;
    }
    return result == GL_WAIT_FAILED ? FenceStatus::Failed : FenceStatus::Pending;
}

void GlDevice::DestroyFence(FenceHandle fence)
{
    if (fence.Valid())
    {
        glDeleteSync(reinterpret_cast<GLsync>(fence.id)); // NOLINT(performance-no-int-to-ptr): the handle stores the GLsync.
    }
}

void GlDevice::ApplyBindGroupLayout(ProgramHandle program, const BindGroupLayoutDesc& layout)
{
    for (const auto& block : layout.uniformBlocks)
    {
        BindUniformBlock(program, block.name.c_str(), block.slot);
    }
    if (layout.textures.empty())
    {
        return;
    }

    // GL 3.3 and WebGL 2 have no glProgramUniform*(): the program is made current for the
    // sampler uniforms and the previous one put back, so the command list's record still holds.
    GLint previous{};
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(program.id);
    m_tracker.OnSetProgram(program);
    for (const auto& texture : layout.textures)
    {
        const GLint location = glGetUniformLocation(program.id, texture.name.c_str());
        if (location < 0)
        {
            continue;
        }
        glUniform1i(location, texture.unit);
        m_tracker.OnSetUniformInt(location, 1, &texture.unit);
    }
    glUseProgram(static_cast<GLuint>(previous));
    m_tracker.OnSetProgram({static_cast<uint32_t>(previous)});
}

void GlDevice::RegisterSamplerUniforms(ProgramHandle program)
{
    GLint uniformCount{};
    GLint maxNameLength{};
    glGetProgramiv(program.id, GL_ACTIVE_UNIFORMS, &uniformCount);
    glGetProgramiv(program.id, GL_ACTIVE_UNIFORM_MAX_LENGTH, &maxNameLength);
    std::vector<char> name(static_cast<size_t>(maxNameLength) + 1);
    std::vector<int> samplerLocations;
    for (GLint index = 0; index < uniformCount; index++)
    {
        GLsizei length{};
        GLint size{};
        GLenum type{};
        glGetActiveUniform(program.id, static_cast<GLuint>(index), maxNameLength, &length, &size, &type, name.data());
        if (!IsSamplerType(type))
        {
            continue;
        }
        const GLint location = glGetUniformLocation(program.id, name.data());
        for (GLint element = 0; location >= 0 && element < size; element++)
        {
            samplerLocations.push_back(location + element);
        }
    }
    m_tracker.OnProgramLinked(program, samplerLocations);
}

} // namespace Gl
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
