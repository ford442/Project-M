// WasmPerfGovernor.cpp
//
// Performance HUD instrumentation (CPU perf timers + WebGL GPU timer queries)
// and the adaptive quality governor that trades per-pixel mesh resolution for
// frame-rate stability. Also hosts the OpenMP introspection exports.
#include "WasmEvents.hpp"
#include "WasmHost.hpp"

// =============================================================================
// Perf HUD / Benchmark support (see docs/PERFORMANCE.md)
//
// CPU-side per-frame timings come from libprojectM's optional perf timer API
// (projectm_perf.h). GPU timing uses the EXT_disjoint_timer_query_webgl2
// extension where available. Both are no-ops unless set_perf_hud(1) was
// called, so there is no overhead in normal use.
// =============================================================================

// Per-instance host state (#168 Phase B). The perf HUD flag and the entire
// adaptive-quality governor (enabled flag, target FPS, current tier, hysteresis
// counters, post-load grace) were process-global; they are now WasmHost members
// so each engine governs its own quality independently (acceptance: "governor v2
// works per instance, not process-wide"). Each body binds same-named local
// references to the active host's members (`auto& g_qualityTier =
// H.qualityTier;`). Governor entry points (UpdateQualityGovernor /
// ResetGovernorCounters / renderLoop) run under the active host.

// GPU timer state lives per WebGL context, keyed on the context object: two
// hosts each render on their own context, and a context re-created after a
// loss is a new object whose queries and extension object are its own. (It
// used to be one Module-wide record that cached the first context's extension
// and query list for every later context.)
//
// Per-stage GPU time. TIME_ELAPSED queries cannot nest: only one
// can be active per context. So instead of one query around the whole frame,
// the frame is cut into consecutive segments, one query each, and every
// segment is labelled with the libprojectM GPU stage that was current while it
// ran (projectm_perf_gpu_stage, reported through OnGpuStageChange() below). A
// frame's stage times are the sums of its segments' times, and gpuMs — still
// whole-frame GPU time — is the sum of all of them. Stage indices match
// projectm_perf_gpu_stage; the JS names are in __pmPerfGpuStageKeys.
//
// Begins the first segment (stage OTHER) for the upcoming render_frame()
// call, if EXT_disjoint_timer_query_webgl2 is available. No-op otherwise.
// `offered` is the host's WasmContextCaps::timerQuery: a context that does not
// offer the extension is not asked for it again (getExtension() is what
// enables it, so this is the only place it is requested).
// clang-format off
EM_JS(void, js_perf_gpu_begin_frame, (int offered), {
    if (typeof GLctx === 'undefined' || !GLctx) {
        return;
    }
    if (!Module.__pmPerfGpuByCtx) {
        Module.__pmPerfGpuByCtx = new WeakMap();
        Module.__pmPerfGpuStageKeys = [
            'gpuOtherMs', 'gpuWarpMs', 'gpuBlurMs', 'gpuShapesMs', 'gpuCopyMs', 'gpuCompositeMs', 'gpuPresentMs',
        ];
    }
    let gpu = Module.__pmPerfGpuByCtx.get(GLctx);
    if (!gpu) {
        gpu = {
            ext: offered ? GLctx.getExtension('EXT_disjoint_timer_query_webgl2') : null,
            // Submitted frames whose queries have not all resolved yet, oldest first.
            pending: [],
            // The frame being recorded: { segments: [{ stage, query }] }, or null.
            open: null,
            // Last resolved frame: whole-frame ms and per-stage ms, -1 = none yet.
            lastMs: -1,
            lastStageMs: Module.__pmPerfGpuStageKeys.map(() => -1),
            // True only on the end_frame() that resolved a new frame, so a
            // benchmark can tell a fresh GPU sample from a repeat of the last one.
            fresh: false,
        };
        Module.__pmPerfGpuByCtx.set(GLctx, gpu);
    }
    if (!gpu.ext) {
        return;
    }
    if (gpu.open) {
        // An unbalanced begin (end_frame never ran): close it so the next
        // beginQuery does not fail with a query already active.
        GLctx.endQuery(gpu.ext.TIME_ELAPSED_EXT);
        gpu.open.segments.forEach((segment) => GLctx.deleteQuery(segment.query));
    }
    gpu.open = { segments: [] };
    const query = GLctx.createQuery();
    GLctx.beginQuery(gpu.ext.TIME_ELAPSED_EXT, query);
    gpu.open.segments.push({ stage: 0, query: query });
});
// clang-format on

