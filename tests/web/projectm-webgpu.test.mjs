// ?gpu= and the GPUDevice behind the webgpu bundle (ADR 0002, phase F).
// Run with: node --test tests/web/projectm-webgpu.test.mjs
//
// The device is held by two implementations that cannot share code: the page's
// (html/projectm-webgpu.ts, a module) and the render worker's (html/worker/webgpu.ts,
// a classic script). The first half runs the same cases against both; the rest is
// which bundle a context boots, and what it falls back to.

import assert from 'node:assert/strict';
import test from 'node:test';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

import { WEBGPU_DEVICE_KEY, WEBGPU_LOST_EVENT, WEBGPU_RESTORED_EVENT, holdWebGpuDevice } from '../../html/projectm-webgpu.js';
import { parseGpu } from '../../html/context/gpu.js';
import { ProjectMContext } from '../../html/projectm-context.js';
import { buildWebGpuBundlePaths, parseWasmBuildsManifest, setWasmBuildsManifest, wasmBundleNameOf } from '../../html/projectm-wasm-version.js';
import { renderWorkerUnsupportedReason } from '../../html/projectm-render-worker-support.js';
import { hideInitError } from '../../html/projectm-init-errors.js';
import { installLifecycleEnv, isCreateHostCall, makeFakeModule } from './helpers/lifecycle-env.mjs';

const WORKER_PART = fileURLToPath(new URL('../../html/worker/webgpu.js', import.meta.url));

const tick = () => new Promise((resolve) => setTimeout(resolve, 0));

async function until(condition, what) {
    for (let i = 0; i < 400; i += 1) {
        if (condition()) return;
        await tick();
    }
    assert.fail(`timed out waiting for ${what}`);
}

/** A GPUDevice as far as the holder sees it; `lose()` is the driver going away. */
class FakeDevice extends EventTarget {
    constructor(descriptor) {
        super();
        this.descriptor = descriptor;
        this.destroyed = false;
        this.lost = new Promise((resolve) => { this.lose = (reason = 'unknown') => resolve({ reason, message: 'test' }); });
    }
    destroy() {
        this.destroyed = true;
        this.lose('destroyed');
    }
}

/**
 * navigator.gpu. `adapters` is what successive requestAdapter() calls find: true, false
 * (null, no adapter) or an Error to reject with; the last one repeats.
 */
function fakeGpu({ adapters = [true], features = [], limits = {}, deviceError = null } = {}) {
    const gpu = {
        adapterOptions: [],
        /** @type {FakeDevice[]} */
        devices: [],
        requestAdapter: async (options) => {
            const found = adapters[Math.min(gpu.adapterOptions.length, adapters.length - 1)];
            gpu.adapterOptions.push(options);
            if (found instanceof Error) throw found;
            if (!found) return null;
            return {
                features: new Set(features),
                limits,
                requestDevice: async (descriptor) => {
                    if (deviceError) throw deviceError;
                    const device = new FakeDevice(descriptor);
                    gpu.devices.push(device);
                    return device;
                },
            };
        },
    };
    return gpu;
}

// ---- the holder, on the page and in the worker --------------------------------

/** Both implementations behind one face; `events` is what each reports outwards. */
const HOLDERS = {
    page: async (gpu, powerPreference = 0) => {
        const canvas = new EventTarget();
        const events = [];
        canvas.addEventListener(WEBGPU_LOST_EVENT, () => events.push('lost'));
        canvas.addEventListener(WEBGPU_RESTORED_EVENT, () => events.push('restored'));
        const waits = [];
        const hold = await holdWebGpuDevice(canvas, {
            gpu,
            powerPreference,
            wait: async (ms) => { waits.push(ms); await tick(); },
        });
        return { canvas, events, waits, release: () => hold.dispose() };
    },
    worker: async (gpu, powerPreference = 0) => {
        const canvas = {};
        const events = [];
        const waits = [];
        const self = { navigator: { gpu } };
        // EventTarget-free scope on purpose: a classic worker part may only use what it is given.
        vm.runInNewContext(readFileSync(WORKER_PART, 'utf8'), {
            self,
            setTimeout: (callback, ms) => { waits.push(ms); setTimeout(callback, 0); },
        }, { filename: WORKER_PART });
        const holder = self.createWorkerWebGpu({
            onLost: () => events.push('lost'),
            onRestored: () => events.push('restored'),
            onError: (message) => events.push(message),
        });
        await holder.holdDevice(canvas, powerPreference);
        return { canvas, events, waits, release: () => holder.release() };
    },
};

