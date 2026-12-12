// Run with: node --test tests/web/projectm-song-loader.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import {
    BROWSER_DECODE_EXTENSIONS,
    MOD_EXTENSIONS,
    classifySongUrl,
    createSongChannel,
    installSongLoaderInterceptor,
    isWorkletCatalogSong,
    parseSongDirectoryListing,
    routeSongUrl,
    songExtension,
    wrapSongChannel,
    openLegacyFlacDecoder,
    bridgedFlacPlayerUrl,
    parseSongManifest,
    scanSongCatalog,
} from '../../html/projectm-song-loader.js';
import { FLAC_PLAYER_SHELL_REV } from '../../html/projectm-audio-player.js';

test('songExtension extracts extension from URLs', () => {
    assert.equal(songExtension('https://example.com/songs/track.MP3'), '.mp3');
    assert.equal(songExtension('https://example.com/a.flac?x=1'), '.flac');
    assert.equal(songExtension('https://example.com/mod/Demo.XM'), '.xm');
});

test('classifySongUrl buckets formats', () => {
    assert.equal(classifySongUrl('https://x/song.mp3'), 'browser');
    assert.equal(classifySongUrl('https://x/song.wav'), 'browser');
    assert.equal(classifySongUrl('https://x/song.flac'), 'flac');
    assert.equal(classifySongUrl('https://x/song.xm'), 'mod');
    assert.equal(classifySongUrl('https://x/song'), 'unknown');
});

test('createSongChannel routes browser formats away from the sng channel', async () => {
    const posts = [];
    let fetchCalled = false;

    class FakeBroadcastChannel {
        constructor(name) {
            this.name = name;
        }
        postMessage(data) {
            posts.push({ channel: this.name, data });
        }
        addEventListener() {}
        close() {}
    }

    const previousBC = globalThis.BroadcastChannel;
    const previousFetch = globalThis.fetch;
    const previousEnsure = globalThis.projectMWorkletNode_Global_Cpp;

    globalThis.BroadcastChannel = FakeBroadcastChannel;
    globalThis.projectMWorkletNode_Global_Cpp = {};
    globalThis.fetch = async () => {
        fetchCalled = true;
        return {
            ok: true,
            async arrayBuffer() {
                return new ArrayBuffer(8);
            },
        };
    };

    const decodeCalls = [];
    globalThis.projectMAudioContext_Global_Cpp = {
        state: 'running',
        decodeAudioData(buf) {
            decodeCalls.push(buf.byteLength);
            return Promise.resolve({
                duration: 1,
                sampleRate: 44100,
                numberOfChannels: 1,
                getChannelData() {
                    return new Float32Array(1024);
                },
            });
        },
    };
    globalThis.projectMWorkletNode_Global_Cpp = {
        port: { postMessage() {} },
    };

    delete globalThis.__projectMSongLoaderInstalled;
    installSongLoaderInterceptor();
    assert.equal(
        globalThis.BroadcastChannel,
        FakeBroadcastChannel,
        'installing the song loader must not replace the page\'s BroadcastChannel',
    );

    const sng = createSongChannel('sng');
    sng.postMessage({ data: 'https://example.com/demo.mp3' });

    await new Promise((resolve) => setTimeout(resolve, 20));

    assert.equal(posts.length, 0, 'mp3 should not be forwarded to FLAC decoder');
    assert.equal(fetchCalled, true);
    assert.equal(decodeCalls.length, 1);

    fetchCalled = false;
    const sngFlac = createSongChannel('sng');
    sngFlac.postMessage({ data: 'https://example.com/demo.flac' });
    await new Promise((resolve) => setTimeout(resolve, 20));
    assert.equal(posts.length, 0, 'flac should play via worklet, not ./flac/ sng');
    assert.equal(fetchCalled, true);
    assert.equal(decodeCalls.length, 2);

    globalThis.BroadcastChannel = previousBC;
    globalThis.fetch = previousFetch;
    if (previousEnsure) {
        globalThis.projectMWorkletNode_Global_Cpp = previousEnsure;
    } else {
        delete globalThis.projectMWorkletNode_Global_Cpp;
    }
    delete globalThis.__projectMSongLoaderInstalled;
    delete globalThis.projectMAudioContext_Global_Cpp;
});