// Closes the current segment and opens one for `stage`. Called from
// libprojectM on every GPU stage change while perf timers are enabled; a no-op
// outside a frame opened by js_perf_gpu_begin_frame() (e.g. a host that calls
// render_frame() directly, without the HUD's frame bracket).
// clang-format off
EM_JS(void, js_perf_gpu_enter_stage, (int stage), {
    const gpu = (Module.__pmPerfGpuByCtx && typeof GLctx !== 'undefined' && GLctx)
        ? Module.__pmPerfGpuByCtx.get(GLctx) : null;
    if (!gpu || !gpu.ext || !gpu.open) {
        return;
    }
    GLctx.endQuery(gpu.ext.TIME_ELAPSED_EXT);
    const query = GLctx.createQuery();
    GLctx.beginQuery(gpu.ext.TIME_ELAPSED_EXT, query);
    gpu.open.segments.push({ stage: stage, query: query });
});
// clang-format on

// Ends the frame's last segment and polls previously submitted frames
// (without blocking) for completed results. A frame resolves once every one
// of its segment queries has; a disjoint frame is discarded, as before.
// clang-format off
EM_JS(void, js_perf_gpu_end_frame, (), {
    const gpu = (Module.__pmPerfGpuByCtx && typeof GLctx !== 'undefined' && GLctx)
        ? Module.__pmPerfGpuByCtx.get(GLctx) : null;
    if (!gpu || !gpu.ext || !gpu.open) {
        return;
    }
    GLctx.endQuery(gpu.ext.TIME_ELAPSED_EXT);
    gpu.pending.push(gpu.open);
    gpu.open = null;
    gpu.fresh = false;
    // GPU timer queries complete asynchronously, often a frame or two later.
    while (gpu.pending.length > 0) {
        const oldest = gpu.pending[0];
        const ready = oldest.segments.every(
            (segment) => GLctx.getQueryParameter(segment.query, GLctx.QUERY_RESULT_AVAILABLE));
        if (!ready) {
            break;
        }
        const disjoint = GLctx.getParameter(gpu.ext.GPU_DISJOINT_EXT);
        if (!disjoint) {
            const stageMs = Module.__pmPerfGpuStageKeys.map(() => 0);
            let totalMs = 0;
            oldest.segments.forEach((segment) => {
                const ms = GLctx.getQueryParameter(segment.query, GLctx.QUERY_RESULT) / 1e6;
                if (segment.stage >= 0 && segment.stage < stageMs.length) {
                    stageMs[segment.stage] += ms;
                }
                totalMs += ms;
            });
            gpu.lastMs = totalMs;
            gpu.lastStageMs = stageMs;
            gpu.fresh = true;
        }
        oldest.segments.forEach((segment) => GLctx.deleteQuery(segment.query));
        gpu.pending.shift();
    }
    // Don't let unresolved frames pile up if results never arrive.
    while (gpu.pending.length > 8) {
        gpu.pending.shift().segments.forEach((segment) => GLctx.deleteQuery(segment.query));
    }
});
// clang-format on

// Returns the current context's most recently completed GPU frame time in
// milliseconds (the sum of its stage segments), or -1 if the timer query
// extension is unavailable or no result has arrived yet.
// clang-format off
EM_JS(double, js_perf_gpu_get_last_ms, (), {
    const gpu = (Module.__pmPerfGpuByCtx && typeof GLctx !== 'undefined' && GLctx)
        ? Module.__pmPerfGpuByCtx.get(GLctx) : null;
    return (gpu && gpu.ext) ? gpu.lastMs : -1;
});
// clang-format on

#ifdef PROJECTM_WEBGPU
// The webgpu flavor's GPU stage times (projectm_webgpu_gpu_timing_result()), stored where
// js_perf_report_frame() reads them; the total goes to it as an argument. `frame` is 0 before the
// first result, and one that did not change is the result of an earlier frame again.
// RenderHostFrame() calls this and reports the frame in the same breath, so one slot
// serves every host of the Module.
// clang-format off
EM_JS(void, js_perf_gpu_set_result, (
    double frame, double otherMs, double warpMs, double blurMs, double shapesMs,
    double copyMs, double compositeMs, double presentMs
), {
    if (!Module.__pmPerfGpuStageKeys) {
        Module.__pmPerfGpuStageKeys = [
            'gpuOtherMs', 'gpuWarpMs', 'gpuBlurMs', 'gpuShapesMs', 'gpuCopyMs', 'gpuCompositeMs', 'gpuPresentMs',
        ];
    }
    const previous = Module.__pmPerfGpuWgpu;
    Module.__pmPerfGpuWgpu = frame > 0 ? {
        ext: true,
        frame: frame,
        lastStageMs: [otherMs, warpMs, blurMs, shapesMs, copyMs, compositeMs, presentMs],
        fresh: !previous || previous.frame !== frame,
    } : null;
});
// clang-format on
#endif

