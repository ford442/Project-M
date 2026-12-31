// Shared types for ProjectMContext (@projectm/types/context). Types only — the
// real ProjectMContext class and createProjectMContext() live in
// html/projectm-context.ts, which imports these shapes, as do the JSDoc modules
// (`@typedef {import('@projectm/types/context').ProjectMContextOptions}`) and
// packages/web. Do not add a `declare class ProjectMContext` stub here: that
// duplicates the real implementation and drifts silently (Epic #163).

import type { ContextAttributeFlagName, ContextBackend, ContextPowerPreference } from './context-fields.ts';

export type ProjectMAudioSource = 'element' | 'external' | 'none';

export type ProjectMAudioSourceActive = 'none' | 'element' | 'external' | 'worklet';

export interface ProjectMAudioSourceStatus {
    activeSource: ProjectMAudioSourceActive;
    streamEnabled: boolean;
    externalEnabled: boolean;
    workletAllowed: boolean;
}

export type ProjectMMeshQuality = 'auto' | 'high' | 'low';

/**
 * Where rendering happens.
 *
 * `'auto'` (the default) asks isRenderWorkerEnabled() — which says yes unless
 * the page opted out with `?renderWorker=0` — and falls back to `'main'` on its
 * own when the browser cannot provide an OffscreenCanvas render worker.
 * `'worker'` demands the worker and fails start() if it cannot have it, which
 * is what a parity test wants. `'main'` pins rendering to this thread.
 */
export type ProjectMRenderTopology = 'auto' | 'worker' | 'main';

/**
 * When the playlist moves on (`projectm-4/rhythm.h`): after the preset duration,
 * every `presetSwitchBars` bars, or on the first downbeat after a detected
 * section change. The musical policies fall back to the timer while the tempo
 * is not known.
 */
export type ProjectMPresetSwitchPolicy = 'timer' | 'bars' | 'section';

/** Musical-time events delivered by `ProjectMContext.on()`. */
export type ProjectMRhythmEventType = 'beat' | 'bar' | 'section';

/** Tempo and phase of the most recent frame, from `ProjectMContext.getRhythmInfo()`. */
export interface ProjectMRhythmInfo {
    /** Beats per minute, 0 while the tracker is not confident. */
    bpm: number;
    /** 0..1, 0 = the beat. */
    beatPhase: number;
    /** 0..1 over a four-beat bar, 0 = downbeat. */
    barPhase: number;
    /** 0..1. */
    confidence: number;
    /** Beats counted since the engine started. */
    beatIndex: number;
    /** Section index. */
    section: number;
}

/**
 * How a frame reaches the canvas. `'browser'` (the default): the browser
 * presents the drawing buffer whenever it composites the page. `'manual'`: the
 * canvas changes only when the engine commits a frame — once per rendered
 * frame, after the compositor — so an offline export ticking a deterministic
 * clock gets exactly one presented frame per tick. Same as
 * `explicitSwapControl: true`, and needs the same bundle (linked with
 * `PROJECTM_WASM_EXPLICIT_SWAP=1`); any other bundle fails start() with init code 9.
 */
export type ProjectMPresentMode = 'browser' | 'manual';

/**
 * Which graphics API to draw with, i.e. which bundle to load:
 *
 * - `'webgl'` (the default): the WebGL 2 bundle.
 * - `'auto'`: the WebGPU bundle when the browser gives out a WebGPU adapter and
 *   this version has a WebGPU build, else the WebGL 2 one.
 * - `'webgpu'`: the same choice, and falling back is logged as a warning.
 *
 * `contextSnapshot.backend` says which one a started context got. See
 * docs/EMSCRIPTEN.md "The webgpu flavor".
 */
export type ProjectMGpu = 'webgl' | 'webgpu' | 'auto';

/** Settings of the temporal flash limiter; see `ProjectMContextOptions.flashLimit`. */
export interface ProjectMFlashLimitOptions {
    /**
     * Span of mean relative luminance (0..1) the presented frames may cover within
     * the limiter's ~1/3 s memory, which also caps every frame-to-frame step.
     * Default 0.06. See docs/FLASH_LIMITER.md.
     */
    threshold?: number;
}

