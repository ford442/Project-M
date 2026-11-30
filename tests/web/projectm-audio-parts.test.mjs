import assert from 'node:assert/strict';
import test from 'node:test';
import {
    normalizePcmPayload,
    preprocessExternalPcm,
    setExternalPcmGain,
} from '../../html/projectm-external-pcm-preprocess.js';
import { createWorkletSafetyNetInstaller } from '../../html/projectm-worklet-safety-net.js';

test('PCM preprocessing validates frames and scales a copy, with storage taking precedence', () => {
    const previousStorage = globalThis.localStorage;
    globalThis.localStorage = { getItem: () => '3' };
    const samples = new Float32Array([0.25, -0.5]);
    try {
        setExternalPcmGain(2);
        assert.deepEqual(normalizePcmPayload(samples, 1, 48000), {
            buffer: samples, channels: 1, sampleRate: 48000, samplesPerChannel: 2,
        });
        assert.equal(normalizePcmPayload(new Float32Array([1, 2, 3]), 2), null);
        assert.equal(normalizePcmPayload(new Float32Array(), 1), null);
        const scaled = preprocessExternalPcm(samples, 1);
        assert.deepEqual([...scaled.samples], [0.75, -1.5]);
        assert.deepEqual([...samples], [0.25, -0.5]);
        globalThis.localStorage.getItem = () => 'invalid';
        assert.deepEqual([...preprocessExternalPcm(samples, 1).samples], [0.5, -1]);
        setExternalPcmGain(1);
        assert.equal(preprocessExternalPcm(samples, 1).samples, samples);
    } finally {
        setExternalPcmGain(1);
        if (previousStorage === undefined) delete globalThis.localStorage;
        else globalThis.localStorage = previousStorage;
    }
});

test('safety net retries only the newest payload and honors the shared load state', async () => {
    const previousChannel = globalThis.BroadcastChannel;
    const previousPath = globalThis.projectMLastSongPath;
    let channel;
    globalThis.BroadcastChannel = class {
        constructor() { channel = this; }
        addEventListener(_type, listener) { this.listener = listener; }
        close() { this.closed = true; }
        emit(data) { this.listener({ data: { data } }); }
    };
    delete globalThis.projectMLastSongPath;
    const calls = [];
    let state;
    const install = createWorkletSafetyNetInstaller({
        ensureWorkletReady: async () => true,
        getSongLoadState: () => state,
        loadSongIntoWorklet: async (...args) => { calls.push(args); return true; },
        loadWavBytesIntoWorklet: async (...args) => { calls.push(args); return true; },
    });
    const release = install();
    try {
        const old = new Uint8Array([1]);
        const latest = new Uint8Array([2]);
        channel.emit(old);
        channel.emit(latest);
        await new Promise((resolve) => setTimeout(resolve, 450));
        assert.deepEqual(calls, [[latest, true, true]]);
        state = 'loading';
        channel.emit(old);
        await new Promise((resolve) => setTimeout(resolve, 450));
        assert.equal(calls.length, 1);
    } finally {
        release();
        assert.equal(channel.closed, true);
        globalThis.BroadcastChannel = previousChannel;
        if (previousPath === undefined) delete globalThis.projectMLastSongPath;
        else globalThis.projectMLastSongPath = previousPath;
    }
});
