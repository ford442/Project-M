#pragma once

#include "WaveformMode.hpp"

#include "Waveforms/WaveformMath.hpp"

#include <Renderer/LineRenderer.hpp>
#include <Renderer/Mesh.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <memory>

namespace libprojectM {
namespace MilkdropPreset {

class PresetState;
class PerFrameContext;

class Waveform
{
public:
    explicit Waveform(PresetState& presetState);

    void Draw(const PerFrameContext& presetPerFrameContext);

private:
    /** @brief Draws with GL's own lines and points, thick ones in four offset passes (LineMode::Classic). */
    void DrawClassic(Waveforms::WaveformMath::VertexList& vertices);

    /** @brief Sets m_color. */
    void MaximizeColors(const PerFrameContext& presetPerFrameContext);
    void ModulateOpacityByVolume(const PerFrameContext& presetPerFrameContext);

    PresetState& m_presetState; //!< The preset state.

    Renderer::LineRenderer m_lines;
    Renderer::UniformBlockWriter m_uniforms; //!< Writes the uniform blocks of DrawClassic() (UniformBlocks.hpp).
    Renderer::Mesh m_waveMesh;               //!< What DrawClassic() draws.

    WaveformMode m_mode{WaveformMode::Circle}; //!< Line drawing mode.

    std::unique_ptr<Waveforms::WaveformMath> m_waveformMath; //!< The waveform vertex math implementation.

    float m_tempAlpha{0.0f}; //!< Calculated alpha value.
    Renderer::Color m_color; //!< The color of the whole wave.
};

} // namespace MilkdropPreset
} // namespace libprojectM
