// Replay links (docs/HOST_LAYER.md "Replay links"): what the page knows about the
// preset on screen (html/projectm-scene.js), the link Copy Link writes and what a
// page opened with one does (html/app-shell/replay.js, clips.js). The engine half
// and a real clipboard are tests/wasm-smoke/replay_link.mjs.

import assert from 'node:assert/strict';
import { afterEach, test } from 'node:test';

import { createClipHandlers } from '../../html/app-shell/clips.js';
import { createClipUi } from '../../html/app-shell/clips-ui.js';
import { buildReplayLink, openReplay } from '../../html/app-shell/replay.js';
import { CommandRefused } from '../../html/projectm-commands.js';
import { buildQuery, resolveParams } from '../../html/projectm-params.js';
import {
    currentScene,
    linkableUrl,
    loadSeededPreset,
    notePresetUrl,
    presetNameOf,
    presetSwitched,
    resetSceneForTests,
    seedFor,
    seedPresetLoad,
    unlinkableReason,
} from '../../html/projectm-scene.js';
import { getCurrentSong, getSongPosition, loadWavBytesIntoWorklet } from '../../html/projectm-worklet-playback.js';
import { createFakeDocument } from './helpers/fake-dom.mjs';

const PAGE = 'https://projectm.test/app/projectm-core.html?old=1#x';
const page = (extra = {}) => ({ location: { href: PAGE, search: '' }, navigator: {}, ...extra });
const quiet = { flashLimit: false, transparent: false, qValues: {} };

afterEach(() => {
    resetSceneForTests();
    for (const name of ['projectMAudioContext_Global_Cpp', 'projectMWorkletNode_Global_Cpp', 'projectMSongLoadState'])
        delete globalThis[name];
});

function show(vfsPath, url, seed) {
    if (url) notePresetUrl(vfsPath, url, 'Swirl.milk');
    if (seed !== undefined) seedPresetLoad(vfsPath, seed);
    presetSwitched(vfsPath);
}

test('the scene is what the engine switched to, with the seed of that load only', () => {
    assert.equal(currentScene(), null);
    show('/presets/a.milk', 'https://projectm.test/a.milk', 7);
    assert.deepEqual(currentScene(), { vfsPath: '/presets/a.milk', url: 'https://projectm.test/a.milk', seed: 7 });
    assert.equal(presetNameOf('/presets/a.milk'), 'Swirl.milk');

    // A load still on its way does not change what is on screen; the engine's own switches have no seed.
    const pending = seedPresetLoad('/presets/b.milk');
    assert.ok(Number.isInteger(pending) && pending >= 0 && pending < 2 ** 32);
    presetSwitched('/presets/a.milk');
    assert.deepEqual(currentScene(), { vfsPath: '/presets/a.milk', url: 'https://projectm.test/a.milk', seed: null });
    presetSwitched('/presets/b.milk');
    assert.equal(currentScene().seed, pending);
    assert.equal(currentScene().url, null);
});

test('a main-thread load is seeded when the bundle can, and loads either way', () => {
    const calls = [];
    const module = { ccall: (name, _, __, args) => calls.push([name, ...args]) };
    loadSeededPreset(module, '/presets/a.milk');
    module._set_next_preset_seed = (seed) => calls.push(['seed', seed]);
    loadSeededPreset(module, '/presets/a.milk');
    presetSwitched('/presets/a.milk');
    assert.deepEqual(calls, [
        ['load_preset_file', '/presets/a.milk'],
        ['seed', currentScene().seed],
        ['load_preset_file', '/presets/a.milk'],
    ]);
});

test('links name this site, the preset library and the preset API in use, nothing else', () => {
    assert.equal(linkableUrl('/a.milk', PAGE), 'https://projectm.test/a.milk');
    assert.equal(linkableUrl('https://storage.noahcohn.com/a.milk', PAGE), 'https://storage.noahcohn.com/a.milk');
    assert.equal(linkableUrl('https://api.test/a.milk', PAGE), null);
    assert.equal(linkableUrl('https://api.test/a.milk', PAGE, 'https://api.test/v1'), 'https://api.test/a.milk');
    for (const bad of ['javascript:alert(1)', 'data:text/plain,x', 'http://[', '//evil.test/a.milk'])
        assert.equal(linkableUrl(bad, PAGE), null, bad);
});

test('a preset that cannot be linked says why', () => {
    assert.match(unlinkableReason(PAGE), /No preset/);
    show('/presets/local_mine.milk');
    assert.match(unlinkableReason(PAGE), /on your disk/);
    show('/presets/bundled.milk');
    assert.match(unlinkableReason(PAGE), /no address/);
    show('/presets/x.milk', 'https://elsewhere.test/x.milk');
    assert.match(unlinkableReason(PAGE), /links do not open/);
    show('/presets/y.milk', '/y.milk');
    // Resolved against the page the test does not have: localhost, so not this page's site.
    assert.notEqual(unlinkableReason(PAGE), null);
});

