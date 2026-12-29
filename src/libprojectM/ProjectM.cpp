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

#include "ProjectM.hpp"

#include "EngineContext.hpp"
#include "Logging.hpp"
#include "PerfTimers.hpp"
#include "Preset.hpp"
#include "PresetFactoryManager.hpp"
#include "PresetPrepareJob.hpp"
#include "PresetSwitchScheduler.hpp"
#include "TimeKeeper.hpp"
#include "Utils.hpp"

#include <MilkdropPreset/AudioTextures.hpp>
#include <MilkdropPreset/HostVariables.hpp>

#include <Audio/PCM.hpp>

#include <Renderer/CopyTexture.hpp>
#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/FlashLimiter.hpp>
#include <Renderer/FrameReadback.hpp>
#include <Renderer/PresetTransition.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/ShaderCache.hpp>
#include <Renderer/RenderGraph.hpp>
#include <Renderer/UniformRingBuffer.hpp>
#include <Renderer/ShaderTranspileCache.hpp>
#include <Renderer/TextureManager.hpp>
#include <Renderer/TransitionShaderManager.hpp>

#include <UserSprites/SpriteManager.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

namespace libprojectM {

namespace {

/**
 * What SetFeedbackPrecision(0) means. 8 bits until a benchmark on real GPUs shows the float
 * format fits the frame budget (#427, #429); ENABLE_HDR_RENDERING builds start with 16.
 */
#ifdef PROJECTM_HDR_RENDERING
constexpr int32_t DefaultFeedbackPrecision{16};
#else
constexpr int32_t DefaultFeedbackPrecision{8};
#endif

} // namespace

ProjectM::ProjectM()
    : ProjectM(std::nullopt)
{
}

ProjectM::ProjectM(std::optional<uint32_t> seed)
    : m_switchScheduler(std::make_unique<PresetSwitchScheduler>())
    , m_engineContext(std::make_shared<EngineContext>())
    , m_presetFactoryManager(std::make_shared<PresetFactoryManager>())
{
    if (seed)
    {
        m_engineContext->SetSeed(seed);
    }
    const ScopedEngineContext engineScope(*m_engineContext);
    Initialize();
}

ProjectM::ProjectM(std::optional<uint32_t> seed, std::unique_ptr<Renderer::Device::IRenderDevice> device)
    : m_switchScheduler(std::make_unique<PresetSwitchScheduler>())
    , m_engineContext(std::make_shared<EngineContext>(std::move(device)))
    , m_presetFactoryManager(std::make_shared<PresetFactoryManager>())
{
    if (seed)
    {
        m_engineContext->SetSeed(seed);
    }
    const ScopedEngineContext engineScope(*m_engineContext);
    Initialize();
}

ProjectM::~ProjectM()
{
    // Can't use "=default" in the header due to unique_ptr requiring the actual type declarations.
    // The context may outlive the engine (prepared presets hold it); the ring does not.
    m_engineContext->SetUniformRing(nullptr);
    if (m_frameReadback)
    {
        // Its buffers and fences belong to this engine's device.
        const ScopedEngineContext engineScope(*m_engineContext);
        m_frameReadback.reset();
    }
}

void ProjectM::PresetSwitchRequestedEvent(bool) const
{
}

void ProjectM::PresetSwitchFailedEvent(const std::string&, const std::string&) const
{
}

void ProjectM::LoadPresetFile(const std::string& presetFilename, bool smoothTransition)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    // Prepared and initialized on this thread, so the default (non-transpiling) context: the
    // shaders are transpiled in Preset::Initialize() exactly as before the load was split.
    auto job = PresetPrepareJob::FromFile(m_presetFactoryManager, {}, presetFilename);
    FinishPresetLoad(*job, smoothTransition, false);
}

void ProjectM::LoadPresetData(std::istream& presetData, bool smoothTransition)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    std::string data{std::istreambuf_iterator<char>(presetData), std::istreambuf_iterator<char>()};
    auto job = PresetPrepareJob::FromData(m_presetFactoryManager, {}, std::move(data));
    FinishPresetLoad(*job, smoothTransition, false);
}

auto ProjectM::BeginPreparePresetFile(const std::string& presetFilename) -> std::unique_ptr<PresetPrepareJob>
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return PresetPrepareJob::FromFile(m_presetFactoryManager, CapturePresetPrepareContext(), presetFilename);
}

auto ProjectM::BeginPreparePresetFile(const std::string& presetFilename, std::string fileContents) -> std::unique_ptr<PresetPrepareJob>
{
    const ScopedEngineContext engineScope(*m_engineContext);
    auto context = CapturePresetPrepareContext();
    context.fileContents = std::move(fileContents);
    return PresetPrepareJob::FromFile(m_presetFactoryManager, std::move(context), presetFilename);
}

auto ProjectM::BeginPreparePresetData(std::string presetData) -> std::unique_ptr<PresetPrepareJob>
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return PresetPrepareJob::FromData(m_presetFactoryManager, CapturePresetPrepareContext(), std::move(presetData));
}

void ProjectM::LoadPreparedPreset(std::unique_ptr<PresetPrepareJob> job, bool smoothTransition)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    if (!job)
    {
        return;
    }
    // The caller is loading asynchronously already, so it can also wait for the links.
    FinishPresetLoad(*job, smoothTransition, true);
}

auto ProjectM::PollPendingPreset() -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    if (!m_pendingPreset)
    {
        return false;
    }
    if (m_pendingPreset->holdForDownbeat || !m_pendingPreset->preset->ShaderCompileComplete())
    {
        return true;
    }

    auto pending = std::move(m_pendingPreset);
    try
    {
        pending->preset->FinishShaderCompile();
        SwitchToPreset(std::move(pending->preset), pending->hardCut);
    }
    catch (const std::exception& ex)
    {
        LOG_ERROR(ex.what());
        PresetSwitchFailedEvent(pending->filename, ex.what());
    }
    return false;
}

void ProjectM::SetParallelShaderCompile(bool enabled)
{
    m_parallelShaderCompileEnabled = enabled;
}

auto ProjectM::ParallelShaderCompile() const -> bool
{
    return m_parallelShaderCompileEnabled && m_parallelShaderCompileSupported;
}

