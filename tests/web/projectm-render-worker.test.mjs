// Unit tests for html/projectm-render-worker.js — the worker half of the
// OffscreenCanvas render-worker wire protocol — and for the protocol itself.
// Run with: node --test tests/web/projectm-render-worker.test.mjs
//
// The worker is a *classic* (non-module) Worker script: it assigns to a bare
// `self`, reads the Emscripten factory `importScripts()` defines as
// `self.createModule`, and has no exports. Importing it under Node's ESM loader
// therefore cannot drive it —
// which is why it had no tests. `node:vm` can: evaluating the source in a
// context whose global carries `self`, `importScripts`, `performance` and
// `setInterval` reproduces the classic-worker scope closely enough to exercise
// the real message handler, with no production refactor and no browser.
//
// The last test in this file is the other half of the same problem: the two
// implementations agree on a wire format written down only in
// packages/types/src/render-worker.ts, so a message type renamed on one side is a
// silent runtime failure. That test reads all three files and fails when they
// drift apart.

import assert from 'node:assert/strict';
import test from 'node:test';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';
import { CONTEXT_LIMITS } from '../../html/projectm-context-config.js';

const WORKER_PATH = fileURLToPath(new URL('../../html/projectm-render-worker.js', import.meta.url));
const HOST_PATH = fileURLToPath(new URL('../../html/projectm-render-worker-host.js', import.meta.url));
const TYPES_PATH = fileURLToPath(new URL('../../packages/types/src/render-worker.ts', import.meta.url));

const WORKER_SOURCE = readFileSync(WORKER_PATH, 'utf8');

// The parts the entry importScripts() from html/worker/ (classic scripts in the
// same worker scope). The fake importScripts() evaluates them in the vm context
// under their real paths, so they run - and are covered - like the entry.
const WORKER_PARTS = ['engine-hooks.js', 'pcm-ring.js', 'capture.js', 'live-texture.js', 'message-handlers.js', 'module-options.js', 'stats.js', 'webgpu.js'].map((name) => {
    const path = fileURLToPath(new URL(`../../html/worker/${name}`, import.meta.url));
    return { url: `./worker/${name}`, path, source: readFileSync(path, 'utf8') };
});
/** The entry and every part: what the wire-protocol test reads. */
const ALL_WORKER_SOURCES = [WORKER_SOURCE, ...WORKER_PARTS.map((part) => part.source)].join('\n');

/**
 * Evaluates the worker parts named in an importScripts() call; returns the
 * URLs that are not parts (the Emscripten glue).
 *
 * @param {vm.Context} context
 * @param {string[]} urls
 */
function loadWorkerParts(context, urls) {
    return urls.filter((url) => {
        const part = WORKER_PARTS.find((candidate) => candidate.url === url);
        if (!part) return true;
        vm.runInContext(part.source, context, { filename: part.path });
        return false;
    });
}

// The bundler-scope variant evaluates a *wrapped* copy of the same source. It
// has to be attributed to a different filename, or V8 coverage folds two texts
// with different line offsets into one report entry for the real worker and its
// numbers become fiction. This path is under tests/, which
// scripts/test_web_embed.sh excludes from coverage entirely.
const BUNDLER_SCOPE_PATH = fileURLToPath(
    new URL('./projectm-render-worker.bundler-scope.js', import.meta.url),
);

// Non-zero heap offsets, as in tests/web/projectm-pcm-ring.test.mjs: the
// descriptor reader treats a zero data pointer as "not allocated yet".
const HEADER_PTR = 16;
const DATA_PTR = 32;

/**
 * A module exposing the WASM PCM ring exports over a fake heap.
 *
 * @param {object} [options]
 * @param {number} [options.capacityFrames]
 * @param {boolean} [options.shared] Back the heap with a SharedArrayBuffer,
 *   as a cross-origin-isolated page does.
 */
function fakeRingModule({ capacityFrames = 4, shared = true } = {}) {
    const byteLength = DATA_PTR + capacityFrames * 2 * 4;
    const memory = shared ? new SharedArrayBuffer(byteLength) : new ArrayBuffer(byteLength);
    /** @type {Array<{ name: string, args: unknown[] }>} */
    const ccalls = [];
    /** @type {Array<[number, number]>} */
    const startRenders = [];
    /** @type {unknown[][]} create_host_with_config()'s arguments, per call. */
    const creates = [];
    let lastInitError = 0;
    // Models the C++ registry's active host: create_host_with_config() makes the
    // new engine (handle 1) active, set_active_host() switches.
    let activeHost = 0;
    const module = {
        HEAPF32: new Float32Array(memory),
        _get_active_host: () => activeHost,
        _get_pcm_ring_header_ptr: () => HEADER_PTR,
        _get_pcm_ring_data_ptr: () => DATA_PTR,
        _get_pcm_ring_capacity_frames: () => capacityFrames,
        _get_pcm_ring_index_modulus: () => capacityFrames * 4,
        // The worker registers the transferred canvas here and runs init()
        // itself, because the engine resolves "#mcanvas" through
        // specialHTMLTargets when there is no document.
        specialHTMLTargets: /** @type {Record<string, unknown>} */ ({}),
        _init: () => 0,
        _start_render: (w, h) => startRenders.push([w, h]),
        // Presence marks a bundle that has the export; the worker calls it
        // through ccall (it takes strings).
        _create_host_with_config: () => { throw new Error('call create_host_with_config through ccall'); },
        _get_last_init_error: () => lastInitError,
        ccall: (/** @type {string} */ name, /** @type {unknown} */ _returnType, /** @type {unknown} */ _argTypes, /** @type {unknown[]} */ args) => {
            if (name === 'create_host_with_config') {
                // Models the C++ export: the config is stored on the new host,
                // then init() builds the engine; 0 handle on failure.
                creates.push([...args]); // built in the vm realm: copy before deepEqual
                const status = module._init();
                lastInitError = status;
                if (status === 0) activeHost = 1;
                return status === 0 ? 1 : 0;
            }
            if (name === 'set_active_host') activeHost = Number(args[0]);
            ccalls.push({ name, args });
            return `${name}-result`;
        },
        header: new Int32Array(memory, HEADER_PTR, 4),
        data: new Float32Array(memory, DATA_PTR, capacityFrames * 2),
        memory,
        ccalls,
        creates,
        startRenders,
    };
    return module;
}

/**
 * Evaluates the worker script in a fake classic-worker global scope.
 *
 * @param {object} [options]
 * @param {((config: Record<string, unknown>) => Promise<any>) | null} [options.createModule]
 *   What `importScripts()` should define. null leaves it undefined.
 * @param {Error | null} [options.importScriptsError]
 * @param {boolean} [options.offscreenCanvas] Whether the scope has OffscreenCanvas.
 * @param {boolean} [options.sharedArrayBuffer]
 * @param {Function | null} [options.offscreenCanvasClass] The OffscreenCanvas
 *   the scope has (an empty class by default), for parts that draw on one.
 * @param {boolean} [options.bundlerScope] Evaluate the source wrapped in a
 *   strict-mode function scope, the way a bundler that treats the file as a
 *   module or an IIFE does. Top-level declarations stop being globals there.
 */
function loadWorker({
    createModule = null,
    importScriptsError = null,
    offscreenCanvas = true,
    sharedArrayBuffer = true,
    bundlerScope = false,
    offscreenCanvasClass = null,
    gpu = undefined,
} = {}) {
    /** @type {any[]} */
    const posted = [];
    /** @type {string[]} */
    const importedScripts = [];
    /** @type {Array<() => void>} */
    const intervals = [];

    const self = {
        onmessage: null,
        navigator: { gpu },
        // Spread into an object from this realm: messages built inside the vm
        // context carry that context's Object.prototype, which deepEqual reads
        // as a different type.
        postMessage: (message) => posted.push({ ...message }),
    };

    const sandbox = {
        self,
        console,
        // Injected from this realm so `instanceof SharedArrayBuffer` and the
        // Atomics the worker uses match the buffers the test creates.
        SharedArrayBuffer: sharedArrayBuffer ? SharedArrayBuffer : undefined,
        Atomics,
        Int32Array,
        Float32Array,
        performance,
        setInterval: (fn) => { intervals.push(fn); return intervals.length; },
        // Real timers: captureFrame() polls with them while the frame renders.
        setTimeout,
        clearInterval: (id) => { if (id > 0 && id <= intervals.length) intervals[id - 1] = null; },
        OffscreenCanvas: offscreenCanvas ? (offscreenCanvasClass ?? class {}) : undefined,
        Uint8Array,
        importScripts: (...urls) => {
            const glue = loadWorkerParts(sandbox, urls);
            if (glue.length === 0) return;
            const [src] = glue;
            importedScripts.push(src);
            if (importScriptsError) throw importScriptsError;
            // Onto `self`, because that is where importScripts() puts it: in a
            // worker `self` IS the global scope. Assigning it as a bare sandbox
            // global instead would only work through the equivalence that
            // bundlers break — see getCreateModule() in the worker.
            if (createModule) self.createModule = createModule;
        },
    };
    if (!sharedArrayBuffer) delete sandbox.SharedArrayBuffer;
    if (!offscreenCanvas) delete sandbox.OffscreenCanvas;
    self.setInterval = sandbox.setInterval;

    vm.createContext(sandbox);
    const source = bundlerScope
        ? `(function(){"use strict";\n${WORKER_SOURCE}\n})();`
        : WORKER_SOURCE;
    vm.runInContext(source, sandbox, {
        filename: bundlerScope ? BUNDLER_SCOPE_PATH : WORKER_PATH,
    });

    return {
        posted,
        importedScripts,
        /** The worker's global scope, where the engine's EM_JS callbacks land. */
        scope: self,
        /** Fires the interval callback the worker registered for stats. */
        tickStats: () => intervals.forEach((fn) => fn?.()),
        /** Stats intervals registered and not cleared. */
        liveIntervals: () => intervals.filter(Boolean).length,
        /** @param {any} data */
        async send(data) {
            self.onmessage({ data });
            // init() is async; let its awaits settle before asserting.
            await new Promise((resolve) => setTimeout(resolve, 0));
        },
    };
}

