// projectm-context-config.js: ProjectMContextOptions → create_host_with_config()'s
// arguments, the legacy set_context_config() mapping, and the one create call
// both topologies make.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import {
    CONTEXT_CONFIG_FLAGS,
    CONTEXT_LIMITS,
    CONTEXT_PROFILES,
    CONTEXT_SNAPSHOT_ATTRIBUTES_MASK,
    CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT,
    CONTEXT_SNAPSHOT_BITS,
    CONTEXT_SNAPSHOT_FORMAT_MASK,
    CONTEXT_SNAPSHOT_FORMAT_SHIFT,
    CONTEXT_SNAPSHOT_POWER_MASK,
    CONTEXT_SNAPSHOT_POWER_SHIFT,
    CONTEXT_SNAPSHOT_LAYOUT,
    CONTEXT_CONFIG_ENUMS,
    CONTEXT_RESERVED_FLAGS,
    contextAttributeMismatches,
    createConfiguredHost,
    decodeContextAttributes,
    decodeContextCaps,
    decodeContextSnapshot,
    legacyContextConfigArgs,
    parseContextProfile,
    qualityTierCeilingFor,
    readContextLimits,
    resolveFeedbackPrecision,
    resolveLineSettings,
    resolveFlashLimit,
    resolveWasmContextConfig,
    withContextProfile,
} from '../../html/projectm-context-config.js';
import { contextConfigFor } from '../../html/context/boot.js';

const F = CONTEXT_CONFIG_FLAGS;

test('defaults: an opaque canvas (WebGL alpha off), premultipliedAlpha on, everything else off, high-performance, RGBA16F', () => {
    assert.deepEqual(resolveWasmContextConfig(), {
        flags: F.premultipliedAlpha,
        powerPreference: 2,
        fboPrecision: 0,
    });
    assert.deepEqual(resolveWasmContextConfig({}), resolveWasmContextConfig());
});

test('a transparent context asks for WebGL alpha unless contextAlpha says otherwise', () => {
    assert.notEqual(resolveWasmContextConfig({ transparent: true }).flags & F.contextAlpha, 0);
    assert.equal(resolveWasmContextConfig({ transparent: false }).flags & F.contextAlpha, 0);
    // A host that toggles transparency at runtime asks for the alpha channel up front...
    assert.notEqual(resolveWasmContextConfig({ transparent: false, contextAlpha: true }).flags & F.contextAlpha, 0);
    // ...and contextAlpha: false is honoured even for a transparent context.
    assert.equal(resolveWasmContextConfig({ transparent: true, contextAlpha: false }).flags & F.contextAlpha, 0);
});

test('the alpha option is a CSS hint: it never decides the WebGL alpha bit', () => {
    // alpha: true used to be read as "the page wants a transparent context";
    // the WebGL bit is contextAlpha, and alpha alone changes nothing.
    assert.equal(resolveWasmContextConfig({ alpha: true }).flags, resolveWasmContextConfig({ alpha: false }).flags);
    assert.equal(resolveWasmContextConfig({ alpha: true, contextAlpha: false }).flags & F.contextAlpha, 0);
    assert.notEqual(resolveWasmContextConfig({ alpha: false, contextAlpha: true }).flags & F.contextAlpha, 0);
});

test('each boolean option sets exactly its own bit', () => {
    const base = resolveWasmContextConfig().flags;
    /** @type {Array<[string, boolean, number]>} */
    const cases = [
        ['antialias', true, F.antialias],
        ['preserveDrawingBuffer', true, F.preserveDrawingBuffer],
        ['depth', true, F.depth],
        ['stencil', true, F.stencil],
        ['contextAlpha', true, F.contextAlpha],
        ['premultipliedAlpha', false, F.premultipliedAlpha],
        ['failIfMajorPerformanceCaveat', true, F.failIfMajorPerformanceCaveat],
        ['explicitSwapControl', true, F.explicitSwapControl],
        ['desynchronized', true, F.desynchronized],
        ['hdrOutput', true, F.hdrOutput],
    ];
    for (const [option, value, bit] of cases) {
        const { flags } = resolveWasmContextConfig({ [option]: value });
        assert.equal(flags ^ base, bit, `${option}: ${value} must toggle only its own bit`);
    }
});

test('presentMode manual is the explicitSwapControl bit; browser (the default) is not', () => {
    const base = resolveWasmContextConfig().flags;
    assert.equal(resolveWasmContextConfig({ presentMode: 'manual' }).flags ^ base, F.explicitSwapControl);
    assert.equal(resolveWasmContextConfig({ presentMode: 'browser' }).flags, base);
    assert.equal(
        resolveWasmContextConfig({ presentMode: 'browser', explicitSwapControl: true }).flags,
        resolveWasmContextConfig({ presentMode: 'manual' }).flags,
        'either spelling asks for manual present',
    );
});