auto ProjectM::CapturePresetPrepareContext() -> PresetPrepareContext
{
    PresetPrepareContext context;
    context.transpileShaders = true;
#ifdef PROJECTM_WEBGPU
    context.wgsl = Renderer::Device::Current().ShadingLanguage().language == Renderer::Device::ShaderLanguage::Wgsl;
#endif
    context.engineContext = m_engineContext;
    context.textureFiles = m_textureManager->ScannedTextureFileNames();
    context.volumeTextureNames = m_textureManager->VolumeTextureNames();

    // The render thread compiles cached GLSL instead of transpiling (MilkdropShader::TranspileHLSLShader()),
    // so preparing would be wasted work for any shader type the cache already holds. The lookup hooks
    // belong to the render thread, which is why this is asked here and not by the preparation. The
    // key and the GLSL are kept, not just the answer: the host may end its cache load before this
    // load is activated, and the activation must still compile the cached GLSL then.
    context.transpileCacheKey = Renderer::GetTranspiledGlslCacheKey();
#ifdef PROJECTM_WEBGPU
    if (context.wgsl)
    {
        context.transpileCacheKey->clear();
    }
#endif
    if (!context.transpileCacheKey->empty())
    {
        for (size_t shaderType = 0; shaderType < context.cachedGlsl.size(); shaderType++)
        {
            context.cachedGlsl.at(shaderType) = Renderer::LookupTranspiledGlsl(*context.transpileCacheKey, static_cast<int>(shaderType));
        }
    }

    return context;
}

void ProjectM::FinishPresetLoad(PresetPrepareJob& job, bool smoothTransition, bool deferShaderLink)
{
    try
    {
        m_textureManager->PurgeTextures();
        job.Run();
        if (job.Failed())
        {
            LOG_ERROR(job.Error());
            PresetSwitchFailedEvent(job.Filename(), job.Error());
            return;
        }

        auto prepared = job.TakePreparedPreset();
        StartPresetTransition(prepared ? prepared->Instantiate() : nullptr, !smoothTransition,
                              deferShaderLink, job.Filename());
    }
    catch (const std::exception& ex)
    {
        LOG_ERROR(ex.what());
        PresetSwitchFailedEvent(job.Filename(), ex.what());
    }
}

void ProjectM::SetTexturePaths(std::vector<std::string> texturePaths)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    m_textureSearchPaths = std::move(texturePaths);
    ReplaceTextureManager();
}

void ProjectM::ResetTextures()
{
    const ScopedEngineContext engineScope(*m_engineContext);
    ReplaceTextureManager();
}

void ProjectM::ReplaceTextureManager()
{
    auto replacement = std::make_unique<Renderer::TextureManager>(m_textureSearchPaths);
    if (m_textureManager)
    {
        // The host registered these and feeds them; new search paths don't end them.
        replacement->AdoptLiveTextures(m_textureManager->LiveTextures());
    }
    if (m_textureLoadCallback)
    {
        replacement->SetTextureLoadCallback(m_textureLoadCallback);
    }
    m_textureManager = std::move(replacement);
}

void ProjectM::SetTextureLoadCallback(Renderer::TextureLoadCallback callback)
{
    m_textureLoadCallback = std::move(callback);
    if (m_textureManager)
    {
        m_textureManager->SetTextureLoadCallback(m_textureLoadCallback);
    }
}

auto ProjectM::ReloadTexture(const std::string& name) -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return m_textureManager && m_textureManager->ReloadTexture(name);
}

auto ProjectM::RegisterLiveTexture(const std::string& name, int width, int height) -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return m_textureManager && m_textureManager->RegisterLiveTexture(name, width, height);
}

auto ProjectM::UpdateLiveTexture(const std::string& name, const void* rgba, size_t bytes) -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return m_textureManager && m_textureManager->UpdateLiveTexture(name, rgba, bytes);
}

auto ProjectM::UnregisterLiveTexture(const std::string& name) -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return m_textureManager && m_textureManager->UnregisterLiveTexture(name);
}

auto ProjectM::SetHostVariable(const std::string& name, double value) -> bool
{
    std::string const lowerCaseName = Utils::ToLower(name);
    if (!std::isfinite(value) || !MilkdropPreset::IsHostWritableVariable(lowerCaseName))
    {
        return false;
    }
    m_hostVariables[lowerCaseName] = value;
    return true;
}

auto ProjectM::ClearHostVariable(const std::string& name) -> bool
{
    if (name.empty())
    {
        bool const hadAny = !m_hostVariables.empty();
        m_hostVariables.clear();
        return hadAny;
    }
    return m_hostVariables.erase(Utils::ToLower(name)) > 0;
}

