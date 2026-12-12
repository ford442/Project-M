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
     * @brief Validates that the program can run in the current state.
     * @param validationMessage The error message if validation failed.
     * @return true if the shader program is valid and can run, false if it broken.
     */
    [[nodiscard]] bool Validate(std::string& validationMessage) const;

    /**
     * @brief The device program, for pipelines (Device::PipelineDesc::shader).
     */
    [[nodiscard]] auto Handle() const -> Device::ProgramHandle
    {
        return m_shaderProgram;
    }

    /**
     * Binds the program into the current context.
     */
    void Bind() const;

    /**
     * Unbinds the program.
     */
    static void Unbind();

    /**
     * @brief Returns the location of an active vertex input of the linked program.
     * @param attribute The vertex input name.
     * @return The location, or -1 if the program has no such active input.
     */
    [[nodiscard]] auto AttributeLocation(const char* attribute) const -> int;

    /**
     * @brief Sets a single float uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param value The value to set.
     */
    void SetUniformFloat(const char* uniform, float value) const;

    /**
     * @brief Sets a float vec2 uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The values to set.
     */
    void SetUniformFloat2(const char* uniform, const glm::vec2& values) const;

    /**
     * @brief Sets an int vec2 uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The values to set.
     */
    void SetUniformInt2(const char* uniform, const glm::ivec2& values) const;

    /**
     * @brief Sets a float vec3 uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The values to set.
     */
    void SetUniformFloat3(const char* uniform, const glm::vec3& values) const;

    /**
     * @brief Sets an int vec3 uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The values to set.
     */
    void SetUniformInt3(const char* uniform, const glm::ivec3& values) const;

    /**
     * @brief Sets a float vec4 uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The values to set.
     */
    void SetUniformFloat4(const char* uniform, const glm::vec4& values) const;

    /**
     * @brief Sets an int vec4 uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The values to set.
     */
    void SetUniformInt4(const char* uniform, const glm::ivec4& values) const;

    /**
     * @brief Sets consecutive elements of a vec4 array uniform in one call.
     * The program must be bound before calling this method!
     * Elements past the highest one the program actually uses are ignored.
     * @param uniform The uniform name, e.g. "u_pp_q" (starts at element 0).
     * @param values The first of @a count vectors to set.
     * @param count The number of vectors to set.
     */
    void SetUniformFloat4Array(const char* uniform, const glm::vec4* values, int count) const;

    /**
     * @brief Sets a float 3x4 matrix uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The matrix to set.
     */
    void SetUniformMat3x4(const char* uniform, const glm::mat3x4& values) const;

    /**
     * @brief Sets a float 4x4 matrix uniform.
     * The program must be bound before calling this method!
     * @param uniform The uniform name
     * @param values The matrix to set.
     */
    void SetUniformMat4x4(const char* uniform, const glm::mat4x4& values) const;

    /**
     * @brief Makes the program's uniform block @a blockName read from uniform buffer slot @a slot
     *        (ICommandList::BindUniformBuffer()), now if linked and again after every link.
     *
     * Not needed for the built-in blocks (BuiltInUniformBlocks in UniformBlocks.hpp): every link
     * binds each of them the program declares.
     */
    void SetUniformBlockBinding(const char* blockName, int slot);

    /**
     * @brief How often the program has linked successfully. A relink resets every uniform, so
     *        state set once per program (bind group uniforms) is keyed on it.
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

    /**
     * @brief Returns a uniform's location, asking the device only the first time a name is used.
     * @param uniform The uniform name.
     * @return The location, or -1 if the program has no such active uniform.
     */
    auto UniformLocation(const char* uniform) const -> int;

    /**
     * @brief Sets a uniform of the bound program, ignoring names the program does not use.
     */
    void SetUniform(const char* uniform, Device::UniformType type, int count, const void* data) const;

    Device::IRenderDevice* m_device{&Device::Current()}; //!< The device that owns the program.
    std::unique_ptr<PendingCompile> m_pending; //!< Compile started but not finished, if any.
    Device::ProgramHandle m_shaderProgram; //!< The program.

    //! Uniform locations looked up since the last link, by name. Cleared on relink.
    mutable std::map<std::string, int, std::less<>> m_uniformLocations;

    Device::ShaderModuleDesc m_module;                               //!< The last compile's.
    std::vector<std::pair<std::string, int>> m_uniformBlockBindings; //!< Applied after each link.
    bool m_linked{false};                                            //!< The last link succeeded.
    uint64_t m_linkCount{};                                          //!< Successful links.
};

} // namespace Renderer
} // namespace libprojectM