test('wrapSongChannel leaves other channels, and non-URL payloads, alone', () => {
    const posts = [];
    const channel = (name) => ({
        name,
        postMessage(data) { posts.push({ channel: name, data }); },
    });

    const other = channel('projectm-audio');
    const original = other.postMessage;
    assert.equal(wrapSongChannel('projectm-audio', other), other);
    assert.equal(other.postMessage, original, 'only the sng channel is wrapped');

    // A post on 'sng' that carries no URL is not a song request: it goes straight through.
    const sng = wrapSongChannel('sng', channel('sng'));
    sng.postMessage({ data: 42 });
    sng.postMessage({ note: 'hello' });
    assert.deepEqual(posts, [
        { channel: 'sng', data: { data: 42 } },
        { channel: 'sng', data: { note: 'hello' } },
    ]);
});

test('createSongChannel names its failure when there is no BroadcastChannel', () => {
    const previous = globalThis.BroadcastChannel;
    try {
        delete globalThis.BroadcastChannel;
        assert.throws(() => createSongChannel('sng'), /BroadcastChannel is not available/);
    } finally {
        globalThis.BroadcastChannel = previous;
    }
});

test('routeSongUrl decodes flac via worklet fetch path', async () => {
    const previousFetch = globalThis.fetch;
    const posts = [];
    class FakeBroadcastChannel {
        constructor(name) {
            this.name = name;
        }
        postMessage(data) {
            posts.push(data);
        }
        addEventListener() {}
        close() {}
    }
    globalThis.openWeeksFlacDecoder = () => {
        throw new Error('should not open ./flac/ when native decode works');
    };
    globalThis.BroadcastChannel = FakeBroadcastChannel;
    globalThis.projectMAudioContext_Global_Cpp = {
        state: 'running',
        decodeAudioData() {
            return Promise.resolve({
                duration: 1,
                sampleRate: 44100,
                numberOfChannels: 2,
                getChannelData() {
                    return new Float32Array(1024);
                },
            });
        },
    };
    globalThis.projectMWorkletNode_Global_Cpp = {
        port: { postMessage() {} },
    };
    delete globalThis.__projectMSongLoaderInstalled;
    delete globalThis.projectMSongLoadState;
    installSongLoaderInterceptor();

    let fetchCalled = false;
    globalThis.fetch = async () => {
        fetchCalled = true;
        return {
            ok: true,
            async arrayBuffer() {
                return new ArrayBuffer(64);
            },
        };
    };
    try {
        const result = await routeSongUrl('https://example.com/x.flac');
        assert.equal(result, 'handled');
        assert.equal(fetchCalled, true);
        assert.equal(posts.length, 0);
    } finally {
        globalThis.fetch = previousFetch;
        delete globalThis.openWeeksFlacDecoder;
        delete globalThis.__projectMSongLoaderInstalled;
        delete globalThis.projectMAudioContext_Global_Cpp;
        delete globalThis.projectMWorkletNode_Global_Cpp;
        delete globalThis.projectMSongLoadState;
    }
});

test('parseSongDirectoryListing extracts file links', () => {
    const html = `<html><body><pre>
<a href="../">Parent Directory</a>
<a href="track01.mp3">track01.mp3</a>
<a href="demo.xm">demo.xm</a>
</pre></body></html>`;
    const urls = parseSongDirectoryListing(html, 'https://projectm.1ink.us/mp3_songs/');
    assert.deepEqual(urls, [
        'https://projectm.1ink.us/mp3_songs/track01.mp3',
        'https://projectm.1ink.us/mp3_songs/demo.xm',
    ]);
});

test('parseSongManifest resolves track urls against the folder', () => {
    const urls = parseSongManifest({
        schema: 1,
        tracks: [
            { title: 'Claws of the Angel', url: 'Claws%20of%20the%20Angel.flac' },
            { title: 'Brother & Sisters', url: 'Brother%20%26%20Sisters.flac' },
            { title: 'no url' },
        ],
    }, 'https://projectm.1ink.us/songs/');
    assert.deepEqual(urls, [
        'https://projectm.1ink.us/songs/Claws%20of%20the%20Angel.flac',
        'https://projectm.1ink.us/songs/Brother%20%26%20Sisters.flac',
    ]);
    assert.equal(parseSongManifest({ schema: 2, tracks: [] }, 'https://x/'), null);
    assert.equal(parseSongManifest('<html>', 'https://x/'), null);
});