void ProjectM::RenderFrame(uint32_t targetFramebufferObject /*= 0*/)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    const Renderer::Device::ScopedPipelineReset pipelineReset;
    Perf::FrameGuard perfFrameGuard;

    // Switch to a preset whose shader programs have finished linking since the last frame.
    {
        // A preset held only for the downbeat is not waiting on the driver.
        const bool pending = PollPendingPreset();
        Perf::SetShaderLinkPending(pending && !(PresetHeldForDownbeat() && m_pendingPreset->preset->ShaderCompileComplete()));
    }

    // Don't render if window area is zero.
    if (m_windowWidth == 0 || m_windowHeight == 0)
    {
        return;
    }

    m_uniformRing->BeginFrame();

    // Update FPS and other timer values.
    m_timeKeeper->UpdateTimers();

    // Update the smoothed measured FPS from the actual frame time, so presets
    // relying on the "fps" variable for time-step compensation animate at the
    // correct speed regardless of the achieved frame rate. An exponential
    // moving average smooths out single-frame jitter (e.g. GC pauses).
    {
        const double secondsSinceLastFrame = m_timeKeeper->SecondsSinceLastFrame();
        if (secondsSinceLastFrame > 0.0)
        {
            constexpr double minFps{1.0};
            constexpr double maxFps{1000.0};
            constexpr double smoothing{0.1};

            double instantFps = 1.0 / secondsSinceLastFrame;
            instantFps = std::max(minFps, std::min(maxFps, instantFps));

            m_measuredFps += smoothing * (instantFps - m_measuredFps);
        }
    }

    // Update and retrieve audio data
    libprojectM::Audio::FrameAudioData audioData;
    {
        PROJECTM_PERF_SCOPE(AudioAnalysis);
        m_audioStorage.UpdateFrameAudioData(m_timeKeeper->SecondsSinceLastFrame(), m_frameCount);
    }
    {
        PROJECTM_PERF_SCOPE(RhythmAnalysis);
        m_audioStorage.UpdateRhythmAnalysis(m_timeKeeper->SecondsSinceLastFrame());
    }
    audioData = m_audioStorage.GetFrameAudioData();
    {
        // Only the audio textures a loaded preset shader samples (#398): none, for every preset
        // without [pm_ext] audio_tex=1.
        PROJECTM_PERF_SCOPE(AudioAnalysis);
        m_audioTextures->Update(audioData, m_timeKeeper->SecondsSinceLastFrame());
    }
    m_rhythmInfo = audioData.rhythm;
    m_bandLoudness = {audioData.bass, audioData.bassAtt, audioData.mid, audioData.midAtt, audioData.treb, audioData.trebAtt};

    const double presetSeconds = m_timeKeeper->GetRunningTime() - m_timeKeeper->PresetTimeA();
    m_switchScheduler->Observe(m_rhythmInfo, presetSeconds);

    // A preset requested ahead of this downbeat switches now, before this frame renders and
    // before the scheduler is asked again (it would see the bars of the old preset).
    ReleaseHeldPreset();
    const bool switchHeld = PresetHeldForDownbeat();

    // Check if the preset isn't locked, and we've not already notified the user
    if (!m_presetChangeNotified && !switchHeld)
    {
        // If preset is done (on the timer, or on the bar/section the policy waits for)
        // and we're not already switching
        if (!m_timeKeeper->IsSmoothing() &&
            m_switchScheduler->SwitchDue(m_rhythmInfo, presetSeconds, m_timeKeeper->PresetDuration(),
                                        m_timeKeeper->PresetProgressA() >= 1.0))
        {
            m_presetChangeNotified = true;
            m_switchHoldArmed = false;
            PresetSwitchRequestedEvent(false);
        }
        else if (!m_timeKeeper->IsSmoothing() && RequestSwitchAhead(presetSeconds))
        {
            // Requested for the coming downbeat.
        }
        else if (m_switchScheduler->HardCutDue(m_hardCutEnabled &&
                                                  m_frameCount > 50 &&
                                                  (audioData.vol - m_previousFrameVolume > m_hardCutSensitivity) &&
                                                  m_timeKeeper->CanHardCut(),
                                              m_rhythmInfo))
        {
            m_presetChangeNotified = true;
            m_switchHoldArmed = false;
            PresetSwitchRequestedEvent(true);
        }
    }

    // If no preset is active, load the idle preset.
    if (!m_activePreset)
    {
        LoadIdlePreset();
        if (!m_activePreset)
        {
            return;
        }

        m_activePreset->Initialize(GetRenderContext());
    }

    if (m_timeKeeper->IsSmoothing() && m_transitioningPreset != nullptr)
    {
        // ToDo: check if new preset is loaded.

        if (m_timeKeeper->SmoothRatio() >= 1.0)
        {
            m_timeKeeper->EndSmoothing();
        }
    }

    auto renderContext = GetRenderContext();

    if (m_transition != nullptr && m_transitioningPreset != nullptr)
    {
        if (m_transition->IsDone(m_timeKeeper->GetFrameTime()))
        {
            m_activePreset = std::move(m_transitioningPreset);
            m_transitioningPreset.reset();
            m_transition.reset();
        }
    }

    // The frame as a graph (B2): the presets' own frames (each a graph of its passes), the
    // present step and the user sprites. The present step runs its own render passes.
    using Renderer::RenderGraph;
    using PassKind = RenderGraph::PassKind;
    auto& graph = *m_frameGraph;
    graph.Reset();
    const auto output = graph.Import("output", {static_cast<uint32_t>(targetFramebufferObject)});
    const auto transitioningImage = graph.Import("transitioning preset image", {});
    const auto activeImage = graph.Import("active preset image", {});

    auto transitioningFrame = [&](RenderGraph::PassContext&) {
        m_transitioningPreset->RenderFrame(audioData, renderContext);
    };
    const bool transitioning = m_transition != nullptr && m_transitioningPreset != nullptr;
    if (transitioning)
    {
        graph.AddPass("transitioning preset frame", {.kind = PassKind::Encoder, .writes = {transitioningImage}}, transitioningFrame);
    }

    // ToDo: Call the to-be-implemented render method in Renderer
    auto activeFrame = [&](RenderGraph::PassContext&) {
        m_activePreset->RenderFrame(audioData, renderContext);
    };
    graph.AddPass("active preset frame", {.kind = PassKind::Encoder, .writes = {activeImage}}, activeFrame);

    auto present = [&](RenderGraph::PassContext&) {
        // Everything from here to the sprites puts the preset's output into the target
        // framebuffer: a blit, a transparency copy, or a transition blend.
        std::optional<Perf::GpuStageScope> presentStage;
        presentStage.emplace(Perf::GpuStage::Present);

        // With the flash limiter on, the output goes into the limiter's frame texture
        // instead, and the limiter puts the (possibly limited) frame into the target below.
        const bool limitFlashes = m_flashLimiter->BeginFrame(renderContext.viewportSizeX, renderContext.viewportSizeY);
        const Renderer::Device::RenderTargetHandle targetFramebuffer{static_cast<uint32_t>(targetFramebufferObject)};
        auto& commands = Renderer::Device::Commands();
        // The pass that draws the output, when it is drawn rather than blitted.
        Renderer::Device::RenderPassDesc presentPass;
        if (limitFlashes)
        {
            presentPass = m_flashLimiter->FramePass();
        }
        else
        {
            presentPass.target = targetFramebuffer;
            presentPass.viewport = Renderer::Device::Rect{0, 0, renderContext.viewportSizeX, renderContext.viewportSizeY};
            presentPass.label = "present";
            // The blit path has no pass: the viewport it leaves is the frame's, as with a pass.
            // (The GL backend sets the default framebuffer's draw buffer to GL_BACK on GLES for
            // every pass and blit into it.)
            commands.SetViewport(*presentPass.viewport);
        }

        if (m_transition != nullptr && m_transitioningPreset != nullptr)
        {
            m_transition->SetTransparencyMode(m_transparencyMode);
            m_transition->SetTransparencyThreshold(m_transparencyThreshold);
            commands.BeginRenderPass(presentPass);
            m_transition->Draw(*m_activePreset, *m_transitioningPreset, renderContext, audioData, m_timeKeeper->GetFrameTime());
            commands.EndRenderPass();
        }
        else if (!m_transparencyMode)
        {
            // Fast hardware blit from the preset's output target instead of drawing a
            // fullscreen shader quad. This path is taken in the common (non-transparency)
            // case and avoids shader program binding and vertex processing overhead entirely.
            const Renderer::Device::Rect frame{0, 0, renderContext.viewportSizeX, renderContext.viewportSizeY};
            if (const auto outputTarget = m_activePreset->OutputRenderTarget())
            {
                commands.Blit(*outputTarget, Renderer::Device::AttachmentPoint::Color0, frame, presentPass.target, frame, Renderer::Device::FilterMode::Nearest);
            }
            else
            {
                commands.BeginRenderPass(presentPass);
                m_textureCopier->Draw(*renderContext.shaderCache, m_activePreset->OutputTexture(), false, false, false, m_transparencyThreshold);
                commands.EndRenderPass();
            }
        }
        else
        {
            // Transparency mode requires a shader pass to convert near-black pixels
            // to fully transparent alpha — a blit cannot do this.
            commands.BeginRenderPass(presentPass);
            m_textureCopier->Draw(*renderContext.shaderCache,
                                  m_activePreset->OutputTexture(),
                                  false,
                                  false,
                                  true,
                                  m_transparencyThreshold);
            commands.EndRenderPass();
        }

        if (limitFlashes)
        {
            m_flashLimiter->EndFrame(targetFramebuffer, m_timeKeeper->SecondsSinceLastFrame(), m_transparencyMode);
        }

        presentStage.reset();
    };
    graph.AddPass(transitioning ? "present (transition)" : m_transparencyMode ? "present (transparency)" : "present",
                  {.kind = PassKind::Encoder, .reads = {activeImage, transitioning ? transitioningImage : RenderGraph::Resource{}}, .writes = {output}},
                  present);

    auto userSprites = [&](RenderGraph::PassContext&) {
        // Draw user sprites
        m_spriteManager->Draw(audioData, renderContext, targetFramebufferObject, {m_activePreset, m_transitioningPreset});
    };
    graph.AddPass("user sprites", {.kind = PassKind::Encoder, .writes = {output, activeImage}}, userSprites);

    if (graph.Compile())
    {
        graph.Execute(Renderer::Device::Commands());
    }

    m_frameCount++;
    m_previousFrameVolume = audioData.vol;
}

