// projectm-context-config.js
//
// The WebGL context config a host passes to create_host_with_config(): one
// encoder for both topologies. The main thread calls the export with it; the
// OffscreenCanvas render worker receives the same object in its `init` message
// and passes the same three numbers. See docs/EMSCRIPTEN.md "WebGL context
// attributes".

import {
    DEFAULT_HOST,
    createHost,
    createHostWithConfig,
    getLastInitError,
    init as wasmInit,
    initWithCanvases,
    setContextConfig,
} from './generated/projectm-wasm-api.js';
import { FORMAT_NAMES } from './projectm-fbo-format.js';
import {
    CONTEXT_BACKEND_NAMES,
    CONTEXT_CONFIG_ENUMS,
    CONTEXT_CONFIG_FLAGS,
    CONTEXT_FBO_PRECISION_NAMES,
    CONTEXT_POWER_PREFERENCE_NAMES,
    CONTEXT_RESERVED_FLAGS,
    CONTEXT_SNAPSHOT_LAYOUT,
} from './generated/projectm-context-fields.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('context-config');

// The flag bits, enum numberings and snapshot layout are generated from
// cmake/WasmContextManifest.json, as are the C++ header and the TypeScript type
// (`npm run check:wasm-dts` fails when the three disagree).
export {
    CONTEXT_BACKEND_NAMES,
    CONTEXT_CONFIG_ENUMS,
    CONTEXT_CONFIG_FLAGS,
    CONTEXT_FBO_PRECISION_NAMES,
    CONTEXT_POWER_PREFERENCE_NAMES,
    CONTEXT_RESERVED_FLAGS,
    CONTEXT_SNAPSHOT_LAYOUT,
};

/**
 * @typedef {import('@projectm/types/context').ProjectMContextOptions} ProjectMContextOptions
 * @typedef {import('@projectm/types/context').ProjectMContextSnapshot} ProjectMContextSnapshot
 * @typedef {import('@projectm/types/context').ProjectMContextCaps} ProjectMContextCaps
 * @typedef {import('@projectm/types/context').ProjectMContextLimits} ProjectMContextLimits
 * @typedef {import('@projectm/types/context').ProjectMContextAttributes} ProjectMContextAttributes
 * @typedef {import('@projectm/types/context').ProjectMContextAttributeMismatch} ProjectMContextAttributeMismatch
 * @typedef {import('@projectm/types/render-worker').WasmContextConfig} WasmContextConfig
 */

/**
 * Bits of get_context_snapshot()'s result. Mirrors WasmContextSnapshotBit in
 * src/wasm/WasmWebGLContext.hpp (tests/web/projectm-context-config.test.mjs
 * keeps the two identical).
 */
export const CONTEXT_SNAPSHOT_BITS = Object.freeze({
    /** The host has a context; without it the whole result is 0. */
    valid: 1 << 0,
    floatColorBuffer: 1 << 1,
    floatBlend: 1 << 2,
    loseContext: 1 << 3,
    /** The attribute fields are set (bundles before they existed leave this 0). */
    attributesKnown: 1 << 4,
    halfFloatColorBuffer: 1 << 5,
    floatLinear: 1 << 6,
    textureFilterAnisotropic: 1 << 7,
    parallelShaderCompile: 1 << 10,
    /** The extension bits are the context's whole enabled set (bundles before the allow-list leave this 0). */
    extensionsKnown: 1 << 11,
    /** EXT_disjoint_timer_query_webgl2 is offered (not enabled: the perf HUD enables it to time). */
    timerQuery: 1 << 14,
    /** get_context_limit() answers on this bundle (bundles before it leave this 0). */
    limitsKnown: 1 << 15,
    /** get_context_snapshot_ext() holds the version-2 word (bundles before it leave this 0). */
    extended: CONTEXT_SNAPSHOT_LAYOUT.extended,
});

/**
 * get_context_limit()'s argument for each limit. Mirrors WasmContextLimit in
 * src/wasm/WasmWebGLContext.hpp (tests/web/projectm-context-config.test.mjs
 * keeps the two identical).
 */
export const CONTEXT_LIMITS = Object.freeze({
    maxTextureSize: 0,
    maxRenderbufferSize: 1,
    maxSamples: 2,
});