/** The init message the host posts (see setupRenderWorker()). */
function initMessage(overrides = {}) {
    return {
        type: 'init',
        canvas: {},
        scriptSrc: 'https://projectm.test/pm/projectm-v.036-thread.js',
        width: 1280,
        height: 720,
        // resolveWasmContextConfig()'s defaults: contextAlpha + premultipliedAlpha.
        contextConfig: { flags: 48, powerPreference: 2, fboPrecision: 0 },
        ...overrides,
    };
}

test('init reports unsupported when the worker scope has no OffscreenCanvas', async () => {
    const worker = loadWorker({ offscreenCanvas: false });
    await worker.send(initMessage());
    assert.deepEqual(worker.posted, [{
        type: 'unsupported',
        reason: 'OffscreenCanvas or importScripts unavailable in worker',
    }]);
});

test('init reports unsupported when the WASM glue fails to load', async () => {
    const worker = loadWorker({ importScriptsError: new Error('404') });
    await worker.send(initMessage());
    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'unsupported');
    assert.match(worker.posted[0].reason, /failed to load https:\/\/projectm\.test\/pm\/projectm-v\.036-thread\.js/);
});

test('init reports unsupported when the glue defines no createModule', async () => {
    const worker = loadWorker({ createModule: null });
    await worker.send(initMessage());
    assert.deepEqual(worker.posted, [{
        type: 'unsupported',
        reason: 'createModule not defined after importScripts',
    }]);
});

test('the worker still finds its factory when a bundler wraps it in a scope', async () => {
    // Regression test for the whole worker render topology under npm consumers.
    //
    // The worker is loaded as `new Worker(new URL('./projectm-render-worker.js',
    // import.meta.url))`, and Vite (and any bundler with the same pattern
    // support) re-processes that file into its own scope. A top-level
    // `var createModule` is the worker global in a classic worker but a plain
    // local once wrapped, so importScripts() could never fill it: init() bailed
    // with "createModule not defined after importScripts", and a minifier that
    // could prove that then dead-code-eliminated the preset and ccall handlers.
    // Reading `self.createModule` survives the wrapping.
    const module = fakeRingModule();
    const worker = loadWorker({ bundlerScope: true, createModule: async () => module });
    await worker.send(initMessage());

    assert.deepEqual(
        worker.posted.filter((message) => message.type === 'unsupported'),
        [],
        'the worker reported unsupported inside a bundler scope',
    );
    assert.ok(
        worker.posted.some((message) => message.type === 'ready'),
        'the worker never reported ready inside a bundler scope',
    );
});

test('init reports an init-error when the module factory rejects', async () => {
    const worker = loadWorker({ createModule: async () => { throw new Error('out of memory'); } });
    await worker.send(initMessage());
    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'init-error');
    assert.equal(worker.posted[0].code, -1);
    assert.match(worker.posted[0].message, /module init failed: Error: out of memory/);
});

// ---- Boot failures after createModule() ---------------------------------------
//
// init() is async. Before it reported its own failures, a throw after the module
// resolved was an unhandled rejection in the worker scope: worker.onerror does
// not fire for those, so the host waited for a 'ready' that never came.

test('a create_host_with_config() that throws is an init-error, not an unhandled rejection', async () => {
    const module = fakeRingModule();
    const original = module.ccall;
    module.ccall = (name, ...rest) => {
        if (name === 'create_host_with_config') throw new Error('RuntimeError: unreachable');
        return original(name, ...rest);
    };
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    assert.deepEqual(worker.posted.map((m) => m.type), ['init-error']);
    assert.match(worker.posted[0].message, /render worker init threw: Error: RuntimeError: unreachable/);
    assert.equal(worker.posted[0].code, 0, 'the code is whatever get_last_init_error() reports');
});

test('a setter that throws after start_render() is an init-error and leaves no stats tick running', async () => {
    const module = fakeRingModule();
    module._set_quality_governor = () => { throw new Error('governor exploded'); };
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ governor: true }));

    assert.deepEqual(worker.posted.map((m) => m.type), ['init-error']);
    assert.match(worker.posted[0].message, /governor exploded/);
    assert.equal(worker.liveIntervals(), 0, 'a failed boot must not leave the stats interval behind');
});

test('a second init is refused instead of starting a second stats tick', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.equal(worker.liveIntervals(), 1);
    worker.posted.length = 0;

    await worker.send(initMessage());

    assert.deepEqual(worker.posted.map((m) => m.type), ['init-error']);
    assert.match(worker.posted[0].message, /already initialised \(state: ready\)/);
    assert.equal(worker.liveIntervals(), 1, 'still exactly one stats interval');
    assert.equal(module.creates.length, 1, 'no second engine');
});

// ---- Shutdown ------------------------------------------------------------------

test('shutdown stops the stats tick, destructs the engine and answers shutdown-complete', async () => {
    const module = fakeRingModule();
    let destructed = 0;
    module._destruct = () => { destructed += 1; };
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    await worker.send({ type: 'shutdown' });

    assert.equal(destructed, 1);
    assert.equal(worker.liveIntervals(), 0);
    assert.deepEqual(worker.posted, [{ type: 'shutdown-complete' }]);

    worker.posted.length = 0;
    await worker.send({ type: 'ccall', name: 'next_preset', returnType: null, argTypes: [], args: [], requestId: 9 });
    assert.equal(worker.posted.length, 1, 'a ccall after shutdown is answered, not left pending');
    assert.equal(worker.posted[0].type, 'ccall-rejected');
    assert.match(worker.posted[0].message, /no engine in the render worker/);
});

test('shutdown while the module is still loading stops the boot before it creates an engine', async () => {
    const module = fakeRingModule();
    /** @type {(value: unknown) => void} */
    let release = () => {};
    const worker = loadWorker({ createModule: () => new Promise((resolve) => { release = () => resolve(module); }) });
    await worker.send(initMessage());
    await worker.send({ type: 'shutdown' });
    worker.posted.length = 0;

    release();
    await new Promise((resolve) => setTimeout(resolve, 0));

    assert.deepEqual(worker.posted, [], 'no ready, no init-error after shutdown');
    assert.equal(module.creates.length, 0);
    assert.equal(worker.liveIntervals(), 0);
});

test('init boots the module, applies the options, publishes the ring, and reports ready', async () => {
    const module = fakeRingModule();
    /** @type {number[]} */
    const targetFps = [];
    /** @type {number[]} */
    const governor = [];
    /** @type {Array<[number, number]>} */
    const mesh = [];
    module._set_target_fps = (fps) => targetFps.push(fps);
    module._set_quality_governor = (on) => governor.push(on);
    module._set_mesh = (x, y) => mesh.push([x, y]);

    /** @type {Record<string, unknown> | null} */
    let factoryConfig = null;
    const worker = loadWorker({
        createModule: async (config) => { factoryConfig = config; return module; },
    });

    const canvas = {};
    await worker.send(initMessage({ canvas, targetFps: 45, governor: false, meshQuality: 'low' }));

    assert.deepEqual(worker.importedScripts, ['https://projectm.test/pm/projectm-v.036-thread.js']);
    // The transferred OffscreenCanvas is what the module renders into.
    assert.equal(factoryConfig.canvas, canvas);
    assert.deepEqual(module.startRenders, [[1280, 720]]);
    assert.deepEqual(targetFps, [45]);
    assert.deepEqual(governor, [0], 'governor:false must reach the module as 0, not be skipped');
    assert.deepEqual(mesh, [[64, 48]]);

    const types = worker.posted.map((m) => m.type);
    assert.deepEqual(types, ['pcm-ring', 'ready'], 'the ring is published before ready');
    const descriptor = worker.posted[0].descriptor;
    assert.equal(descriptor.memory, module.memory);
    assert.equal(descriptor.headerPtr, HEADER_PTR);
    assert.equal(descriptor.dataPtr, DATA_PTR);
    assert.equal(descriptor.capacityFrames, 4);
    assert.equal(descriptor.indexModulus, 16);
});