/** The flash limiter's state, from `ProjectMContext.getFlashLimitStats()`. */
export interface ProjectMFlashLimitStats {
    enabled: boolean;
    threshold: number;
    /** Frames blended toward the previous one since the limiter was enabled. */
    clampedFrames: number;
}

/**
 * What the engine negotiated with WebGL when it created this context's canvas
 * context, from `ProjectMContext.contextSnapshot`. It reports; it requests
 * nothing — the context attributes are the ones passed at start (`antialias`,
 * `depth`, `fboPrecision`, …).
 */
export interface ProjectMContextSnapshot {
    /** `EXT_color_buffer_float`: float (RGBA16F / RGBA32F) render targets are available. */
    readonly floatColorBuffer: boolean;
    /** `EXT_float_blend`: blending into RGBA32F targets is available. */
    readonly floatBlend: boolean;
    /** `WEBGL_lose_context` was present on the context, so a loss can be simulated. */
    readonly loseContext: boolean;
    /**
     * The dual-FBO colour format in use: 0 RGBA16F, 1 RGBA32F, 2 RGBA8 (the
     * `fboPrecision` numbering). Differs from the requested `fboPrecision` when
     * the GPU cannot do it, e.g. 0 or 2 where `floatColorBuffer` is false and 1
     * was asked for.
     */
    readonly fboFormat: 0 | 1 | 2;
    readonly fboFormatName: 'RGBA16F' | 'RGBA32F' | 'RGBA8';
    /**
     * Every WebGL extension the engine enabled on this context, from its fixed
     * allow-list (nothing else is on). Null on bundles from before the
     * allow-list, which enabled everything the browser offered.
     */
    readonly extensions: readonly string[] | null;
    /**
     * The attributes the WebGL context really has, read back with
     * `getContextAttributes()` when it was created. Null on bundles that predate
     * reporting them.
     */
    readonly attributes: ProjectMContextAttributes | null;
    /**
     * Requested vs effective: where {@link attributes} differ from the options
     * this context was started with. Empty when they agree (or cannot be
     * compared). A browser may not offer `antialias` or `desynchronized`;
     * anything else means the canvas could not be given a context of its own.
     */
    readonly mismatches: readonly ProjectMContextAttributeMismatch[];
    /**
     * The snapshot layout the bundle reported: 1 for a bundle from before
     * `get_context_snapshot_ext()` (nine attribute bits, no backend), 2 after.
     */
    readonly version: 1 | 2;
    /** What the bundle draws with. `'webgl'` on a version-1 bundle. */
    readonly backend: ContextBackend;
}

/** The context limits the engine read when it created the context (`get_context_limit()`). */
export interface ProjectMContextLimits {
    /** `MAX_TEXTURE_SIZE`. */
    readonly maxTextureSize: number;
    /** `MAX_RENDERBUFFER_SIZE`: the largest drawing buffer the canvas can have. */
    readonly maxRenderbufferSize: number;
    /** `MAX_SAMPLES`: the most MSAA samples a render target can have (0 when unknown). */
    readonly maxSamples: number;
}

/**
 * Everything the engine negotiated with WebGL, as one capability set, from
 * `ProjectMContext.contextCaps`: read once when the context is created, so
 * nothing needs to probe a context of its own. Fields a bundle cannot report
 * are null.
 */
