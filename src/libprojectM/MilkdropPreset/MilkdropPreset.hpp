/**
 * @file MilkdropPreset.hpp
 * @brief Base class that represents a single Milkdrop preset.
 *
 * projectM -- Milkdrop-esque visualisation SDK
 * Copyright (C)2003-2007 projectM Team
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 * See 'LICENSE.txt' included within this release
 *
 */
#pragma once

#include "Border.hpp"
#include "CustomShape.hpp"
#include "CustomWaveform.hpp"
#include "DarkenCenter.hpp"
#include "FinalComposite.hpp"
#include "MeshLayers.hpp"
#include "MotionVectors.hpp"
#include "ParticleSystem.hpp"
#include "PerFrameContext.hpp"
#include "PerPixelContext.hpp"
#include "PerPixelMesh.hpp"
#include "Preset.hpp"
#include "RaymarchPass.hpp"
#include "SaturateImage.hpp"
#include "Waveform.hpp"

#include <Renderer/CopyTexture.hpp>
#include <Renderer/FeedbackFormat.hpp>
#include <Renderer/Framebuffer.hpp>
#include <Renderer/RenderGraph.hpp>

#include <memory>
#include <string>
#include <vector>

namespace libprojectM {

namespace MilkdropPreset {

class Factory;
class MilkdropPreparedPreset;

class MilkdropPreset : public ::libprojectM::Preset
{

public:
    /**
     * @brief LoadCode a MilkdropPreset by filename with input and output buffers specified.
     * @param factory The factory class that created this preset instance.
     * @param absoluteFilePath the absolute file path of a MilkdropPreset to load from the file system
     */
    MilkdropPreset(const std::string& absoluteFilePath);

    /**
     * @brief LoadCode a MilkdropPreset from an input stream with input and output buffers specified.
     * @param presetData an already initialized input stream to read the MilkdropPreset file from
     * @param presetOutputs initialized and filled with data parsed from a MilkdropPreset
     */
    MilkdropPreset(std::istream& presetData);

    /**
     * @brief Creates a MilkdropPreset from data prepared off the render thread.
     *
     * Skips reading, parsing and analysing the preset, which MilkdropPreparedPreset already did.
     * @param prepared The prepared preset. Consumed.
     */
    explicit MilkdropPreset(MilkdropPreparedPreset&& prepared);

    /**
     * @brief Initializes the preset with rendering-related data.
     * @param renderContext The initial render context.
     */
    void Initialize(const Renderer::RenderContext& renderContext) override;

    /**
     * @brief Renders the preset.
     * @param audioData The frame audio data.
     * @param renderContext The current rendering context/information.
     */
    void RenderFrame(const libprojectM::Audio::FrameAudioData& audioData,
                     const Renderer::RenderContext& renderContext) override;

    auto OutputTexture() const -> std::shared_ptr<Renderer::Texture> override;

    void DrawInitialImage(const std::shared_ptr<Renderer::Texture>& image, const Renderer::RenderContext& renderContext) override;

    auto FramebufferPass() const -> std::optional<Renderer::Device::RenderPassDesc> override;

    auto OutputRenderTarget() const -> std::optional<Renderer::Device::RenderTargetHandle> override;

    auto ShaderCompilePending() const -> bool override;

    auto ShaderCompileComplete() const -> bool override;

    void FinishShaderCompile() override;

    auto ExtensionStats() const -> PresetExtensionStats override;

    auto FeedbackStats() const -> PresetFeedbackStats override;

private:
    /**
     * @brief Picks the precision of the preset's render targets and creates the image pair with it.
     *
     * What the engine asks for (RenderContext::feedbackFormat), unless the preset is marked
     * "// feedback: 8bit". Called once, by Initialize(): a preset keeps its precision.
     */
    void InitializeFeedbackFormat();

    void PerFrameUpdate();

    void Load(const std::string& pathname);

    void Load(std::istream& stream);

    void InitializePreset(PresetFileParser& parsedFile, MilkdropPreparedPreset* prepared = nullptr);

    void CompileCodeAndRunInitExpressions();

    /**
     * @brief Compiles the per-pixel equations into the warp vertex shader, if possible.
     *
     * Fills in the perPixelGpu* fields of the preset state. On refusal the state keeps
     * an empty GLSL string and a reason, and the CPU evaluation path is used unchanged.
     */
    void LowerPerPixelCodeToGlsl();

