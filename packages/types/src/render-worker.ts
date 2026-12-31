// Message protocol shared by the OffscreenCanvas render worker
// (html/projectm-render-worker.ts) and its main-thread bridge
// (html/projectm-render-worker-host.ts).
//
// Types only (@projectm/types/render-worker). The two sides run in different
// global scopes and are typechecked by different tsconfigs — DOM for the host,
// WebWorker for the worker — so this file is the only place the wire format is
// written down. A field renamed on one side and not the other is a silent
// runtime failure across postMessage; declaring it here makes it a build error.
// Both sides post through a function typed with the union they send
// (RenderWorkerHostMessage, RenderWorkerMessage), so an unknown message type or
// a missing field is one too.

import type { HostHandle } from './wasm-api.js';
import type { ContextBackend, WasmContextConfig } from './context-fields.ts';

/**
 * Descriptor for the WASM-owned PCM ring (src/wasm/WasmPcmRing.cpp), as posted
 * from the worker to the host once the module has booted.
 *
 * The ring lives in the worker module's heap, not in a SharedArrayBuffer the
 * host allocated: there is one ring per engine, owned by the engine, and both
 * topologies write into it the same way. `memory` is the module's own
 * `wasmMemory.buffer`, which is only shareable when the page is cross-origin
 * isolated — otherwise the worker posts no descriptor and the host falls back
 * to `postPcm`.
 */
export interface PcmRingDescriptor {
    /**
     * The module's `wasmMemory.buffer`. Typed as ArrayBufferLike because that is
     * what the module exposes; in practice a descriptor only ever crosses
     * postMessage when it is a SharedArrayBuffer (the worker checks before
     * posting), since a plain ArrayBuffer cannot be shared.
     */
    memory: ArrayBufferLike;
    /** Byte offset of the int32 header: [write, capacity, read, overruns]. */
    headerPtr: number;
    /** Byte offset of the interleaved float storage. */
    dataPtr: number;
    /** Stereo frames the ring holds (the data view is twice this long). */
    capacityFrames: number;
    /** Modulus the frame indices wrap at. */
    indexModulus: number;
}

// create_host_with_config()'s context arguments, the one shape both topologies use:
// generated from cmake/WasmContextManifest.json.
export type { WasmContextConfig } from './context-fields.ts';

/**
 * The page's render-path ablation switches (`?blurPath=copy`,
 * `?copyPath=shader`, `?perPixelEval=cpu`). A worker cannot read them itself:
 * its `location` is the worker script's URL, which has no query.
 */
export interface RenderPathOverrides {
    blurCopyPath: boolean;
    copyShaderPath: boolean;
    perPixelForceCpu: boolean;
}

/** Host → worker: boot the module and take over the transferred canvas. */
export interface RenderWorkerInitMessage {
    type: 'init';
    canvas: OffscreenCanvas;
    scriptSrc: string;
    width: number;
    height: number;
    targetFps?: number;
    governor?: boolean;
    meshQuality?: string;
    /**
     * Passed to `create_host_with_config()`, which creates the worker's engine.
     * Required: a bundle without that export answers `unsupported`, and the
     * host falls back to the main thread.
     */
    contextConfig: WasmContextConfig;
    /**
     * What `scriptSrc` draws with; absent means WebGL 2. For `'webgpu'` the
     * worker requests a GPUDevice for the canvas before it creates the engine:
     * the page cannot send one, since a device does not cross postMessage. A
     * worker that gets none answers `unsupported`.
     */
    backend?: ContextBackend;
    /** Applied with `set_render_path_overrides()` before `init()`. */
    renderPathOverrides?: RenderPathOverrides;
    /**
     * The flash limiter, applied to the engine before its first frame. Absent
     * means off. Later changes travel as {@link RenderWorkerSetFlashLimitMessage}.
     */
    flashLimit?: FlashLimitSettings;
    /**
     * `set_feedback_precision()`, applied before the engine's first preset. Absent
     * leaves the build's default.
     */
    feedbackPrecision?: FeedbackPrecisionBits;
    /** `set_line_mode()` and `set_line_scale()`, applied before the engine's first frame. */
    lines?: LineSettings;
}

/** `set_line_mode()`'s argument (0 smooth, 1 classic) and `set_line_scale()`'s; an absent one is not set. */
export interface LineSettings {
    mode?: 0 | 1;
    scale?: number;
}