export interface ProjectMContextCaps {
    /** The WebGL extensions the engine enabled; null on bundles from before the allow-list. */
    readonly extensions: readonly string[] | null;
    /** `EXT_color_buffer_float`: RGBA16F / RGBA32F render targets. */
    readonly floatColorBuffer: boolean;
    /** `EXT_color_buffer_half_float`: RGBA16F render targets. */
    readonly halfFloatColorBuffer: boolean;
    /** `OES_texture_float_linear`: RGBA32F filters linearly. */
    readonly floatLinear: boolean;
    /** `EXT_float_blend`: blending into RGBA32F targets. */
    readonly floatBlend: boolean;
    /** `EXT_texture_filter_anisotropic`. */
    readonly textureFilterAnisotropic: boolean;
    /** `KHR_parallel_shader_compile`: shader links complete off the render thread. */
    readonly parallelShaderCompile: boolean;
    /** `WEBGL_lose_context`: a loss can be simulated. */
    readonly loseContext: boolean;
    /**
     * `EXT_disjoint_timer_query_webgl2` is offered, so the perf HUD can time the
     * GPU. Offered, not enabled: the HUD enables it when it starts timing.
     */
    readonly timerQuery: boolean | null;
    readonly maxTextureSize: number | null;
    /** The canvas backing store is clamped to this (syncCanvasSize()). */
    readonly maxRenderbufferSize: number | null;
    readonly maxSamples: number | null;
    /** The dual-FBO colour format in use, as in {@link ProjectMContextSnapshot.fboFormat}. */
    readonly fboFormat: 0 | 1 | 2;
    readonly fboFormatName: 'RGBA16F' | 'RGBA32F' | 'RGBA8';
    /** The attributes the context really has; null on bundles that predate reporting them. */
    readonly attributes: ProjectMContextAttributes | null;
}

/**
 * WebGL context attributes, by the option names they are requested with: one
 * boolean per flag of cmake/WasmContextManifest.json (`contextAlpha` is the
 * WebGL `alpha` attribute; `explicitSwapControl` is Emscripten's, honoured as
 * requested or start() fails with init code 9; `xrCompatible` is always false
 * before #288), plus the power preference.
 */
export type ProjectMContextAttributes = {
    readonly [K in ContextAttributeFlagName]: boolean;
} & {
    readonly powerPreference: ContextPowerPreference;
};

/** One attribute the context does not have as requested. */
export interface ProjectMContextAttributeMismatch {
    readonly attribute: keyof ProjectMContextAttributes;
    readonly requested: boolean | string;
    readonly effective: boolean | string;
}

/** Options of `ProjectMContext.captureFrame()`. */
export interface ProjectMCaptureFrameOptions {
    /**
     * Render the frame to capture now (one `render_frame()`, i.e. one tick of a
     * deterministic clock) instead of waiting for the render loop to draw it. For
     * offline export with the render loop paused; on a running loop it renders an
     * extra frame. Default false.
     */
    renderFrame?: boolean;
    /** Give up (reject) when no frame arrived within this many ms. Default 5000. */
    timeoutMs?: number;
}

/**
 * One presented frame, read back by `ProjectMContext.captureFrame()`: the
 * drawing buffer's RGBA8 pixels, top row first, `width * height * 4` bytes —
 * `new ImageData(frame.data, frame.width, frame.height)` takes it as is.
 */
export interface ProjectMCapturedFrame {
    width: number;
    height: number;
    data: Uint8ClampedArray;
    /** The engine's rendered-frame count right after this frame. */
    frameIndex: number;
}

/**
 * Anything `updateTexture()` can take a frame from: a `<video>` (a camera
 * stream or a file), a canvas, an image, an `ImageBitmap` or `VideoFrame`, or
 * RGBA8 pixels (`ImageData`, or `{ width, height, data }` with `data` top row
 * first).
 */
export type ProjectMLiveTextureSource =
    | CanvasImageSource
    | ImageData
    | { width: number; height: number; data: Uint8Array | Uint8ClampedArray };

export interface ProjectMRegisterTextureOptions {
    /**
     * Resize the texture to each frame's size (capped by `maxSize`) instead of
     * scaling frames to the size registered. Lets a page register a 1x1
     * placeholder before its presets load and size it once the camera answers.
     */
    followSource?: boolean;
}

export interface ProjectMUpdateTextureOptions {
    /**
     * Cap on the long side of a texture that follows its source, in pixels.
     * Default 1024; the engine's limit is 8192.
     */
    maxSize?: number;
}