test.beforeEach(() => {
    for (const level of ['warn', 'error', 'info']) test.mock.method(console, level, () => {});
});
test.afterEach(() => test.mock.restoreAll());

for (const [name, hold] of Object.entries(HOLDERS)) {
    test(`${name}: the device is on the canvas before the engine is created, with what the engine can use`, async () => {
        const gpu = fakeGpu({
            // One the engine has no use for: it is not asked for.
            features: ['float32-filterable', 'texture-compression-bc', 'timestamp-query', 'float32-blendable'],
            limits: { maxTextureDimension2D: 16384 },
        });
        const { canvas, release } = await hold(gpu, 2);
        assert.equal(canvas[WEBGPU_DEVICE_KEY], gpu.devices[0]);
        assert.equal(gpu.adapterOptions[0].powerPreference, 'high-performance');
        assert.deepEqual([...gpu.devices[0].descriptor.requiredFeatures], ['float32-filterable', 'float32-blendable', 'timestamp-query']);
        assert.equal(gpu.devices[0].descriptor.requiredLimits.maxTextureDimension2D, 16384);
        release();
    });

    test(`${name}: a machine without the optional features gets a plain device`, async () => {
        const gpu = fakeGpu();
        const { release } = await hold(gpu);
        assert.equal(gpu.adapterOptions[0].powerPreference, undefined);
        assert.deepEqual([...gpu.devices[0].descriptor.requiredFeatures], []);
        assert.equal(gpu.devices[0].descriptor.requiredLimits, undefined);
        release();
    });

    test(`${name}: a lost device is taken off the canvas, reported, and replaced`, async () => {
        const gpu = fakeGpu({ adapters: [true, false, new Error('GPU process gone'), true] });
        const held = await hold(gpu);
        gpu.devices[0].lose();
        await until(() => held.events.includes('lost'), 'the loss to be reported');
        assert.equal(held.canvas[WEBGPU_DEVICE_KEY], null, 'the engine must not import the dead device');
        assert.ok(WEBGPU_DEVICE_KEY in held.canvas, 'the canvas stays marked as WebGPU\'s');

        await until(() => held.events.includes('restored'), 'a new device');
        assert.deepEqual(held.events, ['lost', 'restored'], 'failed attempts in between are not events');
        assert.equal(gpu.devices.length, 2);
        assert.equal(held.canvas[WEBGPU_DEVICE_KEY], gpu.devices[1]);
        assert.deepEqual(held.waits, [0, 250, 1000]);

        // And the replacement is watched like the first.
        gpu.devices[1].lose();
        await until(() => held.events.length === 4, 'the second loss and recovery');
        assert.equal(held.canvas[WEBGPU_DEVICE_KEY], gpu.devices[2]);
        held.release();
    });

    test(`${name}: releasing destroys the device, and that is not a loss`, async () => {
        const gpu = fakeGpu();
        const held = await hold(gpu);
        held.release();
        assert.equal(gpu.devices[0].destroyed, true);
        assert.equal(held.canvas[WEBGPU_DEVICE_KEY], null);
        await tick();
        await tick();
        assert.deepEqual(held.events, []);
        assert.equal(gpu.devices.length, 1);
    });

    test(`${name}: a device that arrives after the release is destroyed`, async () => {
        const gpu = fakeGpu();
        const held = await hold(gpu);
        gpu.devices[0].lose();
        await until(() => held.events.includes('lost'), 'the loss to be reported');
        held.release();
        await tick();
        await tick();
        await tick();
        assert.deepEqual(held.events, ['lost']);
        assert.ok(gpu.devices.slice(1).every((device) => device.destroyed), 'no device is left behind');
        assert.equal(held.canvas[WEBGPU_DEVICE_KEY], null);
    });

    test(`${name}: no WebGPU, no adapter and a refused device each reject with their reason`, async () => {
        await assert.rejects(hold(null), /no WebGPU/);
        await assert.rejects(hold(fakeGpu({ adapters: [false] })), /no WebGPU adapter/);
        await assert.rejects(hold(fakeGpu({ deviceError: new Error('too many devices') })), /too many devices/);
    });
}

