// WasmRenderLoop.cpp
//
// The per-frame path of the Emscripten host: the Emscripten main loop, the
// GL state that start_render() establishes once for it, the dual-FBO
// compositor decision, and render_frame() itself.
//
// Two callers drive this. start_render() registers renderLoop() as the
// Emscripten main loop for the classic in-page host; the render worker
// (html/projectm-render-worker.js) instead pauses that loop — see
// set_render_loop_paused() in WasmDeterminism.cpp — and calls render_frame()
// from its own loop. Everything that must happen once per rendered frame
// therefore lives in render_frame(), not renderLoop(); renderLoop() only adds
// the perf-HUD instrumentation and quality governor, which are main-loop
// concerns.
//
// Engine lifecycle (init/destruct/rebind) and AppData ownership live in
// projectM_emscripten.cpp; the FBO/compositor classes live in WasmGraphics.hpp
// and their exports in WasmDualFbo.cpp.
#include "WasmApiBarrier.hpp"
#include "WasmGraphics.hpp"
#include "WasmHost.hpp"
#include "WasmLog.hpp"
#include "WasmWebGLContext.hpp"

// Renders one frame for `H` with the perf-HUD instrumentation and the quality
// governor around it. renderLoop() binds each started host in turn and calls
// this.
//
// A preset load no longer pauses this: the preset is prepared on the host's
// prepare thread while the current one keeps rendering, and render_frame()
// switches to it once it is ready (see WasmPresetPrepare.cpp).
static void RenderHostFrame(WasmHost& H)
{
    auto& g_perfHudEnabled = H.perfHudEnabled;
    // Real clock, deliberately: this measures how long the frame actually took,
    // which is what the governor steps quality on. WasmNow() may be virtual.
    const double frameStartMs = emscripten_get_now();
    // Phase 5: Route through render_frame(). Steady-state frames render directly
    // to the canvas; the dual-FBO compositor runs only during preset crossfades.
    if (g_perfHudEnabled)
    {
#ifdef PROJECTM_WEBGPU
        projectm_webgpu_gpu_timing_begin_frame(H.webgpu.context);
#else
        js_perf_gpu_begin_frame(H.contextCaps.timerQuery ? 1 : 0);
#endif
    }
    WasmApi::render_frame(H);
    // The last GPU frame time that came back, -1 without a timer or before the first result.
    double gpuMs = -1.0;
    if (g_perfHudEnabled)
    {
#ifdef PROJECTM_WEBGPU
        // Timestamp queries where the page's device has them (html/projectm-webgpu.ts asks): the
        // same stage columns as the WebGL timer, for render passes only.
        projectm_webgpu_gpu_timing_end_frame(H.webgpu.context);
        double stageMs[PROJECTM_PERF_GPU_STAGE_COUNT] = {};
        const uint64_t frame = projectm_webgpu_gpu_timing_result(H.webgpu.context, &gpuMs, stageMs, PROJECTM_PERF_GPU_STAGE_COUNT);
        js_perf_gpu_set_result(static_cast<double>(frame), stageMs[0], stageMs[1], stageMs[2], stageMs[3], stageMs[4], stageMs[5], stageMs[6]);
#else
        js_perf_gpu_end_frame();
        gpuMs = js_perf_gpu_get_last_ms();
#endif
    }
    // The compositor (and the legacy fallback) both leave the composited frame
    // in the default framebuffer (FBO 0). The browser presents the canvas directly;
    // no eglSwapBuffers() is required on wasm.
    if (g_perfHudEnabled)
    {
        projectm_perf_frame_timings timings;
        projectm_perf_get_instance_frame_timings(H.appData.projectm_engine, &timings);
        projectm_extension_stats extensions{};
        extensions.struct_size = sizeof(extensions);
        projectm_get_extension_stats(H.appData.projectm_engine, &extensions);
        projectm_feedback_stats feedback{};
        feedback.struct_size = sizeof(feedback);
        projectm_get_feedback_stats(H.appData.projectm_engine, &feedback);
        PostEvent([&] {
            js_perf_report_frame(
                EventHostHandle(H), timings.total_ms, timings.audio_analysis_ms, timings.per_frame_eval_ms,
                timings.per_pixel_eval_ms, timings.blur_ms, timings.waveforms_shapes_ms,
                timings.composite_ms, gpuMs, timings.fps, timings.shader_link_pending,
                timings.per_pixel_eval_path, timings.rhythm_analysis_ms, FlashClampedFramesForHud(H),
                static_cast<int>(extensions.feedback_buffers), static_cast<double>(extensions.feedback_bytes),
                static_cast<int>(extensions.raymarch_width), static_cast<int>(extensions.raymarch_height), static_cast<int>(extensions.raymarch_steps),
                static_cast<int>(extensions.particles), static_cast<int>(extensions.particles_on_gpu),
                static_cast<int>(extensions.mesh_triangles),
                static_cast<int>(feedback.active_bits), static_cast<double>(feedback.image_bytes));
        });
    }
    UpdateQualityGovernor(H, emscripten_get_now() - frameStartMs);
}