export interface ProjectMErrorDetail {
    /**
     * The engine's init code (docs/EMSCRIPTEN.md), `-1` for any other failure,
     * or `-2` (`PRESET_SWITCH_FAILED`) for a preset that failed to load while
     * the engine keeps running.
     */
    code: number;
    message: string;
    error?: unknown;
}

/** Options of `ProjectMContext.mashup()`. */
export interface ProjectMMashupOptions {
    /** The same seed and collection give the same preset (before any retry). */
    seed?: number;
    /** A recipe from an earlier result or a `?mashup=` link: show that one. */
    recipe?: string;
    /** `mashup_corpus.json`. Default: next to the WASM bundle. */
    corpusUrl?: string;
    /** Where the collection's presets are fetched from, tried in order. */
    presetBases?: (base: string) => string[];
}

/** A mash-up that `ProjectMContext.mashup()` showed. */
export interface ProjectMMashup {
    name: string;
    seed: number;
    /** The preset each part came from. */
    donors: { slot: 'general' | 'motion' | 'waves' | 'warp' | 'comp' | 'ext'; base: string; file: string }[];
    /** Pass it to `mashup({ recipe })` for the same preset; null if the collection changed. */
    recipe: string | null;
    /** The preset itself, as a `.milk` file. */
    text: string;
}

export interface ProjectMPresetDetail {
    name: string;
    path?: string;
    text?: string;
}

/**
 * A named set of context attributes and a governor ceiling, for what the
 * context is for (`contextProfile`, `?profile=`). Explicit attribute options
 * win over the profile. See docs/EMSCRIPTEN.md "Context profiles".
 *
 * | profile       | powerPreference  | antialias | desynchronized | fboPrecision | feedbackPrecision | governor ceiling |
 * |---------------|------------------|-----------|----------------|--------------|-------------------|------------------|
 * | `quality`     | high-performance | off       | off            | half         | 16                | 0 (none)         |
 * | `balanced`    | high-performance | off       | off            | half         | auto              | 0 (none)         |
 * | `battery`     | low-power        | off       | off            | byte         | 8                 | 1                |
 * | `low-latency` | high-performance | off       | on             | half         | auto              | 0 (none)         |
 */
export type ProjectMContextProfile = 'quality' | 'balanced' | 'battery' | 'low-latency';

/**
 * Bits per channel of the images a preset's feedback loop reads and writes. `16` is
 * half float: trails fade to black instead of stopping at a dark grey, and slow
 * gradients do not band, for twice the memory and bandwidth. Devices that cannot
 * render to half float use 8. `'auto'` is the build's default, today 8.
 */
export type ProjectMFeedbackPrecision = 'auto' | 8 | 16;

