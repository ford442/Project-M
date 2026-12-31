// Export Video: the page's half (html/projectm-export.ts), the frame loop the
// worker runs (html/projectm-export-run.ts), the worker script itself and the
// dialog (html/app-shell/export-ui.js). The engine, the muxer, the encoders and
// the worker are fakes here; tests/wasm-smoke/export_video.mjs exports with the
// real ones and compares pixels.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

import { createCards } from '../../html/app-shell/cards.js';
import { createClipHandlers } from '../../html/app-shell/clips.js';
import { cancelExport, openExport, parseClock } from '../../html/app-shell/export-ui.js';
import { CommandRefused } from '../../html/projectm-commands.js';
import {
    EXPORT_SIZES,
    ExportError,
    MEMORY_FILE_BYTES,
    canStreamToDisk,
    cutSong,
    decodeSong,
    exportFormats,
    exportUnsupportedReason,
    exportVideo,
    maxSecondsInMemory,
    readPreset,
    videoBitrate,
} from '../../html/projectm-export.js';
import {
    BarCounter,
    MemoryFile,
    hashPixels,
    renderExport,
    sampleAt,
    wantsTextures,
} from '../../html/projectm-export-run.js';
import {
    knownPresets,
    notePresetFile,
    notePresetUrl,
    presetSource,
    presetSwitched,
    resetSceneForTests,
    seedPresetLoad,
} from '../../html/projectm-scene.js';
import { createFakeDocument } from './helpers/fake-dom.mjs';

const html = (path) => new URL(`../../html/${path}`, import.meta.url);
const text = (value) => new TextEncoder().encode(value);
const tick = () => new Promise((resolve) => setTimeout(resolve, 0));

/** Sets globals for the length of `body`. */
async function withGlobals(values, body) {
    const saved = Object.keys(values).map((name) => [name, Object.getOwnPropertyDescriptor(globalThis, name)]);
    for (const [name, value] of Object.entries(values)) {
        Object.defineProperty(globalThis, name, { value, configurable: true, writable: true });
    }
    try {
        return await body();
    } finally {
        for (const [name, descriptor] of saved) {
            if (descriptor) Object.defineProperty(globalThis, name, descriptor);
            else delete globalThis[name];
        }
    }
}

// ---- the frame loop -------------------------------------------------------

/** An engine that writes down what it is told. `broken` presets fail; `readyAfter` polls until one is ready. */
function fakeEngine({ bpm = 0, barPhase = () => 0, broken = [], readyAfter = 0 } = {}) {
    const log = [];
    const files = new Map();
    let polls = 0;
    let failed = false;
    let frames = 0;
    const load = (hard) => (path) => {
        log.push([hard ? 'cut' : 'fade', path]);
        failed = broken.includes(path);
        polls = readyAfter;
    };
    const ccalls = {
        create_host_with_config: () => 7,
        set_active_host: () => 1,
        load_preset_file: load(false),
        load_preset_file_hard: load(true),
        eval_set: (name, value) => log.push(['eval', name, value]),
    };
    const answers = {
        _get_active_host: () => 7,
        _is_preset_ready: () => Number(!failed && polls-- <= 0),
        _preset_switch_failed: () => Number(failed),
        _get_rhythm_bpm: () => bpm,
        _get_rhythm_bar_phase: () => barPhase(frames),
        _set_next_preset_seed: (seed) => log.push(['seed', seed]),
        _set_deterministic_clock: (on, fps) => log.push(['clock', on, fps]),
        _render_frame: () => {
            frames += 1;
            log.push(['frame']);
        },
        _projectm_pcm_add_float_wrapper: (host, pointer, samples, channels) =>
            log.push(['pcm', samples, channels, module.HEAPF32[pointer / 4]]),
        _malloc: () => 16,
    };
    const module = new Proxy(
        {
            specialHTMLTargets: {},
            HEAPF32: new Float32Array(4096),
            FS: { writeFile: (path, bytes) => files.set(path, bytes), mkdirTree() {} },
            ccall: (name, _type, _types, args) => (ccalls[name] ?? answers[`_${name}`])?.(...args),
        },
        {
            get(target, name) {
                if (name in target) return target[name];
                // Not an ABI v2 bundle, and without a sample ring: the plain exports.
                if (typeof name !== 'string' || !name.startsWith('_') || /^_(pm_|get_pcm_ring|pcm_ring)/.test(name))
                    return undefined;
                return answers[name] ?? ((...args) => log.push([name, ...args]) && 0);
            },
        }
    );
    return { module, log, files };
}

function fakeCanvas(size, { lost = false } = {}) {
    let frame = 0;
    const gl = {
        drawingBufferWidth: 2,
        drawingBufferHeight: 2,
        isContextLost: () => lost,
        getParameter: () => null,
        bindFramebuffer() {},
        readPixels: (_x, _y, _w, _h, _f, _t, out) => out.fill((frame += 1)),
    };
    return { ...size, getContext: (type) => (type === 'webgl2' ? gl : null) };
}

