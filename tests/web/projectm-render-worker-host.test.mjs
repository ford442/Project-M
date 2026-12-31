// Unit tests for html/projectm-render-worker-host.js — the main-thread half
// of the OffscreenCanvas render-worker wire protocol
// (packages/types/src/render-worker.ts). The worker half
// (projectm-render-worker.js) is a *classic* (non-module) Worker script — it
// assigns to the bare `self` global and expects `importScripts()` to define a
// global `createModule`, both of which only behave like that under a real
// browser Worker/classic-script global scope. Importing it under Node's ESM
// loader changes `var` semantics enough (module-scoped instead of a
// self/globalThis property) that the init() handshake can't be driven the
// same way a browser would; see AGENTS.md's Testing Instructions for the
// tracked follow-up. This file covers everything reachable from the host
// side without that: the support/enabled guards, setupRenderWorker()'s message
// dispatch and ccall bridging, and the PCM handoff. The ring writer itself is
// no longer defined here — the ring belongs to the WASM module now, and the
// worker posts its descriptor to the host — so it is covered by
// tests/web/projectm-pcm-ring.test.mjs.

import assert from 'node:assert/strict';
import test from 'node:test';
import { resolveWasmContextConfig } from '../../html/projectm-context-config.js';

import {
    isCanvasTransferred,
    isRenderWorkerEnabled,
    isRenderWorkerSupported,
    offscreenCanvasSupportsWebGL2,
    replaceTransferredCanvas,
    renderWorkerUnsupportedReason,
    resolveRenderPathOverrides,
    setupRenderWorker,
} from '../../html/projectm-render-worker-host.js';
import { createWorkerTransport, selectRenderTopology } from '../../html/projectm-render-transport.js';

class FakeWorker {
    constructor(url) {
        this.url = url;
        this.posted = [];
        this.onmessage = null;
        this.onerror = null;
    }
    postMessage(msg, transfer) {
        this.posted.push({ msg, transfer });
    }
    terminate() {
        this.terminated = true;
    }
    /** Test helper: simulate a message arriving from the worker. */
    emit(data) {
        if (this.onmessage) this.onmessage({ data });
    }
}

/**
 * An OffscreenCanvas that can give out a WebGL2 context, as Chromium, Firefox
 * 105+ and Safari 17+ do. The context is a stub that records the probe's
 * release of it.
 */
class WebGL2OffscreenCanvas {
    static released = 0;

    getContext(kind) {
        if (kind !== 'webgl2') return null;
        return {
            getExtension: (name) => (name === 'WEBGL_lose_context'
                ? { loseContext: () => { WebGL2OffscreenCanvas.released += 1; } }
                : null),
        };
    }
}

function installMockWorkerEnv() {
    globalThis.Worker = FakeWorker;
    globalThis.OffscreenCanvas = WebGL2OffscreenCanvas;
}

function clearMockWorkerEnv() {
    delete globalThis.Worker;
    delete globalThis.OffscreenCanvas;
}

function makeCanvas({ offscreen = {}, throwOnTransfer = false } = {}) {
    return {
        transferControlToOffscreen() {
            if (throwOnTransfer) throw new Error('transfer failed');
            return offscreen;
        },
    };
}

test('the render worker is on unless the page opts out', () => {
    assert.equal(isRenderWorkerEnabled({ search: '', storage: null }), true);
    assert.equal(isRenderWorkerEnabled({ search: '?other=1', storage: null }), true);
});

test('isRenderWorkerEnabled reads the renderWorker query param first', () => {
    assert.equal(isRenderWorkerEnabled({ search: '?renderWorker=1', storage: null }), true);
    assert.equal(isRenderWorkerEnabled({ search: '?renderWorker=0', storage: null }), false);
    // Neither an opt-in nor an opt-out: a garbled value must not be able to
    // pin the page to the slower topology.
    assert.equal(isRenderWorkerEnabled({ search: '?renderWorker=nope', storage: null }), true);
});

test('isRenderWorkerEnabled falls back to storage when no query param is present', () => {
    const stored = (value) => ({ getItem: (k) => (k === 'renderWorker' ? value : null) });
    assert.equal(isRenderWorkerEnabled({ search: '', storage: stored('1') }), true);
    assert.equal(isRenderWorkerEnabled({ search: '', storage: stored('0') }), false);
    assert.equal(isRenderWorkerEnabled({ search: '', storage: stored(null) }), true);
});

test('the query param wins over a stored preference in both directions', () => {
    const stored = (value) => ({ getItem: () => value });
    assert.equal(isRenderWorkerEnabled({ search: '?renderWorker=0', storage: stored('1') }), false);
    assert.equal(isRenderWorkerEnabled({ search: '?renderWorker=1', storage: stored('0') }), true);
});