/** `set_feedback_precision()`'s argument: bits per channel, or 0 for the build's default. */
export type FeedbackPrecisionBits = 0 | 8 | 16;

/** The flash limiter's switch and threshold, as both topologies apply them. */
export interface FlashLimitSettings {
    enabled: boolean;
    /** Omitted keeps the engine's current threshold. */
    threshold?: number;
}

/**
 * The engine a host → worker control message is for: the handle the worker
 * reported in {@link RenderWorkerReadyMessage}. The worker selects it before
 * acting, so a call never depends on which engine happened to be active last.
 * 0 (or absent, from an older host page) means the worker's only engine.
 */
export interface RenderWorkerEngineScoped {
    host?: HostHandle;
}

/** Host → worker: canvas size changed. */
export interface RenderWorkerResizeMessage extends RenderWorkerEngineScoped {
    type: 'resize';
    width: number;
    height: number;
}

/** Host → worker: PCM chunk, used only when the ring cannot be shared. */
export interface RenderWorkerPcmMessage {
    type: 'pcm';
    buffer: Float32Array;
    channels: number;
}

/**
 * Host → worker: write a preset into the worker module's virtual filesystem
 * and act on it.
 *
 * Presets cannot go over as a ccall: loading one is a VFS write followed by a
 * call, and the VFS only exists where the module does. Without this message a
 * worker-rendered page can play whatever playlist the bundle shipped with and
 * nothing else — which is most of what "the worker is a second implementation"
 * used to mean in practice.
 */
export interface RenderWorkerPresetMessage extends RenderWorkerEngineScoped {
    type: 'preset';
    /** Path to write inside the worker module's FS, e.g. `/presets/url_x.milk`. */
    vfsPath: string;
    bytes: Uint8Array;
    /**
     * `load` crossfades to it, `load-hard` cuts to it, `add` only appends it to
     * the playlist. Mirrors load_preset_file / load_preset_file_hard /
     * add_preset_file.
     */
    mode: 'load' | 'load-hard' | 'add';
    /** `set_next_preset_seed()`, set right before the load. Ignored by a bundle without it. */
    seed?: number;
}

/**
 * Host → worker: proxy a `Module.ccall`. `requestId` is omitted for
 * fire-and-forget calls (`ccallVoid`), in which case no result is posted back.
 */
export interface RenderWorkerCcallMessage extends RenderWorkerEngineScoped {
    type: 'ccall';
    name: string;
    returnType: CcallReturnType;
    argTypes: readonly CcallArgType[];
    args: readonly unknown[];
    requestId?: number;
}

/** What `Module.ccall` takes as an argument type (WasmApiSignature.argTypes). */
export type CcallArgType = 'number' | 'string';

/** What `Module.ccall` takes as a return type; null for void (WasmApiSignature.returnType). */
export type CcallReturnType = 'number' | 'string' | 'boolean' | null;

/**
 * Host → worker: rebuild the engine on the (restored) WebGL context.
 *
 * The worker runs the same re-init the main thread does — `init()` and
 * `start_render()` against the module it already holds — and answers with a
 * {@link RenderWorkerContextRecoveredMessage}. `init()` is the documented
 * re-init export: it tears down whatever engine is left and rebuilds one, and
 * it refuses with code 5 while the context is still lost. The transferred
 * canvas, its `#mcanvas` registration, the host's context config and the PCM ring
 * all survive a context loss, so nothing else has to be replayed.
 */
export interface RenderWorkerRecoverContextMessage extends RenderWorkerEngineScoped {
    type: 'recover-context';
}

/**
 * Host → worker: turn the engine's flash limiter on or off (and set its
 * threshold). A message of its own rather than two ccalls so the switch and
 * the threshold land on the engine together.
 */
export interface RenderWorkerSetFlashLimitMessage extends RenderWorkerEngineScoped, FlashLimitSettings {
    type: 'set-flash-limit';
}

/**
 * Host → worker: read back the next frame the engine presents (or render one
 * first, with `renderFrame`). Answered with a {@link RenderWorkerFrameCapturedMessage}
 * carrying the same `requestId`. The pixels cannot be read on the host's side:
 * the drawing buffer is the worker's, and only valid inside the frame that drew it.
 */
export interface RenderWorkerCaptureFrameMessage extends RenderWorkerEngineScoped {
    type: 'capture-frame';
    requestId: number;
    renderFrame?: boolean;
    timeoutMs?: number;
}

