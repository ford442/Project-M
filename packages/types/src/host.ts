// Shared ambient types for the projectM host layer (@projectm/types/host).
//
// Types only (no runtime code): the host modules import these shapes
// (`@typedef {import('@projectm/types/host')...}` from JSDoc, `import type`
// from TypeScript) so there is a single source of truth for the Emscripten
// module surface and the host-owned `window` globals. The module surface itself
// is generated (./wasm-api.d.ts); the globals are the ones
// `projectM_emscripten.cpp` sets.

import type { ProjectMModule } from './wasm-api.js';
import type { PerfFrameStats, RhythmEvent } from './render-worker.ts';

/**
 * What every `setup*()` export returns (on its own, or as part of a richer
 * handle): `dispose()` undoes what the setup did — listeners off, timers
 * cleared, the DOM it added removed. Idempotent. See projectm-disposables.js.
 */
export interface Disposable {
    dispose(): void;
}

/**
 * The subset of the Emscripten module instance the host modules touch, before
 * it is known to be fully booted. Every member is optional because the host
 * defensively feature-detects each symbol before use (the WASM build's
 * exported set varies by link flags, and the module may not exist yet).
 *
 * Derived from the generated `ProjectMModule` (rather than hand-duplicated)
 * so a real module instance is always assignable here, and so an
 * (explicit, readiness-checked) cast back to `ProjectMModule` stays a valid
 * narrowing instead of an unrelated-type error.
 */
export type ProjectMModuleLike = Partial<ProjectMModule> & {
    /** Present on the glue instance for modularized builds. */
    wasmMemory?: WebAssembly.Memory;
    HEAPF32?: Float32Array;
};

// ---- Engine callback events -------------------------------------------------
//
// What a `subscribeWasmCallback()` listener (projectm-wasm-callbacks.js) gets:
// one object per engine call. `host` names the engine that made it —
// create_host*()'s handle, 0 for the legacy default host, -1 for a failure
// before any engine existed (create_host*() at the instance cap) — and is null
// when the bundle predates 040 and did not say. A listener subscribed with
// `{ engineHost }` hears only its own engine (and the null ones).

/** Fields every engine callback event carries. */
export interface WasmEngineEvent {
    host: number | null;
}

/** `pmOnGovernorTierChange`: the governor moved to `tier` (0 high … 2 low). */
export interface GovernorTierChangeEvent extends WasmEngineEvent {
    tier: number;
}

/** `pmOnGovernorRenderScaleChange`: the tier's internal render scale (1/0.75/0.5). */
export interface GovernorRenderScaleChangeEvent extends WasmEngineEvent {
    scale: number;
}

/** `pmOnGovernorBlurCapChange`: the tier's blur-level cap (-1 uncapped, else 0-3). */
export interface GovernorBlurCapChangeEvent extends WasmEngineEvent {
    cap: number;
}

/** `pmOnPerfFrame`: one frame's timings, `host` on the stats themselves. */
export type PerfFrameEvent = PerfFrameStats & WasmEngineEvent;

/** `pmSetPerfHudEnabled`: perf instrumentation on that engine turned on or off. */
export interface PerfHudEnabledEvent extends WasmEngineEvent {
    enabled: boolean;
}

/** `pmOnRhythmEvent`: beats, bars and sections (has always carried `host`). */
export type RhythmCallbackEvent = Omit<RhythmEvent, 'host'> & WasmEngineEvent;

/** `pmOnTranspiledShaderStored`: freshly transpiled GLSL worth persisting. */
export interface TranspiledShaderStoredEvent extends WasmEngineEvent {
    /** The preset's cache key, without the engine's namespace. */
    key: string;
    /** 0 = warp, 1 = composite. */
    kind: 0 | 1;
    glsl: string;
}

/** `pmReportInitError`: init() or create_host*() failed (docs/EMSCRIPTEN.md codes). */
export interface InitErrorEvent extends WasmEngineEvent {
    code: number;
    detail: string;
}

/** `pmHideInitError`: init() succeeded. */
export type InitSuccessEvent = WasmEngineEvent;

/**
 * `pmOnPresetSwitchFailed`: a preset failed to load or compile. The engine keeps
 * running the previous preset; this is only the report.
 */