test('worker: an error the device reports goes to the host', async () => {
    const gpu = fakeGpu();
    const held = await HOLDERS.worker(gpu);
    const event = new Event('uncapturederror');
    event.error = { message: 'bind group layout mismatch' };
    gpu.devices[0].dispatchEvent(event);
    assert.deepEqual(held.events, ['WebGPU device error: bind group layout mismatch']);
    held.release();
});

// ---- the bundle ----------------------------------------------------------------

/** builds.json with a WebGPU build of 040 only. */
function manifestWithWebGpu() {
    const build = (name) => ({ glue: `pm/projectm-v.${name}-thread.js`, wasm: `pm/projectm-v.${name}-thread.wasm`, sha256: {}, api: ['init'] });
    return parseWasmBuildsManifest({
        schema: 1,
        default: '040',
        latest: '040',
        builds: { '039': build('039'), '040': { ...build('040'), gpu: { webgpu: build('040webgpu') } } },
    });
}

test('builds.json: gpu.webgpu is the version\'s WebGPU build, and an unsafe one is dropped', () => {
    const manifest = manifestWithWebGpu();
    assert.equal(buildWebGpuBundlePaths('040', manifest)?.pmScript, './pm/projectm-v.040webgpu-thread.js');
    assert.equal(buildWebGpuBundlePaths('039', manifest), null, 'a version without one has none');
    assert.equal(buildWebGpuBundlePaths('040', null), null, 'and without a manifest nothing says there is one');

    const unsafe = parseWasmBuildsManifest({
        schema: 1,
        builds: {
            '040': {
                glue: 'pm/projectm-v.040-thread.js',
                wasm: 'pm/projectm-v.040-thread.wasm',
                gpu: { webgpu: { glue: 'https://evil.example/x.js', wasm: 'pm/x.wasm' } },
            },
        },
    });
    assert.ok(unsafe?.builds['040'], 'the WebGL 2 build is still usable');
    assert.equal(buildWebGpuBundlePaths('040', unsafe), null);
});

test('wasmBundleNameOf reads the bundle a glue URL names', () => {
    assert.equal(wasmBundleNameOf('https://x.test/pm/projectm-v.040webgpu-thread.js?v=1'), 'projectm-v.040webgpu-thread');
    assert.equal(wasmBundleNameOf('https://x.test/engine.js'), null);
});

test('parseGpu takes the three values, in any case, and nothing else', () => {
    assert.equal(parseGpu('WebGPU'), 'webgpu');
    assert.equal(parseGpu('auto'), 'auto');
    assert.equal(parseGpu('metal'), null);
    assert.equal(parseGpu(null), null);
});

// ---- booting a context -----------------------------------------------------------

const BASE = 'https://cdn.test/';
const WEBGL_GLUE = 'https://cdn.test/pm/projectm-v.040-thread.js';
const WEBGPU_GLUE = 'https://cdn.test/pm/projectm-v.040webgpu-thread.js';

/**
 * Runs `body` in a page whose navigator.gpu is `gpu`. `env.glue` lists the glue scripts
 * the page loaded; `env.context(options)` makes a context that is destroyed at the end.
 */
