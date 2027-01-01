#!/usr/bin/env node
/**
 * The Weeks on Fire kiosk on its real page (docs/WEEKS_KIOSK.md), with songs of a
 * few seconds:
 *   - where the browser wants a gesture, the page asks for a tap with the picture
 *     already up; the tap starts the song and full screen;
 *   - each song starts on a preset paired with it, and the next song follows
 *     when it is over, not before, with the page still in full screen;
 *   - in an <iframe> of another site it plays when that site sends COOP/COEP, and
 *     offers a link to itself when it does not.
 *   - ?song=<id> starts that song of the Weeks on Fire site's catalog, from there.
 * Nothing may be requested from another host; the Weeks on Fire site is a stand-in.
 *
 * Usage:
 *   node tests/wasm-smoke/weeks_kiosk.mjs --module cmake-build/wasm-smoke/projectm-v.030-thread.js
 */

import { createServer } from 'node:http';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { presetsForSong } from '../../html/projectm-weeks-kiosk.js';
import { detectRepoRoot, launchChromium, listen, loadPlaywright } from './lib/harness-runtime.mjs';
import { decodePng } from './lib/png.mjs';
import { createSiteServer, keepLocal } from './lib/site-server.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
let modulePath = process.env.PROJECTM_WASM_JS || 'cmake-build/wasm-smoke/projectm-v.030-thread.js';
for (let i = 2; i < process.argv.length; i += 1) {
    if (process.argv[i] === '--module') modulePath = process.argv[++i];
    else throw new Error(`Unknown argument: ${process.argv[i]}`);
}

/** Mono 16-bit PCM at 8 kHz. */
function toneWav(seconds) {
    const rate = 8000;
    const samples = rate * seconds;
    const wav = Buffer.alloc(44 + samples * 2);
    wav.write('RIFF', 0);
    wav.writeUInt32LE(36 + samples * 2, 4);
    wav.write('WAVEfmt ', 8);
    wav.writeUInt32LE(16, 16);
    wav.writeUInt16LE(1, 20);
    wav.writeUInt16LE(1, 22);
    wav.writeUInt32LE(rate, 24);
    wav.writeUInt32LE(rate * 2, 28);
    wav.writeUInt16LE(2, 32);
    wav.writeUInt16LE(16, 34);
    wav.write('data', 36);
    wav.writeUInt32LE(samples * 2, 40);
    for (let i = 0; i < samples; i += 1) {
        wav.writeInt16LE(Math.round(8000 * Math.sin((2 * Math.PI * 220 * i) / rate)), 44 + i * 2);
    }
    return wav;
}

const FIRST = 'Halloween Snake Battle';
const SECOND = 'Daisy Bell';
const SONG_SECONDS = 10;
const listing = (names) => names.map((name) => `<a href="${name}">${name}</a>`).join('\n');
/** Stand-ins for the paired presets, so that the screen tells which is on: one plain colour per song. */
const RED = [255, 0, 0];
const GREEN = [0, 255, 0];
const plain = (rgb) =>
    [
        'MILKDROP_PRESET_VERSION=201',
        'PSVERSION=2',
        'PSVERSION_WARP=2',
        'PSVERSION_COMP=2',
        '[preset00]',
        'comp_1=`shader_body {',
        `comp_2=\`ret = float3(${rgb.map((value) => value / 255).join()});`,
        'comp_3=`}',
        '',
    ].join('\n');
const standIns = (title, rgb) => presetsForSong(title).map((name) => [name, plain(rgb)]);
const presetFiles = Object.fromEntries([
    ...standIns(FIRST, RED),
    ...standIns(SECOND, GREEN),
    // Goes with neither song, so that a match is not luck.
    ['wof_night_highway.milk', plain([0, 0, 255])],
]);
const files = {
    'weeks_songs/index.json': JSON.stringify({
        schema: 1,
        tracks: [
            { url: 'first.wav', title: FIRST, artist: 'The Band' },
            { url: 'second.wav', title: SECOND },
        ],
    }),
    'weeks_songs/first.wav': toneWav(SONG_SECONDS),
    'weeks_songs/second.wav': toneWav(SONG_SECONDS),
    'weeks_presets/wof/': listing(Object.keys(presetFiles)),
    ...Object.fromEntries(Object.entries(presetFiles).map(([name, text]) => [`weeks_presets/wof/${name}`, text])),
    'weeks_presets/': '',
    'weeks_textures/': '',
};

/** The catalog and the one song of the Weeks on Fire site, as GitHub Pages serves them. */
const HUB = 'https://ford442.github.io/weeks_on_fire/audio/';
const HUB_SONG = 'Twilight Time';
const hubFiles = {
    'index.json': [
        'application/json',
        JSON.stringify({ schema: 1, tracks: [{ id: 'twilight-time', url: 'Twilight_Time.wav', title: HUB_SONG }] }),
    ],
    'Twilight_Time.wav': ['audio/wav', toneWav(SONG_SECONDS)],
};

const servers = [];
async function serve(server) {
    servers.push(server);
    return `http://127.0.0.1:${await listen(server)}`;
}
// html/.htaccess sends this CORP too; without it no isolated page can embed the kiosk.
const kiosk = await serve(
    createSiteServer(root, resolve(root, modulePath), files, { 'Cross-Origin-Resource-Policy': 'cross-origin' })
);
const PAGE = `${kiosk}/weeks-on-fire-kiosk.html`;
const ALLOW = 'autoplay; fullscreen; cross-origin-isolated';
const embedder = (headers) =>
    serve(
        createServer((request, response) => {
            response.writeHead(200, { 'Content-Type': 'text/html', ...headers });
            response.end(`<iframe src="${PAGE}" allow="${ALLOW}" width="600" height="400"></iframe>`);
        })
    );