export interface PresetSwitchFailedEvent extends WasmEngineEvent {
    /** The VFS path the engine was asked to switch to. */
    preset: string;
    /** The engine's reason (parse error, shader compile log, ...). */
    message: string;
}

/**
 * `pmOnLog`: one line of the engine's log, about no engine in particular
 * (`host` is null). `level` is a `projectm_log_level`: 5 and up are errors.
 */
export interface EngineLogEvent extends WasmEngineEvent {
    level: number;
    message: string;
}

/** Event type per callback name, for `subscribeWasmCallback()`. */
export interface WasmCallbackEventMap {
    pmOnGovernorTierChange: GovernorTierChangeEvent;
    pmOnGovernorRenderScaleChange: GovernorRenderScaleChangeEvent;
    pmOnGovernorBlurCapChange: GovernorBlurCapChangeEvent;
    pmOnPerfFrame: PerfFrameEvent;
    pmSetPerfHudEnabled: PerfHudEnabledEvent;
    pmOnRhythmEvent: RhythmCallbackEvent;
    pmOnTranspiledShaderStored: TranspiledShaderStoredEvent;
    pmReportInitError: InitErrorEvent;
    pmHideInitError: InitSuccessEvent;
    pmOnPresetSwitchFailed: PresetSwitchFailedEvent;
    pmOnLog: EngineLogEvent;
}

export type WasmCallbackEvent = WasmCallbackEventMap[keyof WasmCallbackEventMap];

/**
 * How the engine calls a positional callback: bundles 040+ put the host handle
 * first; older ones pass the payload alone. The callback bus accepts both.
 */
type EngineCall<Args extends unknown[]> = (...args: [host: number, ...rest: Args] | Args) => void;

/** Custom feed hook signature for {@link setupExternalAudioReceiver}. */
export type ExternalPcmFeedFn = (
    buffer: Float32Array,
    channels: number,
    sampleRate: number | undefined,
    samplesPerChannel: number,
) => boolean | void;

export type { ExternalPcmChunk } from './external-pcm';

