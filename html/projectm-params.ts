// projectm-params.ts
//
// The registry of the host page's URL parameters and the localStorage settings
// that back them: one table, one resolver, one reader of `location.search`.
//
// Before this module about fifty keys were read through twenty separate
// `new URLSearchParams(location.search)` calls, and eight of them were read in
// two places with different rules (`?governor=` empty meant "off the stored
// value" in one and "on" in the other; `?meshQuality=auto` was mapped through
// `hardwareConcurrency` here and passed through raw there). Now:
//
//   * PARAM_DEFS declares each key once: type, default, storage key, the
//     topologies it applies to (the main-thread engine, the render worker, or
//     both), and a doc line. docs/HOST_LAYER.md's parameter table is generated
//     from it (`npm run build:params-docs`).
//   * resolveParams(search, storage) turns a query string into one frozen
//     ResolvedParams, called once at boot and passed down. A module that needs
//     a value takes it from there, never from `location`.
//   * resolveLocationParams() is the only place the host layer reads
//     `location.search`; eslint.config.mjs bans `URLSearchParams` anywhere else
//     in html/ and tests/web/params-registry.test.mjs scans for stragglers.
//
// Resolution order for a key: the URL value, then its storage key, then the
// default. A value that does not parse (or is empty) counts as absent, so a
// stale `?governor=` or a garbled stored setting falls through instead of
// pinning the page to something nobody asked for.
//
// The render worker has no `location` or localStorage of its own, so the page
// resolves once and hands the worker the result (ProjectMContext options).

/** Where a parameter takes effect: the main-thread engine, the render worker, or both. */
export type ParamTopology = 'main' | 'worker';

interface ParamBase {
    /** One line for the generated docs table. */
    readonly doc: string;
    readonly topologies: readonly ParamTopology[];
    /** localStorage key consulted when the URL does not set the parameter. */
    readonly storageKey?: string;
    /** Declared so a feature has a slot to fill; nothing reads it yet. */
    readonly reserved?: true;
}

/** `1`/`true` are on, `0`/`false` are off. `bare` makes a value-less `?key` on. */
export interface BoolParam extends ParamBase {
    readonly kind: 'bool';
    readonly default: boolean;
    readonly bare?: true;
}

/** A base-10 integer; outside min..max counts as absent. */
export interface IntParam extends ParamBase {
    readonly kind: 'int';
    readonly default: number;
    readonly min?: number;
    readonly max?: number;
}

/** A finite number; outside min..max counts as absent. */
export interface FloatParam extends ParamBase {
    readonly kind: 'float';
    readonly default: number;
    readonly min?: number;
    readonly max?: number;
}

/** The literal `auto` or a number >= min. */
export interface AutoFloatParam extends ParamBase {
    readonly kind: 'autoFloat';
    readonly default: number | 'auto';
    readonly min: number;
}

/** One of a closed list. */
export interface EnumParam extends ParamBase {
    readonly kind: 'enum';
    readonly values: readonly string[];
    readonly default: string | null;
    readonly ignoreCase?: true;
}

/** A non-empty string, optionally restricted to an allow-list pattern. */
export interface StringParam extends ParamBase {
    readonly kind: 'string';
    readonly default: string | null;
    readonly allow?: RegExp;
}

export type ParamDef = BoolParam | IntParam | FloatParam | AutoFloatParam | EnumParam | StringParam;

const BOTH = ['main', 'worker'] as const;
const MAIN = ['main'] as const;

/** The context profiles of projectm-context-config.js (CONTEXT_PROFILES); a test keeps them equal. */
export const CONTEXT_PROFILE_NAMES = ['quality', 'balanced', 'battery', 'low-latency'] as const;

/**
 * Below this many logical cores `meshQuality=auto` resolves to `low` (64x48).
 * docs/PERFORMANCE.md "Mesh size". One threshold for both topologies.
 */
export const MESH_AUTO_LOW_THRESHOLD_CORES = 8;