// The single Emscripten main loop services every started host. With one host
// (the compat/default path) this is exactly the old single-instance loop; with
// several (#168 Phase B) each is bound — which makes its own WebGL context
// current — and rendered in turn within the same requestAnimationFrame tick.
// Binding does not change which host is active, so a compat-shim caller that
// yielded between two calls still reaches the host it selected.
//
// The tick is one engine-call scope: the page events every host raised while
// rendering (pmOnPerfFrame, pmOnRhythmEvent, pmOnGovernor*, ...) are delivered
// after the last host's frame, so a handler that destroys a host cannot pull
// it out from under this loop. Each host's frame runs behind the exception
// barrier: one that throws records its error on that host, and the others
// still render.
static void renderLoop()
{
    const WasmEvents::EngineCallScope tick;
    const int slots = HostSlotCount();
    for (int i = 0; i < slots; ++i)
    {
        WasmHost* h = HostSlot(i);
        if (h == nullptr || !h->renderLoopStarted)
        {
            continue;
        }
        WasmApiDetail::RunGuarded(h->handle, "render loop", [h] {
            BindHost(*h);
            RenderHostFrame(*h);
        });
    }
}

namespace WasmApi {

void start_render(WasmHost& H, int width, int height)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_dualFbo = H.dualFbo;
    auto& g_compositorShader = H.compositorShader;
    // No engine means no context to set state on (init() failed, or the
    // context was lost and not yet restored).
    if (!pm)
    {
        WASM_LOG_WARN("start_render: no engine on this host; call init() first.");
        return;
    }
    auto& commands = RenderDevice::Commands();
    RenderDevice::RenderPassDesc canvasClear; // The canvas (default framebuffer).
    canvasClear.label = "start_render clear";
#ifdef PROJECTM_WEBGPU
    WasmWebGpuResizeCanvas(H, width, height);
#endif
    DrawToCanvas(H, canvasClear);
    commands.BeginRenderPass(canvasClear);
    commands.Clear(RenderDevice::ClearColor | RenderDevice::ClearDepth | RenderDevice::ClearStencil);
    commands.EndRenderPass();
    WASM_LOG_INFO("Setting window size: %i x %i", width, height);
    commands.SetViewport({0, 0, width, height}); //  viewport after UsePrg runs at full resolution
    auto* gl = RenderDevice::Current().GlInterop();
    if (gl != nullptr)
    {
        gl->SetNicestQualityHints();
    }
    // Scissor and GL_DITHER are render-pass state now (RenderPassDesc::scissor, ::dither): every
    // projectM pass leaves the scissor test off, and the compositor dithers only the degraded
    // RGBA8 dual-FBO fallback, where every bit of entropy on the final draw hides 8-bit banding.
    // Face culling is pipeline state now, and no projectM pipeline culls; the front face
    // this used to set never took effect.
    // app_data.loading is left alone: it means "a preset preparation is in
    // flight", and starting the render loop does not change that.
    projectm_set_window_size(pm, width, height);
    // Phase 2: Persist dual-FBO dimensions now that the viewport is known.
    // Preset A/B textures are lazily allocated on first transition request.
    g_dualFbo.Resize(width, height);
    // Phase 5: Compile and link the compositing blend shader now that the GL
    // context is current.
    if (!g_compositorShader.Init())
    {
        WASM_LOG_ERROR("start_render: CompositingBlendShader failed to initialise – transitions will be unavailable.");
    }