/**
 * The WebGL extensions the engine enables (its allow-list, in this order), and the
 * snapshot bit that says each one is on.
 * @type {ReadonlyArray<readonly [string, keyof typeof CONTEXT_SNAPSHOT_BITS]>}
 */
const SNAPSHOT_EXTENSIONS = Object.freeze([
    ['EXT_color_buffer_float', 'floatColorBuffer'],
    ['EXT_color_buffer_half_float', 'halfFloatColorBuffer'],
    ['OES_texture_float_linear', 'floatLinear'],
    ['EXT_float_blend', 'floatBlend'],
    ['EXT_texture_filter_anisotropic', 'textureFilterAnisotropic'],
    ['KHR_parallel_shader_compile', 'parallelShaderCompile'],
    ['WEBGL_lose_context', 'loseContext'],
]);
/** Where the active dual-FBO format (FboFloatFormat) sits in the result, and how wide it is. */
export const CONTEXT_SNAPSHOT_FORMAT_SHIFT = CONTEXT_CONFIG_ENUMS.fboPrecision.shift;
export const CONTEXT_SNAPSHOT_FORMAT_MASK = CONTEXT_CONFIG_ENUMS.fboPrecision.mask;
/** The context's real powerPreference, in the create_host_with_config() numbering. */
export const CONTEXT_SNAPSHOT_POWER_SHIFT = CONTEXT_CONFIG_ENUMS.powerPreference.shift;
export const CONTEXT_SNAPSHOT_POWER_MASK = CONTEXT_CONFIG_ENUMS.powerPreference.mask;
/** The context's real attributes, as {@link CONTEXT_CONFIG_FLAGS} bits (version 1: the first nine). */
export const CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT = CONTEXT_SNAPSHOT_LAYOUT.attributesShift;
export const CONTEXT_SNAPSHOT_ATTRIBUTES_MASK = CONTEXT_SNAPSHOT_LAYOUT.attributesMask;

/**
 * A name → its index in a generated numbering, or the field's default for a
 * name the table does not have (an unknown powerPreference is high-performance,
 * an unknown fboPrecision RGBA16F: the documented defaults, not a clamp).
 *
 * @param {ReadonlyArray<string>} names
 * @param {unknown} name
 * @param {number} fallback
 */
function enumIndex(names, name, fallback) {
    const i = typeof name === 'string' ? names.indexOf(name) : -1;
    return i >= 0 ? i : fallback;
}

/**
 * An index → its name, or the default's name for an index the table does not have.
 *
 * @template {string} T
 * @param {ReadonlyArray<T>} names
 * @param {number} index
 * @param {number} fallback
 * @returns {T}
 */
function enumName(names, index, fallback) {
    return names[index] ?? /** @type {T} */ (names[fallback]);
}

/**
 * Attribute flags (+ power preference) → named attributes, in the option names
 * a host passes them by.
 *
 * @param {number} flags {@link CONTEXT_CONFIG_FLAGS} bits.
 * @param {number} powerPreference create_host_with_config() numbering.
 * @returns {ProjectMContextAttributes}
 */
export function decodeContextAttributes(flags, powerPreference) {
    /** @type {Record<string, boolean | string>} */
    const attributes = {};
    for (const [name, bit] of Object.entries(CONTEXT_CONFIG_FLAGS)) {
        attributes[name] = (flags & bit) !== 0;
    }
    attributes.powerPreference = enumName(
        CONTEXT_POWER_PREFERENCE_NAMES, powerPreference, CONTEXT_CONFIG_ENUMS.powerPreference.default);
    return /** @type {ProjectMContextAttributes} */ (Object.freeze(attributes));
}

/**
 * Where the context differs from the config it was created for: "requested vs
 * effective", one entry per attribute, in {@link decodeContextAttributes}'s
 * order. Empty when they agree. A browser may legitimately not offer antialias
 * or desynchronized; anything else here means the canvas could not be given a
 * context of its own (a canvas keeps its first context, and the engine can only
 * swap in a fresh element on the main thread).
 *
 * Manual present (explicitSwapControl) renders through an offscreen back
 * buffer, for which Emscripten always creates the context with
 * preserveDrawingBuffer: that one is expected, not a mismatch.
 *
 * @param {WasmContextConfig} requested
 * @param {ProjectMContextAttributes} effective
 * @returns {ReadonlyArray<ProjectMContextAttributeMismatch>}
 */