// libprojectM's GPU stage callback (projectm_perf_set_gpu_stage_callback()).
// Installed by set_perf_hud(); libprojectM only calls it while perf timers are
// enabled, so it costs nothing otherwise.
static void OnGpuStageChange(projectm_perf_gpu_stage stage, void* /*userData*/)
{
    js_perf_gpu_enter_stage(static_cast<int>(stage));
}

// Notifies the host page that perf timer collection was enabled/disabled on
// `host` (EventHostHandle()), so it can show or hide the on-screen HUD. See
// html/projectm-perf.js.
//
// Every page callback in this file names its engine first (bundle 040+): two
// engines in one Module share these global names, and without the handle a
// listener cannot tell whose tier or frame it is hearing.
// clang-format off
EM_JS(void, js_perf_hud_set_enabled, (double host, int enabled), {
    const deliver = () => {
        if (typeof globalThis.pmSetPerfHudEnabled === 'function') {
            globalThis.pmSetPerfHudEnabled(host, !!enabled);
        }
    };
    const queue = Module['pmEventQueue'];
    if (queue) { queue.post(host, deliver); } else { deliver(); }
});
// clang-format on

// Reports one frame's worth of CPU/GPU timings to the host page. If
// globalThis.pmOnPerfFrame(stats) is defined (see html/projectm-perf.js), it is
// called with a stats object so the HUD and/or benchmark harness can consume it.
// `stats.host` is the engine that rendered the frame.
// clang-format off
EM_JS(void, js_perf_report_frame, (
    double host, double totalMs, double audioMs, double perFrameEvalMs, double perPixelEvalMs,
    double blurMs, double waveformsShapesMs, double compositeMs, double gpuMs, double fps,
    int shaderLinkPending,
    int perPixelEvalPath,
    double rhythmMs,
    double flashClampedFrames,
    int feedbackBuffers,
    double feedbackBytes,
    int raymarchWidth,
    int raymarchHeight,
    int raymarchSteps,
    int particles,
    int particlesOnGpu,
    int meshTriangles,
    int feedbackBits,
    double feedbackImageBytes
), {
    // The GPU readings belong to the context current now (this host's); the
    // handler runs after the frame, when another host's may be.
    const gpu = (Module.__pmPerfGpuByCtx && typeof GLctx !== 'undefined' && GLctx)
        ? Module.__pmPerfGpuByCtx.get(GLctx) : (Module.__pmPerfGpuWgpu || null);
    const gpuStages = {};
    (Module.__pmPerfGpuStageKeys || []).forEach((key, index) => {
        gpuStages[key] = (gpu && gpu.ext) ? gpu.lastStageMs[index] : -1;
    });
    const gpuFresh = !!(gpu && gpu.ext && gpu.fresh);
    const deliver = () => {
        if (typeof globalThis.pmOnPerfFrame !== 'function') {
            return;
        }
        globalThis.pmOnPerfFrame({
            host: host,
            totalMs: totalMs,
            audioMs: audioMs,
            // Onsets, tempo, beat phase and sections (the pm_* preset variables);
            // not part of audioMs.
            rhythmMs: rhythmMs,
            perFrameEvalMs: perFrameEvalMs,
            perPixelEvalMs: perPixelEvalMs,
            blurMs: blurMs,
            waveformsShapesMs: waveformsShapesMs,
            compositeMs: compositeMs,
            gpuMs: gpuMs,
            // Per-stage GPU time for the same resolved frame as gpuMs (they sum
            // to it), -1 each when there is no timer query or no result yet.
            // gpuFresh is true only on the frame whose call resolved a new GPU
            // frame: GPU results arrive a frame or two late and are repeated
            // until the next one, so a sampler must skip the repeats.
            ...gpuStages,
            gpuFresh: gpuFresh,
            fps: fps,
            shaderLinkPending: shaderLinkPending !== 0,
            // 'gpu' when the preset's per_pixel_* code was compiled into the warp
            // vertex shader, 'cpu' when the evaluator ran per vertex. perPixelEvalMs
            // covers different work in the two cases, so an A/B is only meaningful
            // between runs with the same value here.
            perPixelEvalPath: perPixelEvalPath ? 'gpu' : 'cpu',
            // Frames this engine's flash limiter clamped since it was enabled
            // (refreshed about twice a second), -1 while the limiter is off.
            flashClampedFrames: flashClampedFrames,
            // Feedback buffers allocated besides Milkdrop's own ([pm_ext] feedback_count)
            // and their memory. 0 while the governor caps them.
            feedbackBuffers: feedbackBuffers,
            feedbackBytes: feedbackBytes,
            // The raymarch pass's size and loop bound ([pm_ext] raymarch_shader_), 0 without one.
            raymarchWidth: raymarchWidth,
            raymarchHeight: raymarchHeight,
            raymarchSteps: raymarchSteps,
            // Particles simulated ([pm_ext] particles_N_), and those whose equations run on the GPU.
            particles: particles,
            particlesOnGpu: particlesOnGpu,
            // Triangles of the mesh layers ([pm_ext] mesh_N_).
            meshTriangles: meshTriangles,
            // Bits per channel of the running preset's feedback loop (8 or 16), and the memory of
            // every image that follows it (?feedback=).
            feedbackBits: feedbackBits,
            feedbackImageBytes: feedbackImageBytes,
        });
    };
    const queue = Module['pmEventQueue'];
    if (queue) { queue.post(host, deliver); } else { deliver(); }
});
// clang-format on