export const PARAM_DEFS = {
    // ---- Engine, context attributes (docs/EMSCRIPTEN.md "WebGL context attributes") ----
    profile: {
        kind: 'enum',
        values: CONTEXT_PROFILE_NAMES,
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Context profile (`quality`, `balanced`, `battery`, `low-latency`). Attributes the URL does not set come from the profile.',
    },
    aa: {
        kind: 'bool',
        default: false,
        storageKey: 'canvasAA',
        topologies: BOTH,
        doc: 'MSAA on the canvas. Explicit (URL or storage) values win over a profile.',
    },
    capture: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Keep a readable back buffer (`preserveDrawingBuffer`) and skip non-deterministic network I/O. `window.__projectMCaptureMode` does the same.',
    },
    fboPrecision: {
        kind: 'enum',
        values: ['high', 'byte', 'half'],
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Dual-FBO format. Unset: `half`, or the profile’s.',
    },
    feedback: {
        kind: 'enum',
        values: ['8', '16', 'auto'],
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Bits per channel of the presets’ feedback loop: `16` is half float (trails fade to black, no banding), for twice the memory. `auto` is the build’s default, 8. Unset: `auto`, or the profile’s.',
    },
    lines: {
        kind: 'enum',
        values: ['smooth', 'classic'],
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'How waves, shape outlines, motion vectors and dots are drawn: `smooth` is anti-aliased and as wide as the canvas asks for, `classic` is one pixel wide on every canvas (to compare with, for one release). Unset: `smooth`.',
    },
    lineScale: {
        kind: 'float',
        default: 1,
        min: 0.25,
        max: 8,
        topologies: BOTH,
        doc: 'Widens or thins smooth lines and dots.',
    },
    depth: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Depth + stencil attachment on the canvas (off by default).',
    },
    gpu: {
        kind: 'enum',
        values: ['webgl', 'webgpu', 'auto'],
        default: 'webgl',
        storageKey: 'gpu',
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Graphics API, which picks the bundle: `webgl`, `webgpu`, or `auto` (WebGPU where the browser has an adapter). Without WebGPU, or without a WebGPU build of this version, both draw with WebGL 2.',
    },
    hdr: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'HDR output, with `gpu=webgpu` only: a 16-bit float Display P3 canvas whose highlights go above SDR white, where the display and the browser have it.',
    },
    transparent: {
        kind: 'bool',
        default: false,
        storageKey: 'projectm:transparencyMode',
        topologies: MAIN,
        doc: 'Start with the glass layer transparent (core page).',
    },
    // ---- Render settings --------------------------------------------------
    targetFps: {
        kind: 'int',
        default: 60,
        min: 1,
        storageKey: 'targetFps',
        topologies: BOTH,
        doc: 'Frame-rate target for the adaptive governor.',
    },
    governor: {
        kind: 'bool',
        default: true,
        storageKey: 'qualityGovernor',
        topologies: BOTH,
        doc: 'Adaptive quality governor. An empty `?governor=` is ignored.',
    },
    meshQuality: {
        kind: 'enum',
        values: ['auto', 'low', 'high'],
        default: 'auto',
        storageKey: 'meshQuality',
        topologies: BOTH,
        doc: 'Per-pixel mesh (`low` 64×48, `high` 80×60). `auto` picks `low` below 8 logical cores; the resolved value is always `low` or `high`.',
    },
    maxDpr: {
        kind: 'float',
        default: 0,
        min: 0.25,
        max: 8,
        storageKey: 'maxDpr',
        topologies: BOTH,
        doc: 'Caps the devicePixelRatio the canvas is sized with (the benchmark page’s “Optimise for this device” stores one). Unset: no cap.',
    },
    renderWorker: {
        kind: 'bool',
        default: true,
        storageKey: 'renderWorker',
        topologies: MAIN,
        doc: 'Pick the topology: `1` renders in the OffscreenCanvas worker, `0` on the main thread.',
    },
    blurPath: {
        kind: 'enum',
        values: ['copy', 'direct'],
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Render-path ablation: `copy` forces the blur copy path.',
    },
    copyPath: {
        kind: 'enum',
        values: ['shader', 'blit'],
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Render-path ablation: `shader` forces the shader copy.',
    },
    perPixelEval: {
        kind: 'enum',
        values: ['cpu', 'gpu'],
        default: null,
        ignoreCase: true,
        topologies: BOTH,
        doc: 'Render-path ablation: `cpu` forces per-pixel equations onto the CPU.',
    },
    // ---- Musical scheduling (projectM-4/rhythm.h) ---------------------------
    switchOn: {
        kind: 'enum',
        values: ['timer', 'bars', 'section'],
        default: 'timer',
        topologies: BOTH,
        doc: 'What triggers a preset switch.',
    },
    switchBars: {
        kind: 'int',
        default: 16,
        min: 1,
        topologies: BOTH,
        doc: 'Bars between switches when `switchOn=bars`.',
    },
    transitionBeats: {
        kind: 'float',
        default: 0,
        min: 0.000001,
        topologies: BOTH,
        doc: 'Transition length in beats (0: the engine’s timed transition).',
    },
    bpm: {
        kind: 'float',
        default: 0,
        min: 0.000001,
        topologies: BOTH,
        doc: 'Tempo hint in BPM (0: detect).',
    },
    switchPhrase: {
        kind: 'int',
        default: 0,
        min: 2,
        topologies: BOTH,
        doc: 'Phrase length in bars for beat-aligned switches (0: off).',
    },
    dropCut: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Hard-cut to the next preset on a detected drop.',
    },
    rhythmLatency: {
        kind: 'autoFloat',
        default: 'auto',
        min: 0,
        topologies: BOTH,
        doc: 'Beat-clock latency compensation: `auto` or milliseconds (0: none).',
    },
    rhythmNudge: {
        kind: 'float',
        default: 0,
        storageKey: 'rhythmLatencyNudge',
        topologies: BOTH,
        doc: 'The “tap to align” nudge in milliseconds.',
    },
    rhythmDebug: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Log bars and sections to the console.',
    },
    presetDuration: {
        kind: 'float',
        default: 40,
        min: 5,
        topologies: MAIN,
        doc: 'Seconds between the shell’s timed preset switches (>= 5).',
    },
    // ---- Live input (docs/LIVE_INPUT.md) ------------------------------------
    liveTex: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Feed a camera or video into a live texture.',
    },
    liveTexName: {
        kind: 'string',
        default: 'webcam',
        allow: /^[A-Za-z0-9_]{1,64}$/,
        topologies: BOTH,
        doc: 'The live texture’s name (`sampler_<name>`).',
    },
    liveTexSrc: {
        kind: 'string',
        default: 'camera',
        topologies: BOTH,
        doc: '`camera`, or the URL of a video file.',
    },
    liveTexSize: {
        kind: 'int',
        default: 0,
        min: 1,
        topologies: BOTH,
        doc: 'Longest edge of the live texture in pixels (0: the module’s default).',
    },
    // ---- Presets and content ---------------------------------------------------
    wasm: {
        kind: 'string',
        default: null,
        topologies: BOTH,
        doc: 'WASM bundle version (`040`, ...). Normalised against the build manifest by `resolveSelectedWasmVersion()`; its own localStorage key is `projectm-wasm-version`.',
    },
    mode: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: '`weeks_on_fire` points the page at the weeks corpora.',
    },
    presetApi: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'Preset API base URL. Beats `window.PROJECTM_PRESET_API_BASE` and the `apiBase` localStorage key.',
    },
    localPresets: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Local preset drop target and the preset dev panel.',
    },
    // ---- Developer tools -----------------------------------------------------------
    debugSender: {
        kind: 'bool',
        default: false,
        bare: true,
        topologies: MAIN,
        doc: 'Show the PCM test-sender panel off localhost.',
    },
    audioTest: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Synthetic audio test panel.',
    },
    experimental: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'The experimental bridge (docs/EXPERIMENTAL_PRESET_HOOKS.md).',
    },
    depthModule: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'URL of the depth-estimation module for the experimental bridge.',
    },
    devPreset: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Preset hot-reload panel.',
    },
    devPresetUrl: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'Poll URL prefilled in the preset hot-reload panel.',
    },
    devPoll: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Start polling `devPresetUrl` at once.',
    },
    devPollMs: {
        kind: 'int',
        default: 2000,
        min: 500,
        topologies: MAIN,
        doc: 'Polling interval of the preset hot-reload panel (>= 500).',
    },
    simulateInitFail: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Show the init-error overlay without a real failure.',
    },
    // ---- Audio input -------------------------------------------------------------------
    projectm: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Marks a player page as a projectM audio feeder.',
    },
    pcmDebug: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Log every external PCM chunk.',
    },
    pcmhud: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Show the PCM ingress HUD.',
    },
    rev: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'Cache-busting revision the FLAC player page forwards to its assets.',
    },
    // ---- Performance tooling (docs/PERFORMANCE.md) --------------------------------------
    perfhud: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Show the performance HUD.',
    },
    benchmark: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Run the frame-time benchmark (implies the HUD).',
    },
    frames: {
        kind: 'int',
        default: 500,
        min: 1,
        topologies: BOTH,
        doc: 'Frames the benchmark samples.',
    },
    preset: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'Preset file the benchmark loads.',
    },
    crossfade: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Benchmark preset crossfades (needs the main-thread topology).',
    },
    crossfadeSec: {
        kind: 'float',
        default: 20,
        min: 0.5,
        topologies: MAIN,
        doc: 'Length of the crossfade benchmark in seconds (>= 0.5).',
    },
    crossfadePresets: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'Comma-separated presets the crossfade benchmark alternates between.',
    },
    presetSwitchBench: {
        kind: 'bool',
        default: false,
        topologies: MAIN,
        doc: 'Benchmark preset switching (needs the main-thread topology).',
    },
    // ---- Reserved ---------------------------------------------------------------------------
    xr: {
        kind: 'bool',
        default: false,
        reserved: true,
        topologies: MAIN,
        doc: 'Reserved for WebXR (`xrCompatible`, #288). Parsed, not yet read.',
    },
} as const satisfies Record<string, ParamDef>;