test('scanSongCatalog reads index.json and falls back to the listing per folder', async () => {
    const doc = { getElementById: () => null };
    const json = (body) => ({ ok: true, status: 200, headers: { get: () => 'application/json' }, json: async () => body });
    const html = (body, status = 200) => ({ ok: status === 200, status, headers: { get: () => 'text/html' }, text: async () => body });
    const requested = [];
    const fetchImpl = async (url) => {
        requested.push(url);
        if (url.endsWith('/songs/index.json')) return json({ schema: 1, tracks: [{ url: 'A%20B.flac' }] });
        // DreamHost answers a missing index.json with its HTML 404 page (after a 302).
        if (url.endsWith('/mp3_songs/index.json')) return html('<html>404</html>');
        if (url.endsWith('/mp3_songs/')) return html('<pre><a href="one.mp3">one.mp3</a></pre>');
        return html('', 404);
    };
    const previous = globalThis.location;
    globalThis.location = /** @type {any} */ ({ href: 'https://projectm.1ink.us/1ink.1ink' });
    const originalLog = console.log;
    console.log = () => {};
    try {
        const catalog = await scanSongCatalog(/** @type {any} */ (doc), /** @type {any} */ (fetchImpl));
        assert.deepEqual(catalog, [
            'https://projectm.1ink.us/songs/A%20B.flac',
            'https://projectm.1ink.us/mp3_songs/one.mp3',
        ]);
        assert.equal(requested.includes('https://projectm.1ink.us/songs/'), false, 'no listing scrape when index.json exists');
    } finally {
        console.log = originalLog;
        globalThis.location = previous;
    }
});

test('extension sets include mp3 and mod', () => {
    assert.ok(BROWSER_DECODE_EXTENSIONS.has('.mp3'));
    assert.ok(MOD_EXTENSIONS.has('.xm'));
});

test('Start/Change Song catalog excludes tracker modules', () => {
    assert.equal(isWorkletCatalogSong('https://x/a.flac'), true);
    assert.equal(isWorkletCatalogSong('https://x/a.mp3'), true);
    assert.equal(isWorkletCatalogSong('https://x/a.xm'), false);
    assert.equal(isWorkletCatalogSong('https://x/a.mod'), false);
});

test('FLAC fallback opens the bridged player, not ./flac/', async () => {
    const opened = [];
    const previousOpen = globalThis.open;
    globalThis.open = (url) => {
        opened.push(url);
        return { closed: false };
    };
    globalThis.openWeeksFlacDecoder = () => {
        throw new Error('legacy ./flac/ decoder must not open when the shell opens');
    };
    try {
        await openLegacyFlacDecoder('https://projectm.1ink.us/songs/carol.flac');
        assert.equal(opened.length, 1);
        const url = new URL(opened[0]);
        assert.match(url.pathname, /\/flac-player\/?$/);
        assert.equal(url.searchParams.get('projectm'), '1');
        assert.equal(url.searchParams.get('rev'), FLAC_PLAYER_SHELL_REV);
        assert.equal(url.searchParams.get('url'), 'https://projectm.1ink.us/songs/carol.flac');
        assert.match(bridgedFlacPlayerUrl('https://example.com/a.flac'), /projectm=1/);
    } finally {
        globalThis.open = previousOpen;
        delete globalThis.openWeeksFlacDecoder;
    }
});

test('install -> dispose -> install leaves exactly one #musicBtn listener, none after the last dispose', async () => {
    const { createFakeDocument, FakeElement } = await import('./helpers/fake-dom.mjs');
    const { document } = createFakeDocument();
    const button = new FakeElement('button');
    button.id = 'musicBtn';
    document.body.appendChild(button);
    const previousDocument = Object.getOwnPropertyDescriptor(globalThis, 'document');
    const previousFetch = globalThis.fetch;
    Object.defineProperty(globalThis, 'document', { configurable: true, writable: true, value: document });
    // The catalog scan is not under test: fail it quietly.
    globalThis.fetch = async () => ({ ok: false, status: 404, text: async () => '', json: async () => ({}) });
    delete globalThis.__projectMSongLoaderInstalled;
    try {
        const disposeFirst = installSongLoaderInterceptor();
        assert.equal(button.listenerCount('click'), 1);
        assert.equal(installSongLoaderInterceptor()(), undefined, 'a second install is a no-op');
        assert.equal(button.listenerCount('click'), 1);

        disposeFirst();
        assert.equal(button.listenerCount('click'), 0);
        assert.equal(globalThis.__projectMSongLoaderInstalled, false, 'dispose clears the page-once guard');

        const disposeSecond = installSongLoaderInterceptor();
        assert.equal(button.listenerCount('click'), 1, 're-boot after dispose installs again');
        disposeSecond();
        assert.equal(button.listenerCount('click'), 0);
    } finally {
        globalThis.fetch = previousFetch;
        if (previousDocument) Object.defineProperty(globalThis, 'document', previousDocument);
        else delete globalThis.document;
        delete globalThis.__projectMSongLoaderInstalled;
    }
});