void ProjectM::Initialize()
{
    // Check OpenGL first before allocating any additional memory.
    CheckGLSLVersion();

    m_parallelShaderCompileSupported = Renderer::Shader::ParallelCompileSupported();

    m_timeKeeper = std::make_unique<TimeKeeper>(m_presetDuration,
                                                m_softCutDuration,
                                                m_hardCutDuration,
                                                m_easterEgg);

    m_textureManager = std::make_unique<Renderer::TextureManager>(m_textureSearchPaths);
    m_audioTextures = std::make_unique<MilkdropPreset::AudioTextures>();
    m_shaderCache = std::make_unique<Renderer::ShaderCache>();
    m_uniformRing = std::make_unique<Renderer::UniformRingBuffer>(*m_engineContext->RenderDevice());
    m_engineContext->SetUniformRing(m_uniformRing.get());
    m_frameGraph = std::make_unique<Renderer::RenderGraph>();

    m_transitionShaderManager = std::make_unique<Renderer::TransitionShaderManager>();

    m_textureCopier = std::make_unique<Renderer::CopyTexture>();
    m_flashLimiter = std::make_unique<Renderer::FlashLimiter>();

    m_spriteManager = std::make_unique<UserSprites::SpriteManager>();

    m_presetFactoryManager->initialize();

    LoadIdlePreset();

    m_timeKeeper->StartPreset();
}

void ProjectM::CheckGLSLVersion()
{
    const auto glslVersion = Renderer::Device::Current().ShadingLanguage();
#ifdef PROJECTM_WEBGPU
    if (glslVersion.language == Renderer::Device::ShaderLanguage::Wgsl)
    {
        return;
    }
#endif

    if (glslVersion.major == 0)
    {
        std::string error = "Could not retrieve OpenGL shader language version. Is OpenGL available and the context initialized?";
        LOG_FATAL(error);
        throw std::runtime_error(error);
    }
#ifdef USE_GLES
    if (glslVersion.major < 3)
    {
        std::string error = "OpenGL ES shading language version 3.00 or higher is required, but the current context only provides version " + std::to_string(glslVersion.major) + "." + std::to_string(glslVersion.minor) + ".";
        LOG_FATAL(error);
        throw std::runtime_error(error);
    }
#else
    if (glslVersion.major < 3 || (glslVersion.major == 3 && glslVersion.minor < 30))
    {
        std::string error = "OpenGL shading language version 3.30 or higher is required, but the current context only provides version " + std::to_string(glslVersion.major) + "." + std::to_string(glslVersion.minor) + ".";
        LOG_FATAL(error);
        throw std::runtime_error(error);
    }
#endif
}

void ProjectM::LoadIdlePreset()
{
    LoadPresetFile("idle://Geiss & Sperl - Feedback (projectM idle HDR mix).milk", false);
    assert(m_activePreset);
}

void ProjectM::SetWindowSize(uint32_t width, uint32_t height)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    /** Stash the new dimensions */
    m_windowWidth = width;
    m_windowHeight = height;
}