test('resolveFlashLimit: off unless asked, threshold only when it is a number', () => {
    assert.equal(resolveFlashLimit(), null);
    assert.equal(resolveFlashLimit({ flashLimit: false }), null);
    assert.deepEqual(resolveFlashLimit({ flashLimit: true }), { enabled: true });
    assert.deepEqual(resolveFlashLimit({ flashLimit: {} }), { enabled: true });
    assert.deepEqual(resolveFlashLimit({ flashLimit: { threshold: 0.04 } }), { enabled: true, threshold: 0.04 });
    assert.deepEqual(resolveFlashLimit({ flashLimit: { threshold: Number.NaN } }), { enabled: true });
});

test('powerPreference and fboPrecision map to the C++ numbering, unknown values to the defaults', () => {
    assert.equal(resolveWasmContextConfig({ powerPreference: 'default' }).powerPreference, 0);
    assert.equal(resolveWasmContextConfig({ powerPreference: 'low-power' }).powerPreference, 1);
    assert.equal(resolveWasmContextConfig({ powerPreference: 'high-performance' }).powerPreference, 2);
    assert.equal(resolveWasmContextConfig({ powerPreference: /** @type {any} */ ('turbo') }).powerPreference, 2);
    // FboFloatFormat, as dual_fbo_get_format() reports it.
    assert.equal(resolveWasmContextConfig({ fboPrecision: 'half' }).fboPrecision, 0);
    assert.equal(resolveWasmContextConfig({ fboPrecision: 'high' }).fboPrecision, 1);
    assert.equal(resolveWasmContextConfig({ fboPrecision: 'byte' }).fboPrecision, 2);
    assert.equal(resolveWasmContextConfig({ fboPrecision: /** @type {any} */ ('quad') }).fboPrecision, 0);
});

const CONTEXT_TABLE = JSON.parse(readFileSync(new URL('../../cmake/WasmContextManifest.json', import.meta.url), 'utf8'));
const CONTEXT_HEADER = readFileSync(new URL('../../src/wasm/generated/WasmContextFields.hpp', import.meta.url), 'utf8');
/** @param {string} name */
const headerConstant = (name) =>
    Number(CONTEXT_HEADER.match(new RegExp(`\\b${name}\\s*=\\s*(0x[0-9a-fA-F]+|\\d+)`))?.[1]);

test('the flag bits match WasmContextConfigFlag in the generated WasmContextFields.hpp', () => {
    const header = CONTEXT_HEADER;
    /** @type {Record<string, string>} C++ enumerator → JS key */
    const names = {
        kContextFlagAntialias: 'antialias',
        kContextFlagPreserveDrawingBuffer: 'preserveDrawingBuffer',
        kContextFlagDepth: 'depth',
        kContextFlagStencil: 'stencil',
        kContextFlagAlpha: 'contextAlpha',
        kContextFlagPremultipliedAlpha: 'premultipliedAlpha',
        kContextFlagFailIfMajorPerformanceCaveat: 'failIfMajorPerformanceCaveat',
        kContextFlagExplicitSwapControl: 'explicitSwapControl',
        kContextFlagDesynchronized: 'desynchronized',
        kContextFlagXrCompatible: 'xrCompatible',
        kContextFlagHdrOutput: 'hdrOutput',
    };
    const found = [...header.matchAll(/(kContextFlag\w+)\s*=\s*1\s*<<\s*(\d+)/g)];
    assert.equal(found.length, Object.keys(names).length, 'every C++ flag has a JS counterpart');
    for (const [, cxxName, shift] of found) {
        const key = names[cxxName];
        assert.ok(key, `${cxxName} is not mapped`);
        assert.equal(/** @type {any} */ (F)[key], 1 << Number(shift), `${cxxName} / ${key}`);
    }
});

test('legacyContextConfigArgs produces set_context_config()\'s seven arguments', () => {
    const config = resolveWasmContextConfig({ antialias: true, stencil: true, powerPreference: 'low-power', fboPrecision: 'byte' });
    assert.deepEqual(legacyContextConfigArgs(config), [1, 0, 0, 1, 0, 1, 2]);
    assert.equal(legacyContextConfigArgs(resolveWasmContextConfig({ transparent: true }))[4], 1);
});

/** @param {Record<string, unknown>} [extra] */
function recordingModule(extra = {}) {
    /** @type {Array<[string, unknown[]]>} */
    const calls = [];
    const module = {
        calls,
        ccall: (/** @type {string} */ name, /** @type {unknown} */ _r, /** @type {unknown} */ _t, /** @type {unknown[]} */ args) => {
            calls.push([name, args]);
            return name.startsWith('create_host') ? 11 : name === 'init_with_canvases' ? 0 : undefined;
        },
        ...extra,
    };
    return /** @type {any} */ (module);
}

