// GENERATED from projectm-params.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
const BOTH = ['main', 'worker'];
const MAIN = ['main'];
export const CONTEXT_PROFILE_NAMES = ['quality', 'balanced', 'battery', 'low-latency'];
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
        min: 1e-6,
        topologies: BOTH,
        doc: 'Transition length in beats (0: the engine’s timed transition).',
    },
    bpm: {
        kind: 'float',
        default: 0,
        min: 1e-6,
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
        default: 2e3,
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
};
const resolvedParams = /* @__PURE__ */ new WeakSet();
function parseBool(raw, def) {
    const text = raw.trim().toLowerCase();
    if (text === '1' || text === 'true') return true;
    if (text === '0' || text === 'false') return false;
    if (text === '' && def.bare) return true;
    return void 0;
}
function parseNumber(raw, integer) {
    const value = integer ? parseInt(raw, 10) : parseFloat(raw);
    return Number.isFinite(value) ? value : void 0;
}
function inRange(value, def) {
    return (def.min === void 0 || value >= def.min) && (def.max === void 0 || value <= def.max);
}
function parseRaw(raw, def) {
    switch (def.kind) {
        case 'bool':
            return parseBool(raw, def);
        case 'int':
        case 'float': {
            const value = parseNumber(raw, def.kind === 'int');
            return value !== void 0 && inRange(value, def) ? value : void 0;
        }
        case 'autoFloat': {
            if (raw.trim().toLowerCase() === 'auto') return 'auto';
            const value = parseNumber(raw, false);
            return value !== void 0 && value >= def.min ? value : void 0;
        }
        case 'enum': {
            const value = def.ignoreCase ? raw.trim().toLowerCase() : raw;
            return def.values.includes(value) ? value : void 0;
        }
        case 'string':
            return raw !== '' && (!def.allow || def.allow.test(raw)) ? raw : void 0;
    }
}
function readStored(storage, key) {
    try {
        return storage ? storage.getItem(key) : null;
    } catch {
        return null;
    }
}
export function resolveMeshQuality(requested, hardwareConcurrency) {
    if (requested === 'low' || requested === 'high') return requested;
    return (hardwareConcurrency || 1) < MESH_AUTO_LOW_THRESHOLD_CORES ? 'low' : 'high';
}
export function resolveParams(source, storage, env = {}) {
    const query = typeof source === 'string' ? new URLSearchParams(source) : (source ?? new URLSearchParams());
    const values = {};
    const explicit = [];
    for (const key of Object.keys(PARAM_DEFS)) {
        const def = PARAM_DEFS[key];
        let value;
        const fromUrl = query.get(key);
        if (fromUrl !== null) value = parseRaw(fromUrl, def);
        if (value === void 0 && def.storageKey !== void 0) {
            const stored = readStored(storage, def.storageKey);
            if (stored !== null) value = parseRaw(stored, def);
        }
        if (value !== void 0) explicit.push(key);
        values[key] = value ?? def.default;
    }
    values['meshQuality'] = resolveMeshQuality(values['meshQuality'], env.hardwareConcurrency);
    values['explicit'] = Object.freeze(explicit);
    const resolved = Object.freeze(values);
    resolvedParams.add(resolved);
    return resolved;
}
export function isResolvedParams(value) {
    return typeof value === 'object' && value !== null && resolvedParams.has(value);
}
function pageStorage(host) {
    try {
        return host?.localStorage ?? null;
    } catch {
        return null;
    }
}
function pageCores(host) {
    try {
        return host?.navigator?.hardwareConcurrency;
    } catch {
        return void 0;
    }
}
export function paramsFrom(source, storage, env) {
    if (isResolvedParams(source)) return source;
    if (source === void 0 || source === null) return resolveLocationParams();
    return resolveParams(
        source,
        storage === void 0 ? pageStorage(globalThis) : storage,
        env ?? { hardwareConcurrency: pageCores(globalThis) }
    );
}
export function resolveLocationParams(host = globalThis) {
    let search = '';
    try {
        search = host?.location?.search ?? '';
    } catch {
        search = '';
    }
    return resolveParams(search, pageStorage(host), { hardwareConcurrency: pageCores(host) });
}
export function withQueryParam(search, key, value) {
    const next = new URLSearchParams(search);
    next.set(key, value);
    return next.toString();
}
export function setLocationQueryParam(host, key, value) {
    host.location.search = withQueryParam(host.location.search, key, value);
}