void ProjectM::StartPresetTransition(std::unique_ptr<Preset>&& preset, bool hardCut,
                                     bool deferShaderLink, const std::string& filename)
{
    m_presetChangeNotified = m_presetLocked;

    if (preset == nullptr)
    {
        return;
    }

    // A newer preset supersedes one still waiting for its shaders.
    m_pendingPreset.reset();

    // A load answering a request made ahead of a downbeat waits for it. Only while the tempo
    // is known, and only for the request's own bar or the next (a late load falls back to the
    // following downbeat; one long after the request is a different load and is not held).
    constexpr std::uint64_t maxHoldBeats = 3 * Audio::RhythmAnalyzer::BeatsPerBar;
    const bool holdForDownbeat = m_switchHoldArmed && m_rhythmInfo.bpm > 0.0f &&
                                 m_rhythmInfo.beatIndex <= m_switchHoldBeat + maxHoldBeats;
    m_switchHoldArmed = false;

    auto renderContext = GetRenderContext();
    renderContext.deferShaderLink = deferShaderLink && ParallelShaderCompile();
    preset->Initialize(renderContext);

    if (preset->ShaderCompilePending() || holdForDownbeat)
    {
        // Keep rendering the current preset; PollPendingPreset() switches once the
        // driver has linked the new one's programs.
        m_pendingPreset = std::make_unique<PendingPreset>();
        m_pendingPreset->preset = std::move(preset);
        m_pendingPreset->hardCut = hardCut;
        m_pendingPreset->filename = filename;
        m_pendingPreset->holdForDownbeat = holdForDownbeat;
        return;
    }

    SwitchToPreset(std::move(preset), hardCut);
}

void ProjectM::SwitchToPreset(std::unique_ptr<Preset>&& preset, bool hardCut)
{
    // If already in a transition, force immediate completion.
    if (m_transitioningPreset != nullptr)
    {
        m_activePreset = std::move(m_transitioningPreset);
        m_transition.reset();
    }

    if (m_activePreset && !m_presetStartClean)
    {
        preset->DrawInitialImage(m_activePreset->OutputTexture(), GetRenderContext());
    }

    m_switchScheduler->PresetStarted();

    if (hardCut)
    {
        m_activePreset = std::move(preset);
        m_timeKeeper->StartPreset();
    }
    else
    {
        const double softCutDuration = PresetSwitchScheduler::SoftCutDuration(m_softCutDuration, m_softCutDurationBeats, m_rhythmInfo.bpm);
        m_timeKeeper->ChangeSoftCutDuration(softCutDuration);
        m_transitioningPreset = std::move(preset);
        m_timeKeeper->StartSmoothing();
        auto transitionShader = m_transitionShaderManager->RandomTransition();
        m_transition = std::make_unique<Renderer::PresetTransition>(transitionShader, softCutDuration, m_timeKeeper->GetFrameTime());
        if (m_transition && transitionShader)
        {
            m_transition->SetPassCount(m_transitionShaderManager->GetPassCount(transitionShader));
            m_transition->SetTransparencyMode(m_transparencyMode);
            m_transition->SetTransparencyThreshold(m_transparencyThreshold);
        }
    }
}

auto ProjectM::WindowWidth() -> int
{
    return m_windowWidth;
}

auto ProjectM::WindowHeight() -> int
{
    return m_windowHeight;
}

auto ProjectM::AddUserSprite(const std::string& type, const std::string& spriteData) -> uint32_t
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return m_spriteManager->Spawn(type, spriteData, GetRenderContext());
}

void ProjectM::DestroyUserSprite(uint32_t spriteIdentifier)
{
    m_spriteManager->Destroy(spriteIdentifier);
}

void ProjectM::DestroyAllUserSprites()
{
    m_spriteManager->DestroyAll();
}

auto ProjectM::UserSpriteCount() const -> uint32_t
{
    return m_spriteManager->ActiveSpriteCount();
}

void ProjectM::SetUserSpriteLimit(uint32_t maxSprites)
{
    m_spriteManager->SpriteSlots(maxSprites);
}

auto ProjectM::UserSpriteLimit() const -> uint32_t
{
    return m_spriteManager->SpriteSlots();
}

auto ProjectM::UserSpriteIdentifiers() const -> std::vector<uint32_t>
{
    return m_spriteManager->ActiveSpriteIdentifiers();
}

auto ProjectM::UserSpriteGetVariableValue(uint32_t spriteId, const std::string& variableName) const -> double
{
    return m_spriteManager->GetSpriteVariableValue(spriteId, variableName);
}

void ProjectM::UserSpriteSetVariableValue(uint32_t spriteId, const std::string& variableName, double value)
{
    m_spriteManager->SetSpriteVariableValue(spriteId, variableName, value);
}

void ProjectM::BurnInTexture(uint32_t openGlTextureId, int left, int top, int width, int height)
{
    const ScopedEngineContext engineScope(*m_engineContext);
    const Renderer::Device::ScopedPipelineReset pipelineReset;
    auto& commands = Renderer::Device::Commands();
    const auto burnIn = [&](const Preset& preset) {
        if (const auto pass = preset.FramebufferPass())
        {
            commands.BeginRenderPass(*pass);
            m_textureCopier->Draw(*m_shaderCache, Renderer::Device::TextureHandle{openGlTextureId}, m_windowWidth, m_windowHeight, left, top, width, height);
            commands.EndRenderPass();
        }
    };
    if (m_activePreset)
    {
        burnIn(*m_activePreset);
    }

    if (m_transitioningPreset)
    {
        burnIn(*m_transitioningPreset);
    }

    // A GL host finds the default framebuffer bound afterwards, as it always has.
    Renderer::Device::HandBackRenderTarget(Renderer::Device::Current(), {});
}

void ProjectM::SetPresetLocked(bool locked)
{
    // ToDo: Add a preset switch timer separate from the display timer and reset to 0 when
    //       disabling the preset switch lock.
    m_presetLocked = locked;
    m_presetChangeNotified = locked;
}

auto ProjectM::PresetLocked() const -> bool
{
    return m_presetLocked;
}

void ProjectM::SetPresetStartClean(bool enabled)
{
    m_presetStartClean = enabled;
}

auto ProjectM::PresetStartClean() const -> bool
{
    return m_presetStartClean;
}

void ProjectM::SetTransparencyMode(bool enabled)
{
    m_transparencyMode = enabled;
}

auto ProjectM::TransparencyMode() const -> bool
{
    return m_transparencyMode;
}