// ---- the song loader's players belong to the audio-player controller -----------------

import { MOD_PLAYER_BASE_URL, createAudioPlayerController } from '../../html/projectm-audio-player.js';
import { openBridgedFlacPlayer, openModSong } from '../../html/projectm-song-loader.js';

/** Stubs window.open with windows that remember being closed; restores in `restore()`. */
function stubWindowOpen() {
    const previous = globalThis.open;
    /** @type {Array<{ url: string, target?: string, closed: boolean, close(): void }>} */
    const windows = [];
    globalThis.open = (url, target) => {
        const handle = {
            url,
            target,
            closed: false,
            close() {
                handle.closed = true;
            },
        };
        windows.push(handle);
        return handle;
    };
    return {
        windows,
        restore() {
            globalThis.open = previous;
        },
    };
}

test('openModSong opens the MOD player through the controller: its URL, and closed with it', () => {
    const stub = stubWindowOpen();
    try {
        const controller = createAudioPlayerController({ updateUi() {} });
        delete globalThis.__projectMSongLoaderInstalled;
        const uninstall = installSongLoaderInterceptor({ audioPlayer: controller });
        openModSong('https://example.com/mod/demo.xm');
        assert.equal(stub.windows.length, 1);
        const url = new URL(stub.windows[0].url);
        assert.equal(`${url.origin}${url.pathname}`, MOD_PLAYER_BASE_URL.replace(/\/$/, '') + '/', 'the controller’s base URL, not a copy');
        assert.equal(url.searchParams.get('projectm'), '1');
        assert.equal(url.searchParams.get('url'), 'https://example.com/mod/demo.xm');
        assert.equal(stub.windows[0].target, 'mod-player');
        assert.equal(controller.activeSourceId(), 'mod');

        controller.dispose();
        assert.equal(stub.windows[0].closed, true, 'disposing the controller closes the MOD player');
        uninstall();
    } finally {
        stub.restore();
        delete globalThis.__projectMSongLoaderInstalled;
    }
});

test('openModSong honours a #modPlayerUrl the page sets, like the audio button does', async () => {
    const { createFakeDocument, FakeElement } = await import('./helpers/fake-dom.mjs');
    const { document } = createFakeDocument();
    const holder = new FakeElement('div');
    holder.id = 'modPlayerUrl';
    holder.textContent = 'https://mods.example/player/';
    document.body.appendChild(holder);
    const stub = stubWindowOpen();
    const previousDocument = Object.getOwnPropertyDescriptor(globalThis, 'document');
    Object.defineProperty(globalThis, 'document', { configurable: true, writable: true, value: document });
    try {
        const controller = createAudioPlayerController({ updateUi() {}, documentRef: document });
        delete globalThis.__projectMSongLoaderInstalled;
        const uninstall = installSongLoaderInterceptor({ audioPlayer: controller });
        openModSong();
        assert.match(stub.windows[0].url, /^https:\/\/mods\.example\/player\/\?projectm=1/);
        controller.dispose();
        uninstall();
    } finally {
        stub.restore();
        if (previousDocument) Object.defineProperty(globalThis, 'document', previousDocument);
        else delete globalThis.document;
        delete globalThis.__projectMSongLoaderInstalled;
    }
});