/** The parts of Mediabunny the loop uses, writing down what goes into the file. */
function fakeMedia({ onFrame = () => {} } = {}) {
    const file = { video: [], audio: [], state: 'new', format: '' };
    class Output {
        constructor({ format, target }) {
            file.format = format.name;
            this.writer = target.writable.getWriter();
        }
        addVideoTrack() {}
        addAudioTrack() {}
        async start() {
            file.state = 'started';
            await this.writer.write({ type: 'write', data: text('head'), position: 0 });
        }
        async finalize() {
            await this.writer.write({ type: 'write', data: text('tail'), position: 4 });
            await this.writer.close();
            file.state = 'done';
        }
        async cancel() {
            await this.writer.abort();
            file.state = 'cancelled';
        }
    }
    const media = {
        Output,
        Quality: class {},
        StreamTarget: class {
            constructor(writable) {
                this.writable = writable;
            }
        },
        Mp4OutputFormat: class {
            name = 'mp4';
        },
        WebMOutputFormat: class {
            name = 'webm';
        },
        CanvasSource: class {
            async add(timestamp, duration) {
                file.video.push([timestamp, duration]);
                await onFrame(file.video.length);
            }
        },
        AudioSampleSource: class {
            async add({ init }) {
                file.audio.push([init.timestamp, init.data.length / init.numberOfChannels, init.data[0]]);
            }
        },
        AudioSample: class {
            constructor(init) {
                this.init = init;
            }
            close() {}
        },
    };
    return { file, loadMedia: async () => media };
}

const preset = (name, seed = 1) => ({ name, bytes: text(name), seed });
const ramp = (length) => Float32Array.from({ length }, (_, index) => index);
const job = (values = {}) => ({
    scriptSrc: 'https://site.test/pm/projectm-v.040-thread.js',
    contextConfig: { flags: 0x7ff, powerPreference: 2, fboPrecision: 0 },
    width: 64,
    height: 64,
    fps: 30,
    frames: 45,
    videoBitrate: 1e6,
    audioBitrate: 1e5,
    format: { container: 'mp4', videoCodec: 'avc', audioCodec: 'aac', mimeType: 'video/mp4' },
    presets: [preset('a', 11)],
    switchBars: 0,
    channels: [ramp(1500), ramp(1500)],
    sampleRate: 1000,
    file: null,
    evalVars: {},
    flashLimit: null,
    feedbackPrecision: null,
    lines: null,
    rhythmHint: 0,
    textureDirectory: null,
    hashFrames: false,
    ...values,
});

function render(values, { engine = fakeEngine(), media = fakeMedia(), signal, canvas } = {}) {
    const wanted = job(values);
    const reported = [];
    const done = renderExport({
        module: engine.module,
        canvas: canvas ?? fakeCanvas({ width: 64, height: 64 }),
        job: wanted,
        signal: signal ?? new AbortController().signal,
        onFrame: (frame) => reported.push(frame),
        loadMedia: media.loadMedia,
    });
    return { done, engine, media, reported };
}

test('each frame hears its own samples, none twice and none skipped', () => {
    for (const [fps, rate] of [
        [30, 48000],
        [60, 44100],
        [24, 44100],
    ]) {
        assert.equal(sampleAt(0, fps, rate), 0);
        assert.equal(sampleAt(fps * 7, fps, rate), rate * 7);
        for (let n = 0; n < 200; n += 1) {
            const length = sampleAt(n + 1, fps, rate) - sampleAt(n, fps, rate);
            assert.ok(Math.abs(length - rate / fps) <= 1, `${length} samples in frame ${n}`);
        }
    }
});

test('the engine gets a frame of sound, draws, and the picture goes out with its own time', async () => {
    const { done, engine, media } = render();
    const result = await done;

    assert.equal(media.file.video.length, 45);
    media.file.video.forEach(([time, duration], index) => {
        assert.equal(time, index / 30);
        assert.equal(duration, 1 / 30);
    });
    // The sound track is the same samples, about a second at a time.
    assert.deepEqual(media.file.audio, [
        [0, 1000, 0],
        [1, 500, 1000],
    ]);
    const { log } = engine;
    const start = log.findLastIndex(([name]) => name === 'cut') + 1;
    const loop = log.slice(start).filter(([name]) => name === 'pcm' || name === 'frame');
    assert.deepEqual(loop.slice(0, 4), [['pcm', 33, 2, 0], ['frame'], ['pcm', 34, 2, 33], ['frame']]);
    assert.equal(loop.length, 90);

    assert.equal(result.hasAudio, true);
    assert.equal(result.frameHashes, null);
    assert.equal(result.blob.type, 'video/mp4');
    assert.equal(await result.blob.text(), 'headtail');
});

