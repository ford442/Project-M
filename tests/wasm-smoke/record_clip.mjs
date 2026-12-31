#!/usr/bin/env node
/**
 * Record Clip in a real browser (tests/wasm-smoke/record_clip.html,
 * docs/HOST_LAYER.md "Recording a clip"): the engine's canvas and the page's
 * sound into a file, with the engine in the render worker and on the main thread,
 * and the canvas resized half way. Each flash in the file has to be within 50 ms of the
 * burst of sound that caused it (see the note on slow runners below).
 *
 * Usage:
 *   node tests/wasm-smoke/record_clip.mjs --module cmake-build/wasm-smoke/projectm-v.030-thread.js
 */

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

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
let modulePath = process.env.PROJECTM_WASM_JS || 'cmake-build/wasm-smoke/projectm-v.030-thread.js';
for (let i = 2; i < process.argv.length; i += 1) {
    if (process.argv[i] === '--module') modulePath = process.argv[++i];
    else throw new Error(`Unknown argument: ${process.argv[i]}`);
}

const MAX_OFFSET_SEC = 0.05;
const SECONDS = 4;
const TOPOLOGIES = ['worker', 'main'];

/** The time between each flash and the burst nearest to it. */
function offsets({ flashes, bursts }) {
    return flashes.map((flash) =>
        bursts
            .map((burst) => flash - burst)
            .reduce((best, offset) => (Math.abs(offset) < Math.abs(best) ? offset : best), Infinity)
    );
}

const server = createStaticServer(root, { smokeSiblings: true });
const port = await listen(server);
let failed = false;
let browser;
try {
    browser = await launchChromium(loadPlaywright(root).chromium, 'software', {});
    for (const topology of TOPOLOGIES) {
        const page = await browser.newPage();
        page.on('pageerror', (error) => console.error('[browser:pageerror]', error.message));
        if (process.env.PM_DEBUG_CONSOLE) page.on('console', (message) => console.log('[browser]', message.text()));
        await page.goto(
            `http://127.0.0.1:${port}/tests/wasm-smoke/record_clip.html?${new URLSearchParams({
                module: rootRelative(root, resolve(root, modulePath)),
                seconds: String(SECONDS),
                topology,
            })}`
        );
        await page.waitForFunction(() => window.__projectMClipReady);
        await page.click('#start');
        const result = await (
            await page.waitForFunction(() => window.__projectMClipResult, null, { timeout: 90_000 })
        ).jsonValue();
        const fail = (message) => {
            console.error(`FAIL (${topology}): ${message}`);
            failed = true;
        };
        if (result.error) {
            fail(result.error);
            await page.close();
            continue;
        }
        const delays = offsets(result.file);
        console.log(topology, JSON.stringify({ ...result, delays: delays.map((value) => Math.round(value * 1000)) }));
        if (result.errors.length > 0) fail(`errors: ${result.errors.join('; ')}`);
        if (result.resized.join() !== '400,300') fail(`the canvas was not resized: ${result.resized.join('x')}`);
        if (result.silent.hasAudio || !(result.silent.bytes > 0))
            fail('a clip with nothing playing should be silent video');
        if (!result.clip.hasAudio || result.file.codecs[1] === null) fail('the clip has no sound track');
        if (result.file.size.join() !== '320,180') fail(`the video is ${result.file.size.join('x')}`);
        if (result.png.join() !== '400,300,image/png') fail(`the picture is ${result.png.join()}`);
        if (Math.abs(result.file.seconds - SECONDS) > 0.5) fail(`${result.file.seconds} s of video, wanted ${SECONDS}`);
        if (delays.length < 4) fail(`only ${delays.length} flashes in the file`);
        // A flash cannot be placed better than the frames are apart, and software GL, sharing its
        // cores with the encoder, now and then holds one back. So the typical offset is held to
        // the limit (anything systematic shows there), and all but one flash to the limit plus the
        // time the picture before it stood.
        const sorted = delays.map(Math.abs).sort((a, b) => a - b);
        const median = sorted[Math.floor(sorted.length / 2)] ?? Infinity;
        if (median > MAX_OFFSET_SEC) fail(`flashes are typically ${Math.round(median * 1000)} ms from their burst`);
        const late = delays.filter(
            (delay, index) => delay - result.file.gaps[index] > MAX_OFFSET_SEC || delay < -MAX_OFFSET_SEC
        );
        if (late.length > 1) fail(`${late.length} of ${delays.length} flashes are too far from their burst`);
        await page.close();
    }
} finally {
    await browser?.close();
    server.close();
}
if (failed) process.exit(1);
console.log('record clip: OK');