test('createConfiguredHost passes the config with the create call when the bundle has the export', () => {
    const module = recordingModule({ _create_host_with_config: () => 0, _get_last_init_error: () => 0 });
    const config = resolveWasmContextConfig({ antialias: true, fboPrecision: 'high' });
    const result = createConfiguredHost(module, { primary: '#a', secondary: '#b', config, create: 'init' });
    assert.deepEqual(result, { handle: 11, code: 0 });
    assert.deepEqual(module.calls, [['create_host_with_config', ['#a', '#b', config.flags, 2, 1]]]);
});

test('createConfiguredHost reports get_last_init_error() when the create fails', () => {
    const module = recordingModule({ _create_host_with_config: () => 0, _get_last_init_error: () => 8 });
    module.ccall = () => 0;
    const result = createConfiguredHost(module, {
        primary: '#a', secondary: '#b', config: resolveWasmContextConfig({ failIfMajorPerformanceCaveat: true }),
    });
    assert.deepEqual(result, { handle: 0, code: 8 });
});

test('on an older bundle the owned-Module path keeps set_context_config + init_with_canvases', () => {
    const module = recordingModule();
    const result = createConfiguredHost(module, {
        primary: '#a', secondary: '#b', config: resolveWasmContextConfig({ depth: true }), create: 'init',
    });
    assert.deepEqual(result, { handle: 0, code: 0 });
    assert.deepEqual(module.calls.map(([name]) => name), ['set_context_config', 'init_with_canvases']);
});

// ---- get_context_snapshot() ---------------------------------------------------------

/**
 * Packs a snapshot the way get_context_snapshot() does, from the exported layout.
 * `attributes` (flags) and `power` are the context's real ones; leaving
 * `attributes` out packs a snapshot from a bundle that does not report them.
 *
 * @param {{ valid?: boolean, floatColorBuffer?: boolean, floatBlend?: boolean, loseContext?: boolean, format?: number, attributes?: number, power?: number }} [fields]
 */
function packSnapshot({ valid = true, floatColorBuffer = false, floatBlend = false, loseContext = false, format = 0, attributes, power = 2 } = {}) {
    const b = CONTEXT_SNAPSHOT_BITS;
    return (valid ? b.valid : 0)
        | (floatColorBuffer ? b.floatColorBuffer : 0)
        | (floatBlend ? b.floatBlend : 0)
        | (loseContext ? b.loseContext : 0)
        | (format << CONTEXT_SNAPSHOT_FORMAT_SHIFT)
        | (attributes === undefined
            ? 0
            : b.attributesKnown | (power << CONTEXT_SNAPSHOT_POWER_SHIFT) | (attributes << CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT));
}

test('the snapshot layout matches WasmContextSnapshotBit and the format field in WasmWebGLContext.hpp', () => {
    const header = readFileSync(new URL('../../src/wasm/WasmWebGLContext.hpp', import.meta.url), 'utf8');
    /** @type {Record<string, keyof typeof CONTEXT_SNAPSHOT_BITS>} C++ enumerator → JS key */
    const names = {
        kSnapshotValid: 'valid',
        kSnapshotFloatColorBuffer: 'floatColorBuffer',
        kSnapshotFloatBlend: 'floatBlend',
        kSnapshotLoseContext: 'loseContext',
        kSnapshotAttributesKnown: 'attributesKnown',
        kSnapshotHalfFloatColorBuffer: 'halfFloatColorBuffer',
        kSnapshotFloatLinear: 'floatLinear',
        kSnapshotTextureFilterAnisotropic: 'textureFilterAnisotropic',
        kSnapshotParallelShaderCompile: 'parallelShaderCompile',
        kSnapshotExtensionsKnown: 'extensionsKnown',
        kSnapshotTimerQuery: 'timerQuery',
        kSnapshotLimitsKnown: 'limitsKnown',
    };
    const found = [...header.matchAll(/(kSnapshot(?!Format)\w+)\s*=\s*1\s*<<\s*(\d+)/g)];
    assert.equal(found.length, Object.keys(names).length, 'every C++ snapshot bit has a JS counterpart');
    for (const [, cxxName, shift] of found) {
        const key = names[cxxName];
        assert.ok(key, `${cxxName} is not mapped`);
        assert.equal(CONTEXT_SNAPSHOT_BITS[key], 1 << Number(shift), `${cxxName} / ${key}`);
    }

    const constant = headerConstant;
    assert.equal(constant('kSnapshotFboPrecisionShift'), CONTEXT_SNAPSHOT_FORMAT_SHIFT);
    assert.equal(constant('kSnapshotFboPrecisionMask'), CONTEXT_SNAPSHOT_FORMAT_MASK);
    assert.equal(constant('kSnapshotPowerPreferenceShift'), CONTEXT_SNAPSHOT_POWER_SHIFT);
    assert.equal(constant('kSnapshotPowerPreferenceMask'), CONTEXT_SNAPSHOT_POWER_MASK);
    assert.equal(constant('kSnapshotAttributesShift'), CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT);
    assert.equal(constant('kSnapshotAttributesMask'), CONTEXT_SNAPSHOT_ATTRIBUTES_MASK);
    // Version 1 is frozen: today's nine attribute bits at 16. Flags past it travel in the
    // version-2 word, which has room for every flag.
    assert.equal(CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT, 16);
    assert.equal(CONTEXT_SNAPSHOT_ATTRIBUTES_MASK, 0x1ff);
    const allFlags = Object.values(F).reduce((all, bit) => all | bit, 0);
    assert.equal(allFlags & ~CONTEXT_SNAPSHOT_LAYOUT.extAttributesMask, 0);
    assert.ok(CONTEXT_SNAPSHOT_ATTRIBUTES_MASK << CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT > 0);
});

