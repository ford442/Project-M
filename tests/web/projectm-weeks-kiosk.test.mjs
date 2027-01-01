// The Weeks on Fire kiosk (html/projectm-weeks-kiosk.js): which preset goes with
// which song, the order of the songs, and what the page does when it is embedded
// where the engine cannot run. Playback itself needs a browser:
// tests/wasm-smoke/weeks_kiosk.mjs.

import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import {
    bootWeeksKiosk,
    createSongQueue,
    mergeSongs,
    parseSongRequest,
    presetsForSong,
    SONG_PRESETS,
} from '../../html/projectm-weeks-kiosk.js';
import { scanSongFolder, songTitleFromUrl } from '../../html/projectm-song-loader.js';
import { createWeeksPresetLoader } from '../../html/projectm-weeks-on-fire.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const song = (name) => ({ url: `https://x.test/weeks_songs/${name}`, title: name, artist: null });

test('every paired preset is in presets/weeks/wof/', () => {
    for (const [key, presets] of SONG_PRESETS) {
        assert.ok(presets.length > 0, key);
        for (const name of presets) {
            assert.ok(existsSync(join(root, 'presets/weeks/wof', `${name}.milk`)), `${key}: ${name}`);
        }
    }
});

test('songs find their presets by file name or title', () => {
    const first = (url) => presetsForSong(songTitleFromUrl(url))[0];
    assert.equal(first('/s/Halloween+Snake+Battle+001.mp3'), 'wof_laser_snake_battle.milk');
    assert.equal(first('/s/The+Monster+Mash+(Finale).mp3'), 'wof_laser_serpent.milk');
    assert.equal(first('/s/glam-sham-poo.mp3'), 'wof_kick_line.milk');
    assert.equal(first('/s/e295901e_weeksonfire2.flac'), 'wof_fire_wheel.milk');
    assert.equal(first('/s/E%20X%20I.flac'), 'wof_lace_waterfall_live.milk');
    assert.deepEqual(presetsForSong('Next Exit'), [], 'a short key matches the whole title only');
    assert.deepEqual(presetsForSong('Something Else'), []);
});

test('song titles are readable without a manifest', () => {
    assert.equal(songTitleFromUrl('/s/db41f130_Myst%c3%a8reAnimal.flac'), 'Mystère Animal');
    assert.equal(songTitleFromUrl('/s/Daisy+Bell.mp3?x=1'), 'Daisy Bell');
    assert.equal(songTitleFromUrl('/s/100%.flac'), '100%');
});

test('scanSongFolder takes titles from index.json, else from the listing', async () => {
    const base = 'https://x.test/weeks_songs/';
    const json = {
        schema: 1,
        tracks: [{ id: 'a-b', url: 'a%20b.flac', title: 'A B', artist: 'Someone' }, { url: 'c.mp3' }],
    };
    const manifest = async () =>
        new Response(JSON.stringify(json), { headers: { 'content-type': 'application/json' } });
    assert.deepEqual(await scanSongFolder(base, manifest), [
        { url: `${base}a%20b.flac`, title: 'A B', artist: 'Someone', id: 'a-b' },
        { url: `${base}c.mp3`, title: 'c', artist: null },
    ]);
    // The site answers a missing index.json with a 200 error page.
    const listing = async () =>
        new Response('<a href="Big+City.mp3">x</a>', { headers: { 'content-type': 'text/html' } });
    assert.deepEqual(await scanSongFolder(base, listing), [
        { url: `${base}Big+City.mp3`, title: 'Big City', artist: null },
    ]);
});

test('?song= is the id of a song, or an address on this site', () => {
    const page = 'https://x.test/weeks-on-fire-kiosk.html';
    assert.deepEqual(parseSongRequest('daisy-bell', page), { id: 'daisy-bell' });
    assert.deepEqual(parseSongRequest('/weeks_songs/a.flac', page), { url: 'https://x.test/weeks_songs/a.flac' });
    assert.equal(parseSongRequest('https://elsewhere.test/a.mp3', page), null);
    assert.equal(parseSongRequest(null, page), null);
});

test('a song both sites have is played once, as the one with the id', () => {
    const hub = [{ id: 'daisy-bell', url: 'https://hub.test/Daisy_Bell.mp3', title: 'Daisy Bell', artist: null }];
    const local = [song('daisy bell'), song('Exi')];
    assert.deepEqual(mergeSongs(local, hub), [hub[0], local[1]]);
    assert.deepEqual(mergeSongs(local, []), local);
});

test('the queue starts with the requested song, plays all of them, and never repeats one back to back', () => {
    const songs = ['a', 'b', 'c'].map(song);
    for (const random of [() => 0, () => 0.999, Math.random]) {
        const next = createSongQueue(songs, songs[1], random);
        const order = Array.from({ length: 31 }, () => next().title);
        assert.equal(order[0], 'b');
        for (let i = 1; i < order.length; i += 1) assert.notEqual(order[i], order[i - 1]);
        for (let i = 1; i < order.length; i += 3) assert.equal(new Set(order.slice(i, i + 3)).size, 3);
    }
    const only = createSongQueue([songs[0]]);
    assert.deepEqual([only().title, only().title], ['a', 'a']);
    assert.equal(createSongQueue([])(), null);
});

test('loadThemed soft-cuts to a named preset, any themed one without names, and null without a match', async () => {
    const pages = {
        '/p/': '<a href="community.milk">x</a>',
        '/p/wof/': '<a href="wof_a.milk">x</a><a href="wof_b.milk">x</a>',
    };
    const writes = [];
    const loader = createWeeksPresetLoader({
        presetBase: 'https://x.test/p/',
        fetchImpl: async (url) => new Response(pages[new URL(url).pathname] ?? 'preset'),
        writePreset: (path, _bytes, mode) => writes.push([path, mode]),
        random: () => 0,
    });
    assert.equal(await loader.loadThemed(['wof_b.milk', 'wof_missing.milk']), 'wof_b.milk');
    assert.equal(await loader.loadThemed([]), 'wof_a.milk');
    assert.equal(await loader.loadThemed(['community.milk']), null);
    assert.deepEqual(writes.splice(0), [
        ['/presets/wof_b.milk', 'load'],
        ['/presets/wof_a.milk', 'load'],
    ]);
    await loader.seed(3, { loadFirst: false });
    assert.deepEqual(
        writes.map(([, mode]) => mode),
        ['add', 'add', 'add']
    );
});

test('in an iframe without cross-origin isolation the page offers a link to itself', async () => {
    const elements = {};
    const element = (id) => (elements[id] ??= { id, hidden: true, href: '' });
    const href = 'https://x.test/weeks-on-fire-kiosk.html?song=/weeks_songs/a.flac';
    const windowRef = { location: new URL(href), crossOriginIsolated: false, parent: {} };
    const kiosk = bootWeeksKiosk({ getElementById: element, body: { dataset: {} } }, { windowRef });
    await kiosk.ready;
    assert.equal(elements.open.hidden, false);
    assert.equal(elements.open.href, href);
    assert.equal(kiosk.context(), null);
    kiosk.dispose();
});

test('the page has the elements the module and the weeks folders use, and no controls', () => {
    const html = readFileSync(join(root, 'html/weeks-on-fire-kiosk.html'), 'utf8');
    for (const id of ['stage', 'mcanvas', 'song', 'start', 'open', 'textureDir', 'songDir', 'weeksPresetDir']) {
        assert.equal(html.split(`id="${id}"`).length, 2, id);
    }
    assert.doesNotMatch(html, /data-pm-action|panel/);
});
