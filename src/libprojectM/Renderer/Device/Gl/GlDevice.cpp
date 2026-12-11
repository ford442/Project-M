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

void TexImage(GLenum target, const TextureDesc& desc, const void* data)
{
    const auto format = ToGl(desc.format, desc.dataOrder);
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

auto GlDevice::ShadingLanguageVersionString() -> std::string
{
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_SHADING_LANGUAGE_VERSION));
    return version == nullptr ? std::string() : std::string(version);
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

void GlDevice::SetSamplerFilter(SamplerHandle sampler, FilterMode filter)
{
    glSamplerParameteri(sampler.id, GL_TEXTURE_MIN_FILTER, ToGl(filter));
    glSamplerParameteri(sampler.id, GL_TEXTURE_MAG_FILTER, ToGl(filter));
}

void GlDevice::SetSamplerWrap(SamplerHandle sampler, WrapMode wrap)
{
    glSamplerParameteri(sampler.id, GL_TEXTURE_WRAP_S, ToGl(wrap));
    glSamplerParameteri(sampler.id, GL_TEXTURE_WRAP_T, ToGl(wrap));
}

void GlDevice::DestroySampler(SamplerHandle sampler)
{
    if (sampler.Valid())
    {
        glDeleteSamplers(1, &sampler.id);
        m_commands.OnSamplerDeleted(sampler);
    }
}

auto GlDevice::CreateBuffer() -> BufferHandle
{
    GLuint buffer{};
    glGenBuffers(1, &buffer);
    return {buffer};
}

void GlDevice::DestroyBuffer(BufferHandle buffer)
{
    if (buffer.Valid())
    {
        glDeleteBuffers(1, &buffer.id);
    }
}

auto GlDevice::CreateUniformBuffer(size_t bytes) -> BufferHandle
{
    GLuint buffer{};
    glGenBuffers(1, &buffer);
    // The copy-write binding point, so no binding the renderer or the host uses changes.
    glBindBuffer(GL_COPY_WRITE_BUFFER, buffer);
    glBufferData(GL_COPY_WRITE_BUFFER, static_cast<GLsizeiptr>(bytes), nullptr, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
    return {buffer};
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

void GlDevice::ReadBoundBuffer(BufferKind kind, size_t bytes, void* destination)
{
#if defined(__EMSCRIPTEN__)
    emscripten_glGetBufferSubData(ToGl(kind), 0, static_cast<GLsizeiptr>(bytes), destination);
#elif defined(USE_GLES)
    const void* mapped = glMapBufferRange(ToGl(kind), 0, static_cast<GLsizeiptr>(bytes), GL_MAP_READ_BIT);
    if (mapped != nullptr)
    {
        std::memcpy(destination, mapped, bytes);
        glUnmapBuffer(ToGl(kind));
    }
#else
    glGetBufferSubData(ToGl(kind), 0, static_cast<GLsizeiptr>(bytes), destination);
#endif
}

auto GlDevice::CreateVertexArray() -> VertexArrayHandle
{
    GLuint vertexArray{};
    glGenVertexArrays(1, &vertexArray);
    return {vertexArray};
}

void GlDevice::DestroyVertexArray(VertexArrayHandle vertexArray)
{
    if (vertexArray.Valid())
    {
        glDeleteVertexArrays(1, &vertexArray.id);
    }
}

auto GlDevice::CreateRenderTarget() -> RenderTargetHandle
{
    GLuint framebuffer{};
    glGenFramebuffers(1, &framebuffer);
    return {framebuffer};
}

void GlDevice::DestroyRenderTarget(RenderTargetHandle target)
{
    if (!target.Valid())
    {
        return;
    }
    m_tracker.OnDestroyRenderTarget(target);
    glDeleteFramebuffers(1, &target.id);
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

auto GlDevice::BeginCompileProgram(ProgramHandle program,
                                   const std::string& vertexSource,
                                   const std::string& fragmentSource) -> PendingProgram
{
    // Issue everything without reading any status back: reading the compile or link
    // status is what makes the driver finish the work. With KHR_parallel_shader_compile
    // it then runs on driver threads, and IsProgramCompileComplete() can poll for it.
    PendingProgram pending;
    pending.vertexStage = CreateStage(GL_VERTEX_SHADER, vertexSource);
    pending.fragmentStage = CreateStage(GL_FRAGMENT_SHADER, fragmentSource);

    glAttachShader(program.id, pending.vertexStage);
    glAttachShader(program.id, pending.fragmentStage);

    glLinkProgram(program.id);
    return pending;
}

auto GlDevice::IsProgramCompileComplete(ProgramHandle program) -> bool
{
    GLint completed{GL_TRUE};
    glGetProgramiv(program.id, GL_COMPLETION_STATUS_KHR, &completed);
    return completed == GL_TRUE;
}

auto GlDevice::FinishCompileProgram(ProgramHandle program, const PendingProgram& pending) -> ProgramCompileResult
{
    ProgramCompileResult result;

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
    glDetachShader(program.id, pending.vertexStage);
    glDetachShader(program.id, pending.fragmentStage);
    glDeleteShader(pending.vertexStage);
    glDeleteShader(pending.fragmentStage);
}

auto GlDevice::ValidateProgram(ProgramHandle program, std::string& log) -> bool
{
    GLint result{GL_FALSE};
    int infoLogLength;

    glValidateProgram(program.id);

    glGetProgramiv(program.id, GL_VALIDATE_STATUS, &result);
    glGetProgramiv(program.id, GL_INFO_LOG_LENGTH, &infoLogLength);
    if (infoLogLength > 0)
    {
        std::vector<char> validationErrorMessage(infoLogLength + 1);
        glGetProgramInfoLog(program.id, infoLogLength, nullptr, validationErrorMessage.data());
        log = std::string(validationErrorMessage.data());
    }

    return result;
}

auto GlDevice::UniformLocation(ProgramHandle program, const char* name) -> int
{
    return glGetUniformLocation(program.id, name);
}

auto GlDevice::AttributeLocation(ProgramHandle program, const char* name) -> int
{
    return glGetAttribLocation(program.id, name);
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