test('isRenderWorkerSupported requires transferControlToOffscreen, Worker, and OffscreenCanvas', () => {
    clearMockWorkerEnv();
    assert.equal(isRenderWorkerSupported(makeCanvas()), false, 'no Worker/OffscreenCanvas globals yet');

    installMockWorkerEnv();
    assert.equal(isRenderWorkerSupported(makeCanvas()), true);
    assert.equal(isRenderWorkerSupported(null), false);
    assert.equal(isRenderWorkerSupported({}), false, 'canvas without transferControlToOffscreen');
    clearMockWorkerEnv();
});

// The browser matrix (docs/PERFORMANCE.md "Render-worker browser matrix"):
// Safari 16.4-16.x has OffscreenCanvas and transferControlToOffscreen() but only
// a 2D context. Transferring there leaves the fallback without a canvas, so the
// probe has to refuse *before* the transfer.
test('a browser whose OffscreenCanvas has no WebGL2 (Safari < 17) keeps the canvas on the main thread', () => {
    globalThis.Worker = FakeWorker;
    globalThis.OffscreenCanvas = class { getContext(kind) { return kind === '2d' ? {} : null; } };
    try {
        let transferred = false;
        const canvas = { transferControlToOffscreen() { transferred = true; return {}; } };
        assert.equal(offscreenCanvasSupportsWebGL2(), false);
        assert.equal(isRenderWorkerSupported(canvas), false);
        assert.match(renderWorkerUnsupportedReason(canvas), /no WebGL2 context \(Safari < 17\)/);

        let reason = null;
        const handle = setupRenderWorker({ canvas, onUnsupported: (r) => { reason = r; } });
        assert.equal(handle, null);
        assert.match(reason, /no WebGL2 context/);
        assert.equal(transferred, false, 'the canvas must still belong to the page');
    } finally {
        clearMockWorkerEnv();
    }
});

test('the WebGL2 probe releases its context, is cached per constructor, and survives a throwing getContext', () => {
    installMockWorkerEnv();
    // A constructor no earlier test has probed: the answer is cached per constructor.
    globalThis.OffscreenCanvas = class extends WebGL2OffscreenCanvas {};
    try {
        const releasedBefore = WebGL2OffscreenCanvas.released;
        assert.equal(offscreenCanvasSupportsWebGL2(), true);
        assert.equal(offscreenCanvasSupportsWebGL2(), true);
        assert.equal(WebGL2OffscreenCanvas.released - releasedBefore, 1, 'probed once, context released');
    } finally {
        clearMockWorkerEnv();
    }

    globalThis.OffscreenCanvas = class { getContext() { throw new Error('SecurityError'); } };
    try {
        assert.equal(offscreenCanvasSupportsWebGL2(), false);
    } finally {
        clearMockWorkerEnv();
    }
    assert.equal(offscreenCanvasSupportsWebGL2(), false, 'no OffscreenCanvas at all');
});

test('the unsupported reason names the missing capability', () => {
    clearMockWorkerEnv();
    assert.match(renderWorkerUnsupportedReason({}), /transferControlToOffscreen/);
    assert.match(renderWorkerUnsupportedReason(makeCanvas()), /^Worker unavailable/);
    globalThis.Worker = FakeWorker;
    try {
        assert.match(renderWorkerUnsupportedReason(makeCanvas()), /^OffscreenCanvas unavailable/);
    } finally {
        clearMockWorkerEnv();
    }
});

test('setupRenderWorker returns null and calls onUnsupported when the platform lacks support', () => {
    clearMockWorkerEnv();
    let reason = null;
    const handle = setupRenderWorker({
        canvas: makeCanvas(),
        onUnsupported: (r) => { reason = r; },
    });
    assert.equal(handle, null);
    assert.match(reason, /unavailable/);
});

test('setupRenderWorker returns null when transferControlToOffscreen throws', () => {
    installMockWorkerEnv();
    let reason = null;
    const handle = setupRenderWorker({
        canvas: makeCanvas({ throwOnTransfer: true }),
        onUnsupported: (r) => { reason = r; },
    });
    assert.equal(handle, null);
    assert.match(reason, /transferControlToOffscreen failed/);
    clearMockWorkerEnv();
});