test('the engine is set up for a file: seed first, governor off, its own switching off', async () => {
    const { done, engine } = render({
        presets: [preset('a', 77)],
        evalVars: { q1: 0.5 },
        flashLimit: { enabled: true, threshold: 0.1 },
        feedbackPrecision: 16,
        lines: { mode: 1, scale: 2 },
        rhythmHint: 128,
        fps: 24,
        frames: 1,
    });
    await done;
    const { log } = engine;
    const at = (name) => log.findIndex((entry) => entry[0] === name);
    assert.deepEqual(log[at('_set_deterministic_seed')], ['_set_deterministic_seed', 1, 77]);
    assert.equal(at('_set_deterministic_seed'), 0);
    assert.deepEqual(log[at('_set_quality_governor')], ['_set_quality_governor', 0]);
    assert.deepEqual(log[at('_set_preset_locked')], ['_set_preset_locked', 1]);
    assert.deepEqual(log[at('_set_flash_limit_threshold')], ['_set_flash_limit_threshold', 0.1]);
    assert.deepEqual(log[at('_set_flash_limit_enabled')], ['_set_flash_limit_enabled', 1]);
    assert.deepEqual(log[at('_set_feedback_precision')], ['_set_feedback_precision', 16]);
    assert.deepEqual(log[at('_set_line_mode')], ['_set_line_mode', 1]);
    assert.deepEqual(log[at('_set_line_scale')], ['_set_line_scale', 2]);
    assert.deepEqual(log[at('_set_rhythm_hint')], ['_set_rhythm_hint', 128]);
    assert.deepEqual(log[at('eval')], ['eval', 'q1', 0.5]);
    // The clock starts over right before the preset loads, and the seed goes with the load.
    const load = at('cut');
    assert.deepEqual(log.slice(load - 3, load + 1), [
        ['frame'],
        ['clock', 1, 24],
        ['seed', 77],
        ['cut', '/presets/export_0.milk'],
    ]);
});

test('without a song the engine hears silence and the file has no sound track', async () => {
    const { done, media, engine } = render({
        channels: [],
        frames: 2,
        format: { container: 'webm', videoCodec: 'vp9', audioCodec: 'opus', mimeType: 'video/webm' },
    });
    assert.equal((await done).hasAudio, false);
    assert.equal(media.file.format, 'webm');
    assert.deepEqual(media.file.audio, []);
    assert.equal(engine.log.filter(([name]) => name === 'pcm').length, 2);
});

test('a mono song goes to both ears', async () => {
    const { done, engine, media } = render({ channels: [ramp(1500)], frames: 1 });
    await done;
    assert.deepEqual(engine.log.findLast(([name]) => name === 'pcm').slice(0, 3), ['pcm', 33, 2]);
    assert.deepEqual([...engine.module.HEAPF32.subarray(4, 8)], [0, 0, 1, 1]);
    assert.equal(media.file.audio[0][1], 33);
});

test('a timeline switches on bars, waits for each preset, and starts over at its end', async () => {
    // 120 BPM: a bar is 60 frames at 30 fps.
    const engine = fakeEngine({ bpm: 120, barPhase: (frames) => ((frames - 1) % 60) / 60, readyAfter: 2 });
    const { done } = render(
        { presets: [preset('a', 1), preset('b', 2)], switchBars: 1, frames: 200, channels: [] },
        { engine }
    );
    await done;
    const switches = [];
    let frames = -1; // the frame that primes the clock
    for (const [name, value] of engine.log) {
        if (name === 'frame') frames += 1;
        if (name === 'fade' || name === 'cut') switches.push([name, value, frames]);
    }
    assert.deepEqual(switches, [
        ['cut', '/presets/export_0.milk', 0],
        ['fade', '/presets/export_1.milk', 60],
        ['fade', '/presets/export_0.milk', 120],
        ['fade', '/presets/export_1.milk', 180],
    ]);
    assert.deepEqual(
        engine.log.filter(([name]) => name === 'seed').map(([, seed]) => seed),
        [1, 2, 1, 2]
    );
});

test('bars are counted at 120 BPM while there is no tempo, and on the downbeat once there is', () => {
    const steady = new BarCounter(2);
    const due = [];
    for (let frame = 1; frame <= 480; frame += 1) if (steady.step(0, 0, 1 / 60)) due.push(frame);
    assert.deepEqual(due, [240, 480]);

    const heard = new BarCounter(2);
    const downbeats = [];
    for (let frame = 1; frame <= 400; frame += 1)
        if (heard.step(120, (frame % 100) / 100, 1 / 60)) downbeats.push(frame);
    assert.deepEqual(downbeats, [200, 400]);

    assert.equal(new BarCounter(0).step(0, 0, 100), false);
});

test('a broken first preset stops the export; a broken later one leaves the one before it', async () => {
    const broken = ['/presets/export_0.milk'];
    await assert.rejects(render({}, { engine: fakeEngine({ broken }) }).done, /^Error: a does not work/);

    const engine = fakeEngine({ broken: ['/presets/export_1.milk'] });
    const { done, media } = render(
        { presets: [preset('a'), preset('b')], switchBars: 1, frames: 130, channels: [] },
        { engine }
    );
    await done;
    assert.equal(media.file.video.length, 130);
});