/**
 * Host → worker: one frame for a live texture (projectM-4/live_input.h), which
 * the worker writes into the slot's staging buffer on its module's heap and
 * commits. Either an `ImageBitmap` the host already scaled to `width`x`height`
 * (createImageBitmap's resize: a camera or video frame never crosses as pixels)
 * or the RGBA8 pixels themselves. Both are transferred. A frame for a slot that
 * no longer has that size (resized or unregistered since) is dropped.
 */
export interface RenderWorkerTextureFrameMessage extends RenderWorkerEngineScoped {
    type: 'texture-frame';
    /** The live texture's name, as registered with `texture_slot_register()`. */
    name: string;
    width: number;
    height: number;
    bitmap?: ImageBitmap;
    /** `width * height * 4` bytes, top row first. */
    pixels?: ArrayBuffer;
}

/**
 * Host → worker: the host is done with this worker. The worker stops its stats
 * tick, flushes buffered perf frames, destructs its engine and answers
 * {@link RenderWorkerShutdownCompleteMessage}; the host terminates it on that
 * answer, or after a short deadline if none comes.
 */
export interface RenderWorkerShutdownMessage {
    type: 'shutdown';
}

export type RenderWorkerHostMessage =
    | RenderWorkerInitMessage
    | RenderWorkerShutdownMessage
    | RenderWorkerResizeMessage
    | RenderWorkerPcmMessage
    | RenderWorkerPresetMessage
    | RenderWorkerCcallMessage
    | RenderWorkerRecoverContextMessage
    | RenderWorkerSetFlashLimitMessage
    | RenderWorkerCaptureFrameMessage
    | RenderWorkerTextureFrameMessage;

/**
 * One frame of perf-HUD stats, as `js_perf_report_frame()`
 * (src/wasm/WasmPerfGovernor.cpp) builds it and hands to `pmOnPerfFrame`. Keep
 * the keys in sync with that EM_JS block.
 *
 * The CPU fields (`audioMs` … `compositeMs`, `totalMs`) are `steady_clock`
 * submit times. The `gpu*Ms` fields are EXT_disjoint_timer_query_webgl2
 * TIME_ELAPSED results: `gpuMs` is the whole frame and the per-stage fields
 * tile it (they sum to `gpuMs`). Every GPU field is negative when the
 * extension is unavailable or no result has arrived yet.
 */
export interface PerfFrameStats {
    /**
     * The engine that rendered the frame: create_host*()'s handle, 0 for the
     * legacy default host. Absent from bundles before 040; the callback bus
     * (projectm-wasm-callbacks.js) fills it in as null for those.
     */
    host?: number | null;
    totalMs: number;
    audioMs: number;
    /**
     * Rhythm analysis: onsets, tempo, beat phase and sections (the pm_* preset
     * variables). Not part of `audioMs`. Absent from older bundles.
     */
    rhythmMs?: number;
    perFrameEvalMs: number;
    perPixelEvalMs: number;
    blurMs: number;
    waveformsShapesMs: number;
    /** CPU submit time of the composite pass and the Y-flips around it. */
    compositeMs: number;
    gpuMs: number;
    /** GPU stage: clears, user sprites and anything not attributed below. Absent from older bundles. */
    gpuOtherMs?: number;
    /** GPU stage: motion vectors + the warp mesh draw. */
    gpuWarpMs?: number;
    /** GPU stage: the blur chain. */
    gpuBlurMs?: number;
    /** GPU stage: custom shapes/waves, built-in waveform, darken center, border. */
    gpuShapesMs?: number;
    /** GPU stage: the Y-flip copy passes (#176) — the number that decides whether to remove them. */
    gpuCopyMs?: number;
    /** GPU stage: the final composite shader. */
    gpuCompositeMs?: number;
    /** GPU stage: output to the canvas — blit, transparency copy, or the dual-FBO compositor. */
    gpuPresentMs?: number;
    /**
     * True only on the frame that resolved a new GPU result. GPU results arrive
     * a frame or two late and repeat until the next one lands, so a sampler
     * that wants distinct GPU samples skips frames where this is false. Absent
     * from bundles that predate per-stage queries (treat as fresh).
     */
    gpuFresh?: boolean;
    /**
     * Frames this engine's flash limiter clamped since it was enabled (read back
     * about twice a second), or -1 while the limiter is off. Absent from bundles
     * that predate the limiter.
     */
    flashClampedFrames?: number;
    /**
     * Feedback buffers allocated besides Milkdrop's own (`[pm_ext]` `feedback_count`), 0 while the
     * governor caps them. Absent from older bundles.
     */
    feedbackBuffers?: number;
    /** Memory of those buffers in bytes. Absent from older bundles. */
    feedbackBytes?: number;
    /**
     * What the preset's raymarch pass (`[pm_ext]` `raymarch_shader_`) renders at, which the governor
     * scales, and its loop bound; 0 without a pass. Absent from older bundles.
     */
    raymarchWidth?: number;
    raymarchHeight?: number;
    raymarchSteps?: number;
    /**
     * Particles the preset's particle systems (`[pm_ext]` `particles_N_`) simulate, and those whose
     * equations run on the GPU. Absent from older bundles.
     */
    particles?: number;
    particlesOnGpu?: number;
    /** Triangles the preset's mesh layers (`[pm_ext]` `mesh_N_`) draw. */
    meshTriangles?: number;
    /**
     * Bits per channel of the running preset's feedback loop: 8 or 16, 0 before the first preset
     * (`?feedback=`). Absent from older bundles.
     */
    feedbackBits?: number;
    /** Memory in bytes of every image that follows that precision, both presets' in a transition. */
    feedbackImageBytes?: number;
    fps: number;
    /** Absent from bundles that predate KHR_parallel_shader_compile support. */
    shaderLinkPending?: boolean;
    /**
     * How the per-pixel equations were evaluated for this frame. `'gpu'` means
     * they were compiled into the warp vertex shader and `perPixelEvalMs`
     * covers only the draw submission; `'cpu'` means the evaluator ran once
     * per warp mesh vertex. See docs/GPU_PERPIXEL_EVAL.md.
     */
    perPixelEvalPath?: 'gpu' | 'cpu';
}