test('buildQuery only writes what the page that opens it will read back', () => {
    const query = buildQuery({
        seed: 4294967295,
        flashLimit: true,
        qvars: '1:0.5,8:1',
        replay: '/a b.milk',
        bpm: undefined,
    });
    const back = resolveParams(query, null);
    assert.deepEqual(
        [back.seed, back.flashLimit, back.qvars, back.replay, back.explicit.includes('bpm')],
        [4294967295, true, '1:0.5,8:1', '/a b.milk', false]
    );
    assert.throws(() => buildQuery({ seed: -1 }), RangeError);
    assert.throws(() => buildQuery({ qvars: '9:0.5' }), RangeError);
});

test('the link carries the preset, its seed and the visual settings, and drops the rest of the URL', async () => {
    show('/presets/a.milk', 'https://projectm.test/app/a%20b.milk', 9);
    const { url, note } = await buildReplayLink({
        params: resolveParams('aa=1&renderWorker=0&lineScale=2', null),
        state: { flashLimit: true, transparent: true, switchOnBars: true, qValues: { q1: 0.5, q3: 0.33333 } },
        windowRef: page(),
    });
    const link = new URL(url);
    assert.equal(link.origin + link.pathname + link.hash, 'https://projectm.test/app/projectm-core.html');
    assert.deepEqual(Object.fromEntries(link.searchParams), {
        replay: '/app/a%20b.milk',
        seed: '9',
        aa: '1',
        lineScale: '2',
        transparent: '1',
        switchOn: 'bars',
        flashLimit: '1',
        qvars: '1:0.5,3:0.3333',
    });
    assert.match(note, /not match frame for frame/);
    show('/presets/local_mine.milk');
    await assert.rejects(buildReplayLink({ params: resolveParams('', null), state: quiet, windowRef: page() }), /disk/);
});

test('the link says what the page does now, not what it was opened with', async () => {
    show('/presets/a.milk', 'https://projectm.test/a.milk');
    const query = async (search, state) => {
        const params = resolveParams(search, null);
        const { url } = await buildReplayLink({ params, state: { ...quiet, ...state }, windowRef: page() });
        return new URL(url).searchParams;
    };
    // The remote went from bars to the timer, which is the default and needs no word.
    assert.equal((await query('switchOn=bars', { switchOnBars: false })).get('switchOn'), null);
    assert.equal((await query('switchOn=section', { switchOnBars: false })).get('switchOn'), 'section');
    assert.equal((await query('mode=weeks_on_fire', {})).get('mode'), 'weeks_on_fire');
});

test('two presets with one file name, and one loaded twice, keep their own address and seed', () => {
    show('/presets/url_shared.milk', 'https://projectm.test/a/shared.milk', 1);
    // The next one is on its way under the same path; the picture is still the first.
    notePresetUrl('/presets/url_shared.milk', 'https://projectm.test/b/shared.milk');
    seedPresetLoad('/presets/url_shared.milk', 2);
    assert.deepEqual([currentScene().url, currentScene().seed], ['https://projectm.test/a/shared.milk', 1]);
    presetSwitched('/presets/url_shared.milk');
    assert.deepEqual([currentScene().url, currentScene().seed], ['https://projectm.test/b/shared.milk', 2]);

    // Loaded again before the first switch was announced: the last word is the last load's.
    seedPresetLoad('/presets/c.milk', 3);
    seedPresetLoad('/presets/c.milk', 4);
    presetSwitched('/presets/c.milk');
    presetSwitched('/presets/c.milk');
    assert.equal(currentScene().seed, 4);
    presetSwitched('/presets/c.milk');
    assert.equal(currentScene().seed, null, 'a switch nobody loaded has no seed');
});

test('a bundle that cannot seed a load leaves the seed unknown', () => {
    assert.equal(seedFor({ supports: () => false }, '/presets/d.milk'), undefined);
    presetSwitched('/presets/d.milk');
    assert.equal(currentScene().seed, null);
    assert.equal(seedFor({ supports: (name) => name === 'setNextPresetSeed' }, '/presets/d.milk', 6), 6);
});

