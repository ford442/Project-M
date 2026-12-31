// Record Clip and Save Image: the recorder (html/projectm-recorder.ts), its sound
// (html/projectm-clip-audio.ts), and the shell's commands and cards
// (html/app-shell/clips.js, clips-ui.js). MediaRecorder, the canvas and Web Audio
// are fakes here; tests/wasm-smoke/record_clip.mjs records a real engine.

import assert from 'node:assert/strict';
import test from 'node:test';

import { CommandRefused } from '../../html/projectm-commands.js';
import { createClipHandlers } from '../../html/app-shell/clips.js';
import { formatBytes, formatClock } from '../../html/app-shell/cards.js';
import { CLIP_LENGTHS, createClipUi } from '../../html/app-shell/clips-ui.js';
import {
    connectMediaElement,
    disconnectMediaElement,
    findMutedMediaElement,
    isMediaElementMuted,
} from '../../html/projectm-audio-element-source.js';
import { clipAudioSource, openClipAudio } from '../../html/projectm-clip-audio.js';
import {
    feedPCMToModule,
    resetExternalPcmStateForTests,
    setExternalPcmTransport,
} from '../../html/projectm-external-pcm.js';
import {
    clipBitrate,
    clipFileName,
    clipLimitSeconds,
    ClipError,
    copySize,
    frameToPng,
    MAX_CLIP_SECONDS,
    pickClipMimeType,
    startClip,
    supportsClips,
    unpremultiply,
} from '../../html/projectm-recorder.js';
import { FakeElement, createFakeDocument } from './helpers/fake-dom.mjs';

/** Sets globals for the length of `body`. */
async function withGlobals(values, body) {
    const saved = Object.fromEntries(
        Object.keys(values).map((name) => [name, Object.getOwnPropertyDescriptor(globalThis, name)])
    );
    for (const [name, value] of Object.entries(values)) {
        Object.defineProperty(globalThis, name, { value, configurable: true, writable: true });
    }
    try {
        return await body();
    } finally {
        for (const [name, descriptor] of Object.entries(saved)) {
            if (descriptor) Object.defineProperty(globalThis, name, descriptor);
            else delete globalThis[name];
        }
    }
}

class FakeTrack {
    constructor(kind) {
        this.kind = kind;
        this.stopped = false;
    }
    stop() {
        this.stopped = true;
    }
}

class FakeStream {
    constructor(tracks) {
        this.tracks = tracks;
    }
    getTracks() {
        return this.tracks;
    }
    getVideoTracks() {
        return this.tracks.filter((track) => track.kind === 'video');
    }
    getAudioTracks() {
        return this.tracks.filter((track) => track.kind === 'audio');
    }
}

/** A MediaRecorder class that supports `types` and records its instances. */
function fakeRecorder(types, behavior = {}) {
    return class FakeRecorder {
        static instances = [];
        static isTypeSupported = (type) => types.includes(type);
        constructor(stream, options) {
            if (behavior.refuse) throw new Error('refused');
            this.stream = stream;
            this.options = options;
            this.mimeType = options.mimeType;
            this.state = 'inactive';
            FakeRecorder.instances.push(this);
        }
        start(timeslice) {
            if (behavior.startThrows) throw new Error('no');
            this.timeslice = timeslice;
            this.state = 'recording';
            queueMicrotask(() => this.onstart?.());
        }
        stop() {
            this.state = 'inactive';
            const bytes = behavior.empty ? [] : [1, 2, 3];
            queueMicrotask(() => {
                this.ondataavailable?.({ data: new Blob([new Uint8Array(bytes)]) });
                this.onstop?.();
            });
        }
    };
}

/** A document whose canvases draw nowhere but remember what was drawn. */
function canvasDocument() {
    const { document } = createFakeDocument();
    const canvases = [];
    const createElement = document.createElement;
    document.createElement = (tag) => {
        const element = createElement(tag);
        if (tag !== 'canvas') return element;
        const drawn = [];
        Object.assign(element, {
            drawn,
            getContext: (_, options) => ({
                options,
                fillRect() {},
                drawImage: (_source, ...rect) => drawn.push(rect),
                createImageData: (width, height) => ({ data: new Uint8ClampedArray(width * height * 4) }),
                putImageData: (image) => (element.pixels = image.data),
            }),
            captureStream: (fps) => {
                element.fps = fps;
                element.stream = new FakeStream([new FakeTrack('video')]);
                return element.stream;
            },
            toBlob: (callback, type) => callback(new Blob(['png'], { type })),
        });
        canvases.push(element);
        return element;
    };
    return { document, canvases };
}