/**
 * One frame's musical-time events, as `js_report_rhythm_event()`
 * (src/wasm/WasmRhythm.cpp) builds it and hands to `pmOnRhythmEvent`. Keep the
 * keys in sync with that EM_JS block. Only frames with at least one event are
 * reported (a beat about twice a second at 120 BPM), and only while
 * `set_rhythm_events(1)` is on.
 */
export interface RhythmEvent {
    /**
     * The engine host it came from: create_host*()'s handle, 0 for the legacy
     * default host (bundles before 040 sent the default host's address instead).
     */
    host: number;
    /** A beat landed on this frame. */
    beat: boolean;
    /** The beat was a downbeat: a new bar starts. */
    bar: boolean;
    /** A new section of the song was detected. */
    section: boolean;
    /** Tempo in BPM (0 while not confident). */
    bpm: number;
    /** Beats counted since the engine started. */
    beatIndex: number;
    /** 0..1 over the bar. */
    barPhase: number;
    /** Section index after this event. */
    sectionIndex: number;
    /** Tracker confidence, 0..1. */
    confidence: number;
}

/** Worker → host: module booted and the render loop is running. */
export interface RenderWorkerReadyMessage {
    type: 'ready';
    /**
     * The worker engine's host handle (create_host_with_config()'s return).
     * The host stamps it on every control message it sends back.
     */
    host: HostHandle;
    /**
     * `get_context_snapshot()`'s packed result for the worker's context (see
     * `decodeContextSnapshot()` in projectm-context-config.js). Absent from a
     * bundle that predates the export.
     */
    contextSnapshot?: number;
    /**
     * `get_context_limit()` for each `CONTEXT_LIMITS` entry, in that order.
     * Absent from a bundle that predates the export.
     */
    contextLimits?: number[];
    /**
     * `get_context_snapshot_ext()`: the snapshot's version-2 word, sent when
     * `contextSnapshot` has the `extended` bit. Absent from a bundle without it.
     */
    contextSnapshotExt?: number;
}

/** Worker → host: this browser/worker cannot run the offscreen path. */
export interface RenderWorkerUnsupportedMessage {
    type: 'unsupported';
    reason: string;
}

/**
 * Worker → host: the boot failed after the module started loading — the
 * factory rejected, engine creation failed, or something after it threw. Sent
 * instead of 'ready', at most once. The host treats it as a failed boot and
 * falls back to the main-thread topology.
 */
export interface RenderWorkerInitErrorMessage {
    type: 'init-error';
    /** Init error code (as in {@link RenderWorkerErrorMessage}), or -1 when the module could not say. */
    code: number;
    message: string;
}