test('decodeContextSnapshot reads each capability and the format on its own', () => {
    assert.deepEqual(decodeContextSnapshot(packSnapshot()), {
        floatColorBuffer: false, floatBlend: false, loseContext: false, fboFormat: 0, fboFormatName: 'RGBA16F',
        extensions: null, attributes: null, mismatches: [], version: 1, backend: 'webgl',
    });
    assert.equal(decodeContextSnapshot(packSnapshot({ floatColorBuffer: true }))?.floatColorBuffer, true);
    assert.equal(decodeContextSnapshot(packSnapshot({ floatBlend: true }))?.floatBlend, true);
    assert.equal(decodeContextSnapshot(packSnapshot({ loseContext: true }))?.loseContext, true);

    // One capability set must not leak into the others.
    assert.deepEqual(decodeContextSnapshot(packSnapshot({ floatBlend: true })), {
        floatColorBuffer: false, floatBlend: true, loseContext: false, fboFormat: 0, fboFormatName: 'RGBA16F',
        extensions: null, attributes: null, mismatches: [], version: 1, backend: 'webgl',
    });
});

test('decodeContextSnapshot lists the enabled extensions only when the bundle reports the whole set', () => {
    const b = CONTEXT_SNAPSHOT_BITS;
    const bits = b.valid | b.floatColorBuffer | b.floatLinear | b.parallelShaderCompile | b.loseContext;
    assert.equal(decodeContextSnapshot(bits)?.extensions, null, 'an older bundle enabled everything; the list is unknown');
    const snapshot = decodeContextSnapshot(bits | b.extensionsKnown);
    assert.deepEqual(snapshot?.extensions,
        ['EXT_color_buffer_float', 'OES_texture_float_linear', 'KHR_parallel_shader_compile', 'WEBGL_lose_context']);
    assert.ok(Object.isFrozen(snapshot?.extensions));
    assert.deepEqual(decodeContextSnapshot(b.valid | b.extensionsKnown)?.extensions, []);
});

test('decodeContextAttributes names each flag and the power preference', () => {
    const none = decodeContextAttributes(0, 0);
    assert.equal(none.powerPreference, 'default');
    for (const [name, bit] of Object.entries(F)) {
        const attributes = decodeContextAttributes(bit, 1);
        assert.equal(attributes.powerPreference, 'low-power');
        for (const key of Object.keys(F)) {
            assert.equal(/** @type {any} */ (attributes)[key], key === name, `${name} must set only ${name}`);
            assert.equal(/** @type {any} */ (none)[key], false);
        }
    }
    assert.equal(decodeContextAttributes(0, 2).powerPreference, 'high-performance');
    assert.ok(Object.isFrozen(none));
});

test('the snapshot reports the context\'s real attributes, field by field', () => {
    const flags = F.contextAlpha | F.premultipliedAlpha | F.depth | F.desynchronized;
    const snapshot = decodeContextSnapshot(packSnapshot({ floatColorBuffer: true, format: 1, attributes: flags, power: 1 }));
    assert.deepEqual(snapshot?.attributes, decodeContextAttributes(flags, 1));
    // The fields next to it are untouched.
    assert.equal(snapshot?.floatColorBuffer, true);
    assert.equal(snapshot?.floatBlend, false);
    assert.equal(snapshot?.fboFormat, 1);
    // Without a requested config there is nothing to compare against.
    assert.deepEqual(snapshot?.mismatches, []);
});