// =============================================================================
// Adaptive quality governor v2 (see docs/PERFORMANCE.md, issue #178)
//
// Original Milkdrop holds 60 FPS and lets quality settings absorb load
// instead of letting the frame rate drop. v1 only stepped per-pixel mesh
// resolution between two tiers. v2 steps three fill-cost axes together, in
// lockstep, per tier, because mesh-only stepping does not recover FPS on
// fill-bound (fullscreen-pass-heavy) devices:
//
//   - Per-pixel mesh resolution (perPixelEvalMs cost)
//   - Blur level cap (blurMs / fullscreen blur pass cost, see BlurTexture)
//   - Internal render scale (gpuMs fill-rate cost: canvas backing-store
//     resolution vs. its unchanged CSS display size — see
//     html/projectm-fps-governor.js / syncCanvasSize() for how the JS host
//     applies this by shrinking canvas.width/height while leaving
//     canvas.style.width/height alone, letting the browser's own
//     bitmap-to-CSS-box scaling do the "present upscale" for free)
//
// Tuning (see PR description for rationale):
//   - Budget = 1000 / targetFps ms (default targetFps = 60 -> ~16.7ms).
//   - Step DOWN a tier after kOverBudgetFrameThreshold consecutive frames
//     that take longer than kOverBudgetRatio * budget.
//   - Step UP a tier after kUnderBudgetFrameThreshold consecutive frames
//     that take less than kUnderBudgetRatio * budget.
//   - Frames rendered while a preset is being prepared count normally: the
//     preparation runs on the host's prepare thread and the render loop keeps
//     going. The frame that activates the new preset carries its GL compile
//     and link, so it and the kPostLoadGraceFrames frames after it are
//     excluded from the over/under-budget counters (ActivatePreparedPreset()
//     starts the grace), and a single slow preset compile cannot trigger a
//     permanent downgrade.
// =============================================================================

// (g_governorEnabled / g_targetFps / g_qualityTier / g_qualityTierInitialized /
// g_overBudgetFrames / g_underBudgetFrames / g_postLoadGraceFrames
// are now per-host WasmHost members mapped to macros at the top of this file.)

constexpr double kOverBudgetRatio = 1.3;       //!< Step down once frame time exceeds 1.3x budget...
constexpr int kOverBudgetFrameThreshold = 15;  //!< ...for this many consecutive frames (~0.25s @ 60fps).
constexpr double kUnderBudgetRatio = 0.8;      //!< Step back up once frame time is under 0.8x budget...
constexpr int kUnderBudgetFrameThreshold = 90; //!< ...for this many consecutive frames (~1.5s @ 60fps).
constexpr int kMaxQualityTier = 2;             //!< Highest (lowest-quality) tier index.