test('setupRenderWorker posts an init message transferring the offscreen canvas', () => {
    installMockWorkerEnv();
    const prevCOI = globalThis.crossOriginIsolated;
    globalThis.crossOriginIsolated = false; // no SAB ring for this test

    const offscreen = { marker: 'offscreen' };
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen }),
        scriptSrc: 'projectm.js',
        width: 640,
        height: 480,
        targetFps: 30,
        governor: true,
        meshQuality: 'low',
    });

    assert.ok(handle);
    const worker = handle.worker;
    assert.equal(worker.posted.length, 1);
    const { msg, transfer } = worker.posted[0];
    assert.equal(msg.type, 'init');
    assert.equal(msg.canvas, offscreen);
    assert.equal(msg.scriptSrc, 'projectm.js');
    assert.equal(msg.width, 640);
    assert.equal(msg.height, 480);
    assert.equal(msg.targetFps, 30);
    assert.equal(msg.governor, true);
    assert.equal(msg.meshQuality, 'low');
    assert.equal(msg.pcm, undefined, 'the host no longer allocates a ring; the worker owns it');
    // No options of its own: the worker still gets the defaults to create its
    // engine with (an opaque canvas with premultipliedAlpha, high-performance, RGBA16F).
    assert.deepEqual(msg.contextConfig, { flags: 32, powerPreference: 2, fboPrecision: 0 });
    assert.equal(msg.renderPathOverrides, undefined);
    assert.deepEqual(transfer, [offscreen]);

    globalThis.crossOriginIsolated = prevCOI;
    clearMockWorkerEnv();
});

test('setupRenderWorker forwards the context config and render-path switches in the init message', () => {
    installMockWorkerEnv();
    const contextConfig = resolveWasmContextConfig({ preserveDrawingBuffer: true, fboPrecision: 'byte' });
    const renderPathOverrides = resolveRenderPathOverrides('?blurPath=copy');
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen: {} }),
        scriptSrc: 'projectm.js',
        width: 1,
        height: 1,
        contextConfig,
        renderPathOverrides,
    });
    const { msg } = handle.worker.posted[0];
    assert.deepEqual(msg.contextConfig, contextConfig);
    assert.deepEqual(msg.renderPathOverrides, { blurCopyPath: true, copyShaderPath: false, perPixelForceCpu: false });
    clearMockWorkerEnv();
});

test('resolveRenderPathOverrides reads the three ablation switches, case-insensitively', () => {
    assert.deepEqual(resolveRenderPathOverrides(''), {
        blurCopyPath: false, copyShaderPath: false, perPixelForceCpu: false,
    });
    assert.deepEqual(resolveRenderPathOverrides('?blurPath=COPY&copyPath=shader&perPixelEval=Cpu'), {
        blurCopyPath: true, copyShaderPath: true, perPixelForceCpu: true,
    });
    // Other values are not switches.
    assert.deepEqual(resolveRenderPathOverrides('?blurPath=direct&perPixelEval=gpu'), {
        blurCopyPath: false, copyShaderPath: false, perPixelForceCpu: false,
    });
});

test('setupRenderWorker dispatches ready/unsupported/error/stats messages from the worker', () => {
    installMockWorkerEnv();
    const events = { ready: 0, unsupported: null, error: null, stats: null };
    const handle = setupRenderWorker({
        canvas: makeCanvas(),
        onReady: () => { events.ready += 1; },
        onUnsupported: (r) => { events.unsupported = r; },
        onError: (m) => { events.error = m; },
        onStats: (s) => { events.stats = s; },
    });

    handle.worker.emit({ type: 'ready' });
    handle.worker.emit({ type: 'unsupported', reason: 'no webgl2' });
    handle.worker.emit({ type: 'error', message: 'boom' });
    handle.worker.emit({ type: 'stats', fps: 59.9, fboFormat: 1, qualityTier: 2 });

    assert.equal(events.ready, 1);
    assert.equal(events.unsupported, 'no webgl2');
    assert.equal(events.error, 'boom');
    assert.deepEqual(events.stats, { type: 'stats', fps: 59.9, fboFormat: 1, qualityTier: 2 });

    // worker.onerror (a real error event, not a protocol message) also
    // surfaces through onError.
    events.error = null;
    handle.worker.onerror({ message: 'worker crashed' });
    assert.equal(events.error, 'worker crashed');

    clearMockWorkerEnv();
});

test('preset switches reach the subscriber, and a seed travels with the load it is for', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    try {
        const names = [];
        const unsubscribe = handle.onPresetSwitched((name) => names.push(name));
        handle.worker.emit({ type: 'preset-switched', vfsPath: '/presets/a.milk' });
        unsubscribe();
        handle.worker.emit({ type: 'preset-switched', vfsPath: '/presets/b.milk' });
        assert.deepEqual(names, ['/presets/a.milk']);

        const sent = [];
        handle.worker.postMessage = (message) => sent.push(message);
        handle.postPreset('/presets/a.milk', new Uint8Array(1), 'load', 5);
        handle.postPreset('/presets/b.milk', new Uint8Array(1), 'add');
        assert.equal(sent[0].seed, 5);
        assert.equal('seed' in sent[1], false);
    } finally {
        clearMockWorkerEnv();
    }
});