async function withPage({ gpu, search = '' }, body) {
    const env = installLifecycleEnv();
    const navigatorBefore = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    Object.defineProperty(globalThis, 'navigator', { configurable: true, writable: true, value: { gpu } });
    env.window.location.search = search;
    const contexts = [];
    env.fallbacks = [];
    env.module = makeFakeModule();
    env.window.createModule = async () => env.module;
    env.glue = () => env.document.body.children.filter((child) => child.tagName === 'SCRIPT').map((script) => script.src);
    env.context = (options = {}) => {
        const canvas = env.makeCanvas('view');
        const context = new ProjectMContext({
            canvas,
            container: canvas.parentElement,
            windowRef: env.window,
            documentRef: env.document,
            requireCrossOriginIsolation: false,
            renderTopology: 'main',
            wasmBaseUrl: BASE,
            wasmScriptUrl: WEBGL_GLUE,
            webgpuWasmScriptUrl: WEBGPU_GLUE,
            onGpuFallback: (reason) => env.fallbacks.push(reason),
            ...options,
        });
        contexts.push(context);
        return context;
    };
    try {
        await body(env);
    } finally {
        for (const context of contexts) context.destroy();
        hideInitError();
        setWasmBuildsManifest(null);
        env.restore();
        if (navigatorBefore) Object.defineProperty(globalThis, 'navigator', navigatorBefore);
        else delete globalThis.navigator;
    }
}

test('gpu: webgpu boots the WebGPU bundle with the device already on the canvas', async () => {
    const gpu = fakeGpu();
    await withPage({ gpu }, async (env) => {
        let deviceAtCreate;
        const context = env.context({ gpu: 'webgpu' });
        env.module = makeFakeModule({
            onCall: (name) => {
                if (isCreateHostCall(name)) deviceAtCreate = context.canvas[WEBGPU_DEVICE_KEY];
                return undefined;
            },
        });
        await context.start();
        assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGPU_GLUE]);
        assert.equal(deviceAtCreate, gpu.devices[0]);
        assert.deepEqual(env.fallbacks, []);

        context.destroy();
        assert.equal(gpu.devices[0].destroyed, true, 'the device goes with the context');
        assert.equal(env.module.destructed, true);
    });
});

test('the default, and gpu: webgl, never ask for an adapter', async () => {
    for (const options of [{}, { gpu: 'webgl' }]) {
        const gpu = fakeGpu();
        await withPage({ gpu }, async (env) => {
            await env.context(options).start();
            assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGL_GLUE]);
            assert.equal(gpu.adapterOptions.length, 0);
        });
    }
});

test('?gpu= picks the bundle when the page passes no option, and the option wins', async () => {
    await withPage({ gpu: fakeGpu(), search: '?gpu=auto' }, async (env) => {
        await env.context().start();
        assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGPU_GLUE]);
    });
    await withPage({ gpu: fakeGpu(), search: '?gpu=webgpu' }, async (env) => {
        await env.context({ gpu: 'webgl' }).start();
        assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGL_GLUE]);
    });
});

test('gpu: auto without WebGPU, or without an adapter, draws with WebGL 2 and logs no warning', async () => {
    for (const gpu of [undefined, fakeGpu({ adapters: [false] }), fakeGpu({ adapters: [new Error('blocked')] })]) {
        await withPage({ gpu }, async (env) => {
            const warn = test.mock.method(console, 'warn', () => {});
            const error = test.mock.method(console, 'error', () => {});
            const context = env.context({ gpu: 'auto' });
            const canvas = context.canvas;
            await context.start();
            assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGL_GLUE], 'the WebGPU bundle is not even fetched');
            assert.equal(env.fallbacks.length, 1);
            assert.equal(context.canvas, canvas, 'the canvas is untouched, so it is still a WebGL one');
            assert.equal(WEBGPU_DEVICE_KEY in canvas, false);
            assert.equal(warn.mock.callCount() + error.mock.callCount(), 0);
        });
    }
});

test('an adapter that refuses a device falls back to WebGL 2 on a fresh canvas', async () => {
    await withPage({ gpu: fakeGpu({ deviceError: new Error('out of memory') }) }, async (env) => {
        const context = env.context({ gpu: 'webgpu' });
        const original = context.canvas;
        await context.start();
        assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGL_GLUE]);
        assert.match(env.fallbacks[0], /out of memory/);
        assert.notEqual(context.canvas, original, 'the first canvas already gave out a WebGPU context');
        assert.equal(context.canvas.id, original.id);
    });
});

