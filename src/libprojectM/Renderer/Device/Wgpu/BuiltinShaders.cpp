#include "Renderer/Device/Wgpu/BuiltinShaders.hpp"

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

// Defined by the source generate_binary_resources() makes of Shaders/*.wgsl.
namespace BuiltinWgsl {
#define PRJM_BUILTIN_SHADER(name, hash) \
    extern const int name##_bytes;      \
    extern const unsigned char name##_data[];
#include "Renderer/Device/Wgpu/Shaders/BuiltinShaderTable.inc"
#undef PRJM_BUILTIN_SHADER
} // namespace BuiltinWgsl

auto HashGlsl(std::string_view glsl) -> uint64_t
{
    uint64_t hash = 0xcbf29ce484222325ULL;
    while (!glsl.empty())
    {
        const auto end = glsl.find('\n');
        auto line = glsl.substr(0, end);
        glsl = end == std::string_view::npos ? std::string_view{} : glsl.substr(end + 1);

        const auto start = line.find_first_not_of(" \t\r");
        if (start == std::string_view::npos)
        {
            continue;
        }
        line.remove_prefix(start);
        // The prelude (ShaderPrelude.hpp) differs between GLSL 3.30 and GLSL ES 3.00.
        if (line.starts_with("#version") || line.starts_with("precision "))
        {
            continue;
        }
        for (const char character : line)
        {
            if (character != ' ' && character != '\t' && character != '\r')
            {
                hash = (hash ^ static_cast<unsigned char>(character)) * 0x100000001b3ULL;
            }
        }
    }
    return hash;
}

auto FindBuiltinWgsl(std::string_view glsl) -> std::string_view
{
    const auto hash = HashGlsl(glsl);
    const auto text = [](const unsigned char* data, int bytes) {
        return std::string_view(reinterpret_cast<const char*>(data), static_cast<size_t>(bytes));
    };
    switch (hash)
    {
#define PRJM_BUILTIN_SHADER(name, glslHash) \
    case glslHash:                          \
        return text(BuiltinWgsl::name##_data, BuiltinWgsl::name##_bytes);
#include "Renderer/Device/Wgpu/Shaders/BuiltinShaderTable.inc"
#undef PRJM_BUILTIN_SHADER
        default:
            return {};
    }
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