test('rhythm events reach every subscriber until it unsubscribes', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    try {
        const first = [];
        const second = [];
        const unsubscribeFirst = handle.onRhythmEvent((event) => first.push(event.beatIndex));
        handle.onRhythmEvent((event) => second.push(event.beatIndex));

        handle.worker.emit({ type: 'rhythm-event', event: { beat: true, beatIndex: 1 } });
        unsubscribeFirst();
        handle.worker.emit({ type: 'rhythm-event', event: { beat: true, beatIndex: 2 } });

        assert.deepEqual(first, [1]);
        assert.deepEqual(second, [1, 2]);
    } finally {
        clearMockWorkerEnv();
    }
});

test('perf frames and the HUD toggle reach every subscriber, one frame at a time', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    try {
        const frames = [];
        const toggles = [];
        const unsubscribeFrames = handle.onPerfFrame((stats) => frames.push(stats.totalMs));
        handle.onPerfHudEnabled((enabled) => toggles.push(enabled));
        // A subscriber that throws must not starve the others or break the handler.
        const originalError = console.error;
        console.error = () => {};
        const unsubscribeThrower = handle.onPerfFrame(() => { throw new Error('hud bug'); });
        try {
            handle.worker.emit({ type: 'perf-hud', enabled: true });
            handle.worker.emit({ type: 'perf-frames', frames: [{ totalMs: 1 }, { totalMs: 2 }] });
        } finally {
            console.error = originalError;
            unsubscribeThrower();
        }
        assert.deepEqual(toggles, [true]);
        assert.deepEqual(frames, [1, 2], 'a batch is replayed in order');

        unsubscribeFrames();
        handle.worker.emit({ type: 'perf-frames', frames: [{ totalMs: 3 }] });
        assert.deepEqual(frames, [1, 2]);
    } finally {
        clearMockWorkerEnv();
    }
});

test('the last stats message is kept for late subscribers', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    try {
        assert.equal(handle.getLastStats(), null);
        const seen = [];
        const unsubscribe = handle.onStats((stats) => seen.push(stats.fboFormat));
        handle.worker.emit({ type: 'stats', fps: 60, fboFormat: 2, qualityTier: 0 });
        assert.equal(handle.getLastStats().fboFormat, 2);
        assert.deepEqual(seen, [2]);
        unsubscribe();
        handle.worker.emit({ type: 'stats', fps: 60, fboFormat: 0, qualityTier: 0 });
        assert.deepEqual(seen, [2]);
        assert.equal(handle.getLastStats().fboFormat, 0);
    } finally {
        clearMockWorkerEnv();
    }
});

test('setupRenderWorker sends the line settings in the init message, and only when asked', () => {
    installMockWorkerEnv();
    const { worker } = setupRenderWorker({ canvas: makeCanvas(), lines: { mode: 1, scale: 2 } });
    assert.deepEqual(worker.posted[0].msg.lines, { mode: 1, scale: 2 });
    const plain = setupRenderWorker({ canvas: makeCanvas() });
    assert.equal('lines' in plain.worker.posted[0].msg, false);
    clearMockWorkerEnv();
});

test('setupRenderWorker sends the feedback precision in the init message, 0 included, and only when asked', () => {
    installMockWorkerEnv();
    for (const feedbackPrecision of [0, 8, 16]) {
        const { worker } = setupRenderWorker({ canvas: makeCanvas(), feedbackPrecision });
        assert.equal(worker.posted[0].msg.feedbackPrecision, feedbackPrecision);
    }
    const plain = setupRenderWorker({ canvas: makeCanvas() });
    assert.equal('feedbackPrecision' in plain.worker.posted[0].msg, false);
    clearMockWorkerEnv();
});

test('setupRenderWorker sends the flash limiter in the init message, and only when asked', () => {
    installMockWorkerEnv();
    const limited = setupRenderWorker({ canvas: makeCanvas(), flashLimit: { enabled: true, threshold: 0.05 } });
    assert.deepEqual(limited.worker.posted[0].msg.flashLimit, { enabled: true, threshold: 0.05 });
    const plain = setupRenderWorker({ canvas: makeCanvas() });
    assert.equal('flashLimit' in plain.worker.posted[0].msg, false);
    clearMockWorkerEnv();
});

test('postFlashLimit posts set-flash-limit, with the threshold only when one is given', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    handle.postFlashLimit(true, 0.1);
    handle.postFlashLimit(false);
    handle.postFlashLimit(true, Number.NaN);
    assert.deepEqual(handle.worker.posted.slice(1).map((p) => p.msg), [
        { type: 'set-flash-limit', enabled: true, threshold: 0.1, host: 0 },
        { type: 'set-flash-limit', enabled: false, host: 0 },
        { type: 'set-flash-limit', enabled: true, host: 0 },
    ]);
    clearMockWorkerEnv();
});