/** Worker → host: the answer to {@link RenderWorkerShutdownMessage}. */
export interface RenderWorkerShutdownCompleteMessage {
    type: 'shutdown-complete';
}

/** Worker → host: a recoverable failure the host should surface. */
export interface RenderWorkerErrorMessage {
    type: 'error';
    message: string;
    /**
     * Init error code (docs/EMSCRIPTEN.md "Init Error Codes") when the failure
     * was creating the engine: 2 no WebGL 2, 6 canvas missing, 7 make-current
     * failed, 8 software context refused, 9 explicit swap unavailable.
     */
    code?: number;
}

/** Worker → host: periodic render statistics. */
export interface RenderWorkerStatsMessage {
    type: 'stats';
    fps: number;
    fboFormat: number;
    qualityTier: number;
    /**
     * Governor v2 internal render scale (1.0/0.75/0.5) currently applied to the
     * offscreen backing store. The host cannot read it off the canvas — it gave
     * the canvas away — so the worker reports it, and a host that wants to show
     * the effective resolution has the same information it has on the main
     * thread.
     */
    renderScale: number;
    /**
     * `get_render_path_overrides()`: the ablation switches in effect in the
     * worker's module (1 blurPath=copy, 2 copyPath=shader, 4 perPixelEval=cpu),
     * or -1 on a bundle without the export.
     */
    renderPathOverrides: number;
    /**
     * The engine's PCM ring counters, read in the worker. `readIndex` is what
     * the engine has drained, so its rate is the PCM the worker actually
     * consumed; the PCM HUD (html/projectm-pcm-hud.js) turns deltas into
     * frames per second. Absent before the ring exists.
     */
    pcmRing?: PcmRingCounters;
}

/** A snapshot of a PCM ring's header (html/projectm-pcm-ring.js layout). */
export interface PcmRingCounters {
    /** Frames written, modulo `indexModulus`. */
    writeIndex: number;
    /** Frames drained by the engine, modulo `indexModulus`. */
    readIndex: number;
    /** Drains that skipped unread frames because a producer lapped the reader. */
    overruns: number;
    capacityFrames: number;
    indexModulus: number;
    /**
     * `performance.now()` on the thread that read the header. Only differences
     * between two readings from the same thread mean anything.
     */
    sampledAt?: number;
}

/**
 * Worker → host: the module's PCM ring is shareable, here is where it lives.
 * Sent once, after init. Absent means the host must use `postPcm`.
 */
export interface RenderWorkerPcmRingMessage {
    type: 'pcm-ring';
    descriptor: PcmRingDescriptor;
}

/** Worker → host: the result of a `ccall` that carried a `requestId`. */
export interface RenderWorkerCcallResultMessage {
    type: 'ccall-result';
    requestId: number;
    result?: unknown;
}

/**
 * Worker → host: a `ccall` that carried a `requestId` threw (an export the bundle
 * lacks), or the worker had no engine to call. Rejects the host's pending
 * promise with `message`. A `ccall` without a `requestId` (`ccallVoid`)
 * has nothing waiting, so its failure is reported as a
 * {@link RenderWorkerErrorMessage} instead.
 */
export interface RenderWorkerCcallRejectedMessage {
    type: 'ccall-rejected';
    requestId: number;
    message: string;
}

/**
 * Worker → host: the worker's WebGL context was lost. The `webglcontextlost`
 * event fires on the transferred OffscreenCanvas, i.e. in the worker, so this
 * is the only way the page learns of it. By the time this is posted the worker
 * has called `preventDefault()` (which is what lets the browser restore the
 * context) and `pm_handle_context_loss()`, so the engine is already torn down.
 */
export interface RenderWorkerContextLostMessage {
    type: 'context-lost';
}

/**
 * Worker → host: the browser restored the context. Only a notification — no
 * engine exists yet. The host answers with a
 * {@link RenderWorkerRecoverContextMessage}, so recovery is driven from one
 * place in both topologies.
 */
export interface RenderWorkerContextRestoredMessage {
    type: 'context-restored';
}

/**
 * Worker → host: the outcome of a `recover-context` request. `status` is what
 * `init()` returned: `0` means the engine is running again, `5` means the
 * browser has not restored the context yet (not an error — try again after
 * `context-restored`), anything else is an init failure.
 */