const frames = { requestAnimationFrame: () => 7, cancelAnimationFrame() {} };
const engineCanvas = (width, height) => ({ width, height, captureStream() {} });

// ---- the format, the size, the name ------------------------------------------------------

test('the container is MP4 with H.264 where the browser can write it, else WebM', () => {
    const supports = (...types) => ({ isTypeSupported: (type) => types.includes(type) });
    const all = supports('video/mp4;codecs=avc1,mp4a.40.2', 'video/webm;codecs=vp8,opus', 'video/webm');
    assert.equal(pickClipMimeType(true, all), 'video/mp4;codecs=avc1,mp4a.40.2');
    assert.equal(
        pickClipMimeType(true, supports('video/webm;codecs=vp8,opus', 'video/webm')),
        'video/webm;codecs=vp8,opus'
    );
    assert.equal(pickClipMimeType(false, supports('video/mp4;codecs=avc1')), 'video/mp4;codecs=avc1');
    assert.equal(pickClipMimeType(true, supports('video/mp4;codecs=avc1')), null, 'H.264 alone is no format for sound');
    assert.equal(pickClipMimeType(true, undefined), null);
    assert.equal(supportsClips(undefined), false);
});

test('a clip keeps the canvas shape, on even sides, 1920 at most', () => {
    assert.deepEqual(copySize(1281, 721), { width: 1282, height: 722 });
    assert.deepEqual(copySize(3840, 2160), { width: 1920, height: 1080 });
    assert.deepEqual(copySize(1080, 2400), { width: 864, height: 1920 });
    assert.deepEqual(copySize(1, 1), { width: 2, height: 2 });
    assert.equal(clipBitrate(1920, 1080, 60), 12441600);
    assert.equal(clipBitrate(320, 180, 60), 4e6);
    assert.equal(clipLimitSeconds(undefined), MAX_CLIP_SECONDS);
    assert.equal(clipLimitSeconds(15), 15);
    assert.equal(clipLimitSeconds(1e9), MAX_CLIP_SECONDS);
});

test('the file is named after the preset, without what a file system refuses', () => {
    const date = new Date(2026, 11, 31, 8, 5, 9);
    assert.equal(clipFileName('Geiss: a/b*c.milk', 'mp4', date), 'projectM Geiss a b c 2026-12-31 08.05.09.mp4');
    assert.equal(clipFileName(undefined, 'png', date), 'projectM 2026-12-31 08.05.09.png');
});

// ---- recording ---------------------------------------------------------------------------

test('startClip() records a fixed-size copy and resolves with the file when stopped', async () => {
    const { document, canvases } = canvasDocument();
    const Recorder = fakeRecorder(['video/webm;codecs=vp8']);
    await withGlobals({ ...frames, MediaRecorder: Recorder, MediaStream: FakeStream }, async () => {
        const source = engineCanvas(801, 451);
        const recording = await startClip({ canvas: source, seconds: 30, documentRef: document });
        assert.equal(recording.hasAudio, false);
        assert.equal(recording.limitSeconds, 30);
        const [recorder] = Recorder.instances;
        assert.equal(recorder.options.mimeType, 'video/webm;codecs=vp8');
        assert.deepEqual([canvases[0].width, canvases[0].height, canvases[0].fps], [802, 452, 60]);
        assert.ok(recording.elapsedSeconds() >= 0);
        recording.stop();
        recording.stop();
        const clip = await recording.finished;
        assert.equal(clip.blob.size, 3);
        assert.deepEqual([clip.mimeType, clip.extension, clip.hasAudio], ['video/webm', 'webm', false]);
        assert.deepEqual([clip.width, clip.height], [802, 452]);
        assert.ok(canvases[0].stream.tracks[0].stopped, 'the capture is released');
    });
});

test('a clip stops by itself at its length', async () => {
    const { document } = canvasDocument();
    const Recorder = fakeRecorder(['video/webm']);
    await withGlobals({ ...frames, MediaRecorder: Recorder, MediaStream: FakeStream }, async () => {
        const recording = await startClip({ canvas: engineCanvas(64, 64), seconds: 1, documentRef: document });
        const clip = await recording.finished;
        assert.ok(clip.seconds >= 0.95 && clip.seconds < 2, `${clip.seconds}`);
    });
});