    // The state everything above established is what each preset render is
    // put back to (RenderStateGuard), so capture it once here instead of
    // reading it back from GL every frame.
    if (gl != nullptr)
    {
        H.glBaseline = gl->CaptureState();
    }

    // Opt this host into the shared render loop. Register the process-global
    // Emscripten main loop only once; it then iterates every started host.
    //
    // Paced by requestAnimationFrame, one frame per display refresh: vsync
    // aligned, never rendering frames the compositor will not show, and
    // throttled by the browser in a background tab. (It used to be
    // EM_TIMING_SETIMMEDIATE, which spun as fast as the postMessage shim
    // allowed.) The render worker and the deterministic harness pause this
    // loop and drive render_frame() themselves.
    H.renderLoopStarted = true;
    if (!g_mainLoopRegistered)
    {
        emscripten_set_main_loop(renderLoop, 0, 0);
        emscripten_set_main_loop_timing(EM_TIMING_RAF, 1);
        g_mainLoopRegistered = true;
    }

    return;
}

// The shared main loop's Emscripten timing mode (EM_TIMING_RAF = 1), or -1
// before any start_render() registered the loop. Test hook: under a software
// rasteriser a frame costs more than a display refresh, so the frame rate
// alone cannot tell rAF pacing from EM_TIMING_SETIMMEDIATE.
int get_main_loop_timing_mode()
{
    if (!g_mainLoopRegistered)
    {
        return -1;
    }
    int mode = 0;
    int value = 0;
    emscripten_get_main_loop_timing(&mode, &value);
    return mode;
}

} // namespace WasmApi

// Returns true when the dual-FBO compositor path is required this frame.
// Steady-state playback renders directly to the canvas (one pass); the
// offscreen ping-pong FBO + fullscreen compositor blit is only used while a
// preset crossfade is active.
static bool ShouldUseDualFboCompositor(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    auto& g_compositorShader = H.compositorShader;
    auto& g_transitionActive = H.transitionActive;
    return g_transitionActive &&
           g_dualFbo.IsPresetAAllocated() &&
           g_dualFbo.IsPresetBAllocated() &&
           g_compositorShader.IsInitialized();
}

// Reclaims the Preset A ping-pong pair once it has been idle long enough.
//
// Preset A only ever feeds the crossfade compositor. Between transitions
// render_frame() renders straight to the default framebuffer and never samples
// it, so a resident pair is ~14 MB of VRAM (1280x720 RGBA16F; ~31 MB at
// 1920x1080) that nothing reads for the rest of the session. The grace period
// keeps back-to-back preset switches from thrashing glTexImage2D; hosts can tune
// or disable it via dual_fbo_set_idle_release_seconds().
// The direct path presents the preset's output with a blit, alpha channel and
// all, and a preset's alpha is blend-mode leftovers. On an opaque canvas (the
// default) the browser ignores it. On a canvas with an alpha channel and
// transparency mode off it would be read as coverage, and wherever it falls
// below the colour the pixel is invalid premultiplied alpha, which browsers
// composite differently. Overwrite it with 1. (Transparency mode writes real
// coverage itself; the dual-FBO compositor sets its own alpha.)
//
// Run inside render_frame()'s RenderStateGuard, which restores the framebuffer
// binding this changes.
static void FillAlphaOfOpaqueFrame(const WasmHost& H, projectm_handle pm)
{
    if (!WasmWebGLCanvasHasAlpha(H) || projectm_get_transparency_mode(pm))
    {
        return;
    }
    auto& commands = RenderDevice::Commands();
    RenderDevice::RenderPassDesc canvas; // The canvas (default framebuffer), contents kept.
    canvas.label = "opaque alpha fill";
    DrawToCanvas(H, canvas);
    commands.BeginRenderPass(canvas); // No scissor: the whole canvas.
    // Alpha only: the colour is the frame.
    commands.ClearColorAttachment(0, {0.0f, 0.0f, 0.0f, 1.0f}, {false, false, false, true});
    commands.EndRenderPass();
}