export function contextAttributeMismatches(requested, effective) {
    const f = CONTEXT_CONFIG_FLAGS;
    const granted = (requested.flags & f.explicitSwapControl) !== 0
        ? requested.flags | f.preserveDrawingBuffer
        : requested.flags;
    const wanted = decodeContextAttributes(granted, requested.powerPreference);
    /** @type {ProjectMContextAttributeMismatch[]} */
    const mismatches = [];
    for (const attribute of /** @type {Array<keyof ProjectMContextAttributes>} */ (Object.keys(wanted))) {
        if (wanted[attribute] !== effective[attribute]) {
            mismatches.push(Object.freeze({ attribute, requested: wanted[attribute], effective: effective[attribute] }));
        }
    }
    return Object.freeze(mismatches);
}

/**
 * The snapshot's version-2 word (get_context_snapshot_ext()), or null for a
 * version-1 snapshot (the packed int does not set `extended`: an older bundle).
 * Throws on a word whose version this page does not know, rather than reading
 * its fields with this version's layout.
 *
 * @param {number} bits get_context_snapshot()'s result.
 * @param {number | null | undefined} ext get_context_snapshot_ext()'s result.
 * @returns {{ attributeFlags: number, backend: import('@projectm/types/context-fields').ContextBackend } | null}
 */
export function decodeSnapshotExt(bits, ext) {
    const L = CONTEXT_SNAPSHOT_LAYOUT;
    if ((bits & L.extended) === 0) {
        return null;
    }
    const word = Number(ext);
    const version = Number.isInteger(word) ? (word >>> L.extVersionShift) & L.extVersionMask : 0;
    if (version !== L.version) {
        throw new RangeError(`[pm:context-config] context snapshot version ${version} is not supported (this page reads 1 and ${L.version})`);
    }
    const backend = CONTEXT_CONFIG_ENUMS.backend;
    return {
        attributeFlags: (word >>> L.extAttributesShift) & L.extAttributesMask,
        backend: enumName(CONTEXT_BACKEND_NAMES, (word >>> backend.shift) & backend.mask, backend.default),
    };
}

/**
 * get_context_snapshot()'s packed int → what the host negotiated with WebGL, or
 * null when it says the host has no context (before init, or after teardown).
 * The result is frozen, so a host cannot edit what the engine reported.
 *
 * `extensions` lists the WebGL extensions the engine enabled, null on a bundle
 * from before the allow-list (which enabled every extension the browser offered).
 * `attributes` is what the context really has (getContextAttributes()), null on
 * a bundle that predates reporting it. Given the config the engine was created
 * with, `mismatches` lists where the two differ; without it, it is empty.
 *
 * A packed int with the `extended` bit is version 2: `ext` must then be
 * get_context_snapshot_ext()'s word, and a version this page does not know
 * throws ({@link decodeSnapshotExt}).
 *
 * @param {number} packed
 * @param {WasmContextConfig} [requested]
 * @param {number | null} [ext] get_context_snapshot_ext()'s result.
 * @returns {ProjectMContextSnapshot | null}
 */
