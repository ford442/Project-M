/**
 * @file BuiltinShaders.hpp
 * @brief The WGSL twins of projectM's built-in GLSL shaders.
 *
 * The built-in shaders have one source, their GLSL files; scripts/generate_builtin_wgsl.py
 * translates each stage to WGSL (Shaders/, committed) and keys it by a hash of the GLSL. Callers
 * keep handing Shader::CompileProgram() GLSL, and the WebGPU device looks the stages up here.
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/// The hash a built-in shader's twin is stored under; source_hash() in the generator computes the same.
auto HashGlsl(std::string_view glsl) -> uint64_t;

/// The WGSL of the built-in shader stage @a glsl, or an empty view if there is none (a shader
/// changed without running the generator, or one that is not built in).
auto FindBuiltinWgsl(std::string_view glsl) -> std::string_view;

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