export type ParamKey = keyof typeof PARAM_DEFS;

type ValueOf<D extends ParamDef> = D extends BoolParam
    ? boolean
    : D extends IntParam | FloatParam
      ? number
      : D extends AutoFloatParam
        ? number | 'auto'
        : D extends EnumParam
          ? D['values'][number] | (D['default'] extends null ? null : never)
          : D extends StringParam
            ? string | (D['default'] extends null ? null : never)
            : never;

type ParamValues = { -readonly [K in ParamKey]: ValueOf<(typeof PARAM_DEFS)[K]> };

/**
 * What resolveParams() returns: every key's value, frozen. `meshQuality` is
 * already resolved to a concrete tier. `explicit` lists the keys the URL or
 * storage set (as opposed to the default).
 */
export type ResolvedParams = Readonly<Omit<ParamValues, 'meshQuality'> & { meshQuality: 'low' | 'high' }> & {
    readonly explicit: readonly ParamKey[];
};

/** The part of URLSearchParams the resolver uses. */
export interface QueryLike {
    get(name: string): string | null;
}

/** The part of Storage the resolver uses. */
export interface StorageLike {
    getItem(key: string): string | null;
}

export interface ParamsEnv {
    /** navigator.hardwareConcurrency, for `meshQuality=auto`. */
    readonly hardwareConcurrency?: number | undefined;
}