test('captureFrame resolves each request from its own frame-captured reply', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });

    const first = handle.captureFrame({ timeoutMs: 100 });
    const second = handle.captureFrame({ renderFrame: true });
    const [a, b] = handle.worker.posted.slice(1).map((p) => p.msg);
    assert.deepEqual([a.type, a.renderFrame, a.timeoutMs], ['capture-frame', false, 100]);
    assert.deepEqual([b.type, b.renderFrame, 'timeoutMs' in b], ['capture-frame', true, false]);
    assert.notEqual(a.requestId, b.requestId);

    // Answered out of order: each promise takes its own reply.
    handle.worker.emit({ type: 'frame-captured', requestId: b.requestId, width: 1, height: 1, pixels: Uint8Array.of(9, 9, 9, 255).buffer, frameIndex: 8 });
    handle.worker.emit({ type: 'frame-captured', requestId: a.requestId, width: 2, height: 1, pixels: new Uint8Array(8).fill(1).buffer, frameIndex: 7 });
    const [frameA, frameB] = await Promise.all([first, second]);
    assert.equal(frameA.width, 2);
    assert.equal(frameA.frameIndex, 7);
    assert.ok(frameA.data instanceof Uint8ClampedArray);
    assert.deepEqual([...frameA.data], new Array(8).fill(1));
    assert.deepEqual([...frameB.data], [9, 9, 9, 255]);

    // A stray reply for nothing pending is ignored.
    assert.doesNotThrow(() => handle.worker.emit({ type: 'frame-captured', requestId: 999, error: 'late' }));
    clearMockWorkerEnv();
});

test('captureFrame rejects with the worker\'s error', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    const pending = handle.captureFrame();
    const { requestId } = handle.worker.posted[1].msg;
    handle.worker.emit({ type: 'frame-captured', requestId, error: 'captureFrame(): no frame was rendered within 5000 ms' });
    await assert.rejects(pending, /no frame was rendered/);
    clearMockWorkerEnv();
});

test('setupRenderWorker.ccall resolves its promise from a matching ccall-result message', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });

    const pending = handle.ccall('get_fps', 'number', [], []);
    assert.equal(handle.worker.posted.length, 2, 'init + ccall messages posted');
    const ccallMsg = handle.worker.posted[1].msg;
    assert.equal(ccallMsg.type, 'ccall');
    assert.equal(ccallMsg.name, 'get_fps');
    assert.equal(typeof ccallMsg.requestId, 'number');

    handle.worker.emit({ type: 'ccall-result', requestId: ccallMsg.requestId, result: 59.9 });
    assert.equal(await pending, 59.9);

    clearMockWorkerEnv();
});

test('setupRenderWorker.ccall rejects its promise from a matching ccall-rejected message', async () => {
    installMockWorkerEnv();
    const errors = [];
    const handle = setupRenderWorker({ canvas: makeCanvas(), onError: (message) => errors.push(message) });

    const pending = handle.ccall('boom', 'number', [], []);
    const { requestId } = handle.worker.posted[1].msg;

    handle.worker.emit({ type: 'ccall-rejected', requestId, message: 'ccall boom failed: Error: bad arg' });
    await assert.rejects(pending, /ccall boom failed: Error: bad arg/);

    // The entry is gone: a late or duplicate reply for the id is a no-op, and a
    // rejection is the promise's business, not an unsolicited onError.
    assert.doesNotThrow(() => handle.worker.emit({ type: 'ccall-result', requestId, result: 1 }));
    assert.doesNotThrow(() => handle.worker.emit({ type: 'ccall-rejected', requestId, message: 'again' }));
    assert.deepEqual(errors, []);

    clearMockWorkerEnv();
});

test('createWorkerTransport().call() rejects with the worker\'s message when the ccall throws', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    const transport = createWorkerTransport(handle);

    const failing = transport.call('getQualityTier');
    handle.worker.emit({
        type: 'ccall-rejected',
        requestId: handle.worker.posted[1].msg.requestId,
        message: 'ccall get_quality_tier failed: Error: bad arg',
    });
    await assert.rejects(failing, /ccall get_quality_tier failed: Error: bad arg/);

    // A later call on the same transport is unaffected.
    const ok = transport.call('getQualityTier');
    handle.worker.emit({ type: 'ccall-result', requestId: handle.worker.posted[2].msg.requestId, result: 2 });
    assert.equal(await ok, 2);

    clearMockWorkerEnv();
});

test('setupRenderWorker.ccallVoid fires and forgets: no requestId, no pending promise', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });

    handle.ccallVoid('set_preset', ['string'], ['foo.milk']);
    const msg = handle.worker.posted[1].msg;
    assert.equal(msg.type, 'ccall');
    assert.equal(msg.name, 'set_preset');
    assert.equal(msg.requestId, undefined);

    // An unmatched ccall-result (e.g. a stray/duplicate reply) must not throw.
    assert.doesNotThrow(() => handle.worker.emit({ type: 'ccall-result', requestId: 999, result: null }));

    clearMockWorkerEnv();
});