test('init applies the render-path switches, then creates the engine with the context config', async () => {
    const module = fakeRingModule();
    /** @type {string[]} */
    const order = [];
    // Models the C++ side: set_render_path_overrides() sets the switches the
    // engines created afterwards start from, get_render_path_overrides() reads
    // one engine's back as a mask.
    let overrideMask = 0;
    module._set_render_path_overrides = (blur, copy, perPixel) => {
        order.push('set_render_path_overrides');
        overrideMask = (blur ? 1 : 0) | (copy ? 2 : 0) | (perPixel ? 4 : 0);
    };
    module._get_render_path_overrides = () => overrideMask;
    const init = module._init;
    module._init = () => { order.push('init'); return init(); };

    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({
        // antialias + contextAlpha + premultipliedAlpha, RGBA32F.
        contextConfig: { flags: 1 | 16 | 32, powerPreference: 2, fboPrecision: 1 },
        // What resolveRenderPathOverrides('?blurPath=copy') produces on the page.
        renderPathOverrides: { blurCopyPath: true, copyShaderPath: false, perPixelForceCpu: false },
    }));

    // The render paths are fixed before the first preset; the context
    // attributes are an argument of the create call that makes the context.
    assert.deepEqual(order, ['set_render_path_overrides', 'init']);
    assert.deepEqual(module.creates, [['#mcanvas', '', 49, 2, 1]]);
    assert.deepEqual(module.ccalls, [], 'no separate set_context_config step');

    // Read back through the stats tick: the switch reached the worker's module.
    worker.posted.length = 0;
    worker.tickStats();
    assert.equal(worker.posted[0].renderPathOverrides, 1);
});

test('init without render-path switches leaves the module defaults alone', async () => {
    const module = fakeRingModule();
    let called = false;
    module._set_render_path_overrides = () => { called = true; };
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.equal(called, false);
    assert.deepEqual(module.ccalls, []);
    assert.deepEqual(module.creates, [['#mcanvas', '', 48, 2, 0]]);
    assert.equal(worker.posted.at(-1).type, 'ready');
});

test('a bundle without create_host_with_config is unsupported, so the host renders on the main thread', async () => {
    const module = fakeRingModule();
    delete module._create_host_with_config;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'unsupported');
    assert.match(worker.posted[0].reason, /create_host_with_config/);
    assert.deepEqual(module.creates, []);
    assert.deepEqual(module.startRenders, []);
});

test('init registers the transferred canvas under the engine canvas selector', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    const canvas = { id: 'offscreen' };
    await worker.send(initMessage({ canvas }));

    // This is how the engine finds its drawing surface with no document around:
    // emscripten_webgl_create_context("#mcanvas") resolves through
    // specialHTMLTargets first.
    assert.equal(module.specialHTMLTargets['#mcanvas'], canvas);
});

test('init reports unsupported on a bundle that does not export specialHTMLTargets', async () => {
    const module = fakeRingModule();
    delete module.specialHTMLTargets;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'unsupported');
    assert.match(worker.posted[0].reason, /specialHTMLTargets/);
});

test('a failed engine creation is reported with its init code instead of trapping in start_render', async () => {
    const module = fakeRingModule();
    module._init = () => 8; // failIfMajorPerformanceCaveat refused a software context
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ contextConfig: { flags: 48 | 64, powerPreference: 2, fboPrecision: 0 } }));

    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'init-error');
    assert.equal(worker.posted[0].code, 8);
    assert.match(worker.posted[0].message, /engine creation failed in the render worker \(init code 8\)/);
    // start_render() on an engine with no GL context traps on a null function
    // pointer, which surfaces as an unattributable RuntimeError.
    assert.deepEqual(module.startRenders, []);
});

test('the mesh quality option maps anything but "low" to the full grid', async () => {
    const module = fakeRingModule();
    /** @type {Array<[number, number]>} */
    const mesh = [];
    module._set_mesh = (x, y) => mesh.push([x, y]);
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ meshQuality: 'high' }));
    assert.deepEqual(mesh, [[80, 60]]);
});

test('a module heap that cannot be shared publishes no ring, leaving the host on postMessage', async () => {
    const module = fakeRingModule({ shared: false });
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.deepEqual(worker.posted.map((m) => m.type), ['ready']);
});

test('a module without the ring exports publishes no ring', async () => {
    const module = fakeRingModule();
    delete module._get_pcm_ring_data_ptr;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.deepEqual(worker.posted.map((m) => m.type), ['ready']);
});

test('the ring is allocated on demand when the engine has not built it yet', async () => {
    const module = fakeRingModule();
    let allocated = false;
    let initCalls = 0;
    module._get_pcm_ring_data_ptr = () => (allocated ? DATA_PTR : 0);
    module._pcm_ring_init = () => { initCalls += 1; allocated = true; };

    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    assert.ok(initCalls >= 1, 'the worker should have asked the engine to allocate the ring');
    assert.deepEqual(worker.posted.map((m) => m.type), ['pcm-ring', 'ready']);
});

test('resize forwards the new size to the module', async () => {
    const module = fakeRingModule();
    /** @type {Array<[number, number]>} */
    const sizes = [];
    module._set_window_size = (w, h) => sizes.push([w, h]);
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'resize', width: 800, height: 600 });
    assert.deepEqual(sizes, [[800, 600]]);
});

/**
 * Gives a fake module the ABI v2 (#352) shape: pm_host_is_live() and a
 * pm_<name>(host, ...) twin of each named engine export, recording
 * [name, host, ...args] in `pmCalls`. The compat exports stay, as in a real
 * bundle, so the worker sees the same presence checks either way.
 *
 * @param {ReturnType<typeof fakeRingModule>} module
 * @param {string[]} names
 */
function withAbiV2(module, names) {
    /** @type {unknown[][]} */
    const pmCalls = [];
    const target = /** @type {Record<string, unknown>} */ (/** @type {unknown} */ (module));
    target._pm_host_is_live = () => 1;
    for (const name of names) {
        target[`_pm_${name}`] = (/** @type {number} */ host, /** @type {unknown[]} */ ...args) => {
            pmCalls.push([name, host, ...args]);
            return 0;
        };
    }
    return Object.assign(module, { pmCalls });
}

test('ABI v2: engine calls reach the pm_ export with the engine they name, and nothing is activated', async () => {
    const module = withAbiV2(fakeRingModule(), [
        'set_window_size', 'load_preset_file', 'set_flash_limit_threshold', 'set_flash_limit_enabled',
    ]);
    const target = /** @type {Record<string, unknown>} */ (/** @type {unknown} */ (module));
    for (const name of ['set_window_size', 'set_flash_limit_threshold', 'set_flash_limit_enabled']) {
        target[`_${name}`] = () => assert.fail(`compat _${name}() acts on whichever host is active`);
    }
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'resize', width: 800, height: 600 });
    await worker.send({ type: 'set-flash-limit', enabled: true, threshold: 0.1, host: 2 });
    await worker.send({ type: 'ccall', name: 'load_preset_file', returnType: null, argTypes: ['string'], args: ['/p.milk'], host: 2 });
    // Already takes its engine's handle: no pm_ twin, passed through as is.
    await worker.send({ type: 'ccall', name: 'projectm_sprite_destroy_wrapper', returnType: null, argTypes: ['number', 'number'], args: [2, 5] });

    assert.deepEqual(module.pmCalls.map((call) => [...call]), [
        ['set_window_size', 1, 800, 600],
        ['set_flash_limit_threshold', 2, 0.1],
        ['set_flash_limit_enabled', 2, 1],
    ]);
    assert.deepEqual(module.ccalls.map((call) => [call.name, ...call.args]), [
        ['pm_load_preset_file', 2, '/p.milk'],
        ['projectm_sprite_destroy_wrapper', 2, 5],
    ]);
    assert.ok(!module.ccalls.some((call) => call.name === 'set_active_host'), 'no host is activated');
});

test('resize before the module exists is ignored rather than throwing', async () => {
    const worker = loadWorker({ createModule: null });
    await worker.send({ type: 'resize', width: 800, height: 600 });
    assert.deepEqual(worker.posted, []);
});

