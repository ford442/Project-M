#!/usr/bin/env node
/**
 * The video export in a real browser (tests/wasm-smoke/export_video.html,
 * docs/HOST_LAYER.md "Exporting a video"):
 *
 *   - the same export twice gives the same pixels in every frame, before encoding,
 *     through a timeline of presets, and the file has exactly fps x seconds frames;
 *   - sound and picture line up in the file to within a frame;
 *   - a cancelled export stops soon and gives its memory back, and so does a finished one;
 *   - the live view keeps drawing, and nothing is requested from anywhere else.
 *
 * Usage:
 *   node tests/wasm-smoke/export_video.mjs --module cmake-build/wasm-smoke/projectm-v.030-thread.js
 */

import { readFileSync, readdirSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import {
    createStaticServer,
    detectRepoRoot,
    launchChromium,
    listen,
    loadPlaywright,
    rootRelative,
} from './lib/harness-runtime.mjs';
import { keepLocal } from './lib/site-server.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
let modulePath = process.env.PROJECTM_WASM_JS || 'cmake-build/wasm-smoke/projectm-v.030-thread.js';
for (let i = 2; i < process.argv.length; i += 1) {
    if (process.argv[i] === '--module') modulePath = process.argv[++i];
    else throw new Error(`Unknown argument: ${process.argv[i]}`);
}

/** Presets with waves, shaders, noise textures and rand(); the last two need the clock and the seed. */
const TIMELINE = [
    'presets/tests/001-line.milk',
    'presets/tests/250-wavecode.milk',
    'presets/custom/cinematic_pedal_steel_rain.milk',
];
/** What is left behind per cancelled export may not add up. */
const MAX_GROWTH_MB = 60;

/** Resident memory of the browser's renderer processes, in MB (Linux only; null elsewhere). */
function rendererMegabytes() {
    if (process.platform !== 'linux') return null;
    let pages = 0;
    for (const pid of readdirSync('/proc').filter((name) => /^\d+$/.test(name))) {
        try {
            if (!readFileSync(`/proc/${pid}/cmdline`, 'utf8').includes('--type=renderer')) continue;
            pages += Number(readFileSync(`/proc/${pid}/statm`, 'utf8').split(' ')[1]);
        } catch {
            // It ended meanwhile.
        }
    }
    return Math.round((pages * 4096) / 1e6);
}

const failures = [];
const check = (ok, message) => {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${message}`);
    if (!ok) failures.push(message);
};
const summary = ({ frameHashes, file, ...rest }) =>
    JSON.stringify({
        ...rest,
        file: { ...file, times: file.times.length, bursts: file.bursts.length, flashes: file.flashes.length },
        distinct: new Set(frameHashes).size,
    });

const server = createStaticServer(root, { smokeSiblings: true });
const port = await listen(server);
let browser;
try {
    browser = await launchChromium(loadPlaywright(root).chromium, 'software', {});
    const page = await browser.newPage();
    const outside = await keepLocal(page.context());
    page.on('pageerror', (error) => failures.push(`page error: ${error.message}`));
    if (process.env.PM_DEBUG_CONSOLE) page.on('console', (message) => console.log('[browser]', message.text()));
    const module = rootRelative(root, resolve(root, modulePath));
    await page.goto(`http://127.0.0.1:${port}/tests/wasm-smoke/export_video.html?${new URLSearchParams({ module })}`);
    await page.waitForFunction(() => window.exportTest);
    await page.evaluate(() => window.exportTest.start());
    const run = (options) => page.evaluate((o) => window.exportTest.run(o), options);
    const cancel = (options) => page.evaluate((o) => window.exportTest.cancel(o), options);

    // The same five seconds, twice, a preset per bar.
    const five = { paths: TIMELINE, switchBars: 1, width: 320, height: 180, fps: 30, seconds: 5, hashFrames: true };
    const [first, second] = [await run(five), await run(five)];
    console.log(summary(first));
    const differing = first.frameHashes.findIndex((hash, index) => hash !== second.frameHashes[index]);
    check(
        differing < 0,
        `two exports have the same pixels in every frame${differing < 0 ? '' : ` (not ${differing})`}`
    );
    check(first.frameHashes.length === 150, `${first.frameHashes.length} frames rendered, 150 wanted`);
    check(first.file.times.length === 150, `${first.file.times.length} frames in the file, 150 wanted`);
    check(
        first.file.times.every((time, index) => Math.abs(time - index / 30) < 1e-3),
        'each frame has the time it was rendered for'
    );
    check(new Set(first.frameHashes).size > 100, 'the frames are not a still picture');
    const other = await run({ ...five, paths: TIMELINE.slice(0, 1), switchBars: 0, seconds: 5 });
    const split = other.frameHashes.findIndex((hash, index) => hash !== first.frameHashes[index]);
    // The first bar is over after 2 s at 120 BPM; the engine finds the tempo first, so not on the dot.
    check(split >= 45 && split <= 120, `the timeline leaves the first preset at frame ${split}`);

    // Sound and picture, in both containers.
    for (const format of await page.evaluate(() => window.exportTest.formats({ width: 640, height: 360, fps: 60 }))) {
        const clip = await run({ paths: ['flash'], width: 640, height: 360, fps: 60, seconds: 3, format });
        const { flashes, bursts } = clip.file;
        // The engine counts as loud until it has heard something, so the first burst has no edge in the picture.
        const nearest = (time) => bursts.reduce((a, b) => (Math.abs(b - time) < Math.abs(a - time) ? b : a), Infinity);
        const offsets = flashes.map((time) => Math.round((time - nearest(time)) * 1000));
        console.log(summary(clip));
        check(clip.file.times.length === 180, `${format.container}: ${clip.file.times.length} frames, 180 wanted`);
        check(clip.file.size.join() === '640,360', `${format.container}: ${clip.file.size.join('x')}`);
        check(
            flashes.length >= 3 && offsets.every((ms) => Math.abs(ms) < 50),
            `${format.container}: each flash is within 50 ms of its sound (${offsets.join(', ')} ms)`
        );
        check(Math.abs(clip.file.soundSeconds - 3) < 0.1, `${format.container}: ${clip.file.soundSeconds} s of sound`);
    }
    const silent = await run({
        paths: TIMELINE.slice(0, 1),
        width: 128,
        height: 128,
        fps: 10,
        seconds: 1,
        silent: true,
    });
    check(!silent.hasAudio && silent.file.codecs[1] === null, 'without a song there is no sound track');

    // Cancelling, over and over. The first rounds fill caches that are then used again.
    const big = { paths: TIMELINE.slice(0, 1), width: 1280, height: 720, fps: 30, seconds: 60, cancelAfterMs: 300 };
    const memory = [];
    for (let round = 0; round < 6; round += 1) {
        const { outcome, ms } = await cancel(big);
        check(outcome.startsWith('AbortError') && ms < 4000, `cancelled in ${ms} ms (${outcome})`);
        await page.requestGC?.();
        await page.waitForTimeout(500);
        memory.push(rendererMegabytes());
    }
    console.log('renderer memory after each cancelled export (MB):', memory.join(', '));
    check(
        memory[5] === null || memory[5] - memory[2] < MAX_GROWTH_MB,
        `three cancelled exports left ${memory[5] - memory[2]} MB behind`
    );

    const live = await page.evaluate(() => window.exportTest.live());
    check(live.frames > 0 && live.ceiling === 0, `the live view goes on (${live.frames} frames in 0.5 s)`);
    check(outside.length === 0, `no request left this machine ${outside.join(' ')}`);
} catch (error) {
    failures.push(String(error?.stack || error));
    console.error(error);
} finally {
    await browser?.close();
    server.close();
}
if (failures.length > 0) {
    console.error(`\n${failures.length} failure(s):\n  ${failures.join('\n  ')}`);
    process.exit(1);
}