export interface RenderWorkerContextRecoveredMessage {
    type: 'context-recovered';
    status: number;
    /** As in {@link RenderWorkerReadyMessage}, for the rebuilt context; sent when `status` is `0`. */
    contextSnapshot?: number;
    /** As in {@link RenderWorkerReadyMessage}; sent when `status` is `0`. */
    contextLimits?: number[];
    /** As in {@link RenderWorkerReadyMessage}; sent when `status` is `0`. */
    contextSnapshotExt?: number;
}

/**
 * Worker → host: perf-HUD frames the engine reported in the worker.
 *
 * `js_perf_report_frame()` calls `globalThis.pmOnPerfFrame` — which in the
 * worker is the worker's scope, where the page's HUD cannot hear it. The
 * worker batches the frames (one message per ~100 ms, not one per frame) and
 * the host replays them in order, so a benchmark sees every frame.
 */
export interface RenderWorkerPerfFramesMessage {
    type: 'perf-frames';
    frames: PerfFrameStats[];
}

/**
 * Worker → host: `set_perf_hud()` switched the engine's perf instrumentation
 * on or off (the worker-scope `pmSetPerfHudEnabled` call), so the page shows or
 * hides its HUD.
 */
export interface RenderWorkerPerfHudMessage {
    type: 'perf-hud';
    enabled: boolean;
}

/**
 * Worker → host: a beat, bar or section event the engine reported in the worker
 * (`pmOnRhythmEvent` in the worker's scope). Not batched: there are only a few a
 * second, and a batch would deliver the beat late.
 */
export interface RenderWorkerRhythmEventMessage {
    type: 'rhythm-event';
    event: RhythmEvent;
}

/**
 * Worker → host: the preset the engine has just switched to, by its path in the
 * worker's VFS, whoever asked for it (the page, or the engine's own playlist).
 */
export interface RenderWorkerPresetSwitchedMessage {
    type: 'preset-switched';
    vfsPath: string;
}

/**
 * Worker → host: an error the engine logged in the worker (`pmOnLog` in the
 * worker's scope, level 5 and up), such as a shader that did not compile.
 * Warnings and below stay in the worker's console.
 */
export interface RenderWorkerEngineErrorMessage {
    type: 'engine-error';
    message: string;
}

/**
 * Worker → host: the answer to a {@link RenderWorkerCaptureFrameMessage}. Either
 * `width`/`height`/`pixels`/`frameIndex` (RGBA8, top row first; `pixels` is
 * transferred) or `error`.
 */
export interface RenderWorkerFrameCapturedMessage {
    type: 'frame-captured';
    requestId: number;
    width?: number;
    height?: number;
    pixels?: ArrayBuffer;
    frameIndex?: number;
    error?: string;
}

export type RenderWorkerMessage =
    | RenderWorkerContextLostMessage
    | RenderWorkerContextRestoredMessage
    | RenderWorkerContextRecoveredMessage
    | RenderWorkerReadyMessage
    | RenderWorkerUnsupportedMessage
    | RenderWorkerInitErrorMessage
    | RenderWorkerErrorMessage
    | RenderWorkerStatsMessage
    | RenderWorkerPcmRingMessage
    | RenderWorkerCcallResultMessage
    | RenderWorkerCcallRejectedMessage
    | RenderWorkerPerfFramesMessage
    | RenderWorkerPerfHudMessage
    | RenderWorkerRhythmEventMessage
    | RenderWorkerPresetSwitchedMessage
    | RenderWorkerEngineErrorMessage
    | RenderWorkerFrameCapturedMessage
    | RenderWorkerShutdownCompleteMessage;

/** A context-loss notification relayed from the worker. */
export type RenderWorkerContextEvent = 'lost' | 'restored';