export interface ProjectMContextOptions {
    /**
     * Primary render canvas. Prefer passing the element; ProjectMContext assigns a
     * unique id when missing and passes `#id` to WASM (`init_with_canvases`).
     * Legacy hosts may still use a page-global `#mcanvas`.
     */
    canvas: HTMLCanvasElement;
    /**
     * Secondary display canvas (black underlay / flipped composite). Optional for
     * hosts that only need the WebGL surface; when omitted, resize skips it.
     * Legacy default id is `#scanvas`.
     */
    secondaryCanvas?: HTMLCanvasElement | null;
    /**
     * Explicit CSS selectors for the WASM host. When omitted, derived from
     * `canvas.id` / `secondaryCanvas.id` (auto-assigned if needed).
     */
    primaryCanvasSelector?: string;
    secondaryCanvasSelector?: string;
    /** Element observed for resize / DPR sync. Defaults to the canvas parent. */
    container?: HTMLElement;
    /**
     * A projectM Module already booted by `bootProjectMSharedModule()`. When
     * set, this context does NOT boot its own Module; it creates a dedicated
     * engine instance inside the shared one via `create_host()` (#168 Phase B),
     * so several visualizers share one INITIAL_MEMORY reservation without
     * iframes. The shared Module is torn down by whoever booted it, not by this
     * context's `destroy()`. See docs/EMSCRIPTEN.md ("Multi-instance host state").
     */
    sharedModule?: import('./wasm-api.js').ProjectMModule | null;
    /** Override resolved WASM glue URL (absolute or site-relative). */
    wasmScriptUrl?: string;
    /**
     * Graphics API; see {@link ProjectMGpu}. Defaults to the page's `?gpu=`
     * (then its stored setting), else `'webgl'`. Not read for a
     * {@link sharedModule}, which is one bundle already.
     */
    gpu?: ProjectMGpu;
    /**
     * The WebGPU build's glue, for a host that names the bundle itself:
     * `wasmScriptUrl` is always the WebGL 2 one. When both are omitted the
     * build manifest names them.
     */
    webgpuWasmScriptUrl?: string;
    /**
     * Called with the reason when `gpu` asked for WebGPU and the context draws
     * with WebGL 2 instead. Informational: start() carries on.
     */
    onGpuFallback?: (reason: string) => void;
    /** Base URL for `resolveWasmScriptUrl()` when `wasmScriptUrl` is omitted. */
    wasmBaseUrl?: string;
    /**
     * Selectable host bundle version (`?wasm=` / picker). Forwarded to
     * `createProjectMModule({ wasmVersion })` so locateFile remaps smoke
     * artifact names to the chosen deploy tag. Ignored when `wasmScriptUrl`
     * alone is enough and the default bundle is intended.
     */
    wasmVersion?: string;
    /** Fail fast when COOP/COEP headers are missing. Default true. */
    requireCrossOriginIsolation?: boolean;
    meshQuality?: ProjectMMeshQuality;
    targetFps?: number;
    qualityGovernor?: boolean;
    /**
     * Enable near-black pixel transparency in the final blit. Also the default of
     * {@link contextAlpha}: a canvas created without an alpha channel cannot show
     * transparency, so a host that turns it on later with `setTransparent()` passes
     * `contextAlpha: true` up front.
     */
    transparent?: boolean;
    transparencyThreshold?: number;
    aspectCorrection?: boolean;
    /**
     * Hint for hosts compositing over non-black backgrounds (canvas CSS). Not
     * the WebGL alpha attribute — that is {@link contextAlpha}.
     */
    alpha?: boolean;
    /**
     * WebGL context attributes + dual-FBO precision, passed to the WASM host as
     * arguments of `create_host_with_config()` (#128 / #84 / #179 A5), on the
     * main thread and in the render worker alike. These replace the old `?aa=`
     * / `?capture=` / `?fboPrecision=` scraping the C++ side used to do; hosts
     * parse the query string and pass these instead (see `projectm-core.html`).
     * Each engine in a shared Module keeps its own attributes (#246).
     */
    /**
     * WebGL `alpha` attribute: an alpha channel in the drawing buffer. Defaults to
     * {@link transparent}. Off, the canvas is opaque and the page compositor draws
     * it without blending; on, the engine writes premultiplied alpha (opaque
     * pixels, or `(0, 0, 0, 0)` where transparency mode cuts one out).
     */
    contextAlpha?: boolean;
    /**
     * WebGL `premultipliedAlpha` (default true). Hosts that key on canvas
     * transparency with straight alpha turn it off.
     */
    premultipliedAlpha?: boolean;
    /**
     * Refuse a software WebGL renderer (SwiftShader, llvmpipe): start() fails
     * with init code 8 instead of running at a few frames per second. Default
     * false, so headless CI still starts; production hosts can opt in.
     */
    failIfMajorPerformanceCaveat?: boolean;
    /**
     * Manual present: the canvas shows a frame only when the engine commits it
     * (once per `render_frame()`, after the compositor). Needs a bundle linked
     * with `PROJECTM_WASM_EXPLICIT_SWAP=1`; any other bundle fails start() with
     * init code 9. Default false. The hook for offline video capture (#256 / #262).
     */
    explicitSwapControl?: boolean;
    /**
     * `'manual'` presents only frames the engine commits; see
     * {@link ProjectMPresentMode}. Default `'browser'`.
     */
    presentMode?: ProjectMPresentMode;
    /**
     * Temporal flash limiter (default off): blends a frame toward the previous one
     * when its mean luminance would change faster than the threshold allows, for
     * viewers sensitive to flashing. `true` uses the default threshold. Applied to
     * this context's engine before its first frame. Off, frames reach the canvas
     * exactly as without it. See docs/FLASH_LIMITER.md for what it does not cover.
     */
    flashLimit?: boolean | ProjectMFlashLimitOptions;
    /**
     * A named set of the attributes below plus a governor ceiling
     * ({@link ProjectMContextProfile}). It fills only the options left
     * undefined, so `contextProfile: 'battery', fboPrecision: 'half'` is the
     * battery profile with RGBA16F transitions. No profile: the defaults (the
     * same as `'balanced'`). The page shell reads it from `?profile=`.
     */
    contextProfile?: ProjectMContextProfile;
    /**
     * WebGL `desynchronized` hint: low-latency present that may bypass the
     * compositor (and tear). Live hosts only; default false.
     */
    desynchronized?: boolean;
    /**
     * HDR output on the WebGPU bundle (`gpu: 'webgpu'`): a 16-bit float Display P3 canvas
     * whose highlights go above the page's white. The rest of the picture stays as it is.
     * Only on a display and in a browser that have it, else the usual 8-bit canvas;
     * `contextSnapshot.attributes.hdrOutput` says which. Default false. See
     * docs/EMSCRIPTEN.md "HDR output".
     */
    hdrOutput?: boolean;
    /** Multisampled canvas (default false — #178; only sprite geometry benefits). */
    antialias?: boolean;
    /** Keep a stable back-buffer for screenshot/readback hosts (default false). */
    preserveDrawingBuffer?: boolean;
    /** GPU power hint (default 'high-performance'; mobile may want 'low-power'). */
    powerPreference?: 'default' | 'low-power' | 'high-performance';
    /**
     * Canvas depth attachment (default false — #246). Milkdrop's depth use lives
     * on preset FBOs; opt in only for user sprites that need canvas depth.
     */
    depth?: boolean;
    /** Canvas stencil attachment (default false — #246). */
    stencil?: boolean;
    /** Dual-FBO color precision (default 'half' = RGBA16F; 'high' = RGBA32F; 'byte' = RGBA8). */
    fboPrecision?: 'half' | 'high' | 'byte';
    /**
     * Precision of the presets' feedback loop ({@link ProjectMFeedbackPrecision}),
     * applied before the first preset. Unset: the profile's, or the build's default.
     * See docs/EMSCRIPTEN.md "Feedback precision".
     */
    feedbackPrecision?: ProjectMFeedbackPrecision;
    /**
     * How waves, shape outlines, motion vectors and dots are drawn. `'smooth'`, the default, is
     * anti-aliased and keeps their share of the canvas height above 1080 lines. `'classic'` is one
     * pixel wide on every canvas, as before; it is here to compare with and will be removed.
     * See docs/EMSCRIPTEN.md "Lines".
     */
    lines?: 'smooth' | 'classic';
    /** Widens or thins smooth lines and dots: 0.25 to 8, 1 by default. */
    lineScale?: number;
    /**
     * Render-path ablation switches (`?blurPath=copy`, `?copyPath=shader`,
     * `?perPixelEval=cpu`), handed to the WASM host with
     * `set_render_path_overrides()` before init — on either topology, since the
     * render worker cannot read the page URL itself. Defaults to the page's own
     * query string (`windowRef.location.search`).
     */
    renderPathOverrides?: import('./render-worker.ts').RenderPathOverrides;
    presetUrl?: string;
    presetLocked?: boolean;
    /** When the playlist switches presets. Default `'timer'`. */
    presetSwitchPolicy?: ProjectMPresetSwitchPolicy;
    /** Bars per preset (`'bars'`) or the shortest preset in bars (`'section'`). Default 16. */
    presetSwitchBars?: number;
    /**
     * Crossfade length in beats, resolved against the tempo when each crossfade
     * starts. While the tempo is unknown the duration in seconds applies.
     * Default 0: seconds only.
     */
    transitionBeats?: number;
    /** A known tempo (BPM) instead of the estimate, e.g. from track metadata. */
    rhythmHint?: number;
    /**
     * Audio output latency the beat clock compensates, in ms, or `'auto'` to
     * measure it from the AudioContext (re-measured every few seconds, since
     * the browser only knows it once audio runs). Default 0.
     */
    rhythmLatency?: number | 'auto';
    /** Added to the measured latency in `'auto'` mode ("tap to align"), ms. */
    rhythmLatencyNudge?: number;
    /** Quantise bar/section switches to phrases of this many bars (4, 8, 16). Default 0: off. */
    presetSwitchPhrase?: number;
    /** Hard cut on the first downbeat after each detected section change. */
    sectionHardCut?: boolean;
    audioSource?: ProjectMAudioSource;
    /** HTMLMediaElement or CSS selector when `audioSource` is `element`. */
    audioElement?: HTMLMediaElement | string;
    /** Origin allowlist for external PCM postMessage (opt-in; empty disables by default). */
    externalPcmOrigins?: string[];
    /** Fired when the exclusive audio-source policy changes (see AudioSourceRouter). */
    onAudioSourceChange?: (status: ProjectMAudioSourceStatus) => void;
    /**
     * An AudioContext the embedder owns, to build projectM's audio graph on
     * instead of creating one. Adopted when no graph exists yet; projectM never
     * closes it (it closes only the one it created, when the last context goes).
     */
    audioContext?: AudioContext;
    /**
     * Hold a Screen Wake Lock while the page is visible and its AudioContext
     * runs, so a playing visualizer does not dim. Defaults to true; false opts out.
     */
    wakeLock?: boolean;
    /** Reuse an existing {@link AudioSourceRouter} (e.g. legacy `projectm-core.html`). */
    audioRouter?: import('../../../html/projectm-audio-source-router.js').AudioSourceRouter;
    /**
     * Pins the devicePixelRatio the canvas is sized with. Omit it to follow the
     * window's live ratio (browser zoom, moving to another display).
     */
    devicePixelRatio?: number;
    documentRef?: Document;
    windowRef?: Window & typeof globalThis;
    onReady?: (context: import('../../../html/projectm-context.js').ProjectMContext) => void;
    onError?: (detail: ProjectMErrorDetail) => void;
    onPresetChanged?: (detail: ProjectMPresetDetail) => void;
    onFps?: (fps: number) => void;
    /** Where to render; see {@link ProjectMRenderTopology}. Defaults to `'auto'`. */
    renderTopology?: ProjectMRenderTopology;
    /**
     * Called when the render worker was wanted but could not be used, with the
     * reason, just before start() continues on the main thread. Purely
     * informational — the fallback is automatic.
     */
    onRenderWorkerFallback?: (reason: string) => void;
    /**
     * How long to wait for the render worker's 'ready' before giving up on it
     * and falling back to the main thread (or, with `renderTopology: 'worker'`,
     * rejecting start()). Defaults to 30 000 ms; the boot downloads and
     * compiles the bundle inside it.
     */
    renderWorkerBootTimeoutMs?: number;
}

/**
 * `ProjectMContextOptions` after defaults are applied in the constructor — the
 * shape of `ProjectMContext#options`. Keep the `Pick` list in sync with the
 * defaults object in projectm-context.js.
 */
export type ProjectMResolvedContextOptions = Required<
    Pick<
        ProjectMContextOptions,
        | 'requireCrossOriginIsolation'
        | 'meshQuality'
        | 'targetFps'
        | 'qualityGovernor'
        | 'transparent'
        | 'transparencyThreshold'
        | 'aspectCorrection'
        | 'alpha'
        | 'audioSource'
        | 'presetLocked'
        | 'renderTopology'
    >
> &
    ProjectMContextOptions;