static void ReleaseDualFboIfIdle(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    auto& g_transitionActive = H.transitionActive;
    auto& g_transitionEndTime = H.transitionEndTime;
    auto& g_dualFboIdleReleaseSec = H.dualFboIdleReleaseSec;
    if (g_dualFboIdleReleaseSec < 0.0f || g_transitionActive || !g_dualFbo.IsPresetAAllocated())
    {
        return;
    }
    // Preset B live without an active blend means a transition is mid-setup:
    // dual_fbo_begin_transition() has run and the host is still polling before
    // transition_start(). Pulling A out from under it would make that
    // transition_start() bail and degrade the crossfade into a hard cut.
    if (g_dualFbo.IsPresetBAllocated())
    {
        return;
    }
    // No transition has ever ended, so nothing has established an idle baseline.
    if (g_transitionEndTime <= 0.0)
    {
        return;
    }
    const double idleMs = WasmNow(H) - g_transitionEndTime;
    if (idleMs < static_cast<double>(g_dualFboIdleReleaseSec) * 1000.0)
    {
        return;
    }
    g_dualFbo.ReleasePresetA();
}

namespace WasmApi {

void render_frame(WasmHost& H)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_dualFbo = H.dualFbo;
    auto& g_compositorShader = H.compositorShader;
    auto& g_transitionActive = H.transitionActive;
    auto& g_transitionBlend = H.transitionBlend;
    auto& g_transitionDuration = H.activeTransitionDuration;
    auto& g_transitionStartTime = H.transitionStartTime;
    auto& g_transitionEndTime = H.transitionEndTime;
    auto& g_presetBReady = H.presetBReady;
    auto& g_renderedFrameCount = H.renderedFrameCount;
    if (!pm)
    {
        return;
    }

    // A lost context stays usable as a JS object until the page's
    // "webglcontextlost" handler tears the engine down, which runs as a later
    // task. A frame in between must not touch GL: WebGL's createProgram() and
    // createShader() return null on a lost context, and Emscripten's
    // glCreateProgram() then throws ("Cannot set properties of null (setting
    // 'name')") out of whatever compiled a shader that frame.
    if (HostContextLost(H))
    {
        return;
    }

    // Switch to a preset the prepare thread has finished, if any. Its GL half
    // (preset objects, shader compile + link) runs here, on this host's context,
    // between frames of the current preset rather than in place of them.
    ActivatePreparedPreset(H);
    if (!pm)
    {
        return;
    }

    // Deterministic-clock tick (no-op unless the harness enabled it): pins this
    // frame to N/fps before anything reads the time.
    DeterministicFrameTick(H);

    // Single audio ingest: drain everything JS producers wrote into the PCM ring
    // since the last frame and hand it to the engine as one stereo block. Done
    // here rather than in renderLoop() so the render-worker path (which drives
    // render_frame() from its own loop) and any host calling render_frame()
    // directly get identical audio, with no window/AnalyserNode involved.
    pcm_ring_drain(H);

    // Same for live textures: the frames the page committed since the last frame,
    // uploaded once each, before anything samples them.
    UploadLiveTextures(H);

    // Phase 5: Integrated dual-FBO render pipeline (transitions only).
    //
    // When a crossfade is active, the render loop orchestrates:
    //
    //   1. Render Preset A → FBO_A_Write, ping-pong to FBO_A_Read.
    //   2. Render Preset B → FBO_B_Write, ping-pong to FBO_B_Read.
    //   3. Composite to screen: blend FBO_A_Read + FBO_B_Read using uBlend.
    //   4. Advance blend timer; auto-complete when uBlend >= 1.0.
    //
    // Between transitions (the common case), render straight to the default
    // framebuffer via projectm_opengl_render_frame() — the same path used before
    // the dual-FBO work landed — avoiding an extra FBO resolve + fullscreen blit
    // every frame.

    if (!ShouldUseDualFboCompositor(H))
    {
        // Direct-to-canvas path (steady state, startup, or compositor unavailable).
        ReleaseDualFboIfIdle(H);
        RenderStateGuard guard(H.glBaseline ? &*H.glBaseline : nullptr);
#ifdef PROJECTM_WEBGPU
        projectm_opengl_render_frame_fbo(pm, H.webgpu.canvas.id);
#else
        projectm_opengl_render_frame(pm);
#endif
        FillAlphaOfOpaqueFrame(H, pm);
        CollectRhythmEvents(H);
        FlushRhythmEvents(H);
        TakeRequestedFrameCapture(H);
        WasmWebGLCommitFrameIfExplicit(H);
        g_renderedFrameCount++;
        return;
    }