test('an engine that cannot do it says why', async () => {
    const old = fakeEngine();
    old.module.specialHTMLTargets = undefined;
    await assert.rejects(render({}, { engine: old }).done, /too old/);
    await assert.rejects(render({ width: 4096 }).done, /cannot draw at 4096/);
    const canvas = fakeCanvas({ width: 64, height: 64 }, { lost: true });
    const { done, media } = render({}, { canvas });
    await assert.rejects(done, /graphics device was lost/);
    assert.equal(media.file.state, 'cancelled');
});

test('an abort stops between frames and discards the file', async () => {
    const stop = new AbortController();
    const media = fakeMedia({ onFrame: (count) => count === 5 && stop.abort() });
    const aborted = [];
    const file = {
        createWritable: async () => new WritableStream({ abort: () => void aborted.push('discarded') }),
    };
    const { done } = render({ file }, { media, signal: stop.signal });
    await assert.rejects(done, { name: 'AbortError' });
    assert.equal(media.file.video.length, 5);
    assert.deepEqual(aborted, ['discarded']);
});

test('a file on disk is written as it is made, and nothing is kept', async () => {
    const written = [];
    const file = {
        createWritable: async () =>
            new WritableStream({ write: ({ data, position }) => void written.push([position, data.length]) }),
    };
    const { done } = render({ file, frames: 3 });
    assert.equal((await done).blob, null);
    assert.deepEqual(written, [
        [0, 4],
        [4, 4],
    ]);
});

test('the frame hashes tell two pictures apart', async () => {
    const { done } = render({ hashFrames: true, frames: 3 });
    const { frameHashes } = await done;
    assert.equal(new Set(frameHashes).size, 3);
    assert.match(frameHashes[0], /^[0-9a-f]{8}$/);
    assert.equal(hashPixels(new Uint8Array([1, 2, 3, 4])), hashPixels(new Uint8Array([1, 2, 3, 4])));
});

test('the file in memory takes writes in any order, across its pages', async () => {
    const file = new MemoryFile();
    const writer = file.writable.getWriter();
    const page = 4 * 1024 * 1024;
    const data = new Uint8Array(page + 10).map((_, index) => index % 251);
    await writer.write({ type: 'write', data, position: 5 });
    await writer.write({ type: 'write', data: text('start'), position: 0 });
    const bytes = new Uint8Array(await file.blob('video/mp4').arrayBuffer());
    assert.equal(bytes.length, page + 15);
    assert.equal(new TextDecoder().decode(bytes.subarray(0, 5)), 'start');
    assert.deepEqual(bytes.subarray(5), data);
    assert.equal(file.blob('video/mp4').size, 0);
});

test('textures are only fetched for a preset that samples one', async () => {
    const own =
        'sampler_main sampler_fw_main sampler_pc_main sampler_noise_lq sampler_noisevol_hq sampler_blur2 sampler_pm_depth';
    assert.equal(wantsTextures([preset(own)]), false);
    assert.equal(wantsTextures([preset(own), preset('x = tex2D(sampler_clouds, uv);')]), true);
    assert.equal(wantsTextures([preset('sampler_fw_clouds')]), true);

    const fetched = [];
    const fetchImpl = async (url) => {
        fetched.push(String(url));
        return new Response(String(url).endsWith('/') ? '<a href="clouds.jpg">clouds.jpg</a>' : 'jpg');
    };
    await withGlobals({ fetch: fetchImpl }, async () => {
        const { done, engine } = render({
            presets: [preset('sampler_clouds')],
            textureDirectory: 'https://site.test/textures/',
            frames: 1,
        });
        await done;
        assert.ok(engine.files.has('/textures/clouds.jpg'));
    });
    assert.deepEqual(fetched, ['https://site.test/textures/', 'https://site.test/textures/clouds.jpg']);
});

// ---- the worker script ----------------------------------------------------