void ProjectM::SetTransparencyThreshold(float threshold)
{
    m_transparencyThreshold = std::max(0.0f, threshold);
}

auto ProjectM::TransparencyThreshold() const -> float
{
    return m_transparencyThreshold;
}

void ProjectM::SetFlashLimitEnabled(bool enabled)
{
    m_flashLimiter->SetEnabled(enabled);
}

auto ProjectM::FlashLimitEnabled() const -> bool
{
    return m_flashLimiter->Enabled();
}

void ProjectM::SetFlashLimitThreshold(float threshold)
{
    m_flashLimiter->SetThreshold(threshold);
}

auto ProjectM::FlashLimitThreshold() const -> float
{
    return m_flashLimiter->Threshold();
}

auto ProjectM::FlashLimitClampedFrames() -> uint32_t
{
    return m_flashLimiter->ClampedFrames();
}

void ProjectM::SetFrameTime(double secondsSinceStart)
{
    m_timeKeeper->SetFrameTime(secondsSinceStart);
}

void ProjectM::SetSeed(std::optional<uint32_t> seed)
{
    m_engineContext->SetSeed(seed);
    const ScopedEngineContext engineScope(*m_engineContext);
    m_timeKeeper->Reseed();
}

auto ProjectM::RenderOfflineFrame(const float* samples, unsigned int sampleCount, double frameTime, uint32_t targetFramebufferObject) -> bool
{
    if (!std::isfinite(frameTime) || frameTime < m_lastOfflineFrameTime || (sampleCount > 0 && samples == nullptr))
    {
        return false;
    }
    m_lastOfflineFrameTime = frameTime;

    SetParallelShaderCompile(false);
    if (sampleCount > 0)
    {
        m_audioStorage.Add(samples, 2, sampleCount);
    }
    SetFrameTime(frameTime);
    RenderFrame(targetFramebufferObject);
    return true;
}

auto ProjectM::Seed() const -> std::optional<uint32_t>
{
    return m_engineContext->OwnSeed();
}

double ProjectM::GetFrameTime()
{
    return m_timeKeeper->GetFrameTime();
}

void ProjectM::SetBeatSensitivity(float sensitivity)
{
    m_beatSensitivity = std::min(std::max(0.0f, sensitivity), 2.0f);
}

auto ProjectM::GetBeatSensitivity() const -> float
{
    return m_beatSensitivity;
}

auto ProjectM::RhythmInfo() const -> const Audio::RhythmInfo&
{
    return m_rhythmInfo;
}

auto ProjectM::FrameBandLoudness() const -> const BandLoudness&
{
    return m_bandLoudness;
}

void ProjectM::SetRhythmHint(float bpm)
{
    m_audioStorage.SetRhythmHint(bpm);
}

auto ProjectM::RhythmHint() const -> float
{
    return m_audioStorage.RhythmHint();
}

auto ProjectM::FrameReadbackRing() -> Renderer::FrameReadback&
{
    if (!m_frameReadback)
    {
        // Created inside the engine scope, so it remembers this engine's device.
        m_frameReadback = std::make_unique<Renderer::FrameReadback>();
    }
    return *m_frameReadback;
}

auto ProjectM::SetReadbackDepth(uint32_t depth) -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return FrameReadbackRing().SetDepth(depth);
}

auto ProjectM::ReadbackDepth() -> uint32_t
{
    return m_frameReadback ? m_frameReadback->Depth() : Renderer::FrameReadback::DefaultDepth;
}

auto ProjectM::SubmitReadback(uint32_t framebuffer, uint32_t width, uint32_t height, uint64_t tag) -> bool
{
    if (width == 0 || height == 0 || width > Renderer::FrameReadback::MaxDimension || height > Renderer::FrameReadback::MaxDimension)
    {
        return false;
    }
    const ScopedEngineContext engineScope(*m_engineContext);
    return FrameReadbackRing().Submit(framebuffer, static_cast<int>(width), static_cast<int>(height), tag);
}

auto ProjectM::PendingReadbacks() -> uint32_t
{
    return m_frameReadback ? m_frameReadback->Pending() : 0;
}

auto ProjectM::NextReadbackBytes() -> size_t
{
    return m_frameReadback ? m_frameReadback->OldestBytes() : 0;
}

auto ProjectM::AcquireReadback(void* destination, size_t bytes, bool topRowFirst, bool wait,
                               Renderer::FrameReadback::FrameInfo& info) -> bool
{
    if (!m_frameReadback)
    {
        return false;
    }
    const ScopedEngineContext engineScope(*m_engineContext);
    return m_frameReadback->Acquire(destination, bytes, topRowFirst, wait, info);
}

void ProjectM::SetRhythmTransport(const Audio::RhythmAnalyzer::Transport& transport)
{
    m_audioStorage.SetRhythmTransport(transport);
}

void ProjectM::ClearRhythmTransport()
{
    m_audioStorage.ClearRhythmTransport();
}

auto ProjectM::HasRhythmTransport() const -> bool
{
    return m_audioStorage.HasRhythmTransport();
}

// The public enum and the scheduler's are two spellings of one list.
static_assert(static_cast<int>(ProjectM::PresetSwitchPolicy::Bars) == static_cast<int>(PresetSwitchScheduler::Policy::Bars) &&
                  static_cast<int>(ProjectM::PresetSwitchPolicy::Section) == static_cast<int>(PresetSwitchScheduler::Policy::Section),
              "ProjectM::PresetSwitchPolicy and PresetSwitchScheduler::Policy are out of sync");

void ProjectM::SetPresetSwitchPolicy(PresetSwitchPolicy policy, uint32_t bars)
{
    m_switchScheduler->SetPolicy(static_cast<PresetSwitchScheduler::Policy>(policy), bars);
}

auto ProjectM::GetPresetSwitchPolicy() const -> PresetSwitchPolicy
{
    return static_cast<PresetSwitchPolicy>(m_switchScheduler->GetPolicy());
}

auto ProjectM::PresetSwitchBars() const -> uint32_t
{
    return m_switchScheduler->Bars();
}

void ProjectM::SetSoftCutDurationBeats(double beats)
{
    m_softCutDurationBeats = std::isfinite(beats) && beats > 0.0 ? beats : 0.0;
}