test('startClip() says why it cannot record', () =>
    withGlobals({ ...frames, MediaRecorder: undefined, MediaStream: FakeStream }, async () => {
        const { document } = canvasDocument();
        const start = (Recorder) => {
            globalThis.MediaRecorder = Recorder;
            return startClip({ canvas: engineCanvas(64, 64), documentRef: document });
        };
        const warn = console.warn;
        console.warn = () => {};
        try {
            await assert.rejects(start(undefined), { name: 'ClipError', code: 'unsupported' });
            await assert.rejects(start(fakeRecorder([])), { code: 'unsupported' });
            await assert.rejects(start(fakeRecorder(['video/webm'], { refuse: true })), { code: 'unsupported' });
            await assert.rejects(start(fakeRecorder(['video/webm'], { startThrows: true })), { code: 'failed' });
            const Empty = fakeRecorder(['video/webm'], { empty: true });
            const recording = await start(Empty);
            recording.stop();
            await assert.rejects(recording.finished, { code: 'empty' });
            const Broken = fakeRecorder(['video/webm'], { empty: true });
            const broken = await start(Broken);
            Broken.instances[0].onerror({ error: new Error('encoder') });
            await assert.rejects(broken.finished, { code: 'failed' });
        } finally {
            console.warn = warn;
        }
    }));

test('a saved picture has straight alpha, as a PNG needs', async () => {
    const opaque = new Uint8ClampedArray([1, 2, 3, 255]);
    assert.equal(unpremultiply(opaque), opaque, 'an opaque frame is not copied');
    const glass = new Uint8ClampedArray([64, 0, 0, 128, 9, 9, 9, 0]);
    assert.deepEqual([...unpremultiply(glass)], [128, 0, 0, 128, 0, 0, 0, 0]);
    const { document, canvases } = canvasDocument();
    const blob = await frameToPng({ width: 2, height: 1, data: glass, frameIndex: 0 }, document);
    assert.equal(blob.type, 'image/png');
    assert.deepEqual([...canvases[0].pixels], [128, 0, 0, 128, 0, 0, 0, 0]);
});

// ---- the sound ----------------------------------------------------------------------------

function fakeAudioContext(state = 'running') {
    const log = [];
    const context = {
        state,
        currentTime: 1,
        sampleRate: 48000,
        log,
        resume: async () => {},
        close: async () => log.push('close'),
        createMediaStreamDestination: () => ({ stream: new FakeStream([new FakeTrack('audio')]) }),
        createBuffer: (channels, length, rate) => {
            const data = Array.from({ length: channels }, () => new Float32Array(length));
            return { numberOfChannels: channels, duration: length / rate, getChannelData: (c) => data[c] };
        },
        createBufferSource: () => ({
            connect() {},
            start: (time) => log.push(['start', time]),
            stop: () => log.push('stop'),
        }),
        createMediaElementSource: () => ({ connect() {}, disconnect() {} }),
    };
    return context;
}

test('nothing playing gives no sound track; the worklet gives one, and lets go of it', async () => {
    assert.equal(clipAudioSource(), 'none');
    assert.equal(await openClipAudio(), null);
    const context = fakeAudioContext();
    const connected = new Set();
    const node = { context, connect: (to) => connected.add(to), disconnect: (from) => connected.delete(from) };
    await withGlobals({ projectMAudioContext_Global_Cpp: context, projectMWorkletNode_Global_Cpp: node }, async () => {
        assert.equal(clipAudioSource(), 'available');
        const audio = await openClipAudio();
        assert.equal(audio.track.kind, 'audio');
        assert.equal(connected.size, 1);
        audio.dispose();
        audio.dispose();
        assert.equal(connected.size, 0);
        assert.ok(audio.track.stopped);
        assert.deepEqual(context.log, [], "the page's own AudioContext stays open");
    });
});