test('every control message carries the engine the worker announced in ready', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    assert.equal(handle.engineHost(), 0, 'nothing announced yet');
    handle.worker.emit({ type: 'ready', host: 5 });
    assert.equal(handle.engineHost(), 5);

    const before = handle.worker.posted.length;
    handle.postResize(320, 240);
    handle.postPreset('/presets/a.milk', Uint8Array.of(1), 'load');
    handle.ccallVoid('switch_preset', [], []);
    void handle.ccall('get_quality_tier', 'number', [], []);
    void handle.recoverContext();
    handle.postFlashLimit(true);
    void handle.captureFrame().catch(() => {});
    const sent = handle.worker.posted.slice(before).map((p) => [p.msg.type, p.msg.host]);
    assert.deepEqual(sent, [
        ['resize', 5], ['preset', 5], ['ccall', 5], ['ccall', 5], ['recover-context', 5],
        ['set-flash-limit', 5], ['capture-frame', 5],
    ]);

    clearMockWorkerEnv();
});

test('setupRenderWorker.postResize and postPcm post the expected messages', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });

    handle.postResize(320, 240);
    // host: the engine 'ready' reported, 0 before it (this handle never got one).
    assert.deepEqual(handle.worker.posted[1].msg, { type: 'resize', width: 320, height: 240, host: 0 });

    const buf = new Float32Array([1, 2, 3, 4]);
    handle.postPcm(buf, 2);
    const { msg, transfer } = handle.worker.posted[2];
    assert.equal(msg.type, 'pcm');
    assert.equal(msg.buffer, buf);
    assert.equal(msg.channels, 2);
    assert.deepEqual(transfer, [buf.buffer]);

    clearMockWorkerEnv();
});

test('feedPcm posts a copy while the worker has not shared its ring', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });

    assert.equal(handle.getPcmRing(), null, 'no ring until the worker publishes one');

    const buf = new Float32Array([1, 2, 3, 4]);
    handle.feedPcm(buf, 2);
    const { msg, transfer } = handle.worker.posted[1];
    assert.equal(msg.type, 'pcm');
    assert.equal(msg.channels, 2);
    assert.notEqual(msg.buffer, buf, 'the caller keeps its buffer; a copy is transferred');
    assert.deepEqual(Array.from(msg.buffer), [1, 2, 3, 4]);
    assert.deepEqual(transfer, [msg.buffer.buffer]);
    assert.equal(buf.length, 4, "the caller's buffer is not detached");

    clearMockWorkerEnv();
});

test('a pcm-ring message switches feedPcm to writing the module ring directly', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });

    // Stand in for the worker module's heap: header at 0, ring data at 16.
    const capacityFrames = 4;
    const memory = new ArrayBuffer(16 + capacityFrames * 2 * 4);
    handle.worker.emit({
        type: 'pcm-ring',
        descriptor: {
            memory,
            headerPtr: 0,
            dataPtr: 16,
            capacityFrames,
            indexModulus: capacityFrames * 1024,
        },
    });

    const ring = handle.getPcmRing();
    assert.ok(ring, 'the descriptor is mapped into a writer');
    assert.equal(ring.capacityFrames, capacityFrames);

    const postedBefore = handle.worker.posted.length;
    handle.feedPcm(new Float32Array([0.5, -0.5]), 1); // mono -> 2 stereo frames
    assert.equal(handle.worker.posted.length, postedBefore, 'nothing is posted once the ring is shared');

    const header = new Int32Array(memory, 0, 4);
    const data = new Float32Array(memory, 16, capacityFrames * 2);
    assert.equal(Atomics.load(header, 0), 2, 'the write index is published');
    assert.deepEqual(Array.from(data.subarray(0, 4)), [0.5, 0.5, -0.5, -0.5]);

    clearMockWorkerEnv();
});

test('a malformed pcm-ring descriptor surfaces through onError and leaves the ring unset', () => {
    installMockWorkerEnv();
    let error = null;
    const handle = setupRenderWorker({
        canvas: makeCanvas(),
        onError: (m) => { error = m; },
    });

    handle.worker.emit({
        type: 'pcm-ring',
        descriptor: {
            memory: new ArrayBuffer(8),
            headerPtr: 0,
            dataPtr: 4,
            capacityFrames: 1024, // far larger than the buffer
            indexModulus: 1024 * 1024,
        },
    });

    assert.equal(handle.getPcmRing(), null);
    assert.match(error, /PCM ring map failed/);

    clearMockWorkerEnv();
});

