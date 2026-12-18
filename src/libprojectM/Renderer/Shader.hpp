/**
 * @file Shader.hpp
 * @brief Implements an interface to a single shader program instance.
 */
#pragma once

#include "Renderer/Texture.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/mat3x4.hpp>
#include <glm/mat4x4.hpp>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace libprojectM {
namespace Renderer {

/**
 * @brief Shader compilation exception.
 */
class ShaderException : public std::exception
{
public:
    ShaderException(std::string message)
        : m_message(std::move(message))
    {
    }

    virtual ~ShaderException() = default;

    const char* what() const noexcept override
    {
        return m_message.c_str();
    }

    const std::string& message() const
    {
        return m_message;
    }

private:
    std::string m_message;
};


/**
 * @brief Base class containing a shader program, consisting of a vertex and fragment shader.
 */
class Shader
{
public:
    /**
     * Creates a new shader.
     */
    Shader();

    /**
     * Destructor.
     */
    ~Shader();

    /**
     * @brief Compiles a shader module into the program.
     * @throws ShaderException Thrown if compilation of a shader or program linking failed.
     * @param module The program's sources and binding layout. The built-in uniform blocks
     *               (BuiltInUniformBlocks) and those of SetUniformBlockBinding() are added to
     *               its layout.
     */
    void CompileProgram(Device::ShaderModuleDesc module);

    /**
     * @brief Compiles GLSL in the language this build's device takes (kShaderLanguage).
     * @param vertexShaderSource The vertex shader source.
     * @param fragmentShaderSource The fragment shader source.
     * @param layout The unit each sampler reads, and any uniform block slots.
     */
    void CompileProgram(const std::string& vertexShaderSource,
                        const std::string& fragmentShaderSource,
                        Device::BindGroupLayoutDesc layout = {});

    /**
     * @brief Starts compiling and linking a program without waiting for the result.
     *
     * With KHR_parallel_shader_compile the driver does the work on its own threads; poll
     * IsCompileComplete() and then call FinishCompileProgram() before using the program.
     * Without the extension, FinishCompileProgram() simply waits, as CompileProgram() does.
     * CompileProgram() is BeginCompileProgram() followed by FinishCompileProgram().
     * @param module The program's sources and binding layout, as for CompileProgram().
     */
    void BeginCompileProgram(Device::ShaderModuleDesc module);

    /**
     * @brief BeginCompileProgram() for GLSL in the language this build's device takes.
     */
    void BeginCompileProgram(const std::string& vertexShaderSource,
                             const std::string& fragmentShaderSource,
                             Device::BindGroupLayoutDesc layout = {});

    /**
     * @brief The module of the last compile: sources and layout, built-in blocks included.
     */
    [[nodiscard]] auto Module() const -> const Device::ShaderModuleDesc&
    {
        return m_module;
    }

    /**
     * @brief Whether a compile started with BeginCompileProgram() has not been finished yet.
     */
    [[nodiscard]] auto IsCompilePending() const -> bool;

    /**
     * @brief Whether the driver has finished a pending compile and link.
     *
     * Does not block. Only call with KHR_parallel_shader_compile available (see
     * ParallelCompileSupported()); true if nothing is pending.
     */
    [[nodiscard]] auto IsCompileComplete() const -> bool;

    /**
     * @brief Checks the result of a pending compile and link. Blocks until the driver is done.
     * @throws ShaderException Thrown if compilation of a shader or program linking failed,
     *                         with the same message CompileProgram() would have thrown.
     */
    void FinishCompileProgram();

    /**
     * @brief Whether the current device supports KHR_parallel_shader_compile.
     *
     * The device's context must be current.
     */
    [[nodiscard]] static auto ParallelCompileSupported() -> bool;

    /**
     * @brief Test seam: makes IsCompileComplete() report @a complete instead of asking the driver.
     *
     * A driver may finish a link before it is first polled, which leaves the "still linking"
     * path untestable. std::nullopt restores the driver's answer. Not thread-safe; tests only.
     * @param complete The status to report, or std::nullopt.
     */
    static void OverrideCompileCompleteForTesting(std::optional<bool> complete);

    /**
     * @brief Test seam: calls @a observer with every program right after it links (and its
     *        uniform blocks are bound), e.g. to check block layouts against their C++ mirrors.
     *
     * An empty function removes it. Not thread-safe; tests only.
     */
    static void SetLinkObserverForTesting(std::function<void(Device::ProgramHandle)> observer);

    /**
     * @brief The device program, for pipelines (Device::PipelineDesc::shader).
     */
    [[nodiscard]] auto Handle() const -> Device::ProgramHandle
    {
        return m_shaderProgram;
    }

    /**
     * @brief Makes the program's uniform block @a blockName read from uniform buffer slot @a slot
     *        (ICommandList::BindUniformBuffer(), a bind group's uniform buffers): part of the
     *        layout of every compile from the next one on, like a BindGroupLayoutDesc entry.
     *
     * Not needed for the built-in blocks (BuiltInUniformBlocks in UniformBlocks.hpp): every
     * compile's layout has each of them.
     */
    void SetUniformBlockBinding(const char* blockName, int slot);

    /**
     * @brief How often the program has linked successfully. A relink may change the program's
     *        blocks, so state made once per program (bind groups) is keyed on it.
     */
    [[nodiscard]] auto LinkCount() const -> uint64_t
    {
        return m_linkCount;
    }

private:
    /**
     * @brief Shader objects of a compile started with BeginCompileProgram().
     */
    struct PendingCompile {
        Device::PendingProgram stages; //!< Shader stage objects.
    };

    /**
     * @brief Abandons a pending compile, if any.
     */
    void ReleasePendingCompile();

    /**
     * @brief The module's vertex or fragment source in the device's language, for error logs; empty if none.
     */
    [[nodiscard]] auto StageSourceForLog(bool vertex) const -> std::string;

    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the program.
    std::unique_ptr<PendingCompile> m_pending; //!< Compile started but not finished, if any.
    Device::ProgramHandle m_shaderProgram; //!< The program.

    Device::ShaderModuleDesc m_module;                               //!< The last compile's.
    std::vector<std::pair<std::string, int>> m_uniformBlockBindings; //!< Added to each compile's layout.
    uint64_t m_linkCount{};                                          //!< Successful links.
};

} // namespace Renderer
} // namespace libprojectM