test('a page on another preset API names it in the link', async () => {
    show('/presets/a.milk', 'https://api.test/a.milk');
    const windowRef = page({ PROJECTM_PRESET_API_BASE: 'https://api.test/v1' });
    const { url } = await buildReplayLink({ params: resolveParams('', null), state: quiet, windowRef });
    const query = Object.fromEntries(new URL(url).searchParams);
    assert.deepEqual(query, {
        replay: 'https://api.test/a.milk',
        presetApi: 'https://api.test/v1',
        aa: '0',
        transparent: '0',
    });
});

/** The shared worklet, answering position requests with `seconds` (or not at all). */
function fakeWorklet(seconds) {
    const listeners = new Set();
    const posted = [];
    const port = {
        addEventListener: (_, listener) => listeners.add(listener),
        removeEventListener: (_, listener) => listeners.delete(listener),
        postMessage(message) {
            posted.push(message);
            if (message.type !== 'getPlayhead' || seconds === undefined) return;
            for (const listener of [...listeners]) {
                listener({ data: { type: 'playhead', requestId: message.requestId + 1, seconds: 99 } });
                listener({ data: { type: 'playhead', requestId: message.requestId, seconds } });
            }
        },
    };
    globalThis.projectMAudioContext_Global_Cpp = {
        state: 'running',
        resume: async () => {},
        decodeAudioData: async () => ({
            sampleRate: 100,
            length: 1000,
            duration: 10,
            numberOfChannels: 1,
            getChannelData: () => new Float32Array(1000),
        }),
    };
    globalThis.projectMWorkletNode_Global_Cpp = { port };
    return { posted, listeners };
}

test('the song goes into the link with its position, unless it is not on the web', async () => {
    show('/presets/a.milk', 'https://projectm.test/a.milk');
    const { posted, listeners } = fakeWorklet(12.34);
    await loadWavBytesIntoWorklet(new Uint8Array(4), true, true, {
        url: 'https://projectm.test/s/1.flac',
        startAt: 2.5,
    });
    assert.equal(posted[0].startFrame, 250);
    const make = () => buildReplayLink({ params: resolveParams('', null), state: quiet, windowRef: page() });
    const query = new URL((await make()).url).searchParams;
    assert.deepEqual([query.get('song'), query.get('songAt')], ['/s/1.flac', '12.3']);
    assert.equal(listeners.size, 0);

    await loadWavBytesIntoWorklet(new Uint8Array(4));
    assert.deepEqual(getCurrentSong(), { url: null });
    const local = await make();
    assert.equal(new URL(local.url).searchParams.has('song'), false);
    assert.match(local.note, /The song is not in it/);

    // A processor that never answers is a song at no known position, not a hang.
    const mute = fakeWorklet(undefined);
    assert.equal(await getSongPosition(5), null);
    assert.equal(mute.listeners.size, 0);
});

/** Runs openReplay() on a fake context; `fetched` answers its one request. */
async function open(search, { ok = true, current = () => true, setEvalVar = async () => true, works = true } = {}) {
    const log = [];
    const savedFetch = globalThis.fetch;
    globalThis.fetch = async (url) => {
        log.push(['fetch', String(url)]);
        return { ok, status: ok ? 200 : 404, arrayBuffer: async () => new ArrayBuffer(3) };
    };
    const state = { flashLimit: false, transparent: false, qValues: {} };
    try {
        const opened = await openReplay({
            context: {
                transport: {
                    supports: () => true,
                    writePreset: (path, bytes, mode, seed) => {
                        log.push([path, bytes.byteLength, mode, seed]);
                        if (works) presetSwitched(path);
                    },
                    call: async (name) => Number(name === 'presetSwitchFailed' && !works),
                },
                setEvalVar,
            },
            params: resolveParams(search, null),
            state,
            windowRef: page(),
            showStatus: (message) => log.push(['status', message]),
            offerSong: (name, seconds) => log.push(['song', name, seconds]),
            isCurrent: current,
        });
        return { opened, log, state };
    } finally {
        globalThis.fetch = savedFetch;
    }
}

test('opening a link loads the preset with its seed, sets the sliders and offers the song', async () => {
    const { opened, log, state } = await open(
        'replay=/p/a%2520b.milk&seed=9&qvars=1:0.5&song=/s/my%2520song.flac&songAt=61'
    );
    assert.equal(opened, true);
    assert.deepEqual(log, [
        ['fetch', 'https://projectm.test/p/a%20b.milk'],
        ['/presets/url_a_20b.milk', 3, 'load-hard', 9],
        ['song', 'my song.flac', 61],
    ]);
    assert.deepEqual(state.qValues, { q1: 0.5 });
    assert.deepEqual([currentScene().url, currentScene().seed], ['https://projectm.test/p/a%20b.milk', 9]);
    assert.equal(presetNameOf('/presets/url_a_20b.milk'), 'a b.milk');
});