test('a version without a WebGPU build, and a lone wasmScriptUrl, draw with WebGL 2', async () => {
    await withPage({ gpu: fakeGpu() }, async (env) => {
        await env.context({ gpu: 'webgpu', webgpuWasmScriptUrl: undefined }).start();
        assert.match(env.fallbacks[0], /webgpuWasmScriptUrl is not set/);
        assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGL_GLUE]);
    });
});

test('manual present is a WebGL 2 link flavor, so it keeps WebGL 2', async () => {
    await withPage({ gpu: fakeGpu() }, async (env) => {
        await env.context({ gpu: 'webgpu', presentMode: 'manual' }).start().catch(() => {});
        assert.match(env.fallbacks[0], /manual present/);
    });
});

test('a lost device is recovered from: the engine is initialised again, on the next device', async () => {
    const gpu = fakeGpu();
    await withPage({ gpu }, async (env) => {
        const context = env.context({ gpu: 'webgpu' });
        await context.start();
        env.module.calls.length = 0;
        gpu.devices[0].lose();
        await until(() => env.module.calls.some((call) => call.name === '_init'), 'the engine to be initialised again');
        assert.equal(gpu.devices.length, 2);
        assert.equal(context.canvas[WEBGPU_DEVICE_KEY], gpu.devices[1]);
        assert.equal(env.document.getElementById('pm-context-lost').classList.contains('visible'), false, 'the overlay is gone again');
    });
});

test('the canvas of a WebGPU context can be reused for WebGL 2: the element is replaced', async () => {
    await withPage({ gpu: fakeGpu() }, async (env) => {
        const first = env.context({ gpu: 'webgpu' });
        await first.start();
        const { canvas } = first;
        first.destroy();
        const second = env.context({ gpu: 'webgl', canvas, container: canvas.parentElement });
        await second.start();
        assert.notEqual(second.canvas, canvas);
        assert.equal(second.canvas.id, canvas.id);
    });
});

// ---- the render worker ---------------------------------------------------------------

test('the render worker is told which backend its bundle draws with', async () => {
    await withPage({ gpu: fakeGpu() }, async (env) => {
        const started = env.context({ gpu: 'webgpu', renderTopology: 'worker' }).start();
        await until(() => env.workers.length === 1 && env.workers[0].messages.length > 0, 'the render worker to be spawned');
        const init = env.workers[0].messages.find((message) => message.type === 'init');
        assert.equal(init.backend, 'webgpu');
        assert.equal(init.scriptSrc, WEBGPU_GLUE);
        env.workers[0].emit({ type: 'ready', host: 1 });
        await started;
    });
});

test('a worker without a WebGPU device falls back to WebGPU on the main thread', async () => {
    const gpu = fakeGpu();
    await withPage({ gpu }, async (env) => {
        const context = env.context({ gpu: 'webgpu', renderTopology: 'auto' });
        const started = context.start();
        await until(() => env.workers.length === 1, 'the render worker to be spawned');
        env.workers[0].emit({ type: 'unsupported', reason: 'no WebGPU device in the render worker' });
        await started;
        assert.equal(context.transport.topology, 'main');
        assert.deepEqual(env.glue().filter((src) => src.includes('/pm/')), [WEBGPU_GLUE]);
        assert.equal(context.canvas[WEBGPU_DEVICE_KEY], gpu.devices[0]);
        assert.deepEqual(env.fallbacks, []);
    });
});

test('the pre-transfer probe asks for the context type the bundle needs', () => {
    const { Worker: savedWorker, OffscreenCanvas: savedOffscreen } = globalThis;
    const asked = [];
    globalThis.Worker = class {};
    globalThis.OffscreenCanvas = class {
        getContext(type) {
            asked.push(type);
            return type === 'webgl2' ? {} : null;
        }
    };
    const canvas = { transferControlToOffscreen() {} };
    try {
        assert.equal(renderWorkerUnsupportedReason(canvas), null);
        assert.match(renderWorkerUnsupportedReason(canvas, 'webgpu') ?? '', /WebGPU/);
        assert.deepEqual(asked, ['webgl2', 'webgpu']);
    } finally {
        globalThis.Worker = savedWorker;
        globalThis.OffscreenCanvas = savedOffscreen;
    }
});