auto ProjectM::SoftCutDurationBeats() const -> double
{
    return m_softCutDurationBeats;
}

auto ProjectM::RequestSwitchAhead(double presetSeconds) -> bool
{
    bool hardCut = false;
    if (m_switchScheduler->SwitchDueNextBar(m_rhythmInfo, presetSeconds, m_timeKeeper->PresetDuration(),
                                            m_timeKeeper->PresetProgressA() >= 1.0))
    {
        hardCut = false;
    }
    else if (m_switchScheduler->DropCutDue(m_rhythmInfo) && m_timeKeeper->CanHardCut())
    {
        hardCut = true;
    }
    else
    {
        return false;
    }

    m_presetChangeNotified = true;
    m_switchHoldArmed = true;
    m_switchHoldBeat = m_rhythmInfo.beatIndex;
    PresetSwitchRequestedEvent(hardCut);
    return true;
}

void ProjectM::ReleaseHeldPreset()
{
    if (!m_pendingPreset || !m_pendingPreset->holdForDownbeat)
    {
        return;
    }
    const bool tempoLost = m_rhythmInfo.bpm <= 0.0f;
    if (!tempoLost && !m_rhythmInfo.bar)
    {
        return;
    }
    if (!tempoLost && !m_pendingPreset->preset->ShaderCompileComplete())
    {
        // Not linked in time for this downbeat: keep the old preset for one more bar.
        return;
    }
    m_pendingPreset->holdForDownbeat = false;
    PollPendingPreset();
}

auto ProjectM::PresetHeldForDownbeat() const -> bool
{
    return m_pendingPreset && m_pendingPreset->holdForDownbeat;
}

void ProjectM::SetRhythmLatency(double seconds)
{
    m_audioStorage.SetRhythmLatency(seconds);
}

auto ProjectM::RhythmLatency() const -> double
{
    return m_audioStorage.RhythmLatency();
}

void ProjectM::SetPresetSwitchPhrase(uint32_t bars)
{
    m_switchScheduler->SetPhraseBars(bars);
}

auto ProjectM::PresetSwitchPhrase() const -> uint32_t
{
    return m_switchScheduler->PhraseBars();
}

void ProjectM::SetSectionHardCut(bool enabled)
{
    m_switchScheduler->SetSectionHardCut(enabled);
}

auto ProjectM::SectionHardCut() const -> bool
{
    return m_switchScheduler->SectionHardCut();
}

void ProjectM::SetHardCutOnBeat(bool enabled)
{
    m_switchScheduler->SetHardCutOnBeat(enabled);
}

auto ProjectM::HardCutOnBeat() const -> bool
{
    return m_switchScheduler->HardCutOnBeat();
}

auto ProjectM::SoftCutDuration() const -> double
{
    return m_softCutDuration;
}

void ProjectM::SetSoftCutDuration(double seconds)
{
    m_softCutDuration = seconds;
    m_timeKeeper->ChangeSoftCutDuration(seconds);
}

auto ProjectM::HardCutDuration() const -> double
{
    return m_hardCutDuration;
}

void ProjectM::SetHardCutDuration(double seconds)
{
    m_hardCutDuration = static_cast<int>(seconds);
    m_timeKeeper->ChangeHardCutDuration(seconds);
}

auto ProjectM::HardCutEnabled() const -> bool
{
    return m_hardCutEnabled;
}

void ProjectM::SetHardCutEnabled(bool enabled)
{
    m_hardCutEnabled = enabled;
}

auto ProjectM::HardCutSensitivity() const -> float
{
    return m_hardCutSensitivity;
}

void ProjectM::SetHardCutSensitivity(float sensitivity)
{
    m_hardCutSensitivity = sensitivity;
}

void ProjectM::SetPresetDuration(double seconds)
{
    m_timeKeeper->ChangePresetDuration(seconds);
}

auto ProjectM::PresetDuration() const -> double
{
    return m_timeKeeper->PresetDuration();
}

auto ProjectM::TargetFramesPerSecond() const -> int32_t
{
    return m_targetFps;
}

void ProjectM::SetTargetFramesPerSecond(int32_t fps)
{
    m_targetFps = fps;
}

auto ProjectM::AspectCorrection() const -> bool
{
    return m_aspectCorrection;
}

void ProjectM::SetAspectCorrection(bool enabled)
{
    m_aspectCorrection = enabled;
}

auto ProjectM::EasterEgg() const -> float
{
    return m_easterEgg;
}

void ProjectM::SetEasterEgg(float value)
{
    m_easterEgg = value;
    m_timeKeeper->ChangeEasterEgg(value);
}

void ProjectM::MeshSize(uint32_t& meshResolutionX, uint32_t& meshResolutionY) const
{
    meshResolutionX = m_meshX;
    meshResolutionY = m_meshY;
}

void ProjectM::SetMeshSize(uint32_t meshResolutionX, uint32_t meshResolutionY)
{
    m_meshX = meshResolutionX;
    m_meshY = meshResolutionY;

    // Need multiples of two, otherwise will not render a horizontal and/or vertical bar in the center of the warp mesh.
    if (m_meshX % 2 == 1)
    {
        m_meshX++;
    }

    if (m_meshY % 2 == 1)
    {
        m_meshY++;
    }

    // Constrain per-pixel mesh size to sensible limits
    m_meshX = std::max(8u, std::min(300u, m_meshX));
    m_meshY = std::max(8u, std::min(300u, m_meshY));
}

auto ProjectM::MaxBlurLevel() const -> int32_t
{
    return m_maxBlurLevel;
}

void ProjectM::SetMaxBlurLevel(int32_t maxLevel)
{
    m_maxBlurLevel = (maxLevel < 0) ? -1 : std::min(maxLevel, 3);
}

auto ProjectM::BlurResolutionScale() const -> float
{
    return m_blurResolutionScale;
}

void ProjectM::SetBlurResolutionScale(float scale)
{
    m_blurResolutionScale = (scale > 0.0f && scale <= 1.0f) ? scale : 1.0f;
}

auto ProjectM::SetFeedbackPrecision(int32_t bits) -> bool
{
    if (bits != 0 && bits != 8 && bits != 16)
    {
        return false;
    }
    m_feedbackPrecision = bits;
    return true;
}