test('an unknown message type is ignored', async () => {
    const worker = loadWorker({ createModule: null });
    await worker.send({ type: 'nonsense' });
    assert.deepEqual(worker.posted, []);
});

test('posted stereo PCM is written into the module ring and the write index published', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'pcm', buffer: new Float32Array([1, 2, 3, 4]), channels: 2 });

    assert.deepEqual([...module.data], [1, 2, 3, 4, 0, 0, 0, 0]);
    assert.equal(Atomics.load(module.header, 0), 2);
});

test('posted mono PCM is duplicated into both channels', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'pcm', buffer: new Float32Array([7, 8]), channels: 1 });

    assert.deepEqual([...module.data], [7, 7, 8, 8, 0, 0, 0, 0]);
    assert.equal(Atomics.load(module.header, 0), 2);
});

test('the ring wraps and the write index advances modulo indexModulus', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    // Three frames into a four-frame ring, then three more: the last two wrap
    // over slots 0 and 1, and the index (6) stays below the modulus (16).
    await worker.send({ type: 'pcm', buffer: new Float32Array([1, 1, 2, 2, 3, 3]), channels: 2 });
    await worker.send({ type: 'pcm', buffer: new Float32Array([4, 4, 5, 5, 6, 6]), channels: 2 });

    assert.deepEqual([...module.data], [5, 5, 6, 6, 3, 3, 4, 4]);
    assert.equal(Atomics.load(module.header, 0), 6);

    // The index counts frames modulo indexModulus (16), not modulo the ring
    // capacity, so it keeps climbing past a full lap before wrapping.
    for (const expected of [10, 14, 2]) {
        await worker.send({ type: 'pcm', buffer: new Float32Array([9, 9, 9, 9, 9, 9, 9, 9]), channels: 2 });
        assert.equal(Atomics.load(module.header, 0), expected);
    }
});

test('a chunk larger than the ring keeps the newest frames', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    // Six stereo frames into a four-frame ring: frames 1 and 2 are dropped.
    await worker.send({
        type: 'pcm',
        buffer: new Float32Array([1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6]),
        channels: 2,
    });

    assert.deepEqual([...module.data], [3, 3, 4, 4, 5, 5, 6, 6]);
    assert.equal(Atomics.load(module.header, 0), 4);
});

test('an empty or absent PCM buffer is a no-op', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'pcm', channels: 2 });
    await worker.send({ type: 'pcm', buffer: new Float32Array([]), channels: 2 });

    assert.deepEqual([...module.data], [0, 0, 0, 0, 0, 0, 0, 0]);
    assert.equal(Atomics.load(module.header, 0), 0);
});

test('classic worker writes presets before dispatching each load mode, including in bundler scope', async () => {
    for (const bundlerScope of [false, true]) {
        const module = fakeRingModule();
        const writes = [];
        module.FS = {
            mkdirTree: (dir) => writes.push(['mkdir', dir]),
            writeFile: (path, bytes) => writes.push(['write', path, [...bytes]]),
        };
        const worker = loadWorker({ createModule: async () => module, bundlerScope });
        await worker.send(initMessage());
        worker.posted.length = 0;
        for (const mode of ['load', 'load-hard', 'add']) {
            await worker.send({ type: 'preset', vfsPath: '/presets/test.milk', bytes: Uint8Array.of(7), mode });
        }
        assert.deepEqual(writes, Array.from({ length: 3 }, () => [
            ['mkdir', '/presets'], ['write', '/presets/test.milk', [7]],
        ]).flat());
        assert.deepEqual(module.ccalls.map((call) => call.name), ['load_preset_file', 'load_preset_file_hard', 'add_preset_file']);
        assert.deepEqual(worker.posted, []);
    }
});

test('preset write errors are reported without attempting to load', async () => {
    const module = fakeRingModule();
    module.FS = { writeFile: () => { throw new Error('disk full'); } };
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;
    await worker.send({ type: 'preset', vfsPath: '/presets/test.milk', bytes: Uint8Array.of(1), mode: 'load' });
    assert.deepEqual(module.ccalls, []);
    assert.match(worker.posted[0].message, /preset write failed.*disk full/);
});

test('a ccall carrying a requestId is answered with ccall-result', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    await worker.send({
        type: 'ccall', name: 'set_beat_sensitivity', returnType: null,
        argTypes: ['number'], args: [1.5], requestId: 7,
    });

    assert.deepEqual(module.ccalls, [{ name: 'set_beat_sensitivity', args: [1.5] }]);
    assert.deepEqual(worker.posted, [{
        type: 'ccall-result', requestId: 7, result: 'set_beat_sensitivity-result',
    }]);
});

test('a fire-and-forget ccall posts nothing back', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    await worker.send({ type: 'ccall', name: 'next_preset', returnType: null, argTypes: [], args: [] });

    assert.deepEqual(module.ccalls, [{ name: 'next_preset', args: [] }]);
    assert.deepEqual(worker.posted, []);
});

test('a throwing ccall with a requestId is answered with ccall-rejected', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;
    module.ccall = () => { throw new Error('bad arg'); };

    await worker.send({ type: 'ccall', name: 'boom', returnType: null, argTypes: [], args: [], requestId: 3 });

    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'ccall-rejected');
    assert.equal(worker.posted[0].requestId, 3);
    assert.match(worker.posted[0].message, /ccall boom failed: Error: bad arg/);
});

test('a throwing fire-and-forget ccall is still reported as an error', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;
    module.ccall = () => { throw new Error('bad arg'); };

    await worker.send({ type: 'ccall', name: 'boom', returnType: null, argTypes: [], args: [] });

    assert.equal(worker.posted.length, 1);
    assert.equal(worker.posted[0].type, 'error');
    assert.match(worker.posted[0].message, /ccall boom failed: Error: bad arg/);
});

test('a ccall before the module exists is rejected when someone awaits it', async () => {
    const worker = loadWorker({ createModule: null });
    await worker.send({ type: 'ccall', name: 'x', returnType: null, argTypes: [], args: [] });
    assert.deepEqual(worker.posted, [], 'a fire-and-forget call is dropped');
    await worker.send({ type: 'ccall', name: 'x', returnType: null, argTypes: [], args: [], requestId: 1 });
    assert.deepEqual(worker.posted, [{ type: 'ccall-rejected', requestId: 1, message: 'ccall x: no engine in the render worker' }]);
});

test('the stats tick reports fps and the render-quality state', async () => {
    const module = fakeRingModule();
    module._dual_fbo_get_format = () => 1;
    module._get_quality_tier = () => 2;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    worker.tickStats();
    worker.tickStats();

    assert.equal(worker.posted.length, 2);
    // The first tick has no previous frame time to measure against.
    assert.equal(worker.posted[0].fps, 0);
    assert.equal(worker.posted[0].type, 'stats');
    assert.ok(worker.posted[1].fps > 0, 'the second tick should report a rate');
    for (const stats of worker.posted) {
        assert.equal(stats.fboFormat, 1);
        assert.equal(stats.qualityTier, 2);
    }
});

test('the stats tick carries the PCM ring counters the engine published', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    Atomics.store(module.header, 0, 9); // written
    Atomics.store(module.header, 2, 7); // drained by the engine
    Atomics.store(module.header, 3, 1); // overruns
    worker.tickStats();

    const ring = { ...worker.posted[0].pcmRing };
    assert.equal(typeof ring.sampledAt, 'number');
    delete ring.sampledAt;
    assert.deepEqual(ring, { writeIndex: 9, readIndex: 7, overruns: 1, capacityFrames: 4, indexModulus: 16 });
});

test('stats omit the PCM ring when the bundle has none', async () => {
    const module = fakeRingModule();
    delete module._get_pcm_ring_data_ptr;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;
    worker.tickStats();
    assert.equal('pcmRing' in worker.posted[0], false);
});

test('stats fall back to -1 when the bundle lacks the quality exports', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    worker.tickStats();
    assert.equal(worker.posted[0].fboFormat, -1);
    assert.equal(worker.posted[0].qualityTier, -1);
    assert.equal(worker.posted[0].renderPathOverrides, -1);
});

// ---- Flash limiter and frame capture (#286) -------------------------------------
//
// The limiter's switch travels in the init message (so the first frame is already
// limited) and later as set-flash-limit; a capture is read in the worker, inside
// the frame that drew it, and its pixels posted back.

/**
 * Adds the present-pass exports to a fakeRingModule(), with a capture buffer per
 * engine: a capture becomes ready after `framesUntilReady` polls (the render loop
 * drawing the frame), or at once on _render_frame().
 *
 * @param {ReturnType<typeof fakeRingModule>} module
 * @param {{ framesUntilReady?: number, width?: number, height?: number }} [options]
 */
