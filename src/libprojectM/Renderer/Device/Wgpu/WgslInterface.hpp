/**
 * @file WgslInterface.hpp
 * @brief Reads a WGSL shader stage's interface from its source: what a pipeline layout, a vertex
 *        state and the colour targets have to match.
 *
 * WebGPU has no reflection. The sources are projectM's own: WGSLGenerator's presets, the built-in
 * shaders' twins (scripts/generate_builtin_wgsl.py) and tests, so this scans declarations, it does
 * not parse WGSL. A shader it misreads fails to make a pipeline, which is logged.
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

/// One `@group(g) @binding(b) var ...` declaration.
struct WgslBinding {
    enum class Kind : uint8_t
    {
        UniformBuffer,
        Texture2D,
        Texture3D,
        Sampler
    };

    uint32_t group{};
    uint32_t binding{};
    Kind kind{Kind::UniformBuffer};
    std::string name; //!< A texture's or sampler's name without its _tex or _smp suffix.
};

/// The entry point of a vertex stage that draws points larger than a pixel, which WebGPU does not
/// have, as squares: a strip of four vertices per point, the point's attributes advancing per
/// instance, and 1 / the viewport's size at PointsViewportLocation (generate_builtin_wgsl.py).
inline constexpr const char* PointsEntryPoint = "vs_points";
inline constexpr uint32_t PointsViewportLocation = 15;

struct WgslInterface {
    std::string entryPoint; //!< Empty if the source has no entry point for the stage.
    bool expandsPoints{};   //!< A vertex stage with an entry point PointsEntryPoint too.
    std::vector<WgslBinding> bindings;
    uint32_t inputLocations{};  //!< Bit n: the entry point reads @location(n).
    uint32_t outputLocations{}; //!< Bit n: the entry point returns @location(n).
};

enum class WgslStage : uint8_t
{
    Vertex,
    Fragment
};

auto ReadWgslInterface(std::string_view source, WgslStage stage) -> WgslInterface;

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