test('the worker loads the glue it is told to, runs the job and answers a cancel', async () => {
    const posted = [];
    const loaded = [];
    const scope = {
        URL,
        AbortController,
        Error,
        Promise,
        OffscreenCanvas: class {
            constructor(width, height) {
                Object.assign(this, { width, height });
            }
        },
        location: { href: 'https://site.test/projectm-export-worker.js' },
        postMessage: (message) => posted.push(message),
        importScripts: (url) => {
            loaded.push(url);
            if (url.startsWith('./')) run(url.slice(2));
            else if (url.includes('missing')) return;
            else scope.createModule = async (options) => ({ options });
        },
    };
    scope.self = scope;
    const context = vm.createContext(scope);
    // The file name is what lets coverage see the code.
    const run = (path) =>
        vm.runInContext(readFileSync(html(path), 'utf8'), context, {
            filename: html(path).href,
            importModuleDynamically: vm.constants.USE_MAIN_CONTEXT_DEFAULT_LOADER,
        });
    let seen;
    globalThis.exportRunForTest = async (options) => {
        seen = options;
        options.onFrame(3);
        await new Promise((resolve, reject) => {
            options.signal.addEventListener('abort', () => reject(new Error('stopped')));
        });
    };
    const runUrl = `data:text/javascript,${encodeURIComponent('export const renderExport = (o) => globalThis.exportRunForTest(o);')}`;
    run('projectm-export-worker.js');
    const settle = async (count) => {
        for (let i = 0; i < 100 && posted.length < count; i += 1) await tick();
    };

    const scriptSrc = 'https://site.test/pm/projectm-v.040-thread.js';
    scope.onmessage({ data: { type: 'start', job: job({ runUrl, scriptSrc }) } });
    await settle(1);
    assert.deepEqual(loaded, ['./worker/module-options.js', scriptSrc]);
    assert.deepEqual({ ...posted[0] }, { type: 'progress', frame: 3 });
    const { options } = seen.module;
    assert.equal(options.canvas, seen.canvas);
    assert.equal(options.noInitialRun, true);
    assert.equal(options.locateFile('projectm-v.030-thread.wasm'), 'https://site.test/pm/projectm-v.040-thread.wasm');
    scope.onmessage({ data: { type: 'cancel' } });
    await settle(2);
    assert.deepEqual({ ...posted[1] }, { type: 'failed', message: 'stopped', cancelled: true });
    delete globalThis.exportRunForTest;
});

// ---- the page's half ------------------------------------------------------

test('sizes, bitrates and what fits in memory', () => {
    assert.deepEqual(
        EXPORT_SIZES.map(({ width, height, fps }) => `${width}x${height}@${fps}`),
        ['1920x1080@60', '3840x2160@30', '1080x1920@60', '1080x1080@60']
    );
    for (const size of EXPORT_SIZES) {
        const seconds = maxSecondsInMemory(size);
        assert.ok((videoBitrate(size) / 8) * seconds < MEMORY_FILE_BYTES);
        assert.ok(seconds > 100, `${size.id}: ${seconds} s`);
    }
    // The issue's yardstick: three minutes at 1080p60 has to fit.
    assert.ok(maxSecondsInMemory(EXPORT_SIZES[0]) >= 180);
    assert.equal(canStreamToDisk({ showSaveFilePicker() {} }), true);
    assert.equal(canStreamToDisk({}), false);
    assert.match(exportUnsupportedReason({}), /cannot encode/);
});

const song = (seconds, sampleRate = 100) => ({
    sampleRate,
    numberOfChannels: 3,
    duration: seconds,
    getChannelData: (channel) => ramp(seconds * sampleRate).map((value) => value + channel * 1000),
});

test('the song is cut to the video, with silence after its end', () => {
    const [left, right, ...rest] = cutSong(song(3), 2, 1.5);
    assert.equal(rest.length, 0);
    assert.equal(left.length, 150);
    assert.deepEqual([left[0], left[99], left[100], left[149]], [200, 299, 0, 0]);
    assert.equal(right[0], 1200);
});

test('only formats this device can encode are offered, the most portable one first', async () => {
    // Mediabunny remembers what an encoder answered, so each question is about another size.
    const offered = async (width, videoCodec) => {
        const supports = (codec) => /^(opus|mp4a)/.test(codec) || videoCodec.test(codec);
        const formats = await withExporter(() => exportFormats({ width, height: 100, fps: 25 }), supports);
        return formats.map((format) => `${format.container} ${format.videoCodec} ${format.audioCodec}`);
    };
    assert.deepEqual(await offered(100, /^nothing/), []);
    assert.deepEqual(await offered(102, /^vp0?9/), ['webm vp9 opus', 'mp4 vp9 aac']);
    assert.deepEqual(await offered(104, /^avc/), ['mp4 avc aac']);
    assert.deepEqual(await offered(106, /^(avc|vp0?9)/), ['mp4 avc aac', 'webm vp9 opus']);
    assert.deepEqual(await exportFormats(EXPORT_SIZES[0]), []); // no WebCodecs at all
});

test('a song nobody can decode is a readable error', () =>
    withGlobals(
        {
            OfflineAudioContext: class {
                async decodeAudioData() {
                    throw new Error('EncodingError');
                }
            },
        },
        () => assert.rejects(decodeSong(new ArrayBuffer(1)), /cannot decode that song/)
    ));