test('an external player’s chunks are recorded back to back, in a context of their own', async () => {
    const fed = [];
    setExternalPcmTransport({ topology: 'worker', feedPcm: (samples) => fed.push(samples.length) });
    const context = fakeAudioContext();
    try {
        const chunk = () => feedPCMToModule(new Float32Array(960), 2, 48000);
        assert.equal(chunk(), true);
        assert.equal(clipAudioSource(), 'available', 'the page has no AudioContext, but a player is feeding it');
        const audio = await openClipAudio({
            audioContextCtor: function Ctor() {
                return context;
            },
        });
        chunk();
        chunk();
        assert.deepEqual(
            context.log.map(([, time]) => Number(time.toFixed(4))),
            [1.02, 1.03]
        );
        context.currentTime = 5;
        chunk();
        assert.equal(context.log.at(-1)[1], 5.02, 'after a pause it starts from now again');
        // Late chunks that arrive all at once: nothing sounds on top of what comes after it.
        context.currentTime = 10;
        // The fakes never end by themselves; a real one that has played is gone.
        context.log.length = 0;
        const burst = () => feedPCMToModule(new Float32Array(9600), 2, 48000);
        for (let i = 0; i < 4; i += 1) burst();
        assert.deepEqual(
            context.log.map((entry) => (entry === 'stop' ? entry : Number(entry[1].toFixed(4)))),
            ['stop', 10.02, 10.12, 10.22, 'stop', 'stop', 'stop', 10.02]
        );
        audio.dispose();
        chunk();
        assert.deepEqual(context.log.at(-1), 'close');
        assert.equal(fed.length, 9, 'the engine heard every chunk');
    } finally {
        setExternalPcmTransport(null);
        resetExternalPcmStateForTests();
    }
});

test('a playing element from another site without CORS is reported as blocked', async () => {
    const element = (over) => ({ crossOrigin: null, srcObject: null, currentSrc: '', src: '', paused: false, ...over });
    const page = 'https://page.test';
    assert.equal(isMediaElementMuted(element({ currentSrc: 'https://radio.test/live' }), page), true);
    assert.equal(isMediaElementMuted(element({ currentSrc: 'https://radio.test/live', crossOrigin: '' }), page), false);
    assert.equal(isMediaElementMuted(element({ src: '/songs/a.mp3' }), page), false);
    assert.equal(isMediaElementMuted(element({ currentSrc: 'blob:https://page.test/1' }), page), false);
    assert.equal(isMediaElementMuted(element({ srcObject: {}, currentSrc: 'https://radio.test/live' }), page), false);
    assert.equal(isMediaElementMuted(element({}), page), false);

    const radio = element({ currentSrc: 'https://radio.test/live' });
    const context = fakeAudioContext();
    connectMediaElement(radio, { audioContext: context, workletNode: {} });
    try {
        assert.equal(findMutedMediaElement(page), radio);
        await withGlobals({ location: { origin: page } }, async () => {
            assert.equal(clipAudioSource(), 'blocked');
            assert.equal(await openClipAudio(), null);
        });
        radio.paused = true;
        assert.equal(findMutedMediaElement(page), null, 'a paused one is not what is playing');
    } finally {
        disconnectMediaElement(radio);
    }
    radio.paused = false;
    assert.equal(findMutedMediaElement(page), null, 'nor is a disconnected one');
});

test('a sound the browser does not let run is no sound', async () => {
    setExternalPcmTransport({ topology: 'worker', feedPcm() {} });
    const context = fakeAudioContext('suspended');
    try {
        feedPCMToModule(new Float32Array(960), 2, 48000);
        const audioContextCtor = function Ctor() {
            return context;
        };
        assert.equal(await openClipAudio({ audioContextCtor }), null);
        assert.deepEqual(context.log, ['close']);
    } finally {
        setExternalPcmTransport(null);
        resetExternalPcmStateForTests();
    }
});

// ---- the commands -----------------------------------------------------------------------------

/** Handlers over a fake recorder and UI. */
function clipFixture({ silent = true, chosen = 30, hasAudio = true, onLoadUi = () => {} } = {}) {
    const log = [];
    const { document } = createFakeDocument();
    document.querySelectorAll = () => [];
    let finish;
    const recording = {
        finished: new Promise((resolve, reject) => (finish = { resolve, reject })),
        hasAudio,
        limitSeconds: 15,
        elapsedSeconds: () => 1,
        stop: () => {
            log.push('stop');
            finish.resolve({ extension: 'mp4', blob: new Blob(['x']) });
        },
    };
    const state = { recording: false };
    const context = { ready: true, canvas: {}, captureFrame: async () => ({ width: 1, height: 1, data: [] }) };
    const clips = createClipHandlers({
        state,
        getContext: () => context,
        getPresetName: () => 'Swirl',
        showStatus: (message) => log.push(['status', message]),
        onChange: () => log.push(['change', state.recording]),
        documentRef: document,
        windowRef: {},
        loadRecorder: async () => ({
            supportsClips: () => true,
            startClip: async (options) => {
                log.push(['start', options.seconds, options.audio]);
                return recording;
            },
            frameToPng: async () => new Blob(['png']),
            clipFileName: (name, extension) => `${name}.${extension}`,
        }),
        loadUi: async () => (
            onLoadUi(),
            {
                createClipUi: () => ({
                    chooseLength: async () => (log.push('choose'), chosen),
                    askSilentClip: async () => (log.push('ask'), silent),
                    showRecording: () => log.push('live'),
                    hideRecording: () => log.push('hide'),
                    showResult: (_, name) => log.push(['result', name]),
                    download: (_, name) => log.push(['download', name]),
                    dispose: () => log.push('dispose'),
                }),
            }
        ),
    });
    return { ...clips, log, state, context, finish };
}