export function decodeContextSnapshot(packed, requested, ext) {
    const bits = Number(packed);
    const b = CONTEXT_SNAPSHOT_BITS;
    if (!Number.isInteger(bits) || (bits & b.valid) === 0) {
        return null;
    }
    const v2 = decodeSnapshotExt(bits, ext);
    const raw = (bits >> CONTEXT_SNAPSHOT_FORMAT_SHIFT) & CONTEXT_SNAPSHOT_FORMAT_MASK;
    // An index the table does not know degrades to RGBA8, like getFboFormatName().
    const fboFormat = /** @type {0 | 1 | 2} */ (raw < FORMAT_NAMES.length ? raw : 2);
    const attributes = (bits & b.attributesKnown) !== 0
        ? decodeContextAttributes(
            v2 ? v2.attributeFlags : (bits >> CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT) & CONTEXT_SNAPSHOT_ATTRIBUTES_MASK,
            (bits >> CONTEXT_SNAPSHOT_POWER_SHIFT) & CONTEXT_SNAPSHOT_POWER_MASK)
        : null;
    return Object.freeze({
        version: v2 ? CONTEXT_SNAPSHOT_LAYOUT.version : 1,
        backend: v2 ? v2.backend : 'webgl',
        floatColorBuffer: (bits & b.floatColorBuffer) !== 0,
        floatBlend: (bits & b.floatBlend) !== 0,
        loseContext: (bits & b.loseContext) !== 0,
        fboFormat,
        fboFormatName: FORMAT_NAMES[fboFormat],
        extensions: (bits & b.extensionsKnown) !== 0
            ? Object.freeze(SNAPSHOT_EXTENSIONS.filter(([, bit]) => (bits & b[bit]) !== 0).map(([name]) => name))
            : null,
        attributes,
        mismatches: attributes && requested ? contextAttributeMismatches(requested, attributes) : Object.freeze([]),
    });
}
/**
 * The limits a host reads with get_context_limit(), in {@link CONTEXT_LIMITS}
 * order, or null when the bundle cannot answer (no export, or a snapshot without
 * the limitsKnown bit).
 *
 * @param {number} packed get_context_snapshot()'s result.
 * @param {(which: number) => number} getLimit get_context_limit() for this host.
 * @returns {ProjectMContextLimits | null}
 */
export function readContextLimits(packed, getLimit) {
    const bits = Number(packed);
    if (!Number.isInteger(bits) || (bits & CONTEXT_SNAPSHOT_BITS.limitsKnown) === 0) {
        return null;
    }
    const value = (/** @type {number} */ which) => {
        const n = Number(getLimit(which));
        return Number.isFinite(n) && n > 0 ? Math.trunc(n) : 0;
    };
    return Object.freeze({
        maxTextureSize: value(CONTEXT_LIMITS.maxTextureSize),
        maxRenderbufferSize: value(CONTEXT_LIMITS.maxRenderbufferSize),
        maxSamples: value(CONTEXT_LIMITS.maxSamples),
    });
}

/**
 * Everything the engine negotiated with WebGL, as one capability set: the
 * extensions it enabled (and the GPU timer the browser offers), whether it can
 * render to and filter float targets, its limits, and the attributes the
 * context really has. Null when the snapshot says the host has no context.
 *
 * This is what callers read instead of probing a context of their own: the
 * canvas sizing clamps to `maxRenderbufferSize`, the perf HUD's GPU timer only
 * runs where `timerQuery` is true. Fields a bundle cannot report are null
 * (`extensions` before the allow-list, the limits before get_context_limit()).
 *
 * @param {number} packed get_context_snapshot()'s result.
 * @param {ProjectMContextLimits | null} [limits] {@link readContextLimits}'s result.
 * @param {number | null} [ext] get_context_snapshot_ext()'s result.
 * @returns {ProjectMContextCaps | null}
 */
export function decodeContextCaps(packed, limits = null, ext = null) {
    const snapshot = decodeContextSnapshot(packed, undefined, ext);
    if (!snapshot) {
        return null;
    }
    const bits = Number(packed);
    const b = CONTEXT_SNAPSHOT_BITS;
    const has = (/** @type {number} */ bit) => (bits & bit) !== 0;
    return Object.freeze({
        extensions: snapshot.extensions,
        floatColorBuffer: snapshot.floatColorBuffer,
        halfFloatColorBuffer: has(b.halfFloatColorBuffer),
        floatLinear: has(b.floatLinear),
        floatBlend: snapshot.floatBlend,
        textureFilterAnisotropic: has(b.textureFilterAnisotropic),
        parallelShaderCompile: has(b.parallelShaderCompile),
        loseContext: snapshot.loseContext,
        // timerQuery arrived with the limits: without limitsKnown it is unknown, not false.
        timerQuery: has(b.limitsKnown) ? has(b.timerQuery) : null,
        maxTextureSize: limits ? limits.maxTextureSize || null : null,
        maxRenderbufferSize: limits ? limits.maxRenderbufferSize || null : null,
        maxSamples: limits ? limits.maxSamples : null,
        fboFormat: snapshot.fboFormat,
        fboFormatName: snapshot.fboFormatName,
        attributes: snapshot.attributes,
    });
}

