// The render transport: one interface over the two render topologies.
//
// projectM renders either on the main thread (the WASM module is right here,
// calls are direct) or in an OffscreenCanvas render worker (the module lives
// there, calls cross postMessage). Those are genuinely different transports,
// not different APIs, and every caller that knows which one it is talking to
// is a caller that has to be written twice — which is how the worker path
// stayed a second implementation that features kept missing.
//
// A RenderTransport hides the difference. Everything above it (ProjectMContext
// and its callers) issues the same calls either way; only the two factories in
// html/projectm-render-transport.ts know how a call is actually delivered.
//
// Types only (@projectm/types/transport).

import type {
    ProjectMCapturedFrame,
    ProjectMCaptureFrameOptions,
    ProjectMLiveTextureSource,
    ProjectMRegisterTextureOptions,
    ProjectMUpdateTextureOptions,
} from './context.ts';
import type { PerfFrameStats, RenderWorkerHandle, RhythmEvent } from './render-worker.ts';
import type { HostHandle, WasmApiArgs, WasmApiName, WasmApiResult } from './wasm-api.js';

/** Which topology a transport is driving. */
export type RenderTopology = 'main' | 'worker';

/**
 * The one interface ProjectMContext talks to.
 *
 * Note that every call is async, including the ones that are synchronous on
 * the main thread. That is deliberate: a signature that is only awaitable in
 * one topology is a signature callers still have to branch on. `callVoid`
 * exists for the fire-and-forget majority, which needs no round trip in
 * either topology.
 */
export interface RenderTransport {
    readonly topology: RenderTopology;

    /**
     * The Emscripten module, when the caller is on the main thread and
     * genuinely needs it (heap access, FS writes). Null in the worker
     * topology — code that dereferences this unconditionally is code that
     * has not been ported yet.
     */
    readonly module: unknown | null;

    /**
     * The engine this transport drives: create_host*()'s handle, 0 for the
     * default host of a single-engine Module. Every call a transport makes —
     * `call`, `callVoid`, `writePreset`, `resize`, `feedPcm`, `recoverContext` —
     * selects this engine first (on the main thread through the generated
     * `bindModuleToHost()`, in the worker through the `host` field on each
     * control message), so a caller that awaited in between still reaches its
     * own engine. The event subscriptions below hear only this engine.
     */
    readonly host: HostHandle;

    /** The worker handle, or null on the main thread. */
    readonly workerHandle: RenderWorkerHandle | null;

    /**
     * Whether the loaded bundle actually exports this call. Always true in the
     * worker topology, where the module cannot be interrogated synchronously —
     * so treat a false as authoritative and a true as optimistic.
     */
    supports(name: WasmApiName): boolean;

    /**
     * Issue an API call by its camelCase name from WASM_API_SIGNATURES and
     * resolve with its return value. The name and the arguments are checked
     * against the generated signature (WasmApiCalls in
     * @projectm/types/wasm-api), in both topologies: a misspelled call or a
     * string where the export takes a number is a type error, not a ccall that
     * fails in the worker.
     */
    call<K extends WasmApiName>(name: K, ...args: WasmApiArgs<K>): Promise<WasmApiResult<K>>;

    /** Issue an API call and do not wait for it. */
    callVoid<K extends WasmApiName>(name: K, ...args: WasmApiArgs<K>): void;

    /** Hand PCM to the engine over whichever ingest this topology uses. */
    feedPcm(buffer: Float32Array, channels?: number): void;

    /**
     * Write a preset into the engine's virtual filesystem and act on it:
     * `load` crossfades to it, `load-hard` cuts, `add` only appends it to the
     * playlist. The VFS lives wherever the module does, which is why this is a
     * transport operation and not a plain call. `seed` starts a loaded preset's
     * random values from that number (`set_next_preset_seed()`); a bundle
     * without it (`supports('setNextPresetSeed')`) ignores the seed.
     */
    writePreset(vfsPath: string, bytes: Uint8Array, mode?: 'load' | 'load-hard' | 'add', seed?: number): void;

    /** Tell the engine its drawing surface changed size. */
    resize(width: number, height: number): void;

    /**
     * Turn the engine's temporal flash limiter on or off, and set its threshold
     * when one is given (docs/FLASH_LIMITER.md). Ignored by a bundle that
     * predates the limiter.
     */
    setFlashLimit(enabled: boolean, threshold?: number): void;

    /**
     * Read back the next frame this engine presents (or, with `renderFrame`,
     * render one and read it). Rejects on a bundle without frame capture, when
     * the frame cannot be read, or after `timeoutMs`. The pixels are a copy the
     * caller owns.
     */
    captureFrame(options?: ProjectMCaptureFrameOptions): Promise<ProjectMCapturedFrame>;