function withPresentExports(module, { framesUntilReady = 2, width = 2, height = 1 } = {}) {
    /** @type {Array<[string, number, unknown]>} [export, active engine, value] */
    const presentCalls = [];
    /** @type {Map<number, { status: number, polls: number }>} */
    const captures = new Map();
    const heap = new Uint8Array(64);
    const PTR = 8;
    const host = () => module._get_active_host();
    const capture = () => captures.get(host()) ?? { status: 0, polls: 0 };
    const markReady = () => {
        // Each engine's pixels carry its handle, so a mixed-up read shows.
        heap.fill(host() * 10, PTR, PTR + width * height * 4);
        captures.set(host(), { status: 3, polls: 0 });
    };
    Object.assign(module, {
        HEAPU8: heap,
        presentCalls,
        _set_flash_limit_enabled: (v) => presentCalls.push(['enabled', host(), v]),
        _set_flash_limit_threshold: (v) => presentCalls.push(['threshold', host(), v]),
        _capture_frame_request: () => { captures.set(host(), { status: 1, polls: 0 }); return 1; },
        _render_frame: () => { if (capture().status === 1) markReady(); },
        _capture_frame_resolve: () => {
            const c = capture();
            if (c.status === 1 && ++c.polls >= framesUntilReady) markReady();
            return capture().status;
        },
        _capture_frame_width: () => width,
        _capture_frame_height: () => height,
        _capture_frame_data_ptr: () => PTR,
        _capture_frame_index: () => 41,
        _capture_frame_release: () => captures.set(host(), { status: 0, polls: 0 }),
    });
    return module;
}

/** Resolves once the worker posted a message of `type`. */
async function waitForPost(worker, type) {
    for (let i = 0; i < 200; i++) {
        const found = worker.posted.find((message) => message.type === type);
        if (found) return found;
        await new Promise((resolve) => setTimeout(resolve, 5));
    }
    throw new Error(`the worker never posted '${type}'`);
}

test('init applies the flash limiter, threshold first, before the engine renders its first frame', async () => {
    const module = withPresentExports(fakeRingModule());
    let renderingStarted = false;
    const startRender = module._start_render;
    module._start_render = (w, h) => { renderingStarted = true; startRender(w, h); };
    const setEnabled = module._set_flash_limit_enabled;
    module._set_flash_limit_enabled = (v) => {
        assert.equal(renderingStarted, false, 'the limiter must be on before start_render()');
        setEnabled(v);
    };
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ flashLimit: { enabled: true, threshold: 0.04 } }));

    assert.deepEqual(module.presentCalls.map((call) => [...call]), [['threshold', 1, 0.04], ['enabled', 1, 1]]);
    assert.ok(worker.posted.some((message) => message.type === 'ready'));
});

test('init without a flash limit leaves the engine default alone', async () => {
    const module = withPresentExports(fakeRingModule());
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.deepEqual(module.presentCalls, []);
});

test('init sets the feedback precision before the engine loads its first preset', async () => {
    for (const [overrides, expected] of [[{ feedbackPrecision: 16 }, [16]], [{ feedbackPrecision: 0 }, [0]], [{}, []]]) {
        const module = fakeRingModule();
        /** @type {number[]} */
        const precisions = [];
        let renderingStarted = false;
        const startRender = module._start_render;
        module._start_render = (w, h) => { renderingStarted = true; startRender(w, h); };
        module._set_feedback_precision = (bits) => {
            assert.equal(renderingStarted, false);
            precisions.push(bits);
            return true;
        };
        const worker = loadWorker({ createModule: async () => module });
        await worker.send(initMessage(overrides));
        assert.deepEqual(precisions, expected);
        assert.ok(worker.posted.some((message) => message.type === 'ready'));
    }
});

test('init sets how lines are drawn before the first frame, and nothing it was not told', async () => {
    for (const [overrides, expected] of [
        [{ lines: { mode: 1, scale: 0.5 } }, ['mode 1', 'scale 0.5']],
        [{ lines: { mode: 0 } }, ['mode 0']],
        [{ lines: { scale: 2 } }, ['scale 2']],
        [{}, []],
    ]) {
        const module = fakeRingModule();
        /** @type {string[]} */
        const settings = [];
        const startRender = module._start_render;
        module._start_render = (w, h) => { settings.push('start'); startRender(w, h); };
        module._set_line_mode = (mode) => { settings.push(`mode ${mode}`); return true; };
        module._set_line_scale = (scale) => { settings.push(`scale ${scale}`); };
        const worker = loadWorker({ createModule: async () => module });
        await worker.send(initMessage(overrides));
        assert.deepEqual(settings, [...expected, 'start']);
    }

    const older = fakeRingModule();
    const worker = loadWorker({ createModule: async () => older });
    await worker.send(initMessage({ lines: { mode: 1, scale: 2 } }));
    assert.ok(worker.posted.some((message) => message.type === 'ready'), 'a bundle without the exports starts');
});

test('set-flash-limit reaches the engine the message names', async () => {
    const module = withPresentExports(fakeRingModule());
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'set-flash-limit', enabled: true, threshold: 0.1, host: 2 });
    await worker.send({ type: 'set-flash-limit', enabled: false });
    assert.deepEqual(module.presentCalls.map((call) => [...call]), [
        ['threshold', 2, 0.1], ['enabled', 2, 1],
        // No threshold: only the switch, on the worker's own engine.
        ['enabled', 1, 0],
    ]);
});

test('capture-frame waits for the frame, then posts its pixels as a transferable buffer', async () => {
    const module = withPresentExports(fakeRingModule(), { framesUntilReady: 3 });
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    await worker.send({ type: 'capture-frame', requestId: 7, host: 1 });
    const reply = await waitForPost(worker, 'frame-captured');
    assert.equal(reply.requestId, 7);
    assert.equal(reply.error, undefined);
    assert.equal(reply.width, 2);
    assert.equal(reply.height, 1);
    assert.equal(reply.frameIndex, 41);
    assert.ok(reply.pixels instanceof ArrayBuffer || Object.prototype.toString.call(reply.pixels) === '[object ArrayBuffer]');
    assert.deepEqual([...new Uint8Array(reply.pixels)], new Array(8).fill(10));
});

test('capture-frame with renderFrame renders the frame itself and reads it at once', async () => {
    const module = withPresentExports(fakeRingModule(), { framesUntilReady: 1000 });
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'capture-frame', requestId: 1, renderFrame: true, timeoutMs: 50 });
    const reply = await waitForPost(worker, 'frame-captured');
    assert.equal(reply.error, undefined);
    assert.equal(reply.width, 2);
});

test('capture-frame reads the engine it names, even when another one is active meanwhile', async () => {
    const module = withPresentExports(fakeRingModule(), { framesUntilReady: 2 });
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'capture-frame', requestId: 3, host: 2 });
    // The worker's own engine is selected between polls, as a sibling message would.
    await worker.send({ type: 'set-flash-limit', enabled: true });
    const reply = await waitForPost(worker, 'frame-captured');
    assert.deepEqual([...new Uint8Array(reply.pixels)], new Array(8).fill(20), 'engine 2\'s pixels');
});

test('capture-frame answers with an error instead of hanging', async () => {
    // A bundle without the export.
    const old = loadWorker({ createModule: async () => fakeRingModule() });
    await old.send(initMessage());
    await old.send({ type: 'capture-frame', requestId: 4 });
    const refused = await waitForPost(old, 'frame-captured');
    assert.equal(refused.requestId, 4);
    assert.match(refused.error, /predates frame capture/);

    // A frame that never comes.
    const module = withPresentExports(fakeRingModule(), { framesUntilReady: 1e9 });
    const stalled = loadWorker({ createModule: async () => module });
    await stalled.send(initMessage());
    await stalled.send({ type: 'capture-frame', requestId: 5, timeoutMs: 20 });
    const timedOut = await waitForPost(stalled, 'frame-captured');
    assert.match(timedOut.error, /no frame was rendered within 20 ms/);
});

// ---- live textures (html/worker/live-texture.js) --------------------------------

const SLOT_PTR = 8;

/**
 * fakeRingModule() plus a live-texture slot of `width` x `height` at SLOT_PTR on
 * a byte heap. texture_slot_buffer() answers 0 for any other size, as the C++
 * export does for a slot resized since the frame left the host.
 */
function withLiveTextureSlot(module, { width = 2, height = 1 } = {}) {
    const heap = new Uint8Array(SLOT_PTR + width * height * 4 + 8);
    const commits = [];
    const ccall = module.ccall;
    Object.assign(module, {
        HEAPU8: heap,
        _texture_slot_buffer: () => 0, // presence only; the worker calls it through ccall
        commits,
        ccall(name, returnType, argTypes, args) {
            if (name === 'texture_slot_buffer') {
                return args[0] === 'webcam' && args[1] === width * height * 4 ? SLOT_PTR : 0;
            }
            if (name === 'texture_slot_commit') {
                commits.push(args[0]);
                return 1;
            }
            return ccall(name, returnType, argTypes, args);
        },
    });
    return module;
}