test('a preset is read again from its URL, or kept when it was a file', async () => {
    resetSceneForTests();
    assert.equal(presetSource('/presets/none.milk'), null);
    notePresetFile('/presets/local_a.milk', 'a.milk', text('local'));
    seedPresetLoad('/presets/local_a.milk', 5);
    assert.equal(presetSource('/presets/local_a.milk').seed, 5);
    presetSwitched('/presets/local_a.milk');
    const local = await readPreset(presetSource('/presets/local_a.milk'));
    assert.deepEqual(local, { name: 'a.milk', bytes: text('local'), seed: 5 });

    notePresetUrl('/presets/b.milk', 'https://site.test/b.milk');
    await withGlobals({ fetch: async (url) => new Response(`from ${url}`) }, async () => {
        const remote = await readPreset(presetSource('/presets/b.milk'));
        assert.equal(new TextDecoder().decode(remote.bytes), 'from https://site.test/b.milk');
        assert.deepEqual([remote.name, remote.seed], ['b.milk', 0]);
    });
    assert.deepEqual(knownPresets(), ['/presets/local_a.milk', '/presets/b.milk'], 'in the order they were opened');
    resetSceneForTests();
});

class FakeWorker {
    static last = null;
    constructor(url) {
        this.url = String(url);
        this.posted = [];
        this.terminated = false;
        FakeWorker.last = this;
    }
    postMessage(message, transfer) {
        this.posted.push(message);
        this.transfer = transfer ?? this.transfer;
    }
    terminate() {
        this.terminated = true;
    }
    say(data) {
        this.onmessage({ data });
    }
}

const FORMAT = { container: 'mp4', videoCodec: 'avc', audioCodec: 'aac', mimeType: 'video/mp4' };
/** WebCodecs that encode what `supports(codec)` says. */
const codecs = (supports) => {
    const encoder = class {
        static isConfigSupported = async (config) => ({ supported: supports(config.codec), config });
    };
    return { VideoEncoder: encoder, AudioEncoder: encoder, VideoFrame: class {}, AudioData: class {} };
};
const withExporter = (body, supports = () => true) =>
    withGlobals({ Worker: FakeWorker, OffscreenCanvas: class {}, ...codecs(supports) }, body);

function exportSource(values = {}) {
    const calls = [];
    return {
        calls,
        options: { wasmScriptUrl: './pm/projectm-v.040-thread.js', qualityGovernor: true, documentRef: undefined },
        baseUrl: 'https://site.test/app/projectm-context.js',
        transport: { supports: () => true, callVoid: (...call) => calls.push(call) },
        live: { flashLimit: { enabled: true, threshold: 0.2 }, evalVars: new Map([['q3', 0.25]]) },
        preset: { name: 'on-screen.milk', bytes: text('milk'), seed: 9 },
        events: new EventTarget(),
        ...values,
    };
}
const request = (values = {}) => ({ width: 320, height: 180, fps: 30, seconds: 2, format: FORMAT, ...values });
async function started(source, options) {
    FakeWorker.last = null;
    const done = exportVideo(source, options);
    done.catch(() => {});
    for (let i = 0; i < 50 && !FakeWorker.last; i += 1) await tick();
    return { done, worker: FakeWorker.last };
}

test('the job has what is on the live view, and the live view steps down while it runs', () =>
    withExporter(async () => {
        const source = exportSource();
        const progress = [];
        const { done, worker } = await started(
            source,
            request({ audio: song(1), onProgress: (p) => progress.push(p) })
        );
        const { type, job: sent } = worker.posted[0];
        assert.equal(type, 'start');
        assert.match(worker.url, /projectm-export-worker\.js$/);
        assert.match(sent.runUrl, /projectm-export-run\.js$/);
        assert.equal(sent.scriptSrc, 'https://site.test/app/pm/projectm-v.040-thread.js');
        assert.equal(sent.frames, 60);
        assert.deepEqual(sent.presets, [{ name: 'on-screen.milk', bytes: text('milk'), seed: 9 }]);
        assert.deepEqual(sent.flashLimit, { enabled: true, threshold: 0.2 });
        assert.deepEqual(sent.evalVars, { q3: 0.25 });
        assert.equal(sent.channels[0].length, 200);
        assert.equal(worker.transfer.length, 2);
        assert.deepEqual(source.calls, [['setQualityTierCeiling', 2]]);

        await assert.rejects(exportVideo(exportSource(), request()), /already being exported/);

        worker.say({ type: 'progress', frame: 20 });
        await new Promise((resolve) => setTimeout(resolve, 5));
        worker.say({ type: 'progress', frame: 40 });
        assert.deepEqual([progress[0].frame, progress[0].frames, progress[0].secondsLeft], [20, 60, null]);
        assert.ok(progress[1].secondsLeft > 0 && progress[1].secondsLeft < 1);
        worker.say({ type: 'done', blob: new Blob(['x']), hasAudio: true, frameHashes: ['a'] });
        const result = await done;
        assert.equal(await result.blob.text(), 'x');
        assert.deepEqual(
            [result.extension, result.frames, result.seconds, result.hasAudio, result.frameHashes],
            ['mp4', 60, 2, true, ['a']]
        );
        assert.equal(worker.terminated, true);
        assert.deepEqual(source.calls.at(-1), ['setQualityTierCeiling', 0]);
    }));