struct QualityTierSettings {
    size_t meshWidth;
    size_t meshHeight;
    int32_t maxBlurLevel;           //!< -1 = uncapped, else BlurTexture::BlurLevel (0-3). See ProjectM::SetMaxBlurLevel().
    double renderScale;             //!< Internal render scale applied by the JS host (1.0 = full resolution).
    double blurResolutionScale;     //!< Extra blur-texture downscale (issue #177 item 3), see ProjectM::SetBlurResolutionScale().
    double raymarchResolutionScale; //!< Size of the [pm_ext] raymarch pass, see ProjectM::SetRaymarchResolutionScale().
    int32_t maxFeedbackBuffers;     //!< Cap on [pm_ext] feedback_count, see ProjectM::SetMaxFeedbackBuffers().
    bool floatFeedback;             //!< Whether set_feedback_precision(16) is honoured, see ProjectM::SetFeedbackPrecision().
};

// Ordered high -> low quality. Mesh, blur cap, render scale, and blur resolution scale
// step together per tier so a single "reduce quality" decision cuts cost on all fill/
// eval axes at once, matching how the governor's hysteresis (see UpdateQualityGovernor())
// already treats tier transitions as a single atomic step.
//
// blurResolutionScale is intentionally more aggressive than renderScale at the same
// tier: blur is a low-frequency effect, so it tolerates more downscaling than the main
// scene without a visible quality loss (issue #177's "downscale early blur levels more
// aggressively" coordination point with this governor).
//
// maxFeedbackBuffers only drops at the lowest tier: a preset's extra buffers hold its state, and
// they start from black again when they come back. floatFeedback goes with it, and the engine
// applies that one at the next preset: converting a running preset's images would be visible.
constexpr QualityTierSettings kQualityTiers[kMaxQualityTier + 1] = {
    {80, 60, -1, 1.00, 1.00, 1.00, 4, true}, // tier 0: high    - uncapped blur, full resolution
    {64, 48, 2, 0.75, 0.60, 0.50, 4, true},  // tier 1: regular - cap at Blur2, 0.75x render / 0.6x blur-texture / 0.5x raymarch scale
    {48, 36, 1, 0.50, 0.40, 0.25, 1, false}, // tier 2: low     - cap at Blur1, 0.5x render / 0.4x blur-texture / 0.25x raymarch scale, only Milkdrop's feedback buffer, in 8 bits
};

// Notifies the host page when the governor changes the quality tier, so the
// UI can reflect it (e.g. show a "reduced quality" indicator).
// clang-format off
EM_JS(void, js_governor_report_tier, (double host, int tier), {
    const deliver = () => {
        if (typeof globalThis.pmOnGovernorTierChange === 'function') {
            globalThis.pmOnGovernorTierChange(host, tier);
        }
    };
    const queue = Module['pmEventQueue'];
    if (queue) { queue.post(host, deliver); } else { deliver(); }
});
// clang-format on

// Notifies the host page of the tier's internal render scale (1.0/0.75/0.5), so
// it can shrink the canvas backing store while keeping its CSS display size fixed
// (see html/projectm-fps-governor.js and syncCanvasSize() in html/context/render.js).
// This is a *push* notification; get_governor_render_scale() below is the pull
// counterpart for late-binding hosts.
// clang-format off
EM_JS(void, js_governor_report_render_scale, (double host, double scale), {
    const deliver = () => {
        if (typeof globalThis.pmOnGovernorRenderScaleChange === 'function') {
            globalThis.pmOnGovernorRenderScaleChange(host, scale);
        }
    };
    const queue = Module['pmEventQueue'];
    if (queue) { queue.post(host, deliver); } else { deliver(); }
});
// clang-format on

// Notifies the host page of the tier's blur-level cap, mainly for HUD/telemetry.
// The actual clamping is applied purely in C++ via ProjectM::SetMaxBlurLevel(); no
// JS action is required for the cap to take effect.
// clang-format off
EM_JS(void, js_governor_report_blur_cap, (double host, int cap), {
    const deliver = () => {
        if (typeof globalThis.pmOnGovernorBlurCapChange === 'function') {
            globalThis.pmOnGovernorBlurCapChange(host, cap);
        }
    };
    const queue = Module['pmEventQueue'];
    if (queue) { queue.post(host, deliver); } else { deliver(); }
});
// clang-format on

