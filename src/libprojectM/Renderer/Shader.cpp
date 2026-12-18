#include "Shader.hpp"

#include "Renderer/ShaderPrelude.hpp"
#include "Renderer/UniformBlocks.hpp"


#include <Logging.hpp>

#include <string_view>

namespace libprojectM {
namespace Renderer {

namespace {
std::optional<bool> g_compileCompleteOverride; //!< See Shader::OverrideCompileCompleteForTesting().
std::function<void(Device::ProgramHandle)> g_linkObserver; //!< See Shader::SetLinkObserverForTesting().
} // namespace

Shader::Shader()
    : m_shaderProgram(m_device->CreateProgram())
{
}

Shader::~Shader()
{
    ReleasePendingCompile();
    m_device->DestroyProgram(m_shaderProgram);
}

namespace {

auto GlslModule(const std::string& vertexShaderSource, const std::string& fragmentShaderSource,
                Device::BindGroupLayoutDesc layout) -> Device::ShaderModuleDesc
{
    Device::ShaderModuleDesc module;
    module.sources.push_back({kShaderLanguage, vertexShaderSource, fragmentShaderSource});
    module.layout = std::move(layout);
    return module;
}

} // namespace

void Shader::CompileProgram(Device::ShaderModuleDesc module)
{
    BeginCompileProgram(std::move(module));
    FinishCompileProgram();
}

void Shader::CompileProgram(const std::string& vertexShaderSource,
                            const std::string& fragmentShaderSource,
                            Device::BindGroupLayoutDesc layout)
{
    CompileProgram(GlslModule(vertexShaderSource, fragmentShaderSource, std::move(layout)));
}

void Shader::BeginCompileProgram(const std::string& vertexShaderSource,
                                 const std::string& fragmentShaderSource,
                                 Device::BindGroupLayoutDesc layout)
{
    BeginCompileProgram(GlslModule(vertexShaderSource, fragmentShaderSource, std::move(layout)));
}

void Shader::BeginCompileProgram(Device::ShaderModuleDesc module)
{
    ReleasePendingCompile();

    // Every built-in block the program declares reads from its slot (UniformBlocks.hpp), and so
    // does every block SetUniformBlockBinding() named.
    for (const auto& block : BuiltInUniformBlocks)
    {
        module.layout.AddUniformBlock(block.name, block.slot);
    }
    for (const auto& [blockName, slot] : m_uniformBlockBindings)
    {
        module.layout.AddUniformBlock(blockName, slot);
    }
    m_module = std::move(module);

    m_pending = std::make_unique<PendingCompile>();
    m_pending->stages = m_device->BeginCompileProgram(m_shaderProgram, m_module);
}

auto Shader::IsCompilePending() const -> bool
{
    return m_pending != nullptr;
}

auto Shader::IsCompileComplete() const -> bool
{
    if (!m_pending)
    {
        return true;
    }

    if (g_compileCompleteOverride)
    {
        return *g_compileCompleteOverride;
    }

    // Only meaningful with KHR_parallel_shader_compile, whose callers are the only ones that poll.
    return m_device->IsProgramCompileComplete(m_shaderProgram);
}

void Shader::FinishCompileProgram()
{
    if (!m_pending)
    {
        return;
    }

    const auto pending = std::move(m_pending);

    using Status = Device::ProgramCompileResult::Status;
    const auto result = m_device->FinishCompileProgram(m_shaderProgram, pending->stages);
    switch (result.status)
    {
        case Status::Ok:
            // The device applied the module's layout: sampler units and block slots.
            m_linkCount++;
            if (g_linkObserver)
            {
                g_linkObserver(m_shaderProgram);
            }
            return;

        // Report a failed shader compile the way compiling it synchronously did,
        // vertex shader first.
        case Status::VertexCompileFailed:
        case Status::FragmentCompileFailed: {
            const bool vertex = result.status == Status::VertexCompileFailed;
            std::string compileError = "[Shader] Error compiling " + std::string(vertex ? "vertex" : "fragment") + " shader: " + result.log;
            LOG_ERROR(compileError);
            LOG_DEBUG("[Shader] Failed source: " + StageSourceForLog(vertex));
            throw ShaderException(compileError);
        }

        case Status::LinkFailed:
            break;
    }

    std::string linkError = "[Shader] Error linking compiled shader program: " + result.log;
    LOG_ERROR(linkError);
    LOG_DEBUG("[Shader] Vertex shader source: " + StageSourceForLog(true));
    LOG_DEBUG("[Shader] Fragment shader source: " + StageSourceForLog(false));
    throw ShaderException(linkError);
}

auto Shader::StageSourceForLog(bool vertex) const -> std::string
{
    const auto* source = m_module.Source(m_device->ShadingLanguage().language);
    if (source == nullptr)
    {
        return {};
    }
    return vertex ? source->vertex : source->fragment;
}

void Shader::ReleasePendingCompile()
{
    if (m_pending)
    {
        m_device->AbandonCompileProgram(m_shaderProgram, m_pending->stages);
        m_pending.reset();
    }
}

void Shader::SetUniformBlockBinding(const char* blockName, int slot)
{
    m_uniformBlockBindings.emplace_back(blockName, slot);
}

void Shader::SetLinkObserverForTesting(std::function<void(Device::ProgramHandle)> observer)
{
    g_linkObserver = std::move(observer);
}

void Shader::OverrideCompileCompleteForTesting(std::optional<bool> complete)
{
    g_compileCompleteOverride = complete;
}

auto Shader::ParallelCompileSupported() -> bool
{
    return Device::Current().SupportsParallelShaderCompile();
}

} // namespace Renderer
} // namespace libprojectM