/** An OffscreenCanvas whose 2D context returns `fill` for every pixel it reads. */
function fakeDrawingCanvas(fill, drawn) {
    return class {
        constructor(width, height) {
            this.width = width;
            this.height = height;
        }
        getContext() {
            const canvas = this;
            return {
                drawImage: (...args) => drawn.push(args.slice(1)),
                getImageData: (_x, _y, w, h) => ({ data: new Uint8ClampedArray(w * h * 4).fill(fill), width: canvas.width }),
            };
        }
    };
}

test('texture-frame pixels land in the slot staging buffer and are committed', async () => {
    const module = withLiveTextureSlot(fakeRingModule());
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    const pixels = Uint8Array.from([1, 2, 3, 4, 5, 6, 7, 8]).buffer;
    await worker.send({ type: 'texture-frame', name: 'webcam', width: 2, height: 1, pixels, host: 1 });
    assert.deepEqual([...module.HEAPU8.slice(SLOT_PTR, SLOT_PTR + 8)], [1, 2, 3, 4, 5, 6, 7, 8]);
    assert.deepEqual(module.commits, ['webcam']);
    assert.deepEqual(worker.posted, []);
});

test('texture-frame commits by buffer generation on a bundle that has them', async () => {
    const module = withLiveTextureSlot(fakeRingModule());
    /** @type {unknown[][]} */
    const generationCommits = [];
    const ccall = module.ccall;
    Object.assign(module, {
        _texture_slot_generation: () => 0, // presence only, as with _texture_slot_buffer
        ccall(/** @type {string} */ name, /** @type {unknown} */ returnType, /** @type {unknown[]} */ argTypes, /** @type {unknown[]} */ args) {
            if (name === 'texture_slot_generation') return 42;
            if (name === 'texture_slot_commit_generation') {
                generationCommits.push([...args]);
                return 1;
            }
            return ccall(name, returnType, argTypes, args);
        },
    });
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    const pixels = Uint8Array.from([1, 2, 3, 4, 5, 6, 7, 8]).buffer;
    await worker.send({ type: 'texture-frame', name: 'webcam', width: 2, height: 1, pixels, host: 1 });
    assert.deepEqual(generationCommits, [['webcam', 42]], 'the generation read with the buffer is the one committed');
    assert.deepEqual(module.commits, [], 'never the unchecked commit');
});

test('a texture-frame bitmap is drawn at the slot size, copied in, and closed', async () => {
    const drawn = [];
    const module = withLiveTextureSlot(fakeRingModule(), { width: 2, height: 2 });
    const worker = loadWorker({ createModule: async () => module, offscreenCanvasClass: fakeDrawingCanvas(9, drawn) });
    await worker.send(initMessage());

    let closed = 0;
    const bitmap = { close: () => { closed += 1; } };
    await worker.send({ type: 'texture-frame', name: 'webcam', width: 2, height: 2, bitmap });
    assert.deepEqual(drawn, [[0, 0, 2, 2]]);
    assert.deepEqual([...module.HEAPU8.slice(SLOT_PTR, SLOT_PTR + 16)], new Array(16).fill(9));
    assert.deepEqual(module.commits, ['webcam']);
    assert.equal(closed, 1);
});

test('a texture-frame for a slot of another size is dropped, and its bitmap still closed', async () => {
    const module = withLiveTextureSlot(fakeRingModule());
    const worker = loadWorker({ createModule: async () => module, offscreenCanvasClass: fakeDrawingCanvas(9, []) });
    await worker.send(initMessage());
    worker.posted.length = 0;

    let closed = 0;
    await worker.send({ type: 'texture-frame', name: 'webcam', width: 4, height: 4, bitmap: { close: () => { closed += 1; } } });
    await worker.send({ type: 'texture-frame', name: 'unknown', width: 2, height: 1, pixels: new ArrayBuffer(8) });
    assert.deepEqual(module.commits, []);
    assert.equal(closed, 1);
    assert.deepEqual([...module.HEAPU8.slice(SLOT_PTR, SLOT_PTR + 8)], new Array(8).fill(0));
    assert.deepEqual(worker.posted, [], 'a resize race is not an error');
});

test('texture-frame on a bundle without live textures reports it once', async () => {
    const worker = loadWorker({ createModule: async () => fakeRingModule() });
    await worker.send(initMessage());
    worker.posted.length = 0;

    for (let i = 0; i < 3; i++) {
        await worker.send({ type: 'texture-frame', name: 'webcam', width: 2, height: 1, pixels: new ArrayBuffer(8) });
    }
    const errors = worker.posted.filter((msg) => msg.type === 'error');
    assert.equal(errors.length, 1);
    assert.match(errors[0].message, /predates texture_slot_buffer/);
});

test('a texture-frame that cannot be drawn is reported as an error', async () => {
    const module = withLiveTextureSlot(fakeRingModule());
    // The default OffscreenCanvas stand-in has no getContext().
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    worker.posted.length = 0;

    await worker.send({ type: 'texture-frame', name: 'webcam', width: 2, height: 1, bitmap: { close() {} } });
    const [error] = worker.posted;
    assert.equal(error.type, 'error');
    assert.match(error.message, /live texture "webcam"/);
    assert.deepEqual(module.commits, []);
});

test('texture-frame before the engine exists is ignored', async () => {
    const worker = loadWorker({ createModule: async () => fakeRingModule() });
    await worker.send({ type: 'texture-frame', name: 'webcam', width: 1, height: 1, pixels: new ArrayBuffer(4) });
    assert.deepEqual(worker.posted, []);
});

test('both implementations cover every message type declared in the wire protocol', () => {
    const typesSource = readFileSync(TYPES_PATH, 'utf8');
    const hostSource = readFileSync(HOST_PATH, 'utf8');

    /** Interface names in a `export type X = A | B | ...;` union. */
    const unionMembers = (unionName) => {
        const match = new RegExp(`export type ${unionName} =([^;]+);`).exec(typesSource);
        assert.ok(match, `${unionName} should be declared in packages/types/src/render-worker.ts`);
        return match[1].split('|').map((part) => part.trim()).filter(Boolean);
    };

    /** The `type: '...'` discriminant of a message interface. */
    const discriminant = (interfaceName) => {
        const match = new RegExp(`export interface ${interfaceName}(?: extends [\\w, ]+)? \\{[^}]*?type: '([^']+)'`, 's')
            .exec(typesSource);
        assert.ok(match, `${interfaceName} should declare a string literal 'type'`);
        return match[1];
    };

    const hostToWorker = unionMembers('RenderWorkerHostMessage').map(discriminant);
    const workerToHost = unionMembers('RenderWorkerMessage').map(discriminant);

    // Guards the parsing itself: a types file that stopped declaring unions
    // would otherwise make this test vacuously pass.
    assert.deepEqual(
        hostToWorker.slice().sort(),
        ['capture-frame', 'ccall', 'init', 'pcm', 'preset', 'recover-context', 'resize', 'set-flash-limit', 'shutdown', 'texture-frame'],
    );
    assert.deepEqual(
        workerToHost.slice().sort(),
        [
            'ccall-rejected', 'ccall-result', 'context-lost', 'context-recovered', 'context-restored',
            'error', 'frame-captured', 'init-error', 'pcm-ring', 'perf-frames', 'perf-hud', 'preset-switched', 'ready', 'rhythm-event',
            'shutdown-complete', 'stats', 'unsupported',
        ],
    );

    for (const type of hostToWorker) {
        assert.ok(
            ALL_WORKER_SOURCES.includes(`case '${type}':`),
            `projectm-render-worker.js has no case for the '${type}' message`,
        );
        assert.ok(
            hostSource.includes(`type: '${type}'`),
            `projectm-render-worker-host.js never posts a '${type}' message`,
        );
    }

    for (const type of workerToHost) {
        assert.ok(
            hostSource.includes(`case '${type}':`),
            `projectm-render-worker-host.js has no case for the '${type}' message`,
        );
        assert.ok(
            ALL_WORKER_SOURCES.includes(`type: '${type}'`),
            `projectm-render-worker.js never posts a '${type}' message`,
        );
    }
});

// ---- Perf HUD relay ------------------------------------------------------------
//
// js_perf_report_frame() calls globalThis.pmOnPerfFrame, which in the worker is
// the worker's scope. Without the relay ?perfhud=1 showed nothing in the default
// topology.