// What the page asked for, unless the governor's tier is one that cannot afford it.
static void ApplyFeedbackPrecision(WasmHost& H)
{
    const bool allowed = !H.qualityTierInitialized || !H.governorEnabled ||
                         kQualityTiers[std::max(0, std::min(kMaxQualityTier, H.qualityTier))].floatFeedback;
    projectm_set_feedback_precision(H.appData.projectm_engine, allowed ? H.engineSettings.feedbackPrecision : PROJECTM_FEEDBACK_8BIT);
}

// The tier's limits inside the engine: no page involvement, and to be set again on a new engine.
static void ApplyEngineLimits(WasmHost& H, const QualityTierSettings& settings)
{
    projectm_handle pm = H.appData.projectm_engine;
    projectm_set_max_blur_level(pm, settings.maxBlurLevel);
    projectm_set_blur_resolution_scale(pm, static_cast<float>(settings.blurResolutionScale));
    projectm_set_max_feedback_buffers(pm, settings.maxFeedbackBuffers);
    projectm_set_raymarch_resolution_scale(pm, static_cast<float>(settings.raymarchResolutionScale));
    ApplyFeedbackPrecision(H);
}

static void ApplyQualityTier(WasmHost& H, int tier)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_qualityTier = H.qualityTier;
    tier = std::max(H.qualityTierCeiling, std::min(kMaxQualityTier, tier));
    g_qualityTier = tier;
    const QualityTierSettings& settings = kQualityTiers[tier];
    projectm_set_mesh_size(pm, settings.meshWidth, settings.meshHeight);
    // The tier now owns the mesh size; a re-created engine should get it back.
    H.engineSettings.meshSize = std::make_pair(settings.meshWidth, settings.meshHeight);
    ApplyEngineLimits(H, settings);
    const double host = EventHostHandle(H);
    PostEvent([&] {
        js_governor_report_tier(host, tier);
        js_governor_report_render_scale(host, settings.renderScale);
        js_governor_report_blur_cap(host, settings.maxBlurLevel);
    });
}

void ReapplyQualityTierLimits(WasmHost& H)
{
    if (!H.appData.projectm_engine)
    {
        return;
    }
    if (!H.qualityTierInitialized)
    {
        ApplyFeedbackPrecision(H);
        return;
    }
    ApplyEngineLimits(H, kQualityTiers[std::max(0, std::min(kMaxQualityTier, H.qualityTier))]);
}

// Resets the consecutive over/under-budget frame counters. Called whenever
// the governor's configuration changes or a tier transition happens, so a
// single step doesn't immediately trigger another one based on stale counts.
void ResetGovernorCounters(WasmHost& H)
{
    auto& g_overBudgetFrames = H.overBudgetFrames;
    auto& g_underBudgetFrames = H.underBudgetFrames;
    g_overBudgetFrames = 0;
    g_underBudgetFrames = 0;
}

// Evaluates one frame's wall-clock time against the budget and steps the
// quality tier up or down if warranted. No-op if the governor is disabled or
// the frame falls within the post-load grace period.
void UpdateQualityGovernor(WasmHost& H, double frameMs)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_postLoadGraceFrames = H.postLoadGraceFrames;
    auto& g_governorEnabled = H.governorEnabled;
    auto& g_targetFps = H.targetFps;
    auto& g_qualityTier = H.qualityTier;
    auto& g_qualityTierInitialized = H.qualityTierInitialized;
    auto& g_overBudgetFrames = H.overBudgetFrames;
    auto& g_underBudgetFrames = H.underBudgetFrames;
    // renderLoop() calls this for every started host, including one whose
    // engine is gone (context lost, mid-rebind).
    if (!pm)
    {
        return;
    }
    if (!g_qualityTierInitialized)
    {
        size_t width = 0;
        size_t height = 0;
        projectm_get_mesh_size(pm, &width, &height);
        // Find the lowest tier whose mesh width is still >= the current mesh width,
        // so startup syncs to whatever html/projectm-mesh-quality.js already applied
        // (tiers are ordered high -> low, so this picks the first tier at or below it).
        g_qualityTier = 0;
        for (int tier = kMaxQualityTier; tier >= 0; tier--)
        {
            if (width <= kQualityTiers[tier].meshWidth)
            {
                g_qualityTier = tier;
                break;
            }
        }
        g_qualityTierInitialized = true;
    }

    if (g_postLoadGraceFrames > 0)
    {
        g_postLoadGraceFrames--;
        return;
    }

    if (!g_governorEnabled)
    {
        return;
    }

    // A ceiling set before the first frame (or above the tier the mesh size
    // started at) applies as soon as the governor runs.
    if (g_qualityTier < H.qualityTierCeiling)
    {
        ApplyQualityTier(H, H.qualityTierCeiling);
        ResetGovernorCounters(H);
        return;
    }

    const double budgetMs = 1000.0 / static_cast<double>(g_targetFps > 0 ? g_targetFps : 60);

    if (frameMs > budgetMs * kOverBudgetRatio)
    {
        g_overBudgetFrames++;
        g_underBudgetFrames = 0;
    }
    else if (frameMs < budgetMs * kUnderBudgetRatio)
    {
        g_underBudgetFrames++;
        g_overBudgetFrames = 0;
    }
    else
    {
        g_overBudgetFrames = 0;
        g_underBudgetFrames = 0;
    }

    if (g_overBudgetFrames >= kOverBudgetFrameThreshold && g_qualityTier < kMaxQualityTier)
    {
        ApplyQualityTier(H, g_qualityTier + 1);
        ResetGovernorCounters(H);
    }
    else if (g_underBudgetFrames >= kUnderBudgetFrameThreshold && g_qualityTier > H.qualityTierCeiling)
    {
        ApplyQualityTier(H, g_qualityTier - 1);
        ResetGovernorCounters(H);
    }
}