/** The handle `setupRenderWorker()` hands back to the host. */
export interface RenderWorkerHandle {
    worker: Worker;
    /**
     * The worker engine's host handle, from its 'ready' message (0 before
     * then). Every control message this handle posts carries it.
     */
    engineHost(): HostHandle;
    /**
     * `get_context_snapshot()`'s packed result for the worker's context, as its
     * last 'ready' or successful recovery reported it; null before that, and from
     * a bundle that predates the export.
     */
    contextSnapshot(): number | null;
    /** `get_context_limit()`'s answers, reported with {@link contextSnapshot}; null when it was not. */
    contextLimits(): readonly number[] | null;
    /** `get_context_snapshot_ext()`'s word, reported with {@link contextSnapshot}; null when it was not. */
    contextSnapshotExt(): number | null;
    /**
     * Subscribes to the worker's context-loss notifications. Returns the
     * unsubscribe function.
     */
    onContextEvent(listener: (event: RenderWorkerContextEvent) => void): () => void;
    /**
     * Asks the worker to rebuild its engine and resolves with `init()`'s status
     * (see {@link RenderWorkerContextRecoveredMessage}). Overlapping calls share
     * one round trip.
     */
    recoverContext(): Promise<number>;
    /**
     * Subscribes to the perf-HUD frames the worker relays (one call per frame,
     * in order). Returns the unsubscribe function.
     */
    onPerfFrame(listener: (stats: PerfFrameStats) => void): () => void;
    /**
     * Subscribes to the engine's perf-HUD on/off notifications. Returns the
     * unsubscribe function.
     */
    onPerfHudEnabled(listener: (enabled: boolean) => void): () => void;
    /**
     * Subscribes to the beat/bar/section events the worker relays. Returns the
     * unsubscribe function.
     */
    onRhythmEvent(listener: (event: RhythmEvent) => void): () => void;
    /** Subscribes to the engine's preset switches (their VFS paths). Returns the unsubscribe function. */
    onPresetSwitched(listener: (vfsPath: string) => void): () => void;
    /** Subscribes to the errors the worker's engine logs. Returns the unsubscribe function. */
    onEngineError(listener: (message: string) => void): () => void;
    /**
     * The most recent `stats` message, or null before the first one. Lets a
     * late subscriber (the FBO-format banner) read state the worker already
     * reported.
     */
    getLastStats(): RenderWorkerStatsMessage | null;
    /** Subscribes to the worker's periodic stats. Returns the unsubscribe function. */
    onStats(listener: (stats: RenderWorkerStatsMessage) => void): () => void;
    /** Null until the worker posts a shareable ring, and when it never does. */
    getPcmRing(): PcmRingWriter | null;
    /** Writes to the ring when there is one, else posts the chunk. */
    feedPcm(buffer: Float32Array, channels: number): void;
    postResize(width: number, height: number): void;
    postPcm(buffer: Float32Array, channels: number): void;
    /** Writes `bytes` into the worker module's VFS at `vfsPath`, then acts on it. */
    postPreset(vfsPath: string, bytes: Uint8Array, mode?: 'load' | 'load-hard' | 'add', seed?: number): void;
    /** Turns the worker engine's flash limiter on or off (`set-flash-limit`). */
    postFlashLimit(enabled: boolean, threshold?: number): void;
    /**
     * Hands the worker one live-texture frame (`texture-frame`), already at the
     * slot's size. The bitmap or pixel buffer is transferred.
     */
    postTextureFrame(name: string, width: number, height: number, frame: { bitmap?: ImageBitmap; pixels?: ArrayBuffer }): void;
    /**
     * Asks the worker for the next presented frame (`capture-frame`) and resolves
     * with its pixels, or rejects with the worker's error.
     */
    captureFrame(options?: { renderFrame?: boolean; timeoutMs?: number }): Promise<{
        width: number;
        height: number;
        data: Uint8ClampedArray;
        frameIndex: number;
    }>;
    ccall(
        name: string,
        returnType: CcallReturnType,
        argTypes: readonly CcallArgType[],
        args: readonly unknown[],
    ): Promise<unknown>;
    ccallVoid(name: string, argTypes: readonly CcallArgType[], args: readonly unknown[]): void;
    /**
     * Ends the worker: posts 'shutdown', terminates it on 'shutdown-complete'
     * or after `timeoutMs`, and rejects every ccall and capture still waiting.
     * Idempotent; resolves once the worker is terminated.
     */
    shutdown(options?: { timeoutMs?: number }): Promise<void>;
    /** Terminates the worker at once (a failed boot) and rejects whatever is pending. */
    terminate(): void;
    /** `shutdown()` without waiting for it: the `{ dispose }` every setup*() returns. */
    dispose(): void;
}

/** Writer half of the WASM-owned PCM ring (html/projectm-pcm-ring.ts). */
export interface PcmRingWriter {
    /** Duplicates mono input to both channels before writing. */
    write(buffer: Float32Array, channels?: number): number;
    writeIndex(): number;
    capacityFrames: number;
    descriptor: PcmRingDescriptor;
}
