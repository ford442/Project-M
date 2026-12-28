#pragma once

#include "PresetState.hpp"

#include <Renderer/Mesh.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <optional>

namespace libprojectM {
namespace MilkdropPreset {

/**
 * @brief Limits the current render pass's target to 1, as an 8-bit target does by itself.
 *
 * Milkdrop's additive waves, shapes and gamma passes count on the target saturating. On a float
 * one they would add up past white, and every shader that reads the image would see it. This draws
 * white over the target with the "minimum" blend operation. The shaders' own output is clamped, and
 * blending never subtracts, so nothing goes below 0.
 */
class SaturateImage
{
public:
    /**
     * @brief Does nothing for a preset whose targets are 8-bit.
     */
    void Draw(const PresetState& presetState);

private:
    Renderer::UniformBlockWriter m_uniforms; //!< Writes this object's uniform blocks (UniformBlocks.hpp).
    std::optional<Renderer::Mesh> m_mesh;    //!< A fullscreen quad, created on first use.
};

} // namespace MilkdropPreset
} // namespace libprojectM