auto ProjectM::FeedbackPrecision() const -> int32_t
{
    return m_feedbackPrecision;
}

void ProjectM::SetLineMode(Renderer::LineMode mode)
{
    m_lineMode = mode;
}

auto ProjectM::LineMode() const -> Renderer::LineMode
{
    return m_lineMode;
}

void ProjectM::SetLineScale(float scale)
{
    if (std::isfinite(scale))
    {
        m_lineScale = std::clamp(scale, 0.25f, 8.0f);
    }
}

auto ProjectM::LineScale() const -> float
{
    return m_lineScale;
}

auto ProjectM::FloatFeedbackSupported() -> bool
{
    const ScopedEngineContext engineScope(*m_engineContext);
    return Renderer::Device::Current().CanRenderTo(Renderer::Device::TextureFormat::RGBA16F);
}

auto ProjectM::FeedbackStats() const -> PresetFeedbackStats
{
    PresetFeedbackStats total;
    for (const auto* preset : {m_activePreset.get(), m_transitioningPreset.get()})
    {
        if (preset != nullptr)
        {
            const auto stats = preset->FeedbackStats();
            total.bits = total.bits == 0 ? stats.bits : total.bits;
            total.bytes += stats.bytes;
        }
    }
    return total;
}

auto ProjectM::MaxFeedbackBuffers() const -> int32_t
{
    return m_maxFeedbackBuffers;
}

void ProjectM::SetMaxFeedbackBuffers(int32_t count)
{
    m_maxFeedbackBuffers = std::clamp(count, 1, 4);
}

auto ProjectM::RaymarchResolutionScale() const -> float
{
    return m_raymarchResolutionScale;
}

void ProjectM::SetRaymarchResolutionScale(float scale)
{
    // Not a number: full size.
    m_raymarchResolutionScale = scale >= 0.0f ? std::clamp(scale, 0.25f, 1.0f) : 1.0f;
}

auto ProjectM::ExtensionStats() const -> PresetExtensionStats
{
    PresetExtensionStats total;
    for (const auto* preset : {m_activePreset.get(), m_transitioningPreset.get()})
    {
        if (preset != nullptr)
        {
            const auto stats = preset->ExtensionStats();
            total.feedbackBuffers += stats.feedbackBuffers;
            total.feedbackBytes += stats.feedbackBytes;
            total.particles += stats.particles;
            total.particlesOnGpu += stats.particlesOnGpu;
            total.meshTriangles += stats.meshTriangles;
            if (stats.raymarchWidth * stats.raymarchSteps > total.raymarchWidth * total.raymarchSteps)
            {
                total.raymarchWidth = stats.raymarchWidth;
                total.raymarchHeight = stats.raymarchHeight;
                total.raymarchSteps = stats.raymarchSteps;
            }
        }
    }
    return total;
}

void ProjectM::TexelOffsets(float& texelOffsetX, float& texelOffsetY) const
{
    texelOffsetX = m_texelOffsetX;
    texelOffsetY = m_texelOffsetY;
}

void ProjectM::SetTexelOffsets(float texelOffsetX, float texelOffsetY)
{
    m_texelOffsetX = texelOffsetX;
    m_texelOffsetY = texelOffsetY;
}

auto ProjectM::PCM() -> libprojectM::Audio::PCM&
{
    return m_audioStorage;
}

void ProjectM::Touch(float, float, int, int)
{
    // UNIMPLEMENTED
}

void ProjectM::TouchDrag(float, float, int)
{
    // UNIMPLEMENTED
}

void ProjectM::TouchDestroy(float, float)
{
    // UNIMPLEMENTED
}

void ProjectM::TouchDestroyAll()
{
    // UNIMPLEMENTED
}

auto ProjectM::GetRenderContext() -> Renderer::RenderContext
{
    Renderer::RenderContext ctx{};
    ctx.viewportSizeX = m_windowWidth;
    ctx.viewportSizeY = m_windowHeight;
    ctx.time = static_cast<float>(m_timeKeeper->GetRunningTime());
    ctx.progress = static_cast<float>(m_timeKeeper->PresetProgressA());
    ctx.fps = static_cast<float>(m_measuredFps);
    ctx.frame = m_frameCount;
    ctx.aspectX = (m_windowHeight > m_windowWidth) ? static_cast<float>(m_windowWidth) / static_cast<float>(m_windowHeight) : 1.0f;
    ctx.aspectY = (m_windowWidth > m_windowHeight) ? static_cast<float>(m_windowHeight) / static_cast<float>(m_windowWidth) : 1.0f;
    ctx.invAspectX = 1.0f / ctx.aspectX;
    ctx.invAspectY = 1.0f / ctx.aspectY;

    ctx.perPixelMeshX = static_cast<int>(m_meshX);
    ctx.perPixelMeshY = static_cast<int>(m_meshY);
    ctx.maxBlurLevel = m_maxBlurLevel;
    ctx.blurResolutionScale = m_blurResolutionScale;
    const int32_t feedbackPrecision = m_feedbackPrecision != 0 ? m_feedbackPrecision : DefaultFeedbackPrecision;
    ctx.feedbackFormat = feedbackPrecision == 16 && Renderer::Device::Current().CanRenderTo(Renderer::Device::TextureFormat::RGBA16F)
                             ? Renderer::FeedbackFormat::RGBA16F
                             : Renderer::FeedbackFormat::RGBA8;
    ctx.maxFeedbackBuffers = m_maxFeedbackBuffers;
    ctx.lineMode = m_lineMode;
    ctx.lineScale = m_lineScale;
    ctx.raymarchResolutionScale = m_raymarchResolutionScale;

    ctx.texelOffsetX = m_texelOffsetX;
    ctx.texelOffsetY = m_texelOffsetY;

    ctx.textureManager = m_textureManager.get();
    ctx.shaderCache = m_shaderCache.get();
    ctx.audioTextures = m_audioTextures.get();
    ctx.hostVariables = &m_hostVariables;

    if (m_transition)
    {
        ctx.blendProgress = m_transition->Progress(ctx.time);
    }
    else
    {
        ctx.blendProgress = 0.0;
    }

    return ctx;
}

} // namespace libprojectM