/** Runs with a page whose worklet is playing (so clipAudioSource() is 'available'). */
const whilePlaying = (body) => {
    const context = fakeAudioContext();
    return withGlobals({ projectMAudioContext_Global_Cpp: context, projectMWorkletNode_Global_Cpp: { context } }, body);
};
const settle = () => new Promise((resolve) => setTimeout(resolve, 5));

test('recordClip starts with the length it is given, and a second run stops it', () =>
    whilePlaying(async () => {
        const { handlers, log, state } = clipFixture();
        await handlers.recordClip(15);
        assert.equal(state.recording, true);
        assert.deepEqual(log, [['start', 15, true], 'live']);
        await handlers.recordClip(15);
        await settle();
        assert.deepEqual(log.slice(2), ['stop', ['result', 'Swirl.mp4'], 'hide', ['change', false]]);
        assert.equal(state.recording, false);
    }));

test('a clip that got no sound although something plays says so', () =>
    whilePlaying(async () => {
        const { handlers, log } = clipFixture({ hasAudio: false });
        await handlers.recordClip('15');
        assert.match(log.at(-1)[1], /did not let this clip have sound/);
    }));

test('a page that closes while the cards load gets no card', async () => {
    let fixture;
    fixture = clipFixture({ onLoadUi: () => fixture.dispose() });
    await assert.rejects(fixture.handlers.recordClip(), CommandRefused);
    assert.equal(fixture.log.includes('choose'), false);
});

test('without a length the page asks; closing the question records nothing', () =>
    whilePlaying(async () => {
        const asked = clipFixture({ chosen: 0 });
        await asked.handlers.recordClip(undefined);
        assert.deepEqual(asked.log, ['choose', ['start', undefined, true], 'live'], '0 is until stopped');
        const closed = clipFixture({ chosen: null });
        await closed.handlers.recordClip(undefined);
        assert.deepEqual(closed.log, ['choose']);
        assert.equal(closed.state.recording, false);
    }));

test('a clip of silence says so', async () => {
    const { handlers, log } = clipFixture();
    await handlers.recordClip(15);
    assert.deepEqual(log.slice(0, 2), [['start', 15, false], 'live']);
    assert.match(log[2][1], /no sound/);
});

test('a source whose sound cannot be recorded is offered as a silent clip', async () => {
    const radio = { crossOrigin: null, currentSrc: 'https://radio.test/live', paused: false };
    connectMediaElement(radio, { audioContext: fakeAudioContext(), workletNode: {} });
    try {
        await withGlobals({ location: { origin: 'https://page.test' } }, async () => {
            const no = clipFixture({ silent: false });
            await no.handlers.recordClip(15);
            assert.deepEqual(no.log, ['ask']);
            const yes = clipFixture();
            await yes.handlers.recordClip(15);
            assert.deepEqual(yes.log, ['ask', ['start', 15, false], 'live']);
        });
    } finally {
        disconnectMediaElement(radio);
    }
});

test('a recording that fails is reported, and the page is ready for the next', () =>
    whilePlaying(async () => {
        const { handlers, log, state, finish } = clipFixture();
        await handlers.recordClip(15);
        finish.reject(new ClipError('failed', 'The browser stopped recording because of an error.'));
        await settle();
        assert.deepEqual(log.slice(2), [
            ['status', 'The browser stopped recording because of an error.'],
            'hide',
            ['change', false],
        ]);
        assert.equal(state.recording, false);
    }));

test('both commands wait for the engine; saveImage downloads a PNG named after the preset', async () => {
    const { handlers, log, context, dispose } = clipFixture();
    context.ready = false;
    await assert.rejects(handlers.recordClip(15), CommandRefused);
    await assert.rejects(handlers.saveImage(), CommandRefused);
    context.ready = true;
    log.length = 0;
    await handlers.saveImage();
    assert.deepEqual(log, [['download', 'Swirl.png']]);
    context.captureFrame = async () => {
        throw new Error('lost');
    };
    const warn = console.warn;
    console.warn = () => {};
    await assert.rejects(handlers.saveImage(), /could not be saved/);
    console.warn = warn;
    dispose();
    dispose();
    assert.equal(log.at(-1), 'dispose');
});