test('requested vs effective: the snapshot lists each attribute the context did not get', () => {
    const requested = resolveWasmContextConfig({ transparent: true });
    // A context the canvas already held: opaque, with a depth buffer, low-power.
    const effectiveFlags = F.premultipliedAlpha | F.depth;
    const snapshot = decodeContextSnapshot(packSnapshot({ attributes: effectiveFlags, power: 1 }), requested);
    assert.deepEqual(snapshot?.mismatches, [
        { attribute: 'depth', requested: false, effective: true },
        { attribute: 'contextAlpha', requested: true, effective: false },
        { attribute: 'powerPreference', requested: 'high-performance', effective: 'low-power' },
    ]);
    assert.ok(Object.isFrozen(snapshot?.mismatches));
    assert.ok(snapshot?.mismatches.every((entry) => Object.isFrozen(entry)));

    // The same context, asked for exactly what it has: no mismatches.
    const agreeing = { flags: effectiveFlags, powerPreference: 1, fboPrecision: 0 };
    assert.deepEqual(decodeContextSnapshot(packSnapshot({ attributes: effectiveFlags, power: 1 }), agreeing)?.mismatches, []);
    // A bundle that does not report attributes has none to compare.
    assert.deepEqual(decodeContextSnapshot(packSnapshot(), requested)?.mismatches, []);
});

test('manual present expects preserveDrawingBuffer: Emscripten forces it for the offscreen back buffer', () => {
    const requested = resolveWasmContextConfig({ presentMode: 'manual' });
    const granted = requested.flags | F.preserveDrawingBuffer;
    assert.deepEqual(contextAttributeMismatches(requested, decodeContextAttributes(granted, 2)), []);
    // Without manual present the same back buffer is a real difference.
    const browser = resolveWasmContextConfig();
    assert.deepEqual(contextAttributeMismatches(browser, decodeContextAttributes(browser.flags | F.preserveDrawingBuffer, 2)), [
        { attribute: 'preserveDrawingBuffer', requested: false, effective: true },
    ]);
});

test('decodeContextSnapshot maps the format field to FboFloatFormat, unknown values to RGBA8', () => {
    // The fboPrecision numbering, as dual_fbo_get_format() reports it.
    for (const [format, name] of [[0, 'RGBA16F'], [1, 'RGBA32F'], [2, 'RGBA8']]) {
        const snapshot = decodeContextSnapshot(packSnapshot({ format }));
        assert.equal(snapshot?.fboFormat, format);
        assert.equal(snapshot?.fboFormatName, name);
    }
    const unknown = decodeContextSnapshot(packSnapshot({ format: 3 }));
    assert.equal(unknown?.fboFormat, 2);
    assert.equal(unknown?.fboFormatName, 'RGBA8');
});

test('a snapshot with no context behind it decodes to null, not to a false RGBA16F', () => {
    assert.equal(decodeContextSnapshot(0), null, 'get_context_snapshot() answers 0 before init');
    // Capability bits without the valid bit are not a snapshot either.
    assert.equal(decodeContextSnapshot(packSnapshot({ valid: false, floatColorBuffer: true, format: 1 })), null);
    assert.equal(decodeContextSnapshot(Number.NaN), null);
    assert.equal(decodeContextSnapshot(/** @type {any} */ (undefined)), null);
});

test('the decoded snapshot is frozen: a host cannot edit what the engine reported', () => {
    const snapshot = decodeContextSnapshot(packSnapshot({ floatColorBuffer: true }));
    assert.ok(snapshot && Object.isFrozen(snapshot));
    assert.throws(() => { /** @type {any} */ (snapshot).floatColorBuffer = false; }, TypeError);
    assert.equal(snapshot.floatColorBuffer, true);
});

test('the snapshot bits, the format, power and attribute fields never overlap', () => {
    const fields = [
        ...Object.values(CONTEXT_SNAPSHOT_BITS),
        CONTEXT_SNAPSHOT_FORMAT_MASK << CONTEXT_SNAPSHOT_FORMAT_SHIFT,
        CONTEXT_SNAPSHOT_POWER_MASK << CONTEXT_SNAPSHOT_POWER_SHIFT,
        CONTEXT_SNAPSHOT_ATTRIBUTES_MASK << CONTEXT_SNAPSHOT_ATTRIBUTES_SHIFT,
    ];
    fields.forEach((a, i) => fields.forEach((b, j) => {
        if (i !== j) assert.equal(a & b, 0, `fields ${i} and ${j} overlap`);
    }));
});

test('CONTEXT_LIMITS matches WasmContextLimit in WasmWebGLContext.hpp', () => {
    const header = readFileSync(new URL('../../src/wasm/WasmWebGLContext.hpp', import.meta.url), 'utf8');
    /** @type {Record<string, keyof typeof CONTEXT_LIMITS>} */
    const names = {
        kContextLimitMaxTextureSize: 'maxTextureSize',
        kContextLimitMaxRenderbufferSize: 'maxRenderbufferSize',
        kContextLimitMaxSamples: 'maxSamples',
    };
    const found = [...header.matchAll(/(kContextLimit\w+)\s*=\s*(\d+)/g)];
    assert.equal(found.length, Object.keys(names).length, 'every C++ limit has a JS counterpart');
    for (const [, cxxName, value] of found) {
        assert.equal(CONTEXT_LIMITS[names[cxxName]], Number(value), cxxName);
    }
    // The order readContextLimits() and the transports index by.
    assert.deepEqual(Object.values(CONTEXT_LIMITS), [0, 1, 2]);
});