test('what cannot be exported is refused before anything starts', () =>
    withExporter(async () => {
        FakeWorker.last = null;
        const refused = [
            [{ width: 321 }, /even numbers/],
            [{ height: 5000 }, /64 to 4096/],
            [{ fps: 500 }, /fps/],
            [{ seconds: 0 }, /no length/],
            [{ seconds: 1e6 }, /seconds at most/],
            [{ presets: [] }, /no preset/],
            [{ presets: [preset('a'), preset('b')] }, /switchBars/],
        ];
        for (const [values, message] of refused) {
            await assert.rejects(exportVideo(exportSource(), request(values)), (error) => {
                assert.ok(error instanceof ExportError);
                assert.match(error.message, message);
                return true;
            });
        }
        await assert.rejects(exportVideo(exportSource({ preset: null }), request()), /load one first/);
        assert.equal(FakeWorker.last, null);
    }));

test('cancelling ends the worker, removes the empty file and gives the live view its quality back', () =>
    withExporter(async () => {
        const stop = new AbortController();
        const removed = [];
        const file = { getFile: async () => ({ size: 0 }), remove: async () => void removed.push(true) };
        const source = exportSource();
        const { done, worker } = await started(source, request({ signal: stop.signal, file }));
        stop.abort();
        assert.deepEqual(worker.posted.at(-1), { type: 'cancel' });
        worker.say({ type: 'failed', message: 'whatever', cancelled: true });
        await assert.rejects(done, { name: 'AbortError' });
        assert.equal(worker.terminated, true);
        assert.deepEqual(removed, [true]);
        assert.deepEqual(source.calls.at(-1), ['setQualityTierCeiling', 0]);

        // A file that had contents is somebody's.
        const full = { getFile: async () => ({ size: 10 }), remove: async () => void removed.push('no') };
        const second = await started(exportSource(), request({ file: full }));
        second.worker.say({ type: 'failed', message: 'the encoder broke', cancelled: false });
        await assert.rejects(second.done, { name: 'ExportError', message: 'the encoder broke' });
        assert.deepEqual(removed, [true]);
    }));

test('the export ends with its context, and with a worker that does not load', () =>
    withExporter(async () => {
        const source = exportSource();
        const { done, worker } = await started(source, request());
        source.events.dispatchEvent(new Event('destroy'));
        worker.say({ type: 'failed', message: '', cancelled: true });
        await assert.rejects(done, { name: 'AbortError' });

        const broken = await started(exportSource(), request());
        broken.worker.onerror({ message: '' });
        await assert.rejects(broken.done, /its worker did not load/);

        await assert.rejects(exportVideo(exportSource(), request({ signal: AbortSignal.abort() })), {
            name: 'AbortError',
        });
    }));

// ---- the dialog -----------------------------------------------------------

test('a start time is minutes and seconds, or seconds', () => {
    assert.deepEqual(['1:23', '83', ' 0:05.5 ', '', 'x', '1:2:3'].map(parseClock), [83, 83, 5.5, null, null, null]);
});

const find = (node, match) => {
    for (const child of node.children) {
        const found = match(child) ? child : find(child, match);
        if (found) return found;
    }
    return null;
};

function dialog({ picker, context, songUrl } = {}) {
    const { document } = createFakeDocument();
    const cards = createCards(document);
    const shown = [];
    const status = [];
    const windowRef = picker ? { showSaveFilePicker: picker } : {};
    const done = withExporter(() =>
        openExport({
            context: context ?? { exportVideo: async () => ({ blob: new Blob(['v']) }) },
            view: { cards, showResult: (...args) => shown.push(args) },
            presetName: 'My preset',
            showStatus: (...args) => status.push(args),
            windowRef,
            songUrl,
        })
    );
    done.catch(() => {});
    const button = (label) => find(document.body, (node) => node.tagName === 'BUTTON' && node.textContent === label);
    const field = (label) => {
        const form = find(document.body, (node) => node.className === 'pm-clip-form');
        return form.children[form.children.findIndex((node) => node.textContent === label) + 1];
    };
    const ready = async () => {
        for (let i = 0; i < 100 && button('Export').disabled !== false; i += 1) await tick();
    };
    return { document, cards, shown, status, done, button, field, ready };
}

/** Selects do not take their first option by themselves in the fake DOM. */
function choose(ui, values) {
    for (const [label, value] of Object.entries({
        Size: '3',
        Format: '0',
        Song: '0',
        Length: '0',
        Presets: '0',
        ...values,
    })) {
        ui.field(label).value = value;
    }
}