let failed = false;
const check = (ok, message) => {
    if (ok) return;
    console.error(`FAIL: ${message}`);
    failed = true;
};

/**
 * Logs the page's state as it changes. Every Playwright query counts as a user gesture
 * to the browser, which lifts the autoplay block, so a page that is to be blocked can only
 * be watched from its console.
 */
function logState() {
    new MutationObserver(() => {
        const state = document.body?.dataset.state;
        if (state && state !== window.__loggedState) console.log(`kiosk state: ${(window.__loggedState = state)}`);
    }).observe(document, { subtree: true, childList: true, attributeFilter: ['data-state'] });
}

const browser = await launchChromium(loadPlaywright(root).chromium, 'software', {});

async function open(url, label, { hub = false } = {}) {
    const context = await browser.newContext({ viewport: { width: 640, height: 480 } });
    const outside = await keepLocal(context);
    await context.route(`${HUB}**`, (route) => {
        const file = hub ? hubFiles[route.request().url().slice(HUB.length)] : null;
        const headers = { 'Access-Control-Allow-Origin': '*' };
        if (!file) return route.fulfill({ status: 404, headers, body: '' });
        return route.fulfill({ headers, contentType: file[0], body: file[1] });
    });
    await context.addInitScript(logState);
    const page = await context.newPage();
    page.setDefaultTimeout(60_000);
    page.on('pageerror', (error) => check(false, `${label}: page error: ${error.message}`));
    if (process.env.PM_DEBUG_CONSOLE) page.on('console', (message) => console.log('[browser]', message.text()));
    const blocked = page.waitForEvent('console', (message) => message.text() === 'kiosk state: blocked');
    blocked.catch(() => {}); // Only one page waits for it.
    await page.goto(url);
    return {
        page,
        blocked,
        async close() {
            check(outside.length === 0, `${label}: requests left this machine: ${outside.join()}`);
            await context.close();
        },
    };
}

const inState = (frame, state) =>
    frame.waitForFunction((wanted) => document.body.dataset.state === wanted, state, { polling: 100 });
const titled = (frame, title) =>
    frame.waitForFunction((wanted) => document.title.startsWith(wanted), title, { polling: 100 });
const fullscreen = (page) => page.evaluate(() => document.fullscreenElement === document.documentElement);

/** Waits until the top of the page, clear of the button and the title, has one colour. */
async function shows(page, rgb, what) {
    let seen;
    for (const deadline = Date.now() + 30_000; Date.now() < deadline; await page.waitForTimeout(250)) {
        const { data } = decodePng(await page.screenshot({ clip: { x: 300, y: 40, width: 4, height: 4 } }));
        seen = Array.from(data.slice(0, 3));
        if (seen.every((value, i) => Math.abs(value - rgb[i]) < 40)) return;
    }
    check(false, `${what}: the screen is ${seen}, not ${rgb}`);
}

async function playsThrough() {
    const { page, blocked, close } = await open(`${PAGE}?song=/weeks_songs/first.wav`, 'kiosk');
    await blocked;
    check(await page.isVisible('#start'), 'no button to tap where autoplay is blocked');
    await shows(page, RED, `${FIRST}, behind the button`);

    await page.click('#start');
    await inState(page, 'playing');
    const started = Date.now();
    check(!(await page.isVisible('#start')), 'the button is still up while a song plays');
    await page.waitForFunction(() => document.fullscreenElement === document.documentElement);
    const label = await page.innerText('#song');
    check(label === `${FIRST}\nThe Band` || label === `${FIRST}The Band`, `the title reads "${label}"`);

    await titled(page, SECOND);
    const seconds = (Date.now() - started) / 1000;
    check(seconds > SONG_SECONDS - 1.5, `the next song began after ${seconds.toFixed(1)} s of ${SONG_SECONDS}`);
    await shows(page, GREEN, SECOND);
    check(await fullscreen(page), 'the page left full screen between songs');
    console.log(`kiosk: each song on its own preset, the second after ${seconds.toFixed(1)} s, still full screen`);

    await page.keyboard.press('f');
    await page.waitForFunction(() => !document.fullscreenElement);
    await close();
}

async function playsHubSong() {
    const { page, close } = await open(`${PAGE}?song=twilight-time`, 'hub song', { hub: true });
    await titled(page, HUB_SONG);
    await inState(page, 'playing');
    await close();
    console.log('hub song: ?song=<id> plays the file of the Weeks on Fire site');
}

async function embeds() {
    const isolated = await embedder({
        'Cross-Origin-Opener-Policy': 'same-origin',
        'Cross-Origin-Embedder-Policy': 'require-corp',
    });
    const good = await open(isolated, 'isolated iframe');
    const inside = await (await good.page.waitForSelector('iframe')).contentFrame();
    await inState(inside, 'playing');
    await good.close();

    const plain = await open(await embedder({}), 'plain iframe');
    const link = plain.page.frameLocator('iframe').locator('#open');
    await link.waitFor({ state: 'visible' });
    check((await link.getAttribute('href')) === PAGE, 'the link of a plain iframe goes elsewhere');
    await plain.close();
    console.log('iframe: plays in an isolated page, offers a link in a plain one');
}

try {
    await Promise.all([playsThrough(), playsHubSong(), embeds()]);
} catch (error) {
    check(false, error.stack);
} finally {
    await browser.close();
    for (const server of servers) server.close();
}
if (failed) process.exit(1);
console.log('weeks_kiosk: OK');