test('setupRenderWorker relays context-lost / context-restored to every subscriber until they unsubscribe', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen: {} }),
        scriptSrc: 'projectm.js',
        width: 1,
        height: 1,
    });

    const first = [];
    const second = [];
    const offFirst = handle.onContextEvent((event) => first.push(event));
    handle.onContextEvent((event) => second.push(event));

    handle.worker.emit({ type: 'context-lost' });
    handle.worker.emit({ type: 'context-restored' });
    assert.deepEqual(first, ['lost', 'restored']);
    assert.deepEqual(second, ['lost', 'restored']);

    offFirst();
    handle.worker.emit({ type: 'context-lost' });
    assert.deepEqual(first, ['lost', 'restored'], 'an unsubscribed listener must not hear more events');
    assert.deepEqual(second, ['lost', 'restored', 'lost']);

    clearMockWorkerEnv();
});

test('recoverContext posts recover-context once and resolves with the init status the worker reports', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen: {} }),
        scriptSrc: 'projectm.js',
        width: 1,
        height: 1,
    });
    const initial = handle.worker.posted.length;

    const first = handle.recoverContext();
    const second = handle.recoverContext();
    assert.equal(first, second, 'overlapping requests share one round trip');
    assert.deepEqual(handle.worker.posted.slice(initial).map((p) => p.msg), [{ type: 'recover-context', host: 0 }]);

    handle.worker.emit({ type: 'context-recovered', status: 5 });
    assert.equal(await first, 5);

    // Settled: the next request is a fresh round trip.
    const third = handle.recoverContext();
    assert.notEqual(third, first);
    assert.equal(handle.worker.posted.length, initial + 2);
    handle.worker.emit({ type: 'context-recovered', status: 0 });
    assert.equal(await third, 0);

    clearMockWorkerEnv();
});

test('contextSnapshot() is what the worker last reported: null at first, replaced by each successful recovery only', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen: {} }),
        scriptSrc: 'projectm.js',
        width: 1,
        height: 1,
    });
    assert.equal(handle.contextSnapshot(), null, 'nothing reported before ready');

    handle.worker.emit({ type: 'ready', host: 2, contextSnapshot: 271 });
    assert.equal(handle.contextSnapshot(), 271);

    // A recovery that failed leaves the engine without a context: nothing new to report.
    const failed = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 5 });
    await failed;
    assert.equal(handle.contextSnapshot(), 271);

    const recovered = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 0, contextSnapshot: 521 });
    await recovered;
    assert.equal(handle.contextSnapshot(), 521);

    // A bundle without the export recovers without a snapshot: do not keep the old one.
    const again = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 0 });
    await again;
    assert.equal(handle.contextSnapshot(), null);
    assert.equal(handle.contextLimits(), null);

    clearMockWorkerEnv();
});

test('a ready from a bundle that predates the snapshot leaves it null', () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas({ offscreen: {} }), scriptSrc: 'projectm.js', width: 1, height: 1 });
    handle.worker.emit({ type: 'ready', host: 2 });
    assert.equal(handle.contextSnapshot(), null);
    clearMockWorkerEnv();
});

// ---- Boot failures, shutdown, and nothing left pending ------------------------------

test('an init-error goes to onInitError, or to onError when there is no such handler', () => {
    installMockWorkerEnv();
    const initErrors = [];
    const errors = [];
    const handle = setupRenderWorker({
        canvas: makeCanvas(),
        onInitError: (detail) => initErrors.push(detail),
        onError: (message) => errors.push(message),
    });
    handle.worker.emit({ type: 'init-error', code: 8, message: 'engine creation failed' });
    assert.deepEqual(initErrors, [{ code: 8, message: 'engine creation failed' }]);
    assert.deepEqual(errors, []);

    const plain = [];
    const bare = setupRenderWorker({ canvas: makeCanvas(), onError: (message) => plain.push(message) });
    bare.worker.emit({ type: 'init-error', code: -1, message: 'module init failed' });
    assert.deepEqual(plain, ['module init failed']);
    clearMockWorkerEnv();
});

test('shutdown posts shutdown and terminates on shutdown-complete, rejecting what is still pending', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    const ccall = handle.ccall('get_fps', 'number', [], []);
    const capture = handle.captureFrame();
    const recovery = handle.recoverContext();

    const done = handle.shutdown();
    assert.equal(handle.shutdown(), done, 'shutdown is idempotent');
    assert.equal(handle.worker.posted.at(-1).msg.type, 'shutdown');
    assert.equal(handle.worker.terminated, undefined, 'not terminated before the worker answers');

    handle.worker.emit({ type: 'shutdown-complete' });
    await done;
    assert.equal(handle.worker.terminated, true);
    await assert.rejects(ccall, /terminated/);
    await assert.rejects(capture, /terminated/);
    assert.equal(await recovery, -1);
    await assert.rejects(handle.ccall('get_fps', 'number', [], []), /terminated/, 'a call after the end fails at once');
    await assert.rejects(handle.captureFrame(), /terminated/);
    clearMockWorkerEnv();
});