test('readContextLimits asks get_context_limit() only when the snapshot says it answers', () => {
    const b = CONTEXT_SNAPSHOT_BITS;
    /** @type {number[]} */
    const asked = [];
    const getLimit = (/** @type {number} */ which) => {
        asked.push(which);
        return [16384, 8192, 4][which];
    };
    assert.equal(readContextLimits(b.valid, getLimit), null);
    assert.deepEqual(asked, []);
    assert.deepEqual(readContextLimits(b.valid | b.limitsKnown, getLimit),
        { maxTextureSize: 16384, maxRenderbufferSize: 8192, maxSamples: 4 });
    assert.deepEqual(asked, [0, 1, 2]);
    // Garbage from a lost context reads as unknown (0), never as NaN.
    assert.deepEqual(readContextLimits(b.valid | b.limitsKnown, () => Number.NaN),
        { maxTextureSize: 0, maxRenderbufferSize: 0, maxSamples: 0 });
    assert.equal(readContextLimits(Number.NaN, getLimit), null);
});

test('decodeContextCaps: one capability set from the snapshot and the limits', () => {
    const b = CONTEXT_SNAPSHOT_BITS;
    const packed = b.valid | b.floatColorBuffer | b.halfFloatColorBuffer | b.parallelShaderCompile | b.extensionsKnown
        | b.limitsKnown | b.timerQuery | (1 << CONTEXT_SNAPSHOT_FORMAT_SHIFT);
    const caps = decodeContextCaps(packed, { maxTextureSize: 16384, maxRenderbufferSize: 8192, maxSamples: 4 });
    assert.ok(caps && Object.isFrozen(caps));
    assert.deepEqual(caps, {
        extensions: ['EXT_color_buffer_float', 'EXT_color_buffer_half_float', 'KHR_parallel_shader_compile'],
        floatColorBuffer: true,
        halfFloatColorBuffer: true,
        floatLinear: false,
        floatBlend: false,
        textureFilterAnisotropic: false,
        parallelShaderCompile: true,
        loseContext: false,
        timerQuery: true,
        maxTextureSize: 16384,
        maxRenderbufferSize: 8192,
        maxSamples: 4,
        fboFormat: 1,
        fboFormatName: 'RGBA32F',
        attributes: null,
    });
    // A bundle from before the limits: timerQuery and the limits are unknown, not false / 0.
    const old = decodeContextCaps(b.valid | b.extensionsKnown);
    assert.equal(old?.timerQuery, null);
    assert.equal(old?.maxRenderbufferSize, null);
    assert.equal(old?.maxSamples, null);
    // Offered by the snapshot, but no timer on this context.
    assert.equal(decodeContextCaps(b.valid | b.limitsKnown)?.timerQuery, false);
    assert.equal(decodeContextCaps(0), null);
});

test('context profiles: each one encodes to its attribute set', () => {
    assert.deepEqual(Object.keys(CONTEXT_PROFILES), ['quality', 'balanced', 'battery', 'low-latency']);
    assert.deepEqual(resolveWasmContextConfig({ contextProfile: 'quality' }), {
        flags: F.premultipliedAlpha, powerPreference: 2, fboPrecision: 0,
    });
    assert.deepEqual(resolveWasmContextConfig({ contextProfile: 'battery' }), {
        flags: F.premultipliedAlpha, powerPreference: 1, fboPrecision: 2,
    });
    assert.deepEqual(resolveWasmContextConfig({ contextProfile: 'low-latency' }), {
        flags: F.premultipliedAlpha | F.desynchronized, powerPreference: 2, fboPrecision: 0,
    });
    // balanced is exactly what a context without a profile gets.
    assert.deepEqual(resolveWasmContextConfig({ contextProfile: 'balanced' }), resolveWasmContextConfig({}));
});

test('context profiles fill only what the options leave undefined', () => {
    assert.deepEqual(resolveWasmContextConfig({ contextProfile: 'battery', fboPrecision: 'half', antialias: true }), {
        flags: F.premultipliedAlpha | F.antialias, powerPreference: 1, fboPrecision: 0,
    });
    assert.equal(resolveWasmContextConfig({ contextProfile: 'quality', antialias: true }).flags & F.antialias, F.antialias);
    const options = { contextProfile: /** @type {const} */ ('low-latency'), depth: true };
    assert.deepEqual(withContextProfile(options), {
        contextProfile: 'low-latency', depth: true,
        powerPreference: 'high-performance', antialias: false, desynchronized: true, fboPrecision: 'half',
        feedbackPrecision: 'auto',
    });
    // No profile, or an unknown one: the options as given.
    const plain = { antialias: true };
    assert.equal(withContextProfile(plain), plain);
    assert.deepEqual(resolveWasmContextConfig({ contextProfile: /** @type {any} */ ('turbo') }), resolveWasmContextConfig({}));
});