namespace WasmApi {
// Sets the target FPS used both as the preset "fps" hint (projectm_set_fps)
// and as the adaptive quality governor's frame budget reference
// (1000 / target_fps). See html/projectm-fps-governor.js.
void set_target_fps(WasmHost& H, int fps)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_targetFps = H.targetFps;
    if (fps <= 0)
    {
        fps = 60;
    }
    g_targetFps = fps;
    if (pm)
    {
        projectm_set_fps(pm, fps);
    }
    ResetGovernorCounters(H);
    return;
}

// Enables/disables the adaptive quality governor (see UpdateQualityGovernor
// above). Disabling does not change the current quality tier, it just stops
// further automatic adjustments.
void set_quality_governor(WasmHost& H, bool enabled)
{
    auto& g_governorEnabled = H.governorEnabled;
    g_governorEnabled = enabled != 0;
    if (H.appData.projectm_engine)
    {
        ApplyFeedbackPrecision(H);
    }
    ResetGovernorCounters(H);
    return;
}

// Caps how far up the governor may step: `tier` is the best tier it may choose
// (0 = no cap, up to kMaxQualityTier). A running governor above the new ceiling
// steps down to it at once; a disabled one keeps its tier until it is enabled.
// Set by the page's context profile (`battery` sets 1; docs/EMSCRIPTEN.md
// "Context profiles").
void set_quality_tier_ceiling(WasmHost& H, int tier)
{
    H.qualityTierCeiling = std::max(0, std::min(kMaxQualityTier, tier));
    if (H.appData.projectm_engine && H.governorEnabled && H.qualityTierInitialized &&
        H.qualityTier < H.qualityTierCeiling)
    {
        ApplyQualityTier(H, H.qualityTierCeiling);
    }
    ResetGovernorCounters(H);
}

int get_quality_tier_ceiling(WasmHost& H)
{
    return H.qualityTierCeiling;
}

// Returns the governor's current quality tier (0 = high/80x60, 1 = regular/64x48,
// 2 = low/48x36). See kQualityTiers.
int get_quality_tier(WasmHost& H)
{
    auto& g_qualityTier = H.qualityTier;
    return g_qualityTier;
}

// Returns the current tier's internal render scale (1.0/0.75/0.5). Pull
// counterpart to the js_governor_report_render_scale() push notification, for
// hosts that bind pmOnGovernorRenderScaleChange after the governor already
// initialized its starting tier.
double get_governor_render_scale(WasmHost& H)
{
    auto& g_qualityTier = H.qualityTier;
    return kQualityTiers[std::max(0, std::min(kMaxQualityTier, g_qualityTier))].renderScale;
}

// Returns the current tier's blur-level cap (-1 = uncapped, else 0-3). See
// ProjectM::MaxBlurLevel().
int get_governor_blur_cap(WasmHost& H)
{
    auto& g_qualityTier = H.qualityTier;
    return kQualityTiers[std::max(0, std::min(kMaxQualityTier, g_qualityTier))].maxBlurLevel;
}