test('perf frames reported in the worker reach the host in order, batched', async () => {
    const worker = loadWorker({ createModule: async () => fakeRingModule() });
    // init() starts the stats interval this test drives with tickStats().
    await worker.send(initMessage());
    worker.posted.length = 0;
    const frame = (totalMs) => ({ totalMs, gpuMs: -1, fps: 60 });

    // The first frame flushes at once; the next ones wait for the batch window.
    worker.scope.pmOnPerfFrame(frame(1));
    worker.scope.pmOnPerfFrame(frame(2));
    worker.scope.pmOnPerfFrame(frame(3));
    // Arrays built inside the vm carry its Array.prototype; Array.from() brings them into this realm.
    const totals = (message) => Array.from(message.frames, (f) => f.totalMs);
    assert.deepEqual(worker.posted.map((m) => m.type), ['perf-frames']);
    assert.deepEqual(totals(worker.posted[0]), [1]);
    assert.deepEqual({ ...worker.posted[0].frames[0] }, frame(1));

    // The stats interval drains a partial batch, so a stalled loop strands nothing.
    worker.tickStats();
    const batches = () => worker.posted.filter((m) => m.type === 'perf-frames');
    assert.equal(batches().length, 2);
    assert.deepEqual(totals(batches()[1]), [2, 3]);

    worker.tickStats();
    assert.equal(batches().length, 2, 'an empty batch is not posted');
});

test('the HUD toggle is relayed, and switching it off flushes what was measured', () => {
    const worker = loadWorker();
    worker.scope.pmSetPerfHudEnabled(true);
    worker.scope.pmOnPerfFrame({ totalMs: 1 });
    worker.scope.pmOnPerfFrame({ totalMs: 2 });
    worker.scope.pmSetPerfHudEnabled(false);

    assert.deepEqual(worker.posted.map((m) => m.type), ['perf-hud', 'perf-frames', 'perf-frames', 'perf-hud']);
    assert.equal(worker.posted[0].enabled, true);
    assert.deepEqual(Array.from(worker.posted[2].frames, (f) => f.totalMs), [2]);
    assert.equal(worker.posted[3].enabled, false);
});

// ---- Rhythm events -------------------------------------------------------------
//
// js_report_rhythm_event() calls globalThis.pmOnRhythmEvent, the worker's scope
// in this topology. Beats are relayed one by one, not batched: a batch would
// deliver every beat late.

test('rhythm events reported in the worker reach the host one by one', () => {
    const worker = loadWorker();
    const beat = { host: 7, beat: true, bar: false, section: false, bpm: 128, beatIndex: 41, barPhase: 0.25, sectionIndex: 2, confidence: 0.9 };
    worker.scope.pmOnRhythmEvent(beat);
    worker.scope.pmOnRhythmEvent({ ...beat, bar: true, beatIndex: 42, barPhase: 0 });

    assert.deepEqual(worker.posted.map((m) => m.type), ['rhythm-event', 'rhythm-event']);
    assert.deepEqual({ ...worker.posted[0].event }, beat);
    assert.equal(worker.posted[1].event.bar, true);
    assert.equal(worker.posted[1].event.beatIndex, 42);
});

// ---- Which engine ---------------------------------------------------------------
//
// The worker has one engine today. 'ready' names it, the host stamps that handle
// on every control message, and the worker selects it before acting — so a
// second engine in the worker would not depend on whichever was active last.

test('ready names the worker\'s engine, and a message for it costs no activation', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.equal(worker.posted.find((m) => m.type === 'ready').host, 1);

    await worker.send({ type: 'ccall', name: 'next_preset', returnType: null, argTypes: [], args: [], host: 1 });
    assert.deepEqual(module.ccalls.map((call) => call.name), ['next_preset']);
});

test('a control message for another engine selects it before acting', async () => {
    const module = fakeRingModule();
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());

    await worker.send({ type: 'ccall', name: 'next_preset', returnType: null, argTypes: [], args: [], host: 2 });
    await worker.send({ type: 'ccall', name: 'set_preset_locked', returnType: null, argTypes: ['number'], args: [1] });
    assert.deepEqual(module.ccalls.map((call) => [call.name, [...call.args]]), [
        ['set_active_host', [2]], ['next_preset', []],
        // No host on the message: the worker's own engine, selected back.
        ['set_active_host', [1]], ['set_preset_locked', [1]],
    ]);
});

test('the worker\'s engine hooks take both bundle shapes and ignore another engine', async () => {
    const module = fakeRingModule();
    const sizes = [];
    module._set_window_size = (w, h) => sizes.push([w, h]);
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ width: 800, height: 600 }));
    sizes.length = 0;
    worker.posted.length = 0;

    worker.scope.pmOnGovernorRenderScaleChange(2, 0.5); // another engine's tier
    assert.deepEqual(sizes, []);
    worker.scope.pmOnGovernorRenderScaleChange(1, 0.5); // 040: (host, scale)
    assert.deepEqual(sizes.at(-1), [400, 300]);
    worker.scope.pmOnGovernorRenderScaleChange(0.75); // before 040: (scale)
    assert.deepEqual(sizes.at(-1), [600, 450]);

    worker.scope.pmSetPerfHudEnabled(2, true);
    worker.scope.pmOnPerfFrame({ host: 2, totalMs: 9 });
    worker.scope.pmOnRhythmEvent({ host: 2, beat: true });
    assert.deepEqual(worker.posted, [], 'nothing of another engine\'s is relayed');
    worker.scope.pmSetPerfHudEnabled(1, true);
    assert.deepEqual(worker.posted.map((m) => [m.type, m.enabled]), [['perf-hud', true]]);
});

// ---- WebGL context loss ------------------------------------------------------
//
// The webglcontextlost/-restored events fire on the transferred OffscreenCanvas,
// so the worker is the only place they can be heard. It does the
// preventDefault() + pm_handle_context_loss() half itself and relays the rest.

/** A canvas that records listeners and lets a test fire the DOM events. */
function fakeEventCanvas(width = 640, height = 360) {
    /** @type {Record<string, Array<(event: any) => void>>} */
    const listeners = {};
    return {
        width,
        height,
        addEventListener: (type, fn) => { (listeners[type] ||= []).push(fn); },
        /** @returns {{ defaultPrevented: boolean }} */
        fire(type) {
            const event = { defaultPrevented: false, preventDefault() { this.defaultPrevented = true; } };
            (listeners[type] || []).forEach((fn) => fn(event));
            return event;
        },
    };
}

/** @param {ReturnType<typeof fakeRingModule>} module */
function instrumentRecovery(module) {
    /** @type {string[]} */
    const calls = [];
    let initStatus = 0;
    module._pm_handle_context_loss = () => calls.push('pm_handle_context_loss');
    module._init = () => { calls.push('init'); return initStatus; };
    module._start_render = (w, h) => calls.push(`start_render ${w}x${h}`);
    return { calls, setInitStatus: (status) => { initStatus = status; } };
}

test('context loss: the worker prevents default, tears down the engine and tells the host', async () => {
    const module = fakeRingModule();
    const { calls } = instrumentRecovery(module);
    const worker = loadWorker({ createModule: async () => module });
    const canvas = fakeEventCanvas();
    await worker.send(initMessage({ canvas }));
    worker.posted.length = 0;
    calls.length = 0;

    const event = canvas.fire('webglcontextlost');

    assert.equal(event.defaultPrevented, true, 'without preventDefault the browser never restores the context');
    assert.deepEqual(calls, ['pm_handle_context_loss']);
    assert.deepEqual(worker.posted, [{ type: 'context-lost' }]);
});

// ---- WebGPU ---------------------------------------------------------------
//
// A webgpu bundle's engine takes its GPUDevice from the canvas, and a GPUDevice
// cannot be posted, so the worker asks for its own (html/worker/webgpu.ts;
// projectm-webgpu.test.mjs covers the holder itself).

/** navigator.gpu with devices a test can lose. */
function fakeWorkerGpu({ adapter = true } = {}) {
    const devices = [];
    return {
        devices,
        requestAdapter: async () => adapter ? {
            features: new Set(),
            limits: {},
            requestDevice: async () => {
                const device = { destroyed: false, addEventListener() {}, destroy() { device.destroyed = true; } };
                device.lost = new Promise((resolve) => { device.lose = () => resolve({ reason: 'unknown' }); });
                devices.push(device);
                return device;
            },
        } : null,
    };
}

const WEBGPU_DEVICE_KEY = Symbol.for('projectm.webgpuDevice');
const settle = () => new Promise((resolve) => setTimeout(resolve, 5));