test('shutdown terminates a worker that never answers once the deadline passes', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({ canvas: makeCanvas() });
    await handle.shutdown({ timeoutMs: 5 });
    assert.equal(handle.worker.terminated, true);
    clearMockWorkerEnv();
});

test('a canvas handed to the worker is marked transferred, and can be swapped for a fresh copy', () => {
    installMockWorkerEnv();
    const canvas = makeCanvas();
    assert.equal(isCanvasTransferred(canvas), false);
    setupRenderWorker({ canvas });
    assert.equal(isCanvasTransferred(canvas), true);
    assert.equal(isCanvasTransferred(null), false);

    const copy = { id: 'mcanvas', fresh: true };
    const replaced = [];
    const original = {
        cloneNode: (deep) => { assert.equal(deep, false, 'a shallow copy: no children'); return copy; },
        parentNode: { replaceChild: (fresh, old) => replaced.push([fresh, old]) },
    };
    assert.equal(replaceTransferredCanvas(original), copy);
    assert.deepEqual(replaced, [[copy, original]]);
    // A canvas that is not in a document is still copied.
    assert.equal(replaceTransferredCanvas({ cloneNode: () => copy, parentNode: null }), copy);
    clearMockWorkerEnv();
});

test('selectRenderTopology gives up on a worker that never reports ready, at the boot deadline', async () => {
    installMockWorkerEnv();
    const reasons = [];
    const canvas = makeCanvas();
    const transport = await selectRenderTopology({
        canvas,
        preferWorker: true,
        scriptSrc: 'https://cdn.test/pm/projectm.js',
        bootTimeoutMs: 10,
        onFallback: (reason) => reasons.push(reason),
    });
    assert.equal(transport, null);
    assert.deepEqual(reasons, ['render worker did not report ready within 10 ms']);
    clearMockWorkerEnv();
});

test('selectRenderTopology falls back on an init-error and terminates the worker', async () => {
    installMockWorkerEnv();
    /** @type {FakeWorker | null} */
    let spawned = null;
    globalThis.Worker = class extends FakeWorker {
        constructor(url) {
            super(url);
            spawned = this;
        }
    };
    const reasons = [];
    const pending = selectRenderTopology({
        canvas: makeCanvas(),
        preferWorker: true,
        scriptSrc: 'https://cdn.test/pm/projectm.js',
        onFallback: (reason) => reasons.push(reason),
    });
    spawned.emit({ type: 'init-error', code: 7, message: 'make-current failed' });
    assert.equal(await pending, null);
    assert.equal(spawned.terminated, true);
    assert.deepEqual(reasons, ['render worker failed to boot (init code 7): make-current failed']);
    clearMockWorkerEnv();
});

test('contextSnapshotExt() travels with the snapshot: ready, then each successful recovery', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen: {} }),
        scriptSrc: 'projectm.js',
        width: 1,
        height: 1,
    });
    assert.equal(handle.contextSnapshotExt(), null);
    const word = (2 << 28) | 0x220;
    handle.worker.emit({ type: 'ready', host: 2, contextSnapshot: 271 | (1 << 30), contextSnapshotExt: word });
    assert.equal(handle.contextSnapshotExt(), word);

    const failed = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 5 });
    await failed;
    assert.equal(handle.contextSnapshotExt(), word, 'a failed recovery keeps it');

    // A recovery on an older bundle (no word) clears it.
    const recovered = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 0, contextSnapshot: 521 });
    await recovered;
    assert.equal(handle.contextSnapshotExt(), null);
});

test('contextLimits() travels with the snapshot: ready, then each successful recovery', async () => {
    installMockWorkerEnv();
    const handle = setupRenderWorker({
        canvas: makeCanvas({ offscreen: {} }),
        scriptSrc: 'projectm.js',
        width: 1,
        height: 1,
    });
    assert.equal(handle.contextLimits(), null);
    handle.worker.emit({ type: 'ready', host: 2, contextSnapshot: 271, contextLimits: [16384, 8192, 4] });
    assert.deepEqual(handle.contextLimits(), [16384, 8192, 4]);
    assert.ok(Object.isFrozen(handle.contextLimits()));

    const failed = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 5 });
    await failed;
    assert.deepEqual(handle.contextLimits(), [16384, 8192, 4], 'a failed recovery keeps them');

    const recovered = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 0, contextSnapshot: 521, contextLimits: [4096, 4096, 0] });
    await recovered;
    assert.deepEqual(handle.contextLimits(), [4096, 4096, 0]);

    // Anything but an array of numbers is not a set of limits.
    const garbled = handle.recoverContext();
    handle.worker.emit({ type: 'context-recovered', status: 0, contextSnapshot: 521, contextLimits: ['big'] });
    await garbled;
    assert.equal(handle.contextLimits(), null);
});