// Bits per channel of the feedback loop, for the presets loaded from now on (projectm_set_feedback_precision()):
// 0 (the build's default), 8 or 16. The governor's lowest tier holds it at 8 while the governor
// runs. Remembered across engine re-creation, so it may be set before init().
bool set_feedback_precision(WasmHost& H, int bits)
{
    if (bits != PROJECTM_FEEDBACK_AUTO && bits != PROJECTM_FEEDBACK_8BIT && bits != PROJECTM_FEEDBACK_16BIT)
    {
        return false;
    }
    H.engineSettings.feedbackPrecision = bits;
    if (H.appData.projectm_engine)
    {
        ApplyFeedbackPrecision(H);
    }
    return true;
}

// What set_feedback_precision() was last given, whatever the governor makes of it.
int get_feedback_precision(WasmHost& H)
{
    return H.engineSettings.feedbackPrecision;
}

// What the running preset uses: 8 or 16, 0 before the first one.
int get_feedback_bits(WasmHost& H)
{
    projectm_feedback_stats stats{};
    stats.struct_size = sizeof(stats);
    if (!H.appData.projectm_engine || !projectm_get_feedback_stats(H.appData.projectm_engine, &stats))
    {
        return 0;
    }
    return static_cast<int>(stats.active_bits);
}

// Toggles the frame-time profiling HUD/benchmark instrumentation. When
// enabled, CPU timers (libprojectM's projectm_perf API) and, if available,
// WebGL GPU timer queries (whole frame and per stage) are collected each frame and reported to the host
// page via js_perf_report_frame()/globalThis.pmOnPerfFrame. See
// docs/PERFORMANCE.md and html/projectm-perf.js.
void set_perf_hud(WasmHost& H, int enabled)
{
    auto& g_perfHudEnabled = H.perfHudEnabled;
    g_perfHudEnabled = enabled != 0;
    projectm_perf_set_enabled(g_perfHudEnabled);
    // Per-stage GPU timing (js_perf_gpu_enter_stage()). Process-global like the
    // perf timers themselves; each call lands on whichever host is rendering.
    projectm_perf_set_gpu_stage_callback(g_perfHudEnabled ? &OnGpuStageChange : nullptr, nullptr);
    PostEvent([&] { js_perf_hud_set_enabled(EventHostHandle(H), enabled); });
    return;
}

// OpenMP introspection for benchmark reports and runtime verification.
// See docs/PERFORMANCE.md and projectm_perf_get_openmp_info().
int get_omp_enabled()
{
    projectm_perf_openmp_info info{};
    projectm_perf_get_openmp_info(&info);
    return info.compiled_enabled ? 1 : 0;
}

int get_omp_max_threads()
{
    projectm_perf_openmp_info info{};
    projectm_perf_get_openmp_info(&info);
    return info.max_threads;
}

// Current libomp blocktime in ms: how long a helper thread spin-waits after a
// parallel region before it is allowed to sleep.
//
// This is the audio-regression probe. libomp defaults to 200 ms, which is
// ~12 frame periods at 60 fps, so the helpers never sleep and permanently
// occupy their cores — starving the page's AudioWorklet (see the rationale on
// ConfigureWasmOpenMPThreadCount() in projectM_emscripten.cpp). A deployed
// bundle carrying that fix reports 0 here; one without it reports 200.
//
// Returns -1 when built without OpenMP, or with a runtime that has no
// kmp_get_blocktime() — both mean "no libomp spin-wait to worry about".
int get_omp_blocktime()
{
// KMP_VERSION_MAJOR, not __KAI_KMPC_CONVENTION: libomp's omp.h #undefs the
// latter at the end of the header, so gating on it always reported -1 ("no
// libomp") even in bundles that link libomp. See ConfigureWasmOpenMPThreadCount()
// in projectM_emscripten.cpp.
#if defined(_OPENMP) && defined(KMP_VERSION_MAJOR)
    return kmp_get_blocktime();
#else
    return -1;
#endif
}

// Returns omp_get_num_threads() from inside a short parallel region so
// benchmarks can confirm worker threads are actually spawned (not just compiled).
int get_omp_thread_count_in_parallel()
{
    int observed = 1;
#pragma omp parallel
    {
#pragma omp single
        observed = omp_get_num_threads();
    }
    return observed;
}
} // namespace WasmApi