    /**
     * @brief Decides whether the CPU per-pixel loop may use the OpenMP context pool.
     *
     * Fills in perPixelCpuParallel / perPixelCpuSerialReason, and empties the pool for a
     * program whose vertices must run in order (PerPixelGlslLowering::ClassifyEvaluationOrder()).
     * Called after m_perPixelContext compiled its code and before the pool compiles it.
     */
    void ClassifyPerPixelEvaluationOrder();

    /**
     * @brief Loads the warp and composite shader code.
     * @param prepared If not null, the prepared shaders to use instead of analysing the code again.
     */
    void LoadShaderCode(MilkdropPreparedPreset* prepared);

    auto ParseFilename(const std::string& filename) -> std::string;

    std::string m_absoluteFilePath; //!< The absolute file path of the MilkdropPreset
    std::string m_absolutePath;     //!< The absolute path of the MilkdropPreset

    Renderer::Framebuffer m_framebuffer{2};                           //!< Preset rendering framebuffer with two surfaces (last frame and current frame).
                                                                      //!< Index 0 is the current draw target; index 1 holds the previous frame image.
                                                                      //!< After each rendered frame they are swapped so the new image becomes the
                                                                      //!< previous frame source for feedback/warp effects on the next cycle.
    int m_currentFrameBuffer{0};                                      //!< Framebuffer ID of the current frame (draw target).
    int m_previousFrameBuffer{1};                                     //!< Framebuffer ID of the previous frame (read source for warp feedback).
    std::shared_ptr<Renderer::TextureAttachment> m_motionVectorUVMap; //!< The UV map of the previous frame's warp mesh, used for motion vector reverse propagation.

    PresetState m_state;                                                        //!< Preset state container.
    Renderer::FeedbackFormat m_feedbackFormat{Renderer::FeedbackFormat::RGBA8}; //!< InitializeFeedbackFormat().
    PerFrameContext m_perFrameContext;                                          //!< Preset per-frame evaluation code context.
    PerPixelContext m_perPixelContext;                                          //!< Preset per-pixel/per-vertex evaluation code context (used by thread 0).

    //! Additional per-pixel evaluation contexts for OpenMP worker threads 1..N-1.
    //! projectm-eval contexts are not re-entrant (each holds its own registered
    //! variable storage), so the parallel per-vertex loop in
    //! PerPixelMesh::CalculateMesh() needs a dedicated context per thread. All
    //! contexts (including m_perPixelContext) share the same gmegabuf/reg vars
    //! via m_state.globalMemory/m_state.globalRegisters.
    std::vector<std::unique_ptr<PerPixelContext>> m_perPixelContextPool;

    PerPixelMesh m_perPixelMesh; //!< The per-pixel/per-vertex mesh, responsible for most of the movement/warp effects in Milkdrop presets.

    MotionVectors m_motionVectors;                                                      //!< Motion vector grid.
    Waveform m_waveform;                                                                //!< Preset default waveform.
    std::array<std::unique_ptr<CustomWaveform>, CustomWaveformCount> m_customWaveforms; //!< Custom waveforms in this preset.
    std::array<std::unique_ptr<CustomShape>, CustomShapeCount> m_customShapes;          //!< Custom shapes in this preset.
    DarkenCenter m_darkenCenter;                                                        //!< Center darkening effect.
    Border m_border;                                                                    //!< Inner/outer borders.
    Renderer::RenderGraph m_frameGraph;                                                 //!< The frame's passes, declared each frame (B2).
    FeedbackBuffers m_feedbackBuffers;                                                  //!< The extra buffers of [pm_ext] feedback_count (#398 phase 5).
    SaturateImage m_saturate;                                                           //!< Keeps a float image within 0..1 after additive drawing.
    Renderer::CopyTexture m_flipTexture;                                                //!< Texture flip filter

    std::unique_ptr<RaymarchPass> m_raymarchPass;                   //!< The pass of a preset with a [pm_ext] raymarch block, else null.
    std::unique_ptr<MeshLayers> m_meshLayers;                       //!< [pm_ext] mesh_N_, null without any.
    std::vector<std::unique_ptr<ParticleSystem>> m_particleSystems; //!< [pm_ext] particles_N_.

    FinalComposite m_finalComposite; //!< Final composite shader or filters.

    bool m_isFirstFrame{true}; //!< Controls drawing the motion vectors starting with the second frame.
};

} // namespace MilkdropPreset
} // namespace libprojectM