/**
 * The context profiles (`contextProfile` option, `?profile=`): named attribute
 * sets for what a context is for. A profile only fills options the host left
 * undefined, so an explicit `antialias`, `powerPreference`, `desynchronized`,
 * `fboPrecision` or `feedbackPrecision` always wins over it. `qualityTierCeiling` is the best tier the
 * adaptive governor may step up to (set_quality_tier_ceiling(); 0 = full
 * quality). `balanced` is the defaults a context without a profile gets. See
 * docs/EMSCRIPTEN.md "Context profiles".
 */
export const CONTEXT_PROFILES = Object.freeze({
    /**
     * The discrete GPU, a half-float feedback loop, and the display's own resolution
     * (no governor cap; the canvas always follows devicePixelRatio). No MSAA and no
     * RGBA32F transitions: a preset is drawn into textures and reaches the canvas as
     * one full-screen quad, so neither showed in the picture.
     */
    quality: Object.freeze({
        powerPreference: 'high-performance',
        antialias: false,
        desynchronized: false,
        fboPrecision: 'half',
        feedbackPrecision: 16,
        qualityTierCeiling: 0,
    }),
    /** Today's defaults: the discrete GPU, no MSAA, RGBA16F transitions. */
    balanced: Object.freeze({
        powerPreference: 'high-performance',
        antialias: false,
        desynchronized: false,
        fboPrecision: 'half',
        feedbackPrecision: 'auto',
        qualityTierCeiling: 0,
    }),
    /**
     * Laptops on battery and embeds on someone else's page: the integrated GPU,
     * RGBA8 feedback and transitions (half the bandwidth of RGBA16F), and the governor held
     * at tier 1 or below (64x48 mesh, blur capped, 0.75x render scale).
     */
    battery: Object.freeze({
        powerPreference: 'low-power',
        antialias: false,
        desynchronized: false,
        fboPrecision: 'byte',
        feedbackPrecision: 8,
        qualityTierCeiling: 1,
    }),
    /**
     * Live performance: the `desynchronized` canvas hint (the browser may skip
     * the compositor's frame of latency where it supports it), no MSAA resolve.
     */
    'low-latency': Object.freeze({
        powerPreference: 'high-performance',
        antialias: false,
        desynchronized: true,
        fboPrecision: 'half',
        feedbackPrecision: 'auto',
        qualityTierCeiling: 0,
    }),
});

/** @typedef {keyof typeof CONTEXT_PROFILES} ContextProfileName */

/**
 * A profile name from a URL or an attribute, or null for anything else (an
 * unknown name is ignored, not an error: the context starts with the defaults).
 *
 * @param {unknown} name
 * @returns {ContextProfileName | null}
 */
export function parseContextProfile(name) {
    const key = typeof name === 'string' ? name.trim().toLowerCase() : '';
    return Object.prototype.hasOwnProperty.call(CONTEXT_PROFILES, key) ? /** @type {ContextProfileName} */ (key) : null;
}

/**
 * The options with `contextProfile`'s values filled in where the host left an
 * option undefined. Without a (known) profile, the options as given.
 *
 * @template {Partial<ProjectMContextOptions>} T
 * @param {T} options
 * @returns {T}
 */
export function withContextProfile(options) {
    const name = parseContextProfile(options.contextProfile);
    if (!name) {
        return options;
    }
    const profile = CONTEXT_PROFILES[name];
    return {
        ...options,
        powerPreference: options.powerPreference ?? profile.powerPreference,
        antialias: options.antialias ?? profile.antialias,
        desynchronized: options.desynchronized ?? profile.desynchronized,
        fboPrecision: options.fboPrecision ?? profile.fboPrecision,
        feedbackPrecision: options.feedbackPrecision ?? profile.feedbackPrecision,
    };
}

/**
 * The governor ceiling the options ask for (set_quality_tier_ceiling()): the
 * profile's, or null when there is no profile (the engine default, no cap).
 *
 * @param {Partial<ProjectMContextOptions>} options
 * @returns {number | null}
 */
export function qualityTierCeilingFor(options) {
    const name = parseContextProfile(options.contextProfile);
    return name ? CONTEXT_PROFILES[name].qualityTierCeiling : null;
}