/** Anything a module may be handed where it needs the page's parameters. */
export type ParamsSource = ResolvedParams | QueryLike | string | null | undefined;

const resolvedParams = new WeakSet<object>();

function parseBool(raw: string, def: BoolParam): boolean | undefined {
    const text = raw.trim().toLowerCase();
    if (text === '1' || text === 'true') return true;
    if (text === '0' || text === 'false') return false;
    if (text === '' && def.bare) return true;
    return undefined;
}

function parseNumber(raw: string, integer: boolean): number | undefined {
    const value = integer ? parseInt(raw, 10) : parseFloat(raw);
    return Number.isFinite(value) ? value : undefined;
}

function inRange(value: number, def: { min?: number; max?: number }): boolean {
    return (def.min === undefined || value >= def.min) && (def.max === undefined || value <= def.max);
}

function parseRaw(raw: string, def: ParamDef): boolean | number | string | undefined {
    switch (def.kind) {
        case 'bool':
            return parseBool(raw, def);
        case 'int':
        case 'float': {
            const value = parseNumber(raw, def.kind === 'int');
            return value !== undefined && inRange(value, def) ? value : undefined;
        }
        case 'autoFloat': {
            if (raw.trim().toLowerCase() === 'auto') return 'auto';
            const value = parseNumber(raw, false);
            return value !== undefined && value >= def.min ? value : undefined;
        }
        case 'enum': {
            const value = def.ignoreCase ? raw.trim().toLowerCase() : raw;
            return def.values.includes(value) ? value : undefined;
        }
        case 'string':
            return raw !== '' && (!def.allow || def.allow.test(raw)) ? raw : undefined;
    }
}

function readStored(storage: StorageLike | null | undefined, key: string): string | null {
    try {
        return storage ? storage.getItem(key) : null;
    } catch {
        return null; // blocked (private mode, sandboxed iframe)
    }
}

/**
 * `auto` mesh quality for a machine: `low` below MESH_AUTO_LOW_THRESHOLD_CORES
 * logical cores, else `high`; `low`/`high` pass through. The one rule both
 * topologies and `setMeshQuality()` share.
 */