declare global {
    interface Window {
        /** Emscripten module instance published by the WASM glue. */
        Module?: ProjectMModuleLike;
        /** Module factory injected by the generated glue script. */
        createModule?: (...args: unknown[]) => Promise<ProjectMModuleLike> | ProjectMModuleLike;
        /** Basename of the most recently loaded preset. */
        currentPresetName?: string;
        /** Full VFS path of the most recently loaded preset (for context-loss reload). */
        currentPresetPath?: string;
        /**
         * Init-error overlay hooks. Engine callbacks: WasmJsBindings.cpp looks these
         * up by name, and projectm-init-errors.js listens through
         * projectm-wasm-callbacks.js, which owns the global.
         */
        pmReportInitError?: EngineCall<[code: number, detail?: string]>;
        pmHideInitError?: EngineCall<[]>;
        /** Preset-switch-failure hook (js_report_preset_switch_failed); ProjectMContext listens through the bus. */
        pmOnPresetSwitchFailed?: EngineCall<[preset: string, message: string]>;
        /** Engine log lines (js_log_message in src/wasm/WasmLog.cpp); no host handle. */
        pmOnLog?: (level: number, message: string) => void;
        /** Shared AudioContext the page creates (`ensureWorkletReady()`, projectm-worklet-playback.js). */
        projectMAudioContext_Global_Cpp?: AudioContext;
        /**
         * FPS-governor convenience API. Published only by `exposeGovernorGlobals()`
         * in projectm-legacy-globals.js, backed by `setupFpsGovernor()`.
         */
        pmSetTargetFps?: (fps: number) => number;
        pmSetQualityGovernorEnabled?: (enabled: boolean) => boolean;
        pmGetQualityTier?: () => number;
        /**
         * Governor v2 (docs/PERFORMANCE.md): tier-change push notifications from
         * WasmPerfGovernor.cpp. Engine callbacks, owned by projectm-wasm-callbacks.js.
         */
        pmOnGovernorTierChange?: EngineCall<[tier: number]>;
        pmOnGovernorRenderScaleChange?: EngineCall<[scale: number]> | null;
        pmOnGovernorBlurCapChange?: EngineCall<[cap: number]>;
        /** Governor v2 pull getters (legacy shim, like the setters above). */
        pmGetGovernorRenderScale?: () => number;
        pmGetGovernorBlurCap?: () => number;
        /**
         * External audio-player controls for inline `onclick=` handlers in the
         * legacy panel hosts. Published only by `exposeAudioPlayerGlobals()` in
         * projectm-legacy-globals.js.
         */
        cycleAudioPlayer?: () => void;
        closeAudioPlayer?: () => void;
        flacPlayer?: () => void;
        modPlayer?: () => void;
        openFlacPlayer?: (trackUrl?: string) => void;
        openModPlayer?: (trackUrl?: string) => void;
        /**
         * Experimental depth/glTF bridge (`?experimental=1`,
         * projectm-experimental-bridge.js), published by
         * `exposeExperimentalGlobals()` in projectm-legacy-globals.js, and the
         * legacy depth-module loader guard it shares with the B3HD hosts.
         */
        pmExperimental?: Record<string, unknown>;
        /** Legacy global preset-label updater used by the full `.1ink` hosts. */
        updatePresetDisplay?: (name: string, options?: { text?: string }) => void;
        /** Mesh-quality hook (legacy shim; backed by `setupMeshQuality()`). */
        pmSetMeshQuality?: (quality: string) => string;
        /** Dual-FBO color format (legacy shim; see `exposeFboFormatGlobals()`). */
        pmGetFboFormat?: () => 'RGBA32F' | 'RGBA16F' | 'RGBA8';
        /**
         * Transpiled-GLSL cache hook, an engine callback: projectm-shader-cache.js
         * listens through projectm-wasm-callbacks.js and it is called from
         * `js_on_transpiled_shader_stored()` (projectM_emscripten.cpp).
         * `kind` is 0=warp, 1=composite.
         */
        pmOnTranspiledShaderStored?: EngineCall<[cacheKey: string, kind: 0 | 1, glsl: string]>;
        /** Hot-reload hooks for `?devPreset=1` (legacy shim; see `exposePresetDevGlobals()`). */
        pmReloadPresetText?: (text: string, label?: string) => Promise<void>;
        pmPresetDevEnabled?: boolean;
        /**
         * Perf HUD hooks, engine callbacks that projectm-perf.js listens to through
         * projectm-wasm-callbacks.js. `pmOnPerfFrame` is called once per frame from
         * `js_perf_report_frame()` (WasmPerfGovernor.cpp) — the stats shape is
         * defined there and typed as `PerfFrameStats` in
         * packages/types/src/render-worker.ts, since the render worker relays it.
         */
        pmSetPerfHudEnabled?: EngineCall<[enabled: boolean]>;
        pmOnPerfFrame?: (stats: PerfFrameStats) => void;
    }

    /**
     * Globals the WASM glue and `WasmAudioBridge.cpp`'s EM_JS blocks publish on
     * `window`, redeclared as `var` so the host modules can also reach them
     * through `globalThis` (the `Window` augmentation above does not apply to
     * `typeof globalThis`, which is what `globalThis.foo` resolves against).
     *
     * Keep in sync with `WasmAudioBridge.cpp` — these are the JS half of the
     * worklet playback contract, not host-owned state.
     */

    // eslint-disable-next-line no-var
    var Module: ProjectMModuleLike | undefined;

    /**
     * Transpiled-GLSL cache hook, installed by
     * `setupShaderTranspileCacheHooks()` (projectm-shader-cache.js) and called
     * from `js_on_transpiled_shader_stored()` (projectM_emscripten.cpp).
     * `kind` is 0=warp, 1=composite.
     *
     * Declared here as well as on `Window` above because the installer writes it
     * through `globalThis`: preset loading pulls projectm-shader-cache.js into
     * scopes with no `window` (Node tests, the OffscreenCanvas render worker).
     */
    // eslint-disable-next-line no-var
    var pmOnTranspiledShaderStored:
        | EngineCall<[cacheKey: string, kind: 0 | 1, glsl: string]>
        | undefined;

    /** Shared AudioContext the page creates (`ensureWorkletReady()`). */
    // eslint-disable-next-line no-var
    var projectMAudioContext_Global_Cpp: AudioContext | undefined;
    /** Worklet node wired to the projectM PCM path (null while torn down). */
    // eslint-disable-next-line no-var
    var projectMWorkletNode_Global_Cpp: AudioWorkletNode | null | undefined;
    /**
     * Host writer for the WASM-owned PCM ring, installed by
     * `installHostPcmRingWriter()` (html/projectm-pcm-ring.js). The baked EM_JS
     * worklet handler prefers it over its own inline copy of the write.
     */
    // eslint-disable-next-line no-var
    var projectMWritePcmRing:
        | ((buffer: Float32Array, channels?: number) => void)
        | undefined;
    /**
     * Preset writer for hosts whose engine VFS is not on this thread, installed
     * by `installTransportPresetWriter()` (html/projectm-render-transport.js).
     */
    // eslint-disable-next-line no-var
    var projectMWritePreset:
        | ((vfsPath: string, bytes: Uint8Array, mode?: 'load' | 'load-hard' | 'add') => void)
        | undefined;
    /** Safari < 14.1 prefix; absent from lib.dom. */
    // eslint-disable-next-line no-var
    var webkitAudioContext: typeof AudioContext | undefined;
    /**
     * Host implementation of `connect_media_element_source()`, installed by
     * `installMediaElementSourceHook()` (html/projectm-audio-element-source.js).
     */
    // eslint-disable-next-line no-var
    var projectMConnectMediaElement: ((selector: string) => boolean) | undefined;
    /** Source nodes already made per media element, keyed by element. */
    // eslint-disable-next-line no-var
    var projectMElementSources: WeakMap<HTMLMediaElement, MediaElementAudioSourceNode> | undefined;
    /** Host-side song loader installed by projectm-worklet-playback.js. */
    // eslint-disable-next-line no-var
    var projectMLoadSongIntoWorklet:
        | ((path: string, loop?: boolean, startPlaying?: boolean) => void)
        | undefined;
    /**
     * Progress of the in-flight worklet song load. Shared with the engine's
     * `js_load_song_into_worklet` EM_JS; read it through getSongLoadState().
     */
    // eslint-disable-next-line no-var
    var projectMSongLoadState: 'loading' | 'loaded' | 'error' | undefined;
    /** VFS path of the most recent song handed to the worklet. */
    // eslint-disable-next-line no-var
    var projectMLastSongPath: string | undefined;

    /**
     * Weeks-on-Fire demo-mode globals (projectm-weeks-on-fire.js). The FLAC
     * helpers are called from the WASM EM_JS glue, which can only reach the
     * global scope.
     */
    // eslint-disable-next-line no-var
    var __projectMWeeksOnFire: boolean | undefined;
    // eslint-disable-next-line no-var
    var __projectMWeeksPaths: Record<string, string> | undefined;
    // eslint-disable-next-line no-var
    var resolveFlacDecoderUrl: (() => string) | undefined;
    // eslint-disable-next-line no-var
    var ensureWeeksFlacDecoderFrame: (() => HTMLIFrameElement) | undefined;
    // eslint-disable-next-line no-var
    var openWeeksFlacDecoder:
        | ((options?: { preferIframe?: boolean }) => unknown)
        | undefined;

    /**
     * Host-side song routing globals (projectm-song-loader.js). The module
     * reaches these through `globalThis`, so the `Window` members above are
     * not enough on their own.
     */
    // eslint-disable-next-line no-var
    var __projectMSongCatalog: string[] | undefined;
    // eslint-disable-next-line no-var
    var __projectMSongLoaderInstalled: boolean | undefined;
    // eslint-disable-next-line no-var
    var openModPlayer: ((trackUrl?: string) => void) | undefined;

    /** Emscripten runtime globals exported onto the global scope by the glue. */
    // eslint-disable-next-line no-var
    var wasmMemory: WebAssembly.Memory | undefined;
    // eslint-disable-next-line no-var
    var HEAPF32: Float32Array | undefined;
    // eslint-disable-next-line no-var
    var _malloc: ((size: number) => number) | undefined;
    // eslint-disable-next-line no-var
    var _projectm_pcm_add_float_wrapper:
        | ((pmHandle: number, audioPtr: number, samplesPerChannel: number, channels: number) => void)
        | undefined;
    // eslint-disable-next-line no-var
    var FS: { readFile: (path: string) => Uint8Array } | undefined;
}

export {};
