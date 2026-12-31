#!/usr/bin/env node
/**
 * Replay links on the real page (docs/HOST_LAYER.md "Replay links"): Copy Link on
 * projectm-core.html, then the copied link in a new tab. A preset whose picture is
 * nothing but its random values has to come back in the same colour, with the
 * engine in the render worker and on the main thread, and the song has to start
 * where the link was copied. Nothing may be requested from another host.
 *
 * Usage:
 *   node tests/wasm-smoke/replay_link.mjs --module cmake-build/wasm-smoke/projectm-v.030-thread.js
 */

import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { detectRepoRoot, launchChromium, listen, loadPlaywright } from './lib/harness-runtime.mjs';
import { createSiteServer, keepLocal } from './lib/site-server.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
let modulePath = process.env.PROJECTM_WASM_JS || 'cmake-build/wasm-smoke/projectm-v.030-thread.js';
for (let i = 2; i < process.argv.length; i += 1) {
    if (process.argv[i] === '--module') modulePath = process.argv[++i];
    else throw new Error(`Unknown argument: ${process.argv[i]}`);
}

/** Red and blue from the shader's random vector, green from the evaluator's rand(). */
const PRESET = `MILKDROP_PRESET_VERSION=201
PSVERSION=2
PSVERSION_WARP=2
PSVERSION_COMP=2
[preset00]
fDecay=1.0
per_frame_init_1=q1=rand(1000)/1000;
comp_1=\`shader_body {
comp_2=\`ret = float3(rand_preset.x, q1, rand_preset.y);
comp_3=\`}
`;

const SONG_SECONDS = 20;
/** Mono 16-bit PCM at 8 kHz. */
function toneWav() {
    const rate = 8000;
    const samples = rate * SONG_SECONDS;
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

const files = { 'replay/random colour.milk': PRESET, 'songs/tone.wav': toneWav() };
const server = createSiteServer(root, resolve(root, modulePath), files);
const port = await listen(server);
const origin = `http://127.0.0.1:${port}`;
let failed = false;
const check = (ok, message) => {
    if (ok) return;
    console.error(`FAIL: ${message}`);
    failed = true;
};

const browser = await launchChromium(loadPlaywright(root).chromium, 'software', {});
const context = await browser.newContext({ viewport: { width: 640, height: 480 } });
await context.grantPermissions(['clipboard-read', 'clipboard-write'], { origin });
const outside = await keepLocal(context);

/** Opens a link and waits until its preset is the one on screen. */
async function open(link, topology) {
    const url = new URL(link, origin);
    if (topology === 'main') url.searchParams.set('renderWorker', '0');
    const page = await context.newPage();
    page.setDefaultTimeout(20_000);
    page.on('pageerror', (error) => check(false, `${topology}: page error: ${error.message}`));
    if (process.env.PM_DEBUG_CONSOLE) page.on('console', (message) => console.log('[browser]', message.text()));
    await page.goto(url.href);
    await page.waitForFunction(() => document.querySelector('#preset-name')?.textContent?.includes('random colour'));
    const ran = await page.evaluate(() => window.projectMContext.getRenderTopology());
    check(ran === topology, `asked for the ${topology} topology, got ${ran}`);
    return page;
}

/** The colour of the middle pixel, once two captures in a row agree. */
const colour = (page) =>
    page.evaluate(async () => {
        const read = async () => {
            const { data, width, height } = await window.projectMContext.captureFrame();
            const at = 4 * (width * (height >> 1) + (width >> 1));
            return Array.from(data.slice(at, at + 3));
        };
        let last = await read();
        for (let i = 0; i < 40; i += 1) {
            await new Promise((done) => setTimeout(done, 100));
            const next = await read();
            if (next.join() === last.join()) return next;
            last = next;
        }
        throw new Error('the picture never settled');
    });

async function copyLink(page) {
    await page.bringToFront();
    await page.click('[data-pm-action="copyLink"]');
    await page.waitForFunction(() => document.querySelector('#stat')?.textContent?.startsWith('Link copied'));
    return page.evaluate(() => navigator.clipboard.readText());
}

const near = (a, b) => a.every((value, i) => Math.abs(value - b[i]) <= 1);

try {
    const start = '/projectm-core.html?replay=/replay/random%20colour.milk';
    const first = await open(start, 'worker');
    const shown = await colour(first);
    const link = await copyLink(first);
    console.log('worker', shown.join(), link);
    const query = new URL(link).searchParams;
    check(query.get('replay') === '/replay/random%20colour.milk', `the link names ${query.get('replay')}`);
    check(/^\d+$/.test(query.get('seed') ?? ''), `the link has no seed: ${link}`);
    check(!query.has('song'), 'a link copied in silence names a song');
    await first.close();

    for (const topology of ['worker', 'main']) {
        const again = await open(link, topology);
        const colourAgain = await colour(again);
        console.log(`${topology} again`, colourAgain.join());
        check(near(colourAgain, shown), `${topology}: the link showed ${colourAgain}, not ${shown}`);
        await again.close();
    }

    // Without the seed the same preset comes out in other colours, or the check above means nothing.
    const free = await open(start, 'main');
    const colourFree = await colour(free);
    check(!near(colourFree, shown), 'the preset has the same colour without the seed');

    // A preset opened on the main thread makes a link too, and a song goes with it.
    const songLink = `${start}&song=/songs/tone.wav&songAt=5`;
    await free.close();
    const playing = await open(songLink, 'main');
    const mainShown = await colour(playing);
    await playing.click('.pm-clip-primary');
    await playing.waitForFunction(() => globalThis.projectMSongLoadState === 'loaded');
    await playing.waitForTimeout(1500);
    const withSong = await copyLink(playing);
    const songAt = Number(new URL(withSong).searchParams.get('songAt'));
    console.log('song link', withSong);
    check(new URL(withSong).searchParams.get('song') === '/songs/tone.wav', `no song in ${withSong}`);
    check(songAt >= 6 && songAt < 12, `the song was at ${songAt} s`);
    await playing.close();
    const mainAgain = await open(withSong, 'worker');
    check(near(await colour(mainAgain), mainShown), 'a link from the main thread shows other colours in the worker');
    check((await mainAgain.textContent('.pm-clip-primary')).startsWith('Play from 0:'), 'the song is not offered');
    await mainAgain.close();

    // A link must not make the page read from anywhere else.
    const foreign = await context.newPage();
    await foreign.goto(`${origin}/projectm-core.html?replay=https://example.com/a.milk`);
    await foreign.waitForFunction(() => document.querySelector('#stat')?.textContent?.includes('do not open'), null, {
        timeout: 45_000,
    });
    check(!outside.some((url) => url.includes('example.com')), 'a link made the page fetch from another site');
} catch (error) {
    check(false, error.stack);
} finally {
    await browser.close();
    server.close();
}
if (failed) process.exit(1);
console.log('replay_link: OK');
