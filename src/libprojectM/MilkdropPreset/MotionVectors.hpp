#pragma once

#include "PerFrameContext.hpp"
#include "PresetState.hpp"

#include <Renderer/Color.hpp>
#include <Renderer/Mesh.hpp>
#include <Renderer/Point.hpp>
#include <Renderer/UniformBlocks.hpp>
#include <Renderer/VertexInput.hpp>

#include <memory>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

/**
 * @brief Draws a flexible motion vector field.
 *
 * Uses the same drawing logic as Milkdrop, but instead of reverse-propagating the motion data
 * on the CPU, projectM does this within the Motion Vector vertex shader. The Warp effect draws the
 * final U/V coordinates to a float texture, which is then used in the next frame to calculate the
 * vector length at the location of the line origin.
 *
 * The lines are LineRenderer's, with a vertex shader that finds the second end point.
 */
class MotionVectors
{
public:
    MotionVectors() = delete;

    explicit MotionVectors(PresetState& presetState);

    ~MotionVectors();

    MotionVectors(const MotionVectors&) = delete;
    auto operator=(const MotionVectors&) -> MotionVectors& = delete;
    MotionVectors(MotionVectors&&) = delete;
    auto operator=(MotionVectors&&) -> MotionVectors& = delete;

    /**
     * Renders the motion vectors.
     * @param presetPerFrameContext The per-frame context variables.
     * @param motionTexture The u/v "motion" texture written by the warp shader.
     */
    void Draw(const PerFrameContext& presetPerFrameContext, const std::shared_ptr<Renderer::Texture>& motionTexture);

private:
    /** @brief Where lines start, 0..1 across the canvas from its top left corner. */
    struct Grid {
        std::vector<float> columns;
        std::vector<float> rows;
        int columnCount{}; //!< The preset's, with those outside the canvas.
    };

    void DrawSmooth(const Renderer::Color& color, float lengthMultiplier, const std::shared_ptr<Renderer::Texture>& motionTexture);

    /** @brief Draws with GL's own lines, a row at a time (LineMode::Classic). */
    void DrawClassic(const Renderer::Color& color, float lengthMultiplier, const std::shared_ptr<Renderer::Texture>& motionTexture);

    auto GetShader() -> std::shared_ptr<Renderer::Shader>;
    auto GetClassicShader() -> std::shared_ptr<Renderer::Shader>;

    PresetState& m_presetState; //!< The global preset state.

    Renderer::UniformBlockWriter m_uniforms; //!< Writes this object's uniform blocks (UniformBlocks.hpp).
    Grid m_grid;                             //!< This frame's lines.

    Renderer::Device::IRenderDevice* m_device{&Renderer::Device::Current()}; //!< The device that owns m_originBuffer.
    std::vector<Renderer::Point> m_origins;                                  //!< Scratch: one start point per line.
    Renderer::Device::BufferHandle m_originBuffer;                           //!< m_origins, an instance attribute.
    Renderer::VertexInput m_originInput;

    Renderer::Mesh m_motionVectorMesh; //!< What DrawClassic() draws.

    std::weak_ptr<Renderer::Shader> m_shader;        //!< Calculates the trace positions on the GPU.
    std::weak_ptr<Renderer::Shader> m_classicShader; //!< The same for DrawClassic().

    //! The texture sampler.
    std::shared_ptr<Renderer::Sampler> m_sampler{std::make_shared<Renderer::Sampler>(Renderer::Device::WrapMode::ClampToEdge, Renderer::Device::FilterMode::Linear)};
};

} // namespace MilkdropPreset
} // namespace libprojectM