/** The arguments of set_line_mode() (projectm_line_mode). */
const LINE_MODES = Object.freeze({ smooth: 0, classic: 1 });

/**
 * What the options ask set_feedback_precision() for: 8, 16 or 0 (`'auto'`, the
 * build's default), or null when neither the options nor a profile say anything
 * and the engine is left alone. An unknown value is ignored like an unknown profile.
 *
 * @param {Partial<ProjectMContextOptions>} [options]
 * @returns {import('@projectm/types/render-worker').FeedbackPrecisionBits | null}
 */
export function resolveFeedbackPrecision(options = {}) {
    const { feedbackPrecision } = withContextProfile(options);
    switch (feedbackPrecision) {
        case 'auto':
            return 0;
        case 8:
        case 16:
            return feedbackPrecision;
        default:
            return null;
    }
}

/**
 * Context options → create_host_with_config()'s arguments. Every attribute is
 * encoded explicitly, so the C++ defaults never decide anything for a JS host.
 * A `contextProfile` fills the attributes the options leave undefined
 * ({@link withContextProfile}).
 *
 * `presentMode: 'manual'` sets the explicitSwapControl bit, like
 * `explicitSwapControl: true`.
 *
 * `options.alpha` is deliberately not read: it is the canvas-CSS compositing
 * hint. The WebGL alpha bit is `contextAlpha`, which defaults to `transparent`:
 * only transparency mode needs an alpha channel, and an opaque canvas is one
 * the page compositor draws without blending.
 *
 * @param {Partial<ProjectMContextOptions>} [options]
 * @returns {WasmContextConfig}
 */
export function resolveWasmContextConfig(options = {}) {
    options = withContextProfile(options);
    const f = CONTEXT_CONFIG_FLAGS;
    const flags = (options.antialias ? f.antialias : 0)
        | (options.preserveDrawingBuffer ? f.preserveDrawingBuffer : 0)
        | (options.depth ? f.depth : 0)
        | (options.stencil ? f.stencil : 0)
        | ((options.contextAlpha ?? !!options.transparent) ? f.contextAlpha : 0)
        | ((options.premultipliedAlpha ?? true) ? f.premultipliedAlpha : 0)
        | (options.failIfMajorPerformanceCaveat ? f.failIfMajorPerformanceCaveat : 0)
        // presentMode: 'manual' is the same request as explicitSwapControl.
        | ((options.explicitSwapControl || options.presentMode === 'manual') ? f.explicitSwapControl : 0)
        | (options.desynchronized ? f.desynchronized : 0)
        | (options.hdrOutput ? f.hdrOutput : 0);
    return {
        flags,
        powerPreference: enumIndex(
            CONTEXT_POWER_PREFERENCE_NAMES, options.powerPreference, CONTEXT_CONFIG_ENUMS.powerPreference.default),
        fboPrecision: enumIndex(
            CONTEXT_FBO_PRECISION_NAMES, options.fboPrecision, CONTEXT_CONFIG_ENUMS.fboPrecision.default),
    };
}

/**
 * set_context_config()'s seven arguments, for bundles that predate
 * create_host_with_config(). The attributes added since cannot be expressed
 * there; {@link createConfiguredHost} refuses a config that needs them instead
 * of silently dropping them.
 *
 * @param {WasmContextConfig} config
 * @returns {[number, number, number, number, number, number, number]}
 */
export function legacyContextConfigArgs(config) {
    const f = CONTEXT_CONFIG_FLAGS;
    const bit = (/** @type {number} */ mask) => ((config.flags & mask) !== 0 ? 1 : 0);
    return [
        bit(f.antialias),
        bit(f.preserveDrawingBuffer),
        bit(f.depth),
        bit(f.stencil),
        bit(f.contextAlpha),
        config.powerPreference,
        config.fboPrecision,
    ];
}

/** Flags set_context_config() can express; anything else needs the new export. */
const LEGACY_EXPRESSIBLE = CONTEXT_CONFIG_FLAGS.antialias
    | CONTEXT_CONFIG_FLAGS.preserveDrawingBuffer
    | CONTEXT_CONFIG_FLAGS.depth
    | CONTEXT_CONFIG_FLAGS.stencil
    | CONTEXT_CONFIG_FLAGS.contextAlpha;

