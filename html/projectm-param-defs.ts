// projectm-param-defs.ts
//
// The table behind projectm-params.ts: every URL parameter of the host pages, with
// its type, default, storage key, topologies and doc line. Import it through
// projectm-params.js, which re-exports it with the resolver.
// docs/HOST_LAYER.md's parameter table is generated from it (`npm run build:params-docs`).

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
    // ---- Replay links (the Copy Link command, html/projectm-replay-link.ts) -------
    replay: {
        kind: 'string',
        default: null,
        topologies: BOTH,
        doc: 'URL of the preset to start with instead of the startup presets, absolute or relative to the page. Only this site, the public preset library and `presetApi` are read.',
    },
    mashup: {
        kind: 'string',
        default: null,
        // encodeRecipe() in projectm-mashup-recipe.ts: format, collection version, seed, six donors, locks, mutations.
        allow: /^1\.[0-9a-z]{1,16}(\.[0-9a-z]{0,7}){8}(\.\d{1,3}-[0-9a-z]{1,7}){0,24}$/,
        topologies: BOTH,
        doc: 'A mash-up to start with instead of the startup presets: the recipe Copy Link writes (docs/MASHUP.md).',
    },
    seed: {
        kind: 'int',
        default: 0,
        min: 0,
        max: 0xffffffff,
        topologies: BOTH,
        doc: 'The random seed `replay` starts from.',
    },
    song: {
        kind: 'string',
        default: null,
        topologies: MAIN,
        doc: 'URL of a song to offer with a play button (browsers do not start sound without a click). The same sites as `replay`. On `weeks-on-fire-kiosk.html`, the song to begin with: such a URL, or the id of a Weeks on Fire song (`daisy-bell`).',
    },
    songAt: {
        kind: 'float',
        default: 0,
        min: 0,
        max: 86400,
        topologies: MAIN,
        doc: 'Where in `song` to start, in seconds.',
    },
    songTitle: {
        kind: 'bool',
        default: true,
        topologies: MAIN,
        doc: '`weeks-on-fire-kiosk.html` only: `0` hides the title and artist shown when a song starts.',
    },
    flashLimit: {
        kind: 'bool',
        default: false,
        topologies: BOTH,
        doc: 'Start with the flash limiter on (docs/FLASH_LIMITER.md).',
    },
    qvars: {
        kind: 'string',
        default: null,
        allow: /^[1-8]:(0|1|0\.\d{1,4})(,[1-8]:(0|1|0\.\d{1,4})){0,7}$/,
        topologies: BOTH,
        doc: 'Performance sliders to start with: `1:0.5,3:0.25` sets q1 and q3.',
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