test('the dialog exports what it was told and offers the file', async () => {
    resetSceneForTests();
    notePresetFile('/presets/local_a.milk', 'a.milk', text('a'));
    notePresetFile('/presets/local_b.milk', 'b.milk', text('b'));
    seedPresetLoad('/presets/local_a.milk', 40);
    presetSwitched('/presets/local_a.milk');
    const asked = [];
    const context = {
        exportVideo: async (options) => {
            asked.push(options);
            options.onProgress({ frame: 30, frames: 60, secondsLeft: 75 });
            return { blob: new Blob(['v']), extension: 'mp4' };
        },
    };
    const ui = dialog({ context });
    await tick();
    const start = ui.field('Start at');
    await ui.ready();
    choose(ui, { Presets: '1' });
    ui.field('Presets').dispatch('change');
    assert.equal(ui.field('Change every').hidden, false);

    start.value = 'soon';
    ui.button('Export').dispatch('click');
    assert.equal(asked.length, 0);
    start.value = '0:10';
    ui.button('Export').dispatch('click');
    await ui.done;

    assert.equal(asked.length, 1);
    const [options] = asked;
    assert.deepEqual([options.width, options.height, options.fps], [1080, 1080, 60]);
    assert.deepEqual([options.seconds, options.startAt, options.switchBars, options.audio], [15, 10, 4, null]);
    assert.deepEqual(
        options.presets.map(({ name, seed }) => [name, seed]),
        [
            ['a.milk', 40],
            ['b.milk', 41],
        ]
    );
    assert.equal(ui.shown.length, 1);
    assert.match(ui.shown[0][1], /^projectM My preset .*\.mp4$/);
    assert.equal(ui.shown[0][2], 'Your video');
    assert.equal(
        find(ui.document.body, (node) => node.className === 'pm-clip-live'),
        null
    );
    resetSceneForTests();
});

test('closing the dialog, or the save dialog, exports nothing and says nothing', async () => {
    const context = { exportVideo: () => assert.fail('nothing to export') };
    const closed = dialog({ context });
    await tick();
    closed.button('Cancel').dispatch('click');
    await closed.done;

    const picker = async () => {
        throw new DOMException('closed', 'AbortError');
    };
    const saved = dialog({ context, picker });
    await tick();
    await saved.ready();
    choose(saved, {});
    saved.button('Export').dispatch('click');
    await saved.done;
    assert.deepEqual(saved.status, []);
});

test('a preset the page has no file of, and an export that fails, are said in words', async () => {
    resetSceneForTests();
    const bundled = dialog();
    await tick();
    await bundled.ready();
    choose(bundled, {});
    bundled.button('Export').dispatch('click');
    await assert.rejects(
        bundled.done,
        (error) => error instanceof CommandRefused && /cannot be exported/.test(error.message)
    );

    notePresetFile('/presets/local_a.milk', 'a.milk', text('a'));
    presetSwitched('/presets/local_a.milk');
    for (const [error, message] of [
        [new ExportError('This device cannot draw that.'), /cannot draw that/],
        [new TypeError('x is undefined'), /could not be exported/],
    ]) {
        const ui = dialog({
            context: {
                exportVideo: async () => {
                    throw error;
                },
            },
        });
        await tick();
        await ui.ready();
        choose(ui, {});
        ui.button('Export').dispatch('click');
        await assert.rejects(ui.done, (refused) => refused instanceof CommandRefused && message.test(refused.message));
    }
    resetSceneForTests();
});

test('a file on disk is reported by name, a second export waits, Cancel stops the first', async () => {
    notePresetFile('/presets/local_a.milk', 'a.milk', text('a'));
    presetSwitched('/presets/local_a.milk');
    let finish;
    let signal;
    const context = {
        exportVideo: (options) => {
            signal = options.signal;
            return new Promise((resolve, reject) => {
                finish = resolve;
                signal.addEventListener('abort', () => reject(signal.reason));
            });
        },
    };
    const picker = async ({ suggestedName }) => ({ name: suggestedName });
    const run = async () => {
        finish = undefined;
        const ui = dialog({ context, picker });
        await tick();
        await ui.ready();
        choose(ui, {});
        ui.button('Export').dispatch('click');
        for (let i = 0; i < 50 && !finish; i += 1) await tick();
        return ui;
    };
    const first = await run();
    await assert.rejects(dialog({ context }).done, /already being exported/);
    finish({ blob: null });
    await first.done;
    assert.match(first.status[0][0], /^Saved projectM My preset/);

    const second = await run();
    second.button('Cancel').dispatch('click');
    await second.done;
    assert.equal(signal.aborted, true);
    assert.deepEqual(second.status, []);

    const third = await run();
    cancelExport();
    await third.done;
    resetSceneForTests();
});

test('the command opens the dialog once the engine runs', async () => {
    const { document } = createFakeDocument();
    const status = [];
    let ready = false;
    const clips = createClipHandlers({
        state: { recording: false, flashLimit: false, transparent: false, qValues: {} },
        params: {},
        getContext: () => ({ ready }),
        getPresetName: () => 'x',
        showStatus: (...args) => status.push(args),
        onChange() {},
        documentRef: document,
        windowRef: {},
    });
    await assert.rejects(clips.handlers.exportVideo(), CommandRefused);
    ready = true;
    // Node has no VideoEncoder: the reason ends up on the page, and the command itself is done.
    await clips.handlers.exportVideo();
    await tick();
    assert.match(status[0][0], /cannot encode video/);
    clips.dispose();
});