export function resolveMeshQuality(requested: string | null | undefined, hardwareConcurrency?: number): 'low' | 'high' {
    if (requested === 'low' || requested === 'high') return requested;
    return (hardwareConcurrency || 1) < MESH_AUTO_LOW_THRESHOLD_CORES ? 'low' : 'high';
}

/**
 * The page's parameters from a query string (leading `?` optional) or a
 * URLSearchParams, with `storage` consulted for keys the URL does not set. Pure:
 * it reads nothing from the page. Called once at boot.
 */
export function resolveParams(
    source: string | QueryLike | null | undefined,
    storage?: StorageLike | null,
    env: ParamsEnv = {}
): ResolvedParams {
    const query: QueryLike =
        typeof source === 'string' ? new URLSearchParams(source) : (source ?? new URLSearchParams());
    const values: Record<string, unknown> = {};
    const explicit: ParamKey[] = [];
    for (const key of Object.keys(PARAM_DEFS) as ParamKey[]) {
        const def: ParamDef = PARAM_DEFS[key];
        let value: boolean | number | string | undefined;
        const fromUrl = query.get(key);
        if (fromUrl !== null) value = parseRaw(fromUrl, def);
        if (value === undefined && def.storageKey !== undefined) {
            const stored = readStored(storage, def.storageKey);
            if (stored !== null) value = parseRaw(stored, def);
        }
        if (value !== undefined) explicit.push(key);
        values[key] = value ?? def.default;
    }
    values['meshQuality'] = resolveMeshQuality(values['meshQuality'] as string, env.hardwareConcurrency);
    values['explicit'] = Object.freeze(explicit);
    const resolved = Object.freeze(values) as ResolvedParams;
    resolvedParams.add(resolved);
    return resolved;
}

/** Whether `value` came out of resolveParams(). */
export function isResolvedParams(value: unknown): value is ResolvedParams {
    return typeof value === 'object' && value !== null && resolvedParams.has(value);
}

/** The window-ish object resolveLocationParams() reads. */
export interface LocationHost {
    readonly location?: { readonly search?: string } | undefined;
    readonly localStorage?: StorageLike | undefined;
    readonly navigator?: { readonly hardwareConcurrency?: number } | undefined;
}

function pageStorage(host: LocationHost | null | undefined): StorageLike | null {
    try {
        return host?.localStorage ?? null;
    } catch {
        return null; // sandboxed iframe: access itself throws
    }
}

function pageCores(host: LocationHost | null | undefined): number | undefined {
    try {
        return host?.navigator?.hardwareConcurrency;
    } catch {
        return undefined;
    }
}

/**
 * `source` as ResolvedParams, for entry points that accept what a caller or a
 * test has on hand. Already resolved: itself. Nothing (`undefined`/`null`): the
 * page's own, as resolveLocationParams(). A query string or URLSearchParams:
 * resolved against `storage`, which defaults to the page's localStorage (pass
 * `null` for none) and the page's core count.
 */
export function paramsFrom(source: ParamsSource, storage?: StorageLike | null, env?: ParamsEnv): ResolvedParams {
    if (isResolvedParams(source)) return source;
    if (source === undefined || source === null) return resolveLocationParams();
    return resolveParams(
        source,
        storage === undefined ? pageStorage(globalThis as LocationHost) : storage,
        env ?? { hardwareConcurrency: pageCores(globalThis as LocationHost) }
    );
}

/**
 * The page's own parameters: `location.search`, localStorage and
 * `navigator.hardwareConcurrency`, each guarded (a sandboxed iframe throws on
 * localStorage access). The only function in html/ that reads `location.search`.
 */
export function resolveLocationParams(host: LocationHost | null | undefined = globalThis as LocationHost): ResolvedParams {
    let search = '';
    try {
        search = host?.location?.search ?? '';
    } catch {
        search = '';
    }
    return resolveParams(search, pageStorage(host), { hardwareConcurrency: pageCores(host) });
}

/**
 * `search` with one key set, every other key kept. For the redirects that put a
 * parameter in the URL (the WASM picker): they rewrite the query, they do not
 * read settings from it.
 */
export function withQueryParam(search: string, key: string, value: string): string {
    const next = new URLSearchParams(search);
    next.set(key, value);
    return next.toString();
}

/**
 * Reloads the page with `key=value` in its query (the WASM picker's way of
 * switching bundles), every other parameter kept.
 */
export function setLocationQueryParam(host: { location: { search: string } }, key: ParamKey, value: string): void {
    host.location.search = withQueryParam(host.location.search, key, value);
}