test('resolveFeedbackPrecision: the option, else the profile, else nothing', () => {
    assert.equal(resolveFeedbackPrecision(), null, 'the engine keeps its own default');
    assert.equal(resolveFeedbackPrecision({ feedbackPrecision: 'auto' }), 0);
    assert.equal(resolveFeedbackPrecision({ feedbackPrecision: 8 }), 8);
    assert.equal(resolveFeedbackPrecision({ feedbackPrecision: 16 }), 16);
    assert.equal(resolveFeedbackPrecision({ feedbackPrecision: /** @type {any} */ (32) }), null);
    assert.equal(resolveFeedbackPrecision({ feedbackPrecision: /** @type {any} */ ('16') }), null);

    assert.equal(resolveFeedbackPrecision({ contextProfile: 'quality' }), 16);
    assert.equal(resolveFeedbackPrecision({ contextProfile: 'battery' }), 8);
    assert.equal(resolveFeedbackPrecision({ contextProfile: 'balanced' }), 0);
    assert.equal(resolveFeedbackPrecision({ contextProfile: 'low-latency' }), 0);
    assert.equal(resolveFeedbackPrecision({ contextProfile: 'quality', feedbackPrecision: 8 }), 8, 'the option wins');
});

test('context profiles: governor ceiling and name parsing', () => {
    assert.equal(qualityTierCeilingFor({}), null);
    assert.equal(qualityTierCeilingFor({ contextProfile: 'battery' }), 1);
    assert.equal(qualityTierCeilingFor({ contextProfile: 'quality' }), 0);
    assert.equal(parseContextProfile(' Battery '), 'battery');
    assert.equal(parseContextProfile('low-latency'), 'low-latency');
    assert.equal(parseContextProfile('toString'), null);
    assert.equal(parseContextProfile(null), null);
    assert.equal(parseContextProfile(3), null);
});

// ---- context ABI v2: the table, the version-2 snapshot word, the documented defaults ----

/** get_context_snapshot_ext()'s word, packed from the exported layout. */
function packExt({ version = CONTEXT_SNAPSHOT_LAYOUT.version, attributes = 0, backend = 0 } = {}) {
    const L = CONTEXT_SNAPSHOT_LAYOUT;
    return ((version & L.extVersionMask) << L.extVersionShift)
        | ((attributes & L.extAttributesMask) << L.extAttributesShift)
        | ((backend & CONTEXT_CONFIG_ENUMS.backend.mask) << CONTEXT_CONFIG_ENUMS.backend.shift);
}

test('every table field is in the generated header, the JS encoder and the enum ranges', () => {
    for (const field of CONTEXT_TABLE.fields) {
        const pascal = field.name[0].toUpperCase() + field.name.slice(1);
        assert.match(CONTEXT_HEADER, new RegExp(`int ${field.name} = ${field.default};`), `${field.name} default`);
        if (field.kind === 'flag') {
            assert.equal(/** @type {any} */ (F)[field.js], 1 << field.bit, field.js);
            assert.match(CONTEXT_HEADER, new RegExp(`kContextFlag${pascal} = 1 << ${field.bit},`));
        } else {
            const e = /** @type {any} */ (CONTEXT_CONFIG_ENUMS)[field.js];
            assert.equal(e.default, field.default, field.js);
            assert.equal(e.count, field.values.length, field.js);
            assert.equal(headerConstant(`kContext${pascal}Default`), field.default);
            assert.equal(headerConstant(`kContext${pascal}Count`), field.values.length);
        }
    }
    assert.equal(headerConstant('kSnapshotExtVersion'), CONTEXT_SNAPSHOT_LAYOUT.version);
    assert.equal(CONTEXT_SNAPSHOT_BITS.extended, 1 << 30);
    assert.equal(CONTEXT_RESERVED_FLAGS, F.xrCompatible, 'xrCompatible is reserved until #288');
});

test('defaults are the documented ones: MSAA, alpha, depth and stencil off, premultiplied on, high-performance, RGBA16F', () => {
    const config = resolveWasmContextConfig();
    for (const off of ['antialias', 'contextAlpha', 'depth', 'stencil', 'preserveDrawingBuffer', 'failIfMajorPerformanceCaveat', 'desynchronized', 'xrCompatible']) {
        assert.equal(config.flags & /** @type {any} */ (F)[off], 0, `${off} is off`);
    }
    assert.notEqual(config.flags & F.premultipliedAlpha, 0);
    assert.equal(config.powerPreference, CONTEXT_CONFIG_ENUMS.powerPreference.default);
    assert.equal(config.powerPreference, 2, 'high-performance');
    assert.equal(config.fboPrecision, CONTEXT_CONFIG_ENUMS.fboPrecision.default);
    assert.equal(config.fboPrecision, 0, 'RGBA16F');
    assert.equal('backend' in config, false, 'backend is not an argument before #370');
});