/**
 * Create and init an engine whose context uses `config`, in one call: there is
 * no "configure, then create" window for another context to land in.
 *
 * `create: 'host'` makes an additional host in a shared Module (the handle
 * matters: every later op activates it). `create: 'init'` is the owned-Module
 * path; on a bundle without create_host_with_config() it uses
 * init_with_canvases(), like before.
 *
 * `code` is the init error code (docs/EMSCRIPTEN.md "Init Error Codes"), 0 on
 * success, or -1 when the bundle cannot say.
 *
 * @param {import('./generated/projectm-wasm-api.js').ProjectMModule} module
 * @param {{ primary: string, secondary: string, config: WasmContextConfig, create?: 'host' | 'init' }} request
 * @returns {{ handle: import('./generated/projectm-wasm-api.js').HostHandle, code: number }}
 */
export function createConfiguredHost(module, { primary, secondary, config, create = 'host' }) {
    const m = /** @type {any} */ (module);
    if (typeof m._create_host_with_config === 'function') {
        const handle = createHostWithConfig(
            module, primary, secondary, config.flags, config.powerPreference, config.fboPrecision);
        return { handle, code: handle ? 0 : lastInitError(module) };
    }

    // Bundle predates the export: the old two-step, which is only safe because
    // nothing awaits between the two calls.
    // set_context_config() always meant premultipliedAlpha on and everything
    // added since off; any other request would be silently dropped.
    const premultiplied = CONTEXT_CONFIG_FLAGS.premultipliedAlpha;
    if ((config.flags & ~(LEGACY_EXPRESSIBLE | premultiplied)) !== 0 || (config.flags & premultiplied) === 0) {
        logger.warn('this WASM bundle predates create_host_with_config(); '
            + 'premultipliedAlpha / failIfMajorPerformanceCaveat / explicitSwapControl / desynchronized / hdrOutput '
            + 'cannot be applied, so the engine was not created');
        return { handle: DEFAULT_HOST, code: -1 };
    }
    setContextConfig(module, ...legacyContextConfigArgs(config));
    if (create === 'host') {
        const handle = createHost(module, primary, secondary);
        return { handle, code: handle ? 0 : lastInitError(module) };
    }
    const code = primary ? initWithCanvases(module, primary, secondary) : wasmInit(module);
    return { handle: DEFAULT_HOST, code };
}

/**
 * @param {import('./generated/projectm-wasm-api.js').ProjectMModule} module
 * @returns {number}
 */
function lastInitError(module) {
    return typeof /** @type {any} */ (module)._get_last_init_error === 'function'
        ? getLastInitError(module)
        : -1;
}

/**
 * The `lines` and `lineScale` context options as the engine takes them
 * (set_line_mode(), set_line_scale()), or null when they say nothing and the
 * engine is left alone. A value that is none of the known ones is ignored.
 *
 * @param {Partial<ProjectMContextOptions>} [options]
 * @returns {import('@projectm/types/render-worker').LineSettings | null}
 */
export function resolveLineSettings({ lines, lineScale } = {}) {
    const settings = {
        ...(lines === 'smooth' || lines === 'classic' ? { mode: LINE_MODES[lines] } : {}),
        ...(typeof lineScale === 'number' && Number.isFinite(lineScale) && lineScale > 0 ? { scale: lineScale } : {}),
    };
    return Object.keys(settings).length > 0 ? settings : null;
}

/**
 * The `flashLimit` context option as the engine takes it: `null` when the
 * option leaves the limiter alone (absent or `false`, the engine default),
 * else whether to enable it and the threshold to set, if one was given.
 *
 * @param {Partial<ProjectMContextOptions>} [options]
 * @returns {import('@projectm/types/render-worker').FlashLimitSettings | null}
 */
export function resolveFlashLimit(options = {}) {
    const option = options.flashLimit;
    if (!option) {
        return null;
    }
    const threshold = typeof option === 'object' ? option.threshold : undefined;
    return typeof threshold === 'number' && Number.isFinite(threshold)
        ? { enabled: true, threshold }
        : { enabled: true };
}