test('webgpu: the device is on the canvas when the engine is created, and goes with the worker', async () => {
    const module = fakeRingModule();
    const gpu = fakeWorkerGpu();
    const canvas = fakeEventCanvas();
    const { ccall } = module;
    let deviceAtCreate;
    module.ccall = (name, ...rest) => {
        if (name === 'create_host_with_config') deviceAtCreate = canvas[WEBGPU_DEVICE_KEY];
        return ccall.call(module, name, ...rest);
    };
    const worker = loadWorker({ createModule: async () => module, gpu });
    await worker.send(initMessage({ canvas, backend: 'webgpu' }));
    await settle();
    assert.ok(worker.posted.some((m) => m.type === 'ready'));
    assert.equal(gpu.devices.length, 1);
    assert.equal(deviceAtCreate, gpu.devices[0]);

    await worker.send({ type: 'shutdown' });
    assert.equal(gpu.devices[0].destroyed, true);
    assert.equal(worker.posted.at(-1).type, 'shutdown-complete');
});

test('webgpu: a worker without a device says unsupported, so the host can draw on the main thread', async () => {
    for (const gpu of [undefined, fakeWorkerGpu({ adapter: false })]) {
        const worker = loadWorker({ createModule: async () => fakeRingModule(), gpu });
        await worker.send(initMessage({ canvas: fakeEventCanvas(), backend: 'webgpu' }));
        await settle();
        assert.deepEqual(worker.posted.map((m) => m.type), ['unsupported']);
        assert.match(worker.posted[0].reason, /WebGPU/);
    }
});

test('webgpu: a shutdown while the device is requested answers shutdown-complete and nothing after it', async () => {
    const gpu = fakeWorkerGpu();
    const { requestAdapter } = gpu;
    let grant;
    gpu.requestAdapter = () => new Promise((resolve) => { grant = () => resolve(requestAdapter()); });
    const worker = loadWorker({ createModule: async () => fakeRingModule(), gpu });
    await worker.send(initMessage({ canvas: fakeEventCanvas(), backend: 'webgpu' }));
    await worker.send({ type: 'shutdown' });
    grant();
    await settle();
    assert.deepEqual(worker.posted.map((m) => m.type), ['shutdown-complete']);
    assert.ok(gpu.devices.every((device) => device.destroyed));
});

test('webgpu: a lost device is relayed like a lost WebGL context', async () => {
    const module = fakeRingModule();
    const { calls } = instrumentRecovery(module);
    const gpu = fakeWorkerGpu();
    const canvas = fakeEventCanvas();
    const worker = loadWorker({ createModule: async () => module, gpu });
    await worker.send(initMessage({ canvas, backend: 'webgpu' }));
    await settle();
    worker.posted.length = 0;
    calls.length = 0;

    gpu.devices[0].lose();
    await settle();
    assert.deepEqual(calls, ['pm_handle_context_loss'], 'the host drives the re-init');
    assert.deepEqual(worker.posted, [{ type: 'context-lost' }, { type: 'context-restored' }]);
    assert.equal(canvas[WEBGPU_DEVICE_KEY], gpu.devices[1]);
});

test('context restore: the worker only notifies — the host drives the re-init', async () => {
    const module = fakeRingModule();
    const { calls } = instrumentRecovery(module);
    const worker = loadWorker({ createModule: async () => module });
    const canvas = fakeEventCanvas();
    await worker.send(initMessage({ canvas }));
    worker.posted.length = 0;
    calls.length = 0;

    canvas.fire('webglcontextrestored');

    assert.deepEqual(worker.posted, [{ type: 'context-restored' }]);
    assert.deepEqual(calls, [], 'recovery is requested by the host, not started by the worker');
});

test('recover-context re-inits, restarts rendering at the surface size and republishes the ring', async () => {
    const module = fakeRingModule();
    const { calls } = instrumentRecovery(module);
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ canvas: fakeEventCanvas(800, 450) }));
    worker.posted.length = 0;
    calls.length = 0;

    await worker.send({ type: 'recover-context' });

    assert.deepEqual(calls, ['init', 'start_render 800x450']);
    assert.deepEqual(worker.posted.map((m) => m.type), ['pcm-ring', 'context-recovered']);
    assert.equal(worker.posted[1].status, 0);
});

test('recover-context while the context is still lost reports code 5 and builds nothing', async () => {
    const module = fakeRingModule();
    const { calls, setInitStatus } = instrumentRecovery(module);
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ canvas: fakeEventCanvas() }));
    worker.posted.length = 0;
    calls.length = 0;
    setInitStatus(5);

    await worker.send({ type: 'recover-context' });

    assert.deepEqual(calls, ['init'], 'no start_render on a context that is still lost');
    assert.deepEqual(worker.posted, [{ type: 'context-recovered', status: 5 }]);
});

test('recover-context before the module booted answers -1 instead of throwing', async () => {
    const worker = loadWorker({ createModule: async () => fakeRingModule() });
    await worker.send({ type: 'recover-context' });
    assert.deepEqual(worker.posted, [{ type: 'context-recovered', status: -1 }]);
});

test('an init() that throws during recovery is reported and answered -1', async () => {
    const module = fakeRingModule();
    instrumentRecovery(module);
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ canvas: fakeEventCanvas() }));
    worker.posted.length = 0;
    module._init = () => { throw new Error('boom'); };

    await worker.send({ type: 'recover-context' });

    assert.equal(worker.posted[0].type, 'error');
    assert.match(worker.posted[0].message, /context recovery failed: Error: boom/);
    assert.deepEqual(worker.posted[1], { type: 'context-recovered', status: -1 });
});

// ---- Context snapshot --------------------------------------------------------------
//
// get_context_snapshot() describes the worker's context. It rides the 'ready' and
// 'context-recovered' messages instead of a ccall: a ccall whose export is missing
// is never answered (the worker posts an 'error'), and start() must not wait on that.

test('ready carries the context snapshot the module reports', async () => {
    const module = fakeRingModule();
    module._get_context_snapshot = () => 0x10f; // valid + both float bits + lose_context, RGBA32F
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.equal(worker.posted.find((m) => m.type === 'ready').contextSnapshot, 0x10f);
});

test('ready carries get_context_limit() for each CONTEXT_LIMITS entry, in its order', async () => {
    const module = fakeRingModule();
    module._get_context_snapshot = () => 0x810f;
    module._get_context_limit = (which) => [16384, 8192, 4][which] ?? 0;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    const ready = worker.posted.find((m) => m.type === 'ready');
    assert.deepEqual([...ready.contextLimits], [16384, 8192, 4]);
    // The worker cannot import CONTEXT_LIMITS (a classic worker); its own order must be it.
    assert.deepEqual(Object.values(CONTEXT_LIMITS), [0, 1, 2]);
});

test('ready carries the version-2 snapshot word when the bundle exports get_context_snapshot_ext()', async () => {
    const module = fakeRingModule();
    module._get_context_snapshot = () => 0x4000810f; // ... + the extended bit
    module._get_context_snapshot_ext = () => (2 << 28) | 0x220;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    const ready = worker.posted.find((m) => m.type === 'ready');
    assert.equal(ready.contextSnapshotExt, (2 << 28) | 0x220);
});

test('ready leaves the version-2 word out for a bundle without get_context_snapshot_ext()', async () => {
    const module = fakeRingModule();
    module._get_context_snapshot = () => 0x10f;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.equal('contextSnapshotExt' in worker.posted.find((m) => m.type === 'ready'), false);
});

test('ready leaves the limits out for a bundle without get_context_limit()', async () => {
    const module = fakeRingModule();
    module._get_context_snapshot = () => 0x10f;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage());
    assert.equal('contextLimits' in worker.posted.find((m) => m.type === 'ready'), false);
});

test('ready leaves the snapshot out for a bundle that does not export it', async () => {
    const worker = loadWorker({ createModule: async () => fakeRingModule() });
    await worker.send(initMessage());
    const ready = worker.posted.find((m) => m.type === 'ready');
    assert.ok(ready);
    assert.equal('contextSnapshot' in ready, false);
});

test('a successful recovery reports the snapshot of the rebuilt context, a failed one does not', async () => {
    const module = fakeRingModule();
    const { setInitStatus } = instrumentRecovery(module);
    let snapshot = 0x10f;
    module._get_context_snapshot = () => snapshot;
    const worker = loadWorker({ createModule: async () => module });
    await worker.send(initMessage({ canvas: fakeEventCanvas() }));

    snapshot = 0x209; // the restored context came back with RGBA8
    worker.posted.length = 0;
    await worker.send({ type: 'recover-context' });
    assert.equal(worker.posted.find((m) => m.type === 'context-recovered').contextSnapshot, 0x209);

    setInitStatus(5);
    worker.posted.length = 0;
    await worker.send({ type: 'recover-context' });
    assert.deepEqual(worker.posted, [{ type: 'context-recovered', status: 5 }]);
});