test('an unknown powerPreference or fboPrecision falls back to the named default, not a clamp', () => {
    for (const bad of ['turbo', '', 'HIGH-PERFORMANCE', 7, null]) {
        const config = resolveWasmContextConfig({ powerPreference: /** @type {any} */ (bad), fboPrecision: /** @type {any} */ (bad) });
        assert.equal(config.powerPreference, 2, `powerPreference ${String(bad)} -> high-performance`);
        assert.equal(config.fboPrecision, 0, `fboPrecision ${String(bad)} -> half (RGBA16F)`);
    }
    // And an index out of the numbering decodes to the default's name.
    assert.equal(decodeContextAttributes(0, 3).powerPreference, 'high-performance');
});

test('a version-1 snapshot (older bundle) decodes as before: no extended bit, nine attribute bits, webgl', () => {
    const flags = F.premultipliedAlpha | F.desynchronized;
    const snapshot = decodeContextSnapshot(packSnapshot({ attributes: flags, power: 1 }), undefined, 12345);
    assert.equal(snapshot?.version, 1);
    assert.equal(snapshot?.backend, 'webgl');
    assert.deepEqual(snapshot?.attributes, decodeContextAttributes(flags, 1));
    assert.equal(snapshot?.attributes?.xrCompatible, false);
});

test('a version-2 snapshot reads its attributes (all flags) and backend from the second word', () => {
    const flags = F.premultipliedAlpha | F.xrCompatible;
    // The version-1 field cannot hold xrCompatible; the word can.
    const packed = packSnapshot({ attributes: flags & CONTEXT_SNAPSHOT_ATTRIBUTES_MASK, power: 2 }) | CONTEXT_SNAPSHOT_BITS.extended;
    const snapshot = decodeContextSnapshot(packed, undefined, packExt({ attributes: flags, backend: 1 }));
    assert.equal(snapshot?.version, 2);
    assert.equal(snapshot?.backend, 'webgpu');
    assert.equal(snapshot?.attributes?.xrCompatible, true);
    assert.equal(snapshot?.attributes?.premultipliedAlpha, true);
    // An unknown backend id reads as the default.
    assert.equal(decodeContextSnapshot(packed, undefined, packExt({ backend: 9 }))?.backend, 'webgl');
    // decodeContextCaps reads the same word.
    assert.equal(decodeContextCaps(packed, null, packExt({ attributes: flags }))?.attributes?.xrCompatible, true);
});

test('the decoder rejects an unknown snapshot version instead of reading past the mask', () => {
    const packed = packSnapshot({ attributes: F.premultipliedAlpha }) | CONTEXT_SNAPSHOT_BITS.extended;
    assert.throws(() => decodeContextSnapshot(packed, undefined, packExt({ version: 3 })), RangeError);
    assert.throws(() => decodeContextSnapshot(packed, undefined, null), RangeError, 'extended bit without its word');
    assert.throws(() => decodeContextCaps(packed, null, packExt({ version: 15 })), RangeError);
});

test('resolveLineSettings: only what the options say, and only what the engine knows', () => {
    assert.equal(resolveLineSettings(), null, 'the engine keeps its own defaults');
    assert.equal(resolveLineSettings({}), null);
    assert.deepEqual(resolveLineSettings({ lines: 'smooth' }), { mode: 0 });
    assert.deepEqual(resolveLineSettings({ lines: 'classic', lineScale: 2 }), { mode: 1, scale: 2 });
    assert.deepEqual(resolveLineSettings({ lineScale: 0.5 }), { scale: 0.5 });
    for (const lineScale of [0, -1, NaN, Infinity, /** @type {any} */ ('2')]) {
        assert.equal(resolveLineSettings({ lineScale }), null, String(lineScale));
    }
    assert.equal(resolveLineSettings({ lines: /** @type {any} */ ('toString') }), null);
});

test('hdrOutput is only asked for where the display shows it', () => {
    /** @param {boolean | null} high Null: no matchMedia. */
    const flagsOn = (high) => {
        /** @type {string[]} */
        const queries = [];
        const windowRef = /** @type {any} */ (high === null ? {} : {
            matchMedia: (/** @type {string} */ query) => {
                queries.push(query);
                return { matches: high };
            },
        });
        const { flags } = contextConfigFor(/** @type {any} */ ({ hdrOutput: true, windowRef }));
        assert.deepEqual(queries, high === null ? [] : ['(dynamic-range: high)']);
        return flags & F.hdrOutput;
    };
    assert.equal(flagsOn(true), F.hdrOutput);
    assert.equal(flagsOn(false), 0);
    assert.equal(flagsOn(null), 0);
    assert.equal(contextConfigFor(/** @type {any} */ ({})).flags, resolveWasmContextConfig().flags);
});
