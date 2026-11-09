/**
 * projectM -- Milkdrop-esque visualisation SDK
 * Copyright (C)2003-2004 projectM Team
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

#include "MilkdropPreset.hpp"

#include "Factory.hpp"
#include "MilkdropPreparedPreset.hpp"
#include "MilkdropPresetExceptions.hpp"
#include "PerPixelGlslLowering.hpp"
#include "PresetFileParser.hpp"

#include <Logging.hpp>
#include <PerfTimers.hpp>
#include <Utils.hpp>

#include <algorithm>
#include <limits>

#ifdef PRJM_ENABLE_OPENMP
#include <omp.h>
#endif

namespace libprojectM {
namespace MilkdropPreset {

MilkdropPreset::MilkdropPreset(const std::string& absoluteFilePath)
    : m_absoluteFilePath(absoluteFilePath)
    , m_perFrameContext(m_state.globalMemory, &m_state.globalRegisters)
    , m_perPixelContext(m_state.globalMemory, &m_state.globalRegisters)
    , m_motionVectors(m_state)
    , m_waveform(m_state)
    , m_darkenCenter(m_state)
    , m_border(m_state)
{
    Load(absoluteFilePath);
}

MilkdropPreset::MilkdropPreset(std::istream& presetData)
    : m_perFrameContext(m_state.globalMemory, &m_state.globalRegisters)
    , m_perPixelContext(m_state.globalMemory, &m_state.globalRegisters)
    , m_motionVectors(m_state)
    , m_waveform(m_state)
    , m_darkenCenter(m_state)
    , m_border(m_state)
{
    Load(presetData);
}

MilkdropPreset::MilkdropPreset(MilkdropPreparedPreset&& prepared)
    : m_absoluteFilePath(prepared.m_absoluteFilePath)
    , m_perFrameContext(m_state.globalMemory, &m_state.globalRegisters)
    , m_perPixelContext(m_state.globalMemory, &m_state.globalRegisters)
    , m_motionVectors(m_state)
    , m_waveform(m_state)
    , m_darkenCenter(m_state)
    , m_border(m_state)
{
    if (!m_absoluteFilePath.empty())
    {
        SetFilename(ParseFilename(m_absoluteFilePath));
    }
    InitializePreset(*prepared.m_parser, &prepared);
}

void MilkdropPreset::Initialize(const Renderer::RenderContext& renderContext)
{
    assert(renderContext.textureManager);
    m_state.renderContext = renderContext;
    InitializeFeedbackFormat();
    m_state.blurTexture.Initialize(m_state.renderContext);
    m_state.LoadShaders();

    // Initialize variables and code now we have a proper render state.
    CompileCodeAndRunInitExpressions();

    // Update framebuffer and texture sizes if needed
    m_framebuffer.SetSize(renderContext.viewportSizeX, renderContext.viewportSizeY);
    m_motionVectorUVMap->SetSize(renderContext.viewportSizeX, renderContext.viewportSizeY);
    if (m_state.mainTexture.expired())
    {
        m_state.mainTexture = m_framebuffer.GetColorAttachmentTexture(1, 0);
    }

    // Black until the warp has written them. The shaders are declared with these textures.
    if (m_state.extensions.feedbackCount > 1)
    {
        m_state.feedbackTextures = m_feedbackBuffers.SampledTextures();
    }

    m_perPixelMesh.CompileWarpShader(m_state);
    m_finalComposite.CompileCompositeShader(m_state);
    if (m_raymarchPass)
    {
        // Last, so random textures and rand_preset fall as in the preset without the pass.
        m_raymarchPass->Compile(m_state);
    }
    if (m_meshLayers)
    {
        m_meshLayers->Compile(m_state, m_absoluteFilePath.substr(0, m_absoluteFilePath.find_last_of("/\\") + 1));
    }
    for (auto& particles : m_particleSystems)
    {
        particles->Compile(m_state);
    }

    if (m_state.extensions.feedbackCount > 1 && !m_perPixelMesh.HasCustomWarpShader())
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] feedback_count=" + std::to_string(m_state.extensions.feedbackCount) +
                 " without a warp shader that writes the buffers: they stay black.");
    }
}

auto MilkdropPreset::ShaderCompilePending() const -> bool
{
    return m_perPixelMesh.IsWarpShaderCompilePending() || m_finalComposite.IsCompositeShaderCompilePending() ||
           (m_raymarchPass && m_raymarchPass->IsCompilePending()) || (m_meshLayers && m_meshLayers->IsCompilePending()) ||
           std::any_of(m_particleSystems.begin(), m_particleSystems.end(), [](const auto& particles) { return particles->IsCompilePending(); });
}

auto MilkdropPreset::ShaderCompileComplete() const -> bool
{
    return m_perPixelMesh.IsWarpShaderCompileComplete() && m_finalComposite.IsCompositeShaderCompileComplete() &&
           (!m_raymarchPass || m_raymarchPass->IsCompileComplete()) && (!m_meshLayers || m_meshLayers->IsCompileComplete()) &&
           std::all_of(m_particleSystems.begin(), m_particleSystems.end(), [](const auto& particles) { return particles->IsCompileComplete(); });
}

void MilkdropPreset::FinishShaderCompile()
{
    // Any fallback compiled from here on (default composite, re-transpiled cached GLSL) is
    // compiled synchronously, as it would have been in Initialize().
    m_state.renderContext.deferShaderLink = false;
    m_perPixelMesh.FinishWarpShader(m_state);
    m_finalComposite.FinishCompositeShader(m_state);
    if (m_raymarchPass)
    {
        m_raymarchPass->FinishCompile(m_state);
    }
    if (m_meshLayers)
    {
        m_meshLayers->FinishCompile(m_state);
    }
    for (auto& particles : m_particleSystems)
    {
        particles->FinishCompile();
    }
}

void MilkdropPreset::RenderFrame(const libprojectM::Audio::FrameAudioData& audioData, const Renderer::RenderContext& renderContext)
{
    m_state.audioData = audioData;
    m_state.renderContext = renderContext;
    m_state.renderContext.feedbackFormat = m_feedbackFormat;

    // Update framebuffer and u/v texture size if needed
    if (m_framebuffer.SetSize(renderContext.viewportSizeX, renderContext.viewportSizeY))
    {
        m_motionVectorUVMap->SetSize(renderContext.viewportSizeX, renderContext.viewportSizeY);
        m_isFirstFrame = true;
    }

    m_state.mainTexture = m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0);

    // First evaluate per-frame code
    {
        PROJECTM_PERF_SCOPE(PerFrameEval);
        PerFrameUpdate();
    }

    const Renderer::Device::Rect viewport{0, 0, renderContext.viewportSizeX, renderContext.viewportSizeY};
    auto& commands = Renderer::Device::Commands();
    commands.SetViewport(viewport);

    // The frame, declared as passes (B2, docs/RENDER_DEVICE.md "Render graph"). Pass functions
    // are the lambdas below; they run in Execute(), in the order they are added.
    using Renderer::RenderGraph;
    using PassKind = RenderGraph::PassKind;
    auto& graph = m_frameGraph;
    graph.Reset();
    const auto previous = graph.Import("previous frame", m_framebuffer.Target(m_previousFrameBuffer));
    const auto current = graph.Import("current frame", m_framebuffer.Target(m_currentFrameBuffer));
    const auto flipped = graph.Import("flipped image", {});
    const auto motionUv = graph.Import("motion vector u/v", {});
    const auto blur = graph.Import("blur levels", {});
    const auto raymarch = graph.Import("raymarch image", {});

    // Extra shader passes (#229) alternate between two viewport-sized targets. The warp and the
    // composite passes never run at once, so their transients share the pool's targets.
    const RenderGraph::TargetDesc passTarget{renderContext.viewportSizeX, renderContext.viewportSizeY, Renderer::FeedbackTextureFormat(m_feedbackFormat)};
    const auto passTargets = [&](int count, const char* first, const char* second) {
        return std::array<RenderGraph::Resource, 2>{count > 0 ? graph.CreateTransient(first, passTarget) : RenderGraph::Resource{},
                                                    count > 1 ? graph.CreateTransient(second, passTarget) : RenderGraph::Resource{}};
    };
    const auto warpTargets = passTargets(m_perPixelMesh.WarpPassCount(), "warp pass target A", "warp pass target B");
    const auto compositeTargets = passTargets(m_finalComposite.CompositePassCount(), "composite pass target A", "composite pass target B");

    // The extra feedback buffers ([pm_ext] feedback_count), as many as the governor allows. Only a
    // custom warp shader writes them.
    const int feedbackCount = m_perPixelMesh.HasCustomWarpShader() ? m_state.extensions.feedbackCount : 1;
    if (m_state.extensions.feedbackCount > 1)
    {
        m_feedbackBuffers.Update(feedbackCount, std::min(feedbackCount, renderContext.maxFeedbackBuffers) - 1,
                                 renderContext.viewportSizeX, renderContext.viewportSizeY, m_feedbackFormat);
        m_state.feedbackTextures = m_feedbackBuffers.SampledTextures();
    }
    const auto feedback = graph.Import("feedback buffers", {});

    // The copy path (PROJECTM_COPY_SHADER_PATH, ?copyPath=shader) is a different declaration.
    const auto copyPath = Renderer::CopyTexture::DefaultPath();
    m_flipTexture.SetPath(copyPath);
    const bool shaderCopies = copyPath == Renderer::CopyTexture::Path::Shader;

    // Motion vector field. Drawn to the previous frame texture before warping it.
    // Only do it after drawing one frame after init or resize.
    const bool drawMotionVectors = FeedbackBuffers::HasMotionVectorOutput(feedbackCount);
    auto motionVectors = [&](RenderGraph::PassContext&) {
        if (!m_isFirstFrame && drawMotionVectors)
        {
            PROJECTM_PERF_GPU_STAGE(Warp);
            m_motionVectors.Draw(m_perFrameContext, m_motionVectorUVMap->Texture());
        }
    };
    graph.AddPass("motion vectors", {.target = previous, .reads = {motionUv}}, motionVectors);

    // The raymarch pass ([pm_ext] raymarch_layer=warp): blended into the previous frame, so the
    // warp moves it and it feeds back. It reads that frame as it was before the blend.
    const bool raymarchWarp = m_raymarchPass && m_raymarchPass->Enabled() && m_raymarchPass->Layer() == RaymarchPassDesc::Layer::Warp;
    const bool raymarchComposite = m_raymarchPass && m_raymarchPass->Enabled() && m_raymarchPass->Layer() == RaymarchPassDesc::Layer::Composite;
    auto raymarchBeforeWarp = [&](RenderGraph::PassContext&) {
        const auto main = m_state.mainTexture;
        if (m_raymarchPass->ReadsMainTexture())
        {
            PROJECTM_PERF_GPU_STAGE(Copy);
            m_flipTexture.Draw(*renderContext.shaderCache, m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0), nullptr, true, false);
            m_state.mainTexture = m_flipTexture.Texture();
        }
        PROJECTM_PERF_GPU_STAGE(Warp);
        m_raymarchPass->Render(m_state, m_perFrameContext);
        m_state.mainTexture = main;
    };
    auto blendRaymarchBeforeWarp = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_GPU_STAGE(Warp);
        m_raymarchPass->Blend(*renderContext.shaderCache, false);
    };
    if (raymarchWarp)
    {
        graph.AddPass("raymarch", {.kind = PassKind::Encoder, .reads = {previous, blur, feedback}, .writes = {flipped, raymarch}}, raymarchBeforeWarp);
        graph.AddPass("blend raymarch", {.target = previous, .viewport = viewport, .reads = {raymarch}}, blendRaymarchBeforeWarp);
    }

    // y-flip the previous frame and assign the flipped texture as "main".
    // When the preset uses only the default warp shader the fragment shader
    // can fold the flip into the sample coordinate (u_flipMainTex = 1), so
    // we skip this fullscreen CopyTexture pass entirely and hand the raw
    // (un-flipped) texture to the warp draw.  Custom HLSL warp shaders
    // expect Milkdrop UV convention (v=0 at top) via sampler_main, so the
    // pre-flip is still needed for those presets.
    auto flipMain = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_GPU_STAGE(Copy);
        m_flipTexture.Draw(*renderContext.shaderCache, m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0), nullptr, true, false);
        m_state.mainTexture = m_flipTexture.Texture();
    };
    const bool customWarp = m_perPixelMesh.HasCustomWarpShader();
    if (customWarp)
    {
        graph.AddPass(shaderCopies ? "flip main (shader)" : "flip main (blit)",
                      {.kind = PassKind::Encoder, .reads = {previous}, .writes = {flipped}}, flipMain);
    }
    else
    {
        m_state.mainTexture = m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0);
    }

    // The feedback buffers the last warp wrote, for every shader of this frame.
    auto flipFeedback = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_GPU_STAGE(Copy);
        m_feedbackBuffers.Flip(*renderContext.shaderCache, copyPath);
        m_state.feedbackTextures = m_feedbackBuffers.SampledTextures();
    };
    if (m_feedbackBuffers.Count() > 0)
    {
        graph.AddPass(shaderCopies ? "flip feedback buffers (shader)" : "flip feedback buffers (blit)",
                      {.kind = PassKind::Encoder, .writes = {feedback}}, flipFeedback);
    }

    // Add motion vector u/v texture for the warp mesh draw and clean both buffers. Before the
    // pass: its attachments are fixed while it is open.
    auto attachMotionUv = [&](RenderGraph::PassContext&) {
        if (drawMotionVectors)
        {
            m_framebuffer.SetAttachment(m_currentFrameBuffer, 1, m_motionVectorUVMap);
        }
        m_feedbackBuffers.Attach(m_framebuffer, m_currentFrameBuffer);
    };
    graph.AddPass("attach motion vector u/v", {.kind = PassKind::Encoder, .writes = {current}}, attachMotionUv);

    // We now draw to the current framebuffer.
    // Draw previous frame image warped via per-pixel mesh and warp shader
    auto warp = [&](RenderGraph::PassContext& context) {
        PROJECTM_PERF_SCOPE(PerPixelEval);
        PROJECTM_PERF_GPU_STAGE(Warp);
        // On the GPU path the bucket below covers only the draw submission, not the
        // equations, so the reader has to know which path produced the number.
        libprojectM::Perf::SetPerPixelPath(m_state.perPixelGpuGlsl.empty()
                                               ? libprojectM::Perf::PerPixelPath::Cpu
                                               : libprojectM::Perf::PerPixelPath::Gpu);
        m_state.warpPassTargets = {context.Transient(warpTargets[0]), context.Transient(warpTargets[1])};
        m_perPixelMesh.Draw(m_state, m_perFrameContext, m_perPixelContext, m_perPixelContextPool);
        m_state.warpPassTargets = {};
    };
    graph.AddPass("warp", {.target = current, .viewport = viewport, .reads = {customWarp ? flipped : previous, blur, feedback}, .writes = {warpTargets[0], warpTargets[1], motionUv}},
                  warp);

    // Remove the u/v texture from the framebuffer.
    auto detachMotionUv = [&](RenderGraph::PassContext&) {
        if (drawMotionVectors)
        {
            m_framebuffer.RemoveColorAttachment(m_currentFrameBuffer, 1);
        }
        m_feedbackBuffers.Detach(m_framebuffer, m_currentFrameBuffer);
    };
    graph.AddPass("detach motion vector u/v", {.kind = PassKind::Encoder, .writes = {current}}, detachMotionUv);

    // Update blur textures
    const auto warpedImage = m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0);
    assert(warpedImage.get());
    m_state.blurTexture.SetLevelCap(renderContext.maxBlurLevel);
    m_state.blurTexture.SetResolutionScale(renderContext.blurResolutionScale);
    m_state.blurTexture.AddPasses(graph, *warpedImage, m_perFrameContext, previous, blur);

    // The mesh layers ([pm_ext] mesh_N_): in front of the warped image and behind the waves, so they
    // leave trails like those do. Their shaders read the previous frame, like the warp shader.
    auto drawMeshes = [&](RenderGraph::PassContext&) {
        const auto main = m_state.mainTexture;
        if (!customWarp && m_meshLayers->ReadsMainTexture())
        {
            PROJECTM_PERF_GPU_STAGE(Copy);
            m_flipTexture.Draw(*renderContext.shaderCache, m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0), nullptr, true, false);
            m_state.mainTexture = m_flipTexture.Texture();
        }
        PROJECTM_PERF_SCOPE(WaveformsShapes);
        PROJECTM_PERF_GPU_STAGE(Shapes);
        m_meshLayers->Draw(m_state, m_perFrameContext, m_framebuffer.GetColorAttachmentTexture(m_currentFrameBuffer, 0));
        m_state.mainTexture = main;
    };
    if (m_meshLayers && m_meshLayers->Enabled())
    {
        graph.AddPass("mesh layers", {.kind = PassKind::Encoder, .reads = {previous, flipped, blur, feedback}, .writes = {flipped, current}}, drawMeshes);
    }

    // Draw audio-data-related stuff, on top of the warped image (the blur left it bound).
    auto shapesAndWaves = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_SCOPE(WaveformsShapes);
        PROJECTM_PERF_GPU_STAGE(Shapes);
        for (auto& shape : m_customShapes)
        {
            shape->Draw();
        }
        for (auto& wave : m_customWaveforms)
        {
            wave->Draw(m_perFrameContext);
        }
        m_waveform.Draw(m_perFrameContext);

        // Done in DrawSprites() in Milkdrop
        if (*m_perFrameContext.darken_center > 0)
        {
            m_darkenCenter.Draw();
        }
        m_border.Draw(m_perFrameContext);
    };
    graph.AddPass("shapes and waves", {.target = current, .viewport = viewport}, shapesAndWaves);

    // The particle systems ([pm_ext] particles_N_): all simulated here, drawn on top of the waves
    // (layer=feedback, so they leave trails) or over the finished image below (layer=overlay).
    auto updateParticles = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_SCOPE(WaveformsShapes);
        PROJECTM_PERF_GPU_STAGE(Shapes);
        for (auto& particles : m_particleSystems)
        {
            particles->Update(m_state, m_perFrameContext);
        }
    };
    const auto drawParticles = [&](ParticleSystemDesc::Layer layer) {
        PROJECTM_PERF_SCOPE(WaveformsShapes);
        PROJECTM_PERF_GPU_STAGE(Shapes);
        for (auto& particles : m_particleSystems)
        {
            if (particles->Layer() == layer)
            {
                particles->Draw(m_state);
            }
        }
    };
    auto feedbackParticles = [&](RenderGraph::PassContext&) { drawParticles(ParticleSystemDesc::Layer::Feedback); };
    auto overlayParticles = [&](RenderGraph::PassContext&) { drawParticles(ParticleSystemDesc::Layer::Overlay); };
    const auto hasParticles = [&](ParticleSystemDesc::Layer layer) {
        return std::any_of(m_particleSystems.begin(), m_particleSystems.end(), [layer](const auto& particles) { return particles->Enabled() && particles->Layer() == layer; });
    };
    const bool particlesInFeedback = hasParticles(ParticleSystemDesc::Layer::Feedback);
    const bool particlesInOverlay = hasParticles(ParticleSystemDesc::Layer::Overlay);
    const auto particleState = graph.Import("particle state", {});
    if (particlesInFeedback || particlesInOverlay)
    {
        graph.AddPass("update particles", {.kind = PassKind::Encoder, .writes = {particleState}}, updateParticles);
    }
    if (particlesInFeedback)
    {
        graph.AddPass("particles", {.target = current, .viewport = viewport, .reads = {particleState}}, feedbackParticles);
    }

    // Additive waves, shapes and particles stop at white on an 8-bit target; make a float one agree
    // before the composite reads it and the next frame's warp feeds it back.
    auto saturateFeedback = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_GPU_STAGE(Shapes);
        m_saturate.Draw(m_state);
    };
    auto saturateOverlay = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_GPU_STAGE(Composite);
        m_saturate.Draw(m_state);
    };
    const bool saturate = m_feedbackFormat != Renderer::FeedbackFormat::RGBA8;
    if (saturate)
    {
        graph.AddPass("saturate feedback", {.target = current, .viewport = viewport}, saturateFeedback);
    }

    // y-flip the image for final compositing again
    // The CPU bucket covers the flips and the composite together (each pass adds to it); on the
    // GPU they are separate stages, because the flips are what #176 wants to rank.
    auto flipForComposite = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_SCOPE(Composite);
        {
            PROJECTM_PERF_GPU_STAGE(Copy);
            m_flipTexture.Draw(*renderContext.shaderCache, m_framebuffer.GetColorAttachmentTexture(m_currentFrameBuffer, 0), nullptr, true, false);
        }
        m_state.mainTexture = m_flipTexture.Texture();
    };
    graph.AddPass(shaderCopies ? "flip for composite (shader)" : "flip for composite (blit)",
                  {.kind = PassKind::Encoder, .reads = {current}, .writes = {flipped}}, flipForComposite);

    // The raymarch pass ([pm_ext] raymarch_layer=composite): blended into the image the composite
    // reads, which the next frame does not see.
    auto raymarchBeforeComposite = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_SCOPE(Composite);
        PROJECTM_PERF_GPU_STAGE(Composite);
        m_raymarchPass->Render(m_state, m_perFrameContext);
        m_flipTexture.DrawOnto("blend raymarch", [&] { m_raymarchPass->Blend(*renderContext.shaderCache, true); });
    };
    if (raymarchComposite)
    {
        graph.AddPass("raymarch", {.kind = PassKind::Encoder, .reads = {flipped, blur, feedback}, .writes = {flipped, raymarch}}, raymarchBeforeComposite);
    }

    auto composite = [&](RenderGraph::PassContext& context) {
        PROJECTM_PERF_SCOPE(Composite);
        PROJECTM_PERF_GPU_STAGE(Composite);
        m_state.compositePassTargets = {context.Transient(compositeTargets[0]), context.Transient(compositeTargets[1])};
        m_finalComposite.Draw(m_state, m_perFrameContext);
        m_state.compositePassTargets = {};
    };
    graph.AddPass("composite", {.target = previous, .viewport = viewport, .reads = {flipped, blur, feedback}, .writes = {compositeTargets[0], compositeTargets[1]}},
                  composite);

    // Flip texture again in "previous" framebuffer as old-school effects are still upside down.
    auto flipBack = [&](RenderGraph::PassContext&) {
        PROJECTM_PERF_SCOPE(Composite);
        PROJECTM_PERF_GPU_STAGE(Copy);
        m_flipTexture.Draw(*renderContext.shaderCache, m_framebuffer.GetColorAttachmentTexture(m_previousFrameBuffer, 0), m_framebuffer, m_previousFrameBuffer, true, false);
    };
    if (!m_finalComposite.HasCompositeShader())
    {
        graph.AddPass(shaderCopies ? "flip composite back (shader)" : "flip composite back (blit)",
                      {.kind = PassKind::Encoder, .reads = {previous}, .writes = {previous}}, flipBack);
    }

    if (particlesInOverlay)
    {
        graph.AddPass("overlay particles", {.target = previous, .viewport = viewport, .reads = {particleState}}, overlayParticles);
        if (saturate)
        {
            graph.AddPass("saturate overlay", {.target = previous, .viewport = viewport}, saturateOverlay);
        }
    }

    if (graph.Compile())
    {
        graph.Execute(commands);
    }

    // Swap framebuffer IDs for the next frame.
    // This ping-pong swap makes the just-rendered frame available as the
    // "previous frame" texture for feedback/warp effects in the next cycle.
    std::swap(m_currentFrameBuffer, m_previousFrameBuffer);

    m_isFirstFrame = false;
}

auto MilkdropPreset::OutputTexture() const -> std::shared_ptr<Renderer::Texture>
{
    // the composited image is always stored in the "current" framebuffer after a frame is rendered.
    return m_framebuffer.GetColorAttachmentTexture(m_currentFrameBuffer, 0);
}

void MilkdropPreset::DrawInitialImage(const std::shared_ptr<Renderer::Texture>& image, const Renderer::RenderContext& renderContext)
{
    m_framebuffer.SetSize(renderContext.viewportSizeX, renderContext.viewportSizeY);

    // Render to previous framebuffer, as this is the image used to draw the next frame on.
    m_flipTexture.Draw(*renderContext.shaderCache, image, m_framebuffer, m_previousFrameBuffer);

    // A GL host finds the default framebuffer bound afterwards, as it always has.
    Renderer::Device::HandBackRenderTarget(Renderer::Device::Current(), {});
}

auto MilkdropPreset::FramebufferPass() const -> std::optional<Renderer::Device::RenderPassDesc>
{
    if (m_framebuffer.Width() > 0 && m_framebuffer.Height() > 0)
    {
        return m_framebuffer.RenderPass(m_previousFrameBuffer, "burn-in");
    }
    return std::nullopt;
}

auto MilkdropPreset::OutputRenderTarget() const -> std::optional<Renderer::Device::RenderTargetHandle>
{
    // OutputTexture() returns GetColorAttachmentTexture(m_currentFrameBuffer, 0), so the target
    // holding it is the same index's.
    return m_framebuffer.Target(m_currentFrameBuffer);
}

auto MilkdropPreset::ExtensionStats() const -> PresetExtensionStats
{
    PresetExtensionStats stats;
    stats.feedbackBuffers = m_feedbackBuffers.Count();
    stats.feedbackBytes = m_feedbackBuffers.MemoryBytes();
    if (m_raymarchPass)
    {
        stats.raymarchWidth = m_raymarchPass->Width();
        stats.raymarchHeight = m_raymarchPass->Height();
        stats.raymarchSteps = m_raymarchPass->Steps();
    }
    if (m_meshLayers)
    {
        stats.meshTriangles = m_meshLayers->Triangles();
    }
    for (const auto& particles : m_particleSystems)
    {
        stats.particles += particles->Count();
        stats.particlesOnGpu += particles->OnGpu() ? particles->Count() : 0;
    }
    return stats;
}

auto MilkdropPreset::FeedbackStats() const -> PresetFeedbackStats
{
    PresetFeedbackStats stats;
    stats.bits = m_feedbackFormat == Renderer::FeedbackFormat::RGBA16F ? 16 : 8;

    // The image pair, its flipped copy and what the extra shader passes alternate between.
    constexpr uint64_t fullSizeImages{3};
    stats.bytes = (fullSizeImages + m_frameGraph.GetStats().pooledTargets) *
                  Renderer::FeedbackImageBytes(m_feedbackFormat, m_framebuffer.Width(), m_framebuffer.Height());
    stats.bytes += m_feedbackBuffers.MemoryBytes();
    stats.bytes += m_state.blurTexture.MemoryBytes();
    if (m_raymarchPass)
    {
        stats.bytes += m_raymarchPass->MemoryBytes();
    }
    return stats;
}

void MilkdropPreset::InitializeFeedbackFormat()
{
    m_feedbackFormat = m_state.byteFeedback ? Renderer::FeedbackFormat::RGBA8 : m_state.renderContext.feedbackFormat;
    m_state.renderContext.feedbackFormat = m_feedbackFormat;

    const auto format = Renderer::FeedbackTextureFormat(m_feedbackFormat);
    m_framebuffer.CreateColorAttachment(0, 0, format); // Main image 1 (current)
    m_framebuffer.CreateColorAttachment(1, 0, format); // Main image 2 (previous)
    m_flipTexture.SetFormat(format);
}

void MilkdropPreset::PerFrameUpdate()
{
    m_perFrameContext.LoadStateVariables(m_state);
    if (m_state.renderContext.hostVariables != nullptr)
    {
        m_perFrameContext.LoadHostVariables(*m_state.renderContext.hostVariables);
    }
    m_perPixelContext.LoadStateReadOnlyVariables(m_state, m_perFrameContext);

    m_perFrameContext.ExecutePerFrameCode();

    m_perPixelContext.LoadPerFrameQVariables(m_state, m_perFrameContext);

    // Broadcast the per-frame read-only and Q variables to the additional
    // per-thread per-pixel contexts used by the parallel mesh evaluation loop.
    for (auto& perPixelContext : m_perPixelContextPool)
    {
        perPixelContext->CopyFrameStateFrom(m_perPixelContext);
    }

    // Clamp gamma and echo zoom values
    *m_perFrameContext.gamma = std::max(0.0, std::min(8.0, *m_perFrameContext.gamma));
    *m_perFrameContext.echo_zoom = std::max(0.001, std::min(1000.0, *m_perFrameContext.echo_zoom));

    // Write the (possibly preset-modified) gamma/video echo values back to the
    // preset state, as VideoEcho::Draw() and FinalComposite read these from
    // m_state rather than the per-frame eval context. Without this, presets
    // that animate "gamma", "echo_zoom", "echo_alpha" or "echo_orient" in
    // per_frame code (very common in Milkdrop2 presets) would always render
    // with the preset file's static fGammaAdj/fVideoEcho* header values.
    m_state.gammaAdj = static_cast<float>(*m_perFrameContext.gamma);
    m_state.videoEchoZoom = static_cast<float>(*m_perFrameContext.echo_zoom);
    m_state.videoEchoAlpha = static_cast<float>(*m_perFrameContext.echo_alpha);
    m_state.videoEchoOrientation = Utils::SaturatingToInt(*m_perFrameContext.echo_orient, std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
}

void MilkdropPreset::Load(const std::string& pathname)
{
    LOG_DEBUG("[MilkdropPreset] Loading preset from file \"" + pathname + "\".");

    SetFilename(ParseFilename(pathname));

    PresetFileParser parser;

    if (!parser.Read(pathname))
    {
        const std::string error = "[MilkdropPreset] Could not parse preset file \"" + pathname + "\".";
        LOG_ERROR(error);
        throw MilkdropPresetLoadException(error);
    }

    InitializePreset(parser);
}

void MilkdropPreset::Load(std::istream& stream)
{
    LOG_DEBUG("[MilkdropPreset] Loading preset from stream.");

    PresetFileParser parser;

    if (!parser.Read(stream))
    {
        const std::string error = "[MilkdropPreset] Could not parse preset data.";
        LOG_ERROR(error);
        throw MilkdropPresetLoadException(error);
    }

    InitializePreset(parser);
}

void MilkdropPreset::InitializePreset(PresetFileParser& parsedFile, MilkdropPreparedPreset* prepared)
{
    // Create the offscreen rendering surfaces.
    // MilkdropPreset uses a ping-pong framebuffer pair:
    //   - m_framebuffer[0] = current frame render target
    //   - m_framebuffer[1] = previous frame (used for feedback/warp effects)
    // After each frame they are swapped with std::swap().
    // InitializeFeedbackFormat() creates them, once the engine's precision is known.
    m_motionVectorUVMap = std::make_shared<Renderer::TextureAttachment>(Renderer::Device::TextureFormat::RG16F, 0, 0);

    // Load global init variables into the state
    m_state.Initialize(parsedFile);

    // Register code context variables
    m_perFrameContext.RegisterBuiltinVariables();
    m_perPixelContext.RegisterBuiltinVariables();

    // Create one additional per-pixel evaluation context per extra OpenMP
    // worker thread (threads 1..N-1). projectm-eval contexts are not
    // re-entrant, so PerPixelMesh::CalculateMesh() needs a dedicated context
    // per thread to evaluate per-pixel code in parallel. All contexts share
    // the gmegabuf/reg vars via m_state.globalMemory/m_state.globalRegisters.
    // ClassifyPerPixelEvaluationOrder() drops the pool again for a program
    // whose vertices can see each other (memory, regs, rand(), carried vars).
    m_perPixelContextPool.clear();
#ifdef PRJM_ENABLE_OPENMP
    const int threadCount = std::max(1, omp_get_max_threads());
    m_perPixelContextPool.reserve(threadCount - 1);
    for (int i = 1; i < threadCount; i++)
    {
        // Unseeded: see PerPixelContext(). The engine's random stream must not advance by
        // the thread count.
        auto perPixelContext = std::make_unique<PerPixelContext>(m_state.globalMemory, &m_state.globalRegisters, false);
        perPixelContext->RegisterBuiltinVariables();
        m_perPixelContextPool.push_back(std::move(perPixelContext));
    }
#endif

    // Custom waveforms:
    for (int i = 0; i < CustomWaveformCount; i++)
    {
        auto wave = std::make_unique<CustomWaveform>(m_state);
        wave->Initialize(parsedFile, i);
        m_customWaveforms[i] = std::move(wave);
    }

    // Custom shapes:
    for (int i = 0; i < CustomShapeCount; i++)
    {
        auto shape = std::make_unique<CustomShape>(m_state);
        shape->Initialize(parsedFile, i);
        m_customShapes[i] = std::move(shape);
    }

    // Preload shaders
    LoadShaderCode(prepared);
}

void MilkdropPreset::LowerPerPixelCodeToGlsl()
{
    m_state.perPixelGpuGlsl.clear();
    m_state.perPixelGpuReason.clear();
    m_state.perPixelGpuUniforms = 0;
    m_state.perPixelGpuQVectors = 0;
    m_state.perPixelGpuCpuSlice.reset();

    if (m_state.perPixelCode.empty())
    {
        // No equations at all: CalculateMesh() already broadcasts the per-frame values
        // without running the evaluator, so there is nothing for the GPU path to win.
        m_state.perPixelGpuReason = "preset has no per-pixel code";
        return;
    }

    if (PerPixelGlslLowering::ForcedToCpu())
    {
        m_state.perPixelGpuReason = "forced to the CPU path (PROJECTM_PER_PIXEL_EVAL=cpu / perPixelEval=cpu)";
        return;
    }

#ifdef PROJECTM_WEBGPU
    if (Renderer::Device::Current().ShadingLanguage().language == Renderer::Device::ShaderLanguage::Wgsl)
    {
        m_state.perPixelGpuReason = "the WebGPU device evaluates per-pixel code on the CPU";
        return;
    }
#endif

    if (m_perPixelContext.perPixelCodeHandle == nullptr)
    {
        m_state.perPixelGpuReason = "per-pixel code does not compile and is skipped";
        return;
    }

    const auto lowering = PerPixelGlslLowering::Lower(m_perPixelContext.perPixelCodeHandle);
    if (!lowering.lowered)
    {
        m_state.perPixelGpuReason = lowering.reason;
        LOG_DEBUG("[MilkdropPreset] Per-pixel code stays on the CPU: " + lowering.reason);
        return;
    }

    m_state.perPixelGpuGlsl = lowering.glsl;
    m_state.perPixelGpuUniforms = lowering.uniforms;
    m_state.perPixelGpuQVectors = lowering.qVectors;
    // The slice runs on m_perPixelContext, whose program it was lowered from.
    m_state.perPixelGpuCpuSlice = lowering.cpuSlice;
    // NOLINTNEXTLINE(bugprone-branch-clone): LOG_DEBUG compiles to nothing in release builds, which leaves both branches empty.
    if (lowering.cpuSlice)
    {
        LOG_DEBUG("[MilkdropPreset] Per-pixel code compiled to GLSL, running on the GPU; " + lowering.cpuSliceReason);
    }
    else
    {
        LOG_DEBUG("[MilkdropPreset] Per-pixel code compiled to GLSL, running on the GPU.");
    }
}

void MilkdropPreset::ClassifyPerPixelEvaluationOrder()
{
    // The CPU loop runs one vertex per thread context. That is only the same as running the
    // vertices in order when none of them can see another (ABI v2 #352 C): a frame must not
    // depend on how many threads the host gave OpenMP.
    const auto order = PerPixelGlslLowering::ClassifyEvaluationOrder(m_perPixelContext.perPixelCodeHandle);
    m_state.perPixelCpuParallel = order.parallel;
    m_state.perPixelCpuSerialReason = order.reason;
    if (!order.parallel)
    {
        // CalculateMesh() never runs more threads than there are contexts.
        m_perPixelContextPool.clear();
        LOG_DEBUG("[MilkdropPreset] Per-pixel code runs on one thread, in vertex order: " + order.reason);
    }
}

void MilkdropPreset::CompileCodeAndRunInitExpressions()
{
    // Per-frame init and code
    m_perFrameContext.LoadStateVariables(m_state);
    m_perFrameContext.EvaluateInitCode(m_state);
    m_perFrameContext.CompilePerFrameCode(m_state.perFrameCode);

    // Per-vertex code
    m_perPixelContext.CompilePerPixelCode(m_state.perPixelCode);
    if (m_perPixelContext.perPixelCodeHandle == nullptr)
    {
        m_perPixelContextPool.clear(); // Nothing to run, so no thread needs a context (or repeats the warning).
    }
    ClassifyPerPixelEvaluationOrder();
    for (auto& perPixelContext : m_perPixelContextPool)
    {
        perPixelContext->CompilePerPixelCode(m_state.perPixelCode);
    }

    LowerPerPixelCodeToGlsl();

    for (int i = 0; i < CustomWaveformCount; i++)
    {
        auto& wave = m_customWaveforms[i];
        wave->CompileCodeAndRunInitExpressions(m_perFrameContext);
    }

    for (int i = 0; i < CustomShapeCount; i++)
    {
        auto& shape = m_customShapes[i];
        shape->CompileCodeAndRunInitExpressions();
    }
}

void MilkdropPreset::LoadShaderCode(MilkdropPreparedPreset* prepared)
{
    if (prepared != nullptr)
    {
        m_perPixelMesh.LoadWarpShader(std::move(prepared->m_warpShader));
        m_finalComposite.LoadCompositeShader(m_state, std::move(prepared->m_compositeShader));
    }
    else
    {
        m_perPixelMesh.LoadWarpShader(m_state);
        m_finalComposite.LoadCompositeShader(m_state);
    }

    // Extra shader passes (#229) are not prepared off the render thread: only presets that
    // declare them have any, and they are analysed here and transpiled at compile time.
    m_perPixelMesh.LoadWarpPasses(m_state);
    m_finalComposite.LoadCompositePasses(m_state);

    // The [pm_ext] raymarch pass, likewise, and after the others: its shader takes from the
    // engine's random stream too.
    if (m_state.extensions.raymarch)
    {
        m_raymarchPass = std::make_unique<RaymarchPass>();
        m_raymarchPass->Load(*m_state.extensions.raymarch, m_state.ShaderOptions());
    }

    if (!m_state.extensions.meshes.empty())
    {
        m_meshLayers = std::make_unique<MeshLayers>();
        m_meshLayers->Load(m_state);
    }

    m_particleSystems.clear();
    for (const auto& desc : m_state.extensions.particles)
    {
        m_particleSystems.push_back(std::make_unique<ParticleSystem>(m_state, desc));
    }
}

auto MilkdropPreset::ParseFilename(const std::string& filename) -> std::string
{
    const std::size_t start = filename.find_last_of('/');

    if (start == std::string::npos || start >= (filename.length() - 1))
    {
        return "";
    }

    return filename.substr(start + 1, filename.length());
}


} // namespace MilkdropPreset
} // namespace libprojectM