// ---- the cards ----------------------------------------------------------------------------------

/** Every element under `root`, depth first. */
const walk = (root) => root.children.flatMap((child) => [child, ...walk(child)]);

function uiFixture(navigator = {}) {
    const { document } = createFakeDocument();
    const urls = new Set();
    const windowRef = {
        navigator,
        URL: {
            createObjectURL: () => {
                urls.add('blob:1');
                return 'blob:1';
            },
            revokeObjectURL: (url) => urls.delete(url),
        },
    };
    const ui = createClipUi({ documentRef: document, windowRef });
    const press = (text) =>
        walk(document.body)
            .find((node) => node.textContent === text)
            .dispatch('click');
    const card = () => document.body.children.find((node) => node.getAttribute('role') === 'dialog');
    return { ui, document, press, card, urls };
}

test('the length chooser answers with the picked length, or null when it is closed', async () => {
    const { ui, press, card } = uiFixture();
    const picked = ui.chooseLength();
    assert.deepEqual(
        CLIP_LENGTHS.map(({ seconds }) => seconds),
        [15, 30, 60, 0]
    );
    press('60 s');
    assert.equal(await picked, 60);
    assert.equal(card(), undefined, 'the card is gone');
    const closed = ui.chooseLength();
    let stopped = false;
    card().dispatch('keydown', { key: 'Escape', stopPropagation: () => (stopped = true) });
    assert.equal(await closed, null);
    assert.ok(stopped, 'the page does not see Escape as its own shortcut');
    const silent = ui.askSilentClip();
    press('Record without sound');
    assert.equal(await silent, true);
    const cancel = ui.askSilentClip();
    press('Cancel');
    assert.equal(await cancel, false);
});

test('the finished clip is previewed, downloaded, shared where the browser can, and released', () => {
    const clip = {
        blob: new Blob(['x'.repeat(2_000_000)]),
        mimeType: 'video/mp4',
        extension: 'mp4',
        seconds: 15.2,
        width: 1920,
        height: 1080,
        hasAudio: false,
    };
    const shared = [];
    const { ui, document, press, card, urls } = uiFixture({
        canShare: ({ files }) => files[0].type === 'video/mp4',
        share: async ({ files }) => shared.push(files[0].name),
    });
    ui.showResult(clip, 'a.mp4');
    const link = walk(card()).find((node) => node.textContent === 'Download');
    assert.deepEqual([link.href, link.download, link.focused], ['blob:1', 'a.mp4', true]);
    assert.ok(walk(card()).some((node) => node.textContent === '0:15 · 1920 × 1080 · MP4 · 2.0 MB · no sound'));
    press('Share');
    assert.deepEqual(shared, ['a.mp4']);
    press('Close');
    assert.equal(urls.size, 0, 'the preview is released');

    const plain = uiFixture();
    plain.ui.showResult({ ...clip, hasAudio: true }, 'a.mp4');
    assert.equal(
        walk(plain.card()).some((node) => node.textContent === 'Share'),
        false
    );
    plain.ui.dispose();
    assert.equal(plain.document.body.children.length, 0);
    assert.equal(document.body.children.length, 0);
});

test('while recording there is a dot, the time and Stop', () => {
    const { ui, document, press } = uiFixture();
    let stopped = false;
    ui.showRecording({ elapsedSeconds: () => 65, limitSeconds: 600, stop: () => (stopped = true) });
    assert.ok(walk(document.body).some((node) => node.textContent === '1:05 / 10:00'));
    press('Stop');
    assert.ok(stopped);
    ui.hideRecording();
    assert.equal(document.body.children.length, 0);
    assert.equal(formatClock(-1), '0:00');
    assert.equal(formatBytes(1500), '2 kB');
});

test('download() clicks a link and takes it away again', () => {
    const { ui, document } = uiFixture();
    let clicked = 0;
    FakeElement.prototype.click = function click() {
        clicked += 1;
    };
    try {
        ui.download(new Blob(['x']), 'a.png');
    } finally {
        delete FakeElement.prototype.click;
    }
    assert.equal(clicked, 1);
    assert.equal(document.body.children.length, 0);
    ui.dispose();
});