    const int w = g_dualFbo.Width();
    const int h = g_dualFbo.Height();
    const bool ditherOutput = (g_dualFbo.GetFormat() == FboFloatFormat::RGBA8);
    const bool transparencyMode = projectm_get_transparency_mode(pm);
    const float transparencyThreshold = projectm_get_transparency_threshold(pm);

    // --- Step 1: Render Preset A into its Write FBO ---
    // Note: projectm_opengl_render_frame() hardcodes its final composite blit to
    // FBO 0 (the default framebuffer / canvas) regardless of which FBO is bound
    // when called. Use projectm_opengl_render_frame_fbo() so the final composite
    // lands in our Write FBO instead of clobbering the canvas directly.
    {
        RenderStateGuard guard(H.glBaseline ? &*H.glBaseline : nullptr);
        projectm_opengl_render_frame_fbo(pm, g_dualFbo.GetAWriteFBO().id);
    }
    CollectRhythmEvents(H);
    g_dualFbo.SwapPresetA();

    // --- Step 2: Render Preset B into its Write FBO ---
    reset_render_state_between_pipelines();
    {
        RenderStateGuard guard(H.glBaseline ? &*H.glBaseline : nullptr);
        projectm_opengl_render_frame_fbo(pm, g_dualFbo.GetBWriteFBO().id);
    }
    CollectRhythmEvents(H);
    g_dualFbo.SwapPresetB();

    // --- Step 3: Composite to the default framebuffer (browser canvas) ---
    // Timed as the Present stage, like libprojectM's own output blit: with the
    // perf HUD on, this is the soft-cut cost gpuPresentMs carries.
    const projectm_perf_gpu_stage previousStage = projectm_perf_enter_gpu_stage(PROJECTM_PERF_GPU_STAGE_PRESENT);
#ifdef PROJECTM_WEBGPU
    g_compositorShader.SetCanvas(H.webgpu.canvas);
#endif
    g_compositorShader.Draw(g_dualFbo.GetAReadTex(), g_dualFbo.GetBReadTex(), g_dualFbo.GetFilter(),
                            g_transitionBlend, w, h, ditherOutput,
                            transparencyMode, transparencyThreshold);
    projectm_perf_enter_gpu_stage(previousStage);

    // --- Step 4: Advance blend timer ---
    float newBlend;
    if (g_transitionDuration <= 0.0f)
    {
        // Hard cut: jump immediately to full B.
        newBlend = 1.0f;
    }
    else
    {
        // Time-based blend (WasmNow() returns milliseconds).
        const double now = WasmNow(H);
        newBlend = static_cast<float>((now - g_transitionStartTime) / (static_cast<double>(g_transitionDuration) * 1000.0));
    }
    g_transitionBlend = newBlend < 1.0f ? newBlend : 1.0f;

    if (g_transitionBlend >= 1.0f)
    {
        // Transition complete: promote B → A, release B's FBOs, reset state.
        g_dualFbo.PromoteBtoA();
        g_transitionBlend = 0.0f;
        g_transitionActive = false;
        g_presetBReady = false;
        // Start the Preset A idle clock: from here nothing samples the pair
        // until the next transition, so ReleaseDualFboIfIdle() can reclaim it.
        g_transitionEndTime = WasmNow(H);
        WASM_LOG_INFO("Phase5: Transition complete – Preset B promoted to A.");
    }
    FlushRhythmEvents(H);
    // A requested capture reads what the compositor just drew, before the commit.
    TakeRequestedFrameCapture(H);
    // explicitSwapControl hosts present here, once, after the compositor.
    WasmWebGLCommitFrameIfExplicit(H);
    g_renderedFrameCount++;
}

void set_window_size(WasmHost& H, int width, int height)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_dualFbo = H.dualFbo;
    if (!pm)
    {
        return;
    }
    WasmWebGLResizeCanvases(H, width, height);
    auto& commands = RenderDevice::Commands();
    commands.SetViewport({0, 0, width, height});
    if (H.glBaseline)
    {
        SetBaselineViewportAndScissor(*H.glBaseline, width, height);
    }
    projectm_set_window_size(pm, width, height);
    // Phase 2: Resize all allocated dual ping-pong FBOs to match the new viewport.
    g_dualFbo.Resize(width, height);
}

} // namespace WasmApi