    /**
     * Creates or resizes a live texture (projectM-4/live_input.h) on this
     * engine. Resolves false for a name or size the engine refuses.
     */
    registerTexture(
        name: string,
        width: number,
        height: number,
        options?: ProjectMRegisterTextureOptions
    ): Promise<boolean>;

    /**
     * Uploads one frame into a live texture, scaled to its size (a texture that
     * follows its source, or one not registered yet, is sized from the frame
     * first). Resolves false when the frame was dropped: the source has no size
     * yet, the previous frame for that name is still on its way, or the engine
     * refused it. Only the newest frame matters, so dropping is the point.
     */
    updateTexture(
        name: string,
        source: ProjectMLiveTextureSource,
        options?: ProjectMUpdateTextureOptions
    ): Promise<boolean>;

    /** Removes a live texture. Resolves true if it existed. */
    unregisterTexture(name: string): Promise<boolean>;

    /**
     * Registers every live texture this transport knows again, at its size, on
     * the engine a context-loss recovery rebuilt. Resolves how many came back.
     */
    restoreTextures(): Promise<number>;

    /**
     * Subscribes to WebGL context loss/restore notifications that the transport
     * itself can see. In the worker topology the context lives in the worker, so
     * the transport relays what the worker reports. On the main thread the
     * canvas is right here and reports the DOM events itself, so this never
     * fires — listen on the canvas (see html/projectm-context-loss.js).
     * Returns the unsubscribe function.
     */
    onContextEvent(listener: (event: 'lost' | 'restored') => void): () => void;

    /**
     * Subscribes to the engine's perf-HUD frames (`pmOnPerfFrame`), one call per
     * rendered frame while `set_perf_hud(1)` is on. On the main thread that is
     * the WASM callback bus; in the worker topology the worker relays the frames
     * it hears in its own scope. Returns the unsubscribe function.
     */
    onPerfFrame(listener: (stats: PerfFrameStats) => void): () => void;

    /**
     * Subscribes to the engine's perf-HUD on/off notifications
     * (`pmSetPerfHudEnabled`). Returns the unsubscribe function.
     */
    onPerfHudEnabled(listener: (enabled: boolean) => void): () => void;

    /**
     * Subscribes to the engine's beat/bar/section events (`pmOnRhythmEvent`),
     * reported while `set_rhythm_events(1)` is on. On the main thread that is
     * the WASM callback bus; in the worker topology the worker relays them.
     * Only this transport's engine (`host`); a sibling engine in the same
     * Module is filtered out. Returns the unsubscribe function.
     */
    onRhythmEvent(listener: (event: RhythmEvent) => void): () => void;

    /**
     * Subscribe to the presets the engine switches to, by VFS path, whoever
     * asked for the switch. Worker topology only: a main-thread engine calls the
     * page's own `updatePresetDisplay()` global, and this subscription is silent
     * there. Returns the unsubscribe function.
     */
    onPresetSwitched(listener: (vfsPath: string) => void): () => void;

    /**
     * Subscribes to the errors the engine logs (a shader that did not compile,
     * an equation that did not parse), in either topology. On the main thread
     * the log is page-wide, so a second engine's errors arrive here too.
     * Returns the unsubscribe function. Optional so a transport written before
     * it still type-checks.
     */
    onEngineError?(listener: (message: string) => void): () => void;

    /**
     * Rebuild the engine on a restored WebGL context and start rendering again.
     * Resolves with `init()`'s status: `0` recovered, `5` the browser has not
     * restored the context yet (not an error), anything else an init failure.
     * `width`/`height` size the render target on the main thread; the worker
     * already knows its surface and ignores them.
     */
    recoverContext(width?: number, height?: number): Promise<number>;

    /**
     * `get_context_snapshot()`'s packed result for this transport's context, or
     * null when this bundle predates the export (or, in the worker topology,
     * before the worker has reported one). Synchronous in both topologies: the
     * worker reports it in its 'ready' message and after each recovery, so
     * reading it never waits on the worker.
     */
    contextSnapshot(): number | null;

    /**
     * `get_context_limit()`'s answers for this transport's context, in
     * `CONTEXT_LIMITS` order (`[maxTextureSize, maxRenderbufferSize, maxSamples]`),
     * or null when the bundle predates the export (or the worker has not
     * reported them yet). Synchronous like {@link contextSnapshot}, and reported
     * at the same moments.
     */
    contextLimits(): readonly number[] | null;

    /**
     * `get_context_snapshot_ext()`: the snapshot's version-2 word, for a
     * {@link contextSnapshot} that sets the `extended` bit. Null when the bundle
     * predates it. Reported at the same moments as {@link contextSnapshot}.
     * Optional so a transport written before it still type-checks; a missing
     * method reads as null.
     */
    contextSnapshotExt?(): number | null;

    /** Release whatever this transport owns (the worker, or the module). */
    destroy(): void;
}