test('a link that cannot be opened says so and leaves the page to its usual start', async () => {
    const foreign = await open('replay=https://evil.test/a.milk');
    assert.equal(foreign.opened, false);
    assert.deepEqual(
        foreign.log.map(([what]) => what),
        ['status']
    );
    const missing = await open('replay=/a.milk', { ok: false });
    assert.equal(missing.opened, false);
    assert.match(missing.log.at(-1)[1], /could not be loaded/);
    // Fetched, but the engine cannot run it.
    const broken = await open('replay=/broken.milk', { works: false });
    assert.equal(broken.opened, false);
    assert.match(broken.log.at(-1)[1], /does not work here/);
    // The page went away while the preset was on its way: nothing is written, nobody is told.
    const gone = await open('replay=/a.milk', { current: () => false });
    assert.deepEqual([gone.opened, gone.log.length], [false, 1]);
    // An older engine has no sliders; the preset still plays. A foreign song is not offered.
    const old = await open('replay=/a.milk&qvars=1:1&song=https://evil.test/s.mp3', {
        setEvalVar: async () => {
            throw new Error('no eval_set');
        },
    });
    assert.deepEqual([old.opened, old.state.qValues, old.log.length], [true, {}, 2]);
});

/** The commands of clips.js on a page with a Copy Link button. */
function linkPage(clipboard) {
    const log = [];
    const attributes = { title: 'Copy a link (C)' };
    const button = {
        getAttribute: (name) => attributes[name] ?? null,
        setAttribute: (name, value) => (attributes[name] = value),
    };
    const clips = createClipHandlers({
        state: { recording: false, ...quiet },
        params: resolveParams('', null),
        getContext: () => null,
        getPresetName: () => 'x',
        showStatus: (message) => log.push(message),
        onChange: () => {},
        documentRef: { querySelectorAll: () => [button] },
        windowRef: page({ navigator: { clipboard } }),
        loadUi: async () => ({ createClipUi: () => ({ showLink: (url) => log.push(['card', url]), dispose() {} }) }),
    });
    return { ...clips, log, attributes };
}

test('Copy Link writes the clipboard, or shows the link when the browser refuses', async () => {
    const written = [];
    const copy = linkPage({ writeText: async (text) => written.push(text) });
    copy.refreshLinkButton();
    assert.equal(copy.attributes['aria-disabled'], 'true');
    assert.match(copy.attributes.title, /No preset/);
    await assert.rejects(copy.handlers.copyLink(), CommandRefused);

    show('/presets/a.milk', 'https://projectm.test/a.milk', 1);
    copy.refreshLinkButton();
    assert.deepEqual([copy.attributes['aria-disabled'], copy.attributes.title], ['false', 'Copy a link (C)']);
    await copy.handlers.copyLink();
    const link = 'https://projectm.test/app/projectm-core.html?replay=%2Fa.milk&seed=1&aa=0&transparent=0';
    assert.deepEqual(written, [link]);
    assert.match(copy.log.at(-1), /^Link copied/);

    const refused = linkPage({
        writeText: async () => {
            throw new Error('NotAllowedError');
        },
    });
    await refused.handlers.copyLink();
    assert.deepEqual(refused.log, [['card', link]]);
});

test('Copy Link hands the clipboard a promise while the click still counts', async () => {
    const items = [];
    globalThis.ClipboardItem = class {
        constructor(types) {
            this.types = types;
        }
    };
    try {
        show('/presets/a.milk', 'https://projectm.test/a.milk', 1);
        const copy = linkPage({
            write: async ([item]) => items.push(await (await item.types['text/plain']).text()),
        });
        await copy.handlers.copyLink();
        assert.match(items[0], /seed=1&/);
    } finally {
        delete globalThis.ClipboardItem;
    }
});

test('the song card plays on click, and the link card holds the link', () => {
    const { document } = createFakeDocument();
    const ui = createClipUi({ documentRef: document, windowRef: {} });
    const cards = () => document.body.children.filter((node) => node.className === 'pm-clip-card');
    const inside = (node, test) =>
        [...node.children].flatMap((child) => [...(test(child) ? [child] : []), ...inside(child, test)]);
    let played = 0;
    ui.offerSong('song.flac', 75, async () => {
        played += 1;
    });
    const play = inside(cards()[0], (node) => node.textContent === 'Play from 1:15')[0];
    play.dispatch('click');
    assert.deepEqual([played, cards().length], [1, 0]);

    ui.showLink('https://projectm.test/?replay=a');
    assert.equal(
        inside(cards()[0], (node) => node.className === 'pm-clip-link')[0].value,
        'https://projectm.test/?replay=a'
    );
    ui.dispose();
});