test('the bridged FLAC shell opens through the controller and is closed with it', () => {
    const stub = stubWindowOpen();
    try {
        const controller = createAudioPlayerController({ updateUi() {} });
        delete globalThis.__projectMSongLoaderInstalled;
        const uninstall = installSongLoaderInterceptor({ audioPlayer: controller });
        const handle = openBridgedFlacPlayer('https://projectm.1ink.us/songs/carol.flac');
        assert.ok(handle, 'the controller returns what it opened');
        assert.equal(stub.windows.length, 1);
        assert.equal(controller.activeSourceId(), 'flac');
        controller.dispose();
        assert.equal(stub.windows[0].closed, true);
        uninstall();
    } finally {
        stub.restore();
        delete globalThis.__projectMSongLoaderInstalled;
    }
});

/** A BroadcastChannel that records what happens to it. */
function recordingChannel() {
    /** @type {Array<{ name: string, posts: unknown[], closed: boolean }>} */
    const channels = [];
    const previous = globalThis.BroadcastChannel;
    globalThis.BroadcastChannel = class {
        constructor(name) {
            this.record = { name, posts: [], closed: false };
            channels.push(this.record);
        }
        postMessage(data) {
            this.record.posts.push(data);
        }
        addEventListener() {}
        close() {
            this.record.closed = true;
        }
    };
    return {
        channels,
        restore() {
            globalThis.BroadcastChannel = previous;
        },
    };
}

test('the legacy FLAC decoder fallback posts twice on one channel, then closes it', async (t) => {
    const stub = stubWindowOpen();
    const recording = recordingChannel();
    globalThis.open = () => null; // the shell cannot open: the legacy path runs
    t.mock.timers.enable({ apis: ['setTimeout'] });
    try {
        const controller = createAudioPlayerController({ updateUi() {} });
        delete globalThis.__projectMSongLoaderInstalled;
        const uninstall = installSongLoaderInterceptor({ audioPlayer: controller });
        const done = openLegacyFlacDecoder('https://projectm.1ink.us/songs/carol.flac');
        await Promise.resolve();
        t.mock.timers.tick(800);
        await done;
        assert.equal(recording.channels.length, 1, 'one channel, not one per post');
        assert.equal(recording.channels[0].posts.length, 1);
        t.mock.timers.tick(1500);
        assert.deepEqual(recording.channels[0].posts, [
            { data: 'https://projectm.1ink.us/songs/carol.flac' },
            { data: 'https://projectm.1ink.us/songs/carol.flac' },
        ]);
        assert.equal(recording.channels[0].closed, true, 'closed after the last post');
        controller.dispose();
        uninstall();
    } finally {
        recording.restore();
        stub.restore();
        delete globalThis.__projectMSongLoaderInstalled;
    }
});

test('disposing the controller cancels the legacy decoder’s pending posts and closes its channel', async (t) => {
    const stub = stubWindowOpen();
    const recording = recordingChannel();
    globalThis.open = () => null;
    t.mock.timers.enable({ apis: ['setTimeout'] });
    try {
        const controller = createAudioPlayerController({ updateUi() {} });
        delete globalThis.__projectMSongLoaderInstalled;
        const uninstall = installSongLoaderInterceptor({ audioPlayer: controller });
        const done = openLegacyFlacDecoder('https://projectm.1ink.us/songs/carol.flac');
        await Promise.resolve();
        controller.dispose();
        await done; // released: the function ends instead of waiting for a timer that is gone
        t.mock.timers.tick(5000);
        assert.deepEqual(recording.channels.map((channel) => channel.posts.length), [0], 'nothing posted after dispose');
        assert.equal(recording.channels[0].closed, true);
        uninstall();
    } finally {
        recording.restore();
        stub.restore();
        delete globalThis.__projectMSongLoaderInstalled;
    }
});

test('a window the controller opened for the loader is closed by dispose even after a later source', () => {
    const stub = stubWindowOpen();
    try {
        const controller = createAudioPlayerController({ updateUi() {} });
        delete globalThis.__projectMSongLoaderInstalled;
        const uninstall = installSongLoaderInterceptor({ audioPlayer: controller });
        openModSong('https://example.com/mod/a.xm');
        openBridgedFlacPlayer('https://projectm.1ink.us/songs/a.flac');
        assert.equal(stub.windows[0].closed, true, 'switching sources closes the MOD player');
        controller.dispose();
        assert.deepEqual(stub.windows.map((handle) => handle.closed), [true, true]);
        uninstall();
    } finally {
        stub.restore();
        delete globalThis.__projectMSongLoaderInstalled;
    }
});
