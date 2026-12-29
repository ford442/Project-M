#!/usr/bin/env node
/**
 * The benchmark page (html/projectm-benchmark.html) in a real browser, start to finish: every
 * backend and feedback precision on a small canvas, with the reload between groups, the record,
 * and "Optimise for this device". Chromium draws in software here, so the numbers mean nothing and
 * only their shape is checked; what the page computes from them is tests/web's business.
 *
 * Usage:
 *   node tests/wasm-smoke/benchmark_page.mjs [--webgpu-module <glue>] [--webgl-module <glue>]
 */

import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { matrixRecordProblems } from './lib/frame-budget-matrix.mjs';
import { createStaticServer, detectRepoRoot, launchChromium, listen, loadPlaywright, rootRelative } from './lib/harness-runtime.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
const options = {
    webgpu: 'cmake-build/wasm-smoke-webgpu/projectm-v.030-thread.js',
    webgl: 'cmake-build/wasm-smoke/projectm-v.030-thread.js',
};
for (let i = 2; i < process.argv.length; i += 1) {
    const arg = process.argv[i];
    if (arg === '--webgpu-module') options.webgpu = process.argv[++i];
    else if (arg === '--webgl-module') options.webgl = process.argv[++i];
    else throw new Error(`Unknown argument: ${arg}`);
}

const { chromium } = loadPlaywright(root);
const server = createStaticServer(root, { smokeSiblings: true });
const port = await listen(server);
const url = (path) => rootRelative(root, resolve(root, path));
const FRAMES = 12;
const PRESETS = 5;

let failed = false;
const check = (ok, what) => {
    console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`);
    failed ||= !ok;
};

/** One whole run in a browser of `mode`; `backends` are the ones that have to produce runs. */
async function runPage(mode, backends) {
    console.log(`${mode}:`);
    const browser = await launchChromium(chromium, mode);
    const page = await browser.newPage({ viewport: { width: 1000, height: 800 } });
    const errors = [];
    let loads = 0;
    page.on('load', () => (loads += 1));
    page.on('pageerror', (error) => {
        if (error.message !== "Unable to load a worklet's module.") errors.push(error.message);
    });
    if (process.env.PM_DEBUG_CONSOLE) page.on('console', (message) => console.log(`    [${message.type()}] ${message.text()}`));
    try {
        await page.addInitScript((overrides) => {
            window.__projectMBenchmark = overrides;
        }, {
            wasmScriptUrl: url(options.webgl),
            webgpuWasmScriptUrl: url(options.webgpu),
            presetBases: [`http://localhost:${port}${url('presets/custom')}/`],
            frames: FRAMES,
            warmupFrames: 3,
            // Two sizes, so the size is seen to change; software rendering cannot do 4K in a test's time.
            resolutions: [{ id: 'small', width: 320, height: 180 }, { id: 'medium', width: 480, height: 270 }],
        });
        // localhost is a secure context, which navigator.gpu needs.
        await page.goto(`http://localhost:${port}${url('html/projectm-benchmark.html')}`, { waitUntil: 'load', timeout: 60000 });
        await page.locator('#start').click();
        await page.locator('#results:not([hidden])').waitFor({ timeout: 600000 });

        const record = JSON.parse(await page.locator('#json').inputValue());
        const groups = 2 * 2 * 2;
        check(matrixRecordProblems(record).length === 0, `the record is a benchmark-page frame-budget/1 (${matrixRecordProblems(record).slice(0, 3).join('; ')})`);
        check(record.softwareGl === true && record.source.environment.device.class === 'software', `software rendering is called that (${record.gpu})`);
        check(record.failed.length === 0, `no preset failed (${JSON.stringify(record.failed)})`);
        const ran = [...new Set(record.presets.map((run) => run.backend))].sort();
        check(JSON.stringify(ran) === JSON.stringify(backends), `runs on ${backends.join(' and ')} (${ran.join(', ')})`);
        const expectedRuns = backends.length * 4 * PRESETS;
        check(record.presets.length === expectedRuns, `${expectedRuns} runs (${record.presets.length})`);
        check(record.skipped.length === groups - backends.length * 4, `the other groups are skipped with a reason (${JSON.stringify(record.skipped.slice(0, 1))})`);
        // The first load shows the form and runs the first group; every other group starts with a reload.
        check(loads === backends.length * 4, `the page reloaded between groups, and only for those that run (${loads} loads)`);
        check(record.presets.every((run) => run.frameMs.count === FRAMES && run.intervalMs.count === FRAMES - 1), `${FRAMES} frames each`);
        check(record.presets.every((run) => run.frameMs.p50 > 0 && run.intervalMs.p50 > 0), 'every run has times');
        const bitsSeen = await page.evaluate(() => JSON.parse(sessionStorage.getItem('projectm:benchmark')).cells);
        const wrongBits = Object.entries(bitsSeen).flatMap(([group, cells]) =>
            Object.values(cells).filter((cell) => cell.feedbackBits.length > 0 && String(cell.feedbackBits) !== group.split('-').pop()).map(() => group));
        check(wrongBits.length === 0, `the engine ran the feedback precision of its group (${[...new Set(wrongBits)].join(', ')})`);
        const size = await page.evaluate(() => [document.getElementById('mcanvas').width, document.getElementById('mcanvas').height]);
        check(size[0] === 480 && size[1] === 270 && record.presets.at(-1).width === 480, `the canvas has the last group's size in device pixels (${size.join('x')})`);
        for (const backend of backends) {
            const timed = record.presets.filter((run) => run.backend === backend && run.gpuMs?.count > 0);
            const offered = record.source.environment[backend === 'webgl' ? 'gpuTimerWebgl' : 'gpuTimerWebgpu'];
            console.log(`       ${backend}: GPU timer ${offered ? 'offered' : 'not offered'}, ${timed.length} runs with GPU times`);
            if (offered) {
                check(timed.length > 0, `${backend}: GPU times where the browser has a timer`);
                check(timed.every((run) => Math.abs(Object.values(run.gpuStagesMs).reduce((sum, stage) => sum + stage.mean, 0) - run.gpuMs.mean) < 0.05),
                    `${backend}: the stages add up to the GPU time`);
            }
        }

        await page.locator('#optimise').click();
        const stored = await page.evaluate(() => ({ gpu: localStorage.getItem('gpu'), maxDpr: localStorage.getItem('maxDpr'), meshQuality: localStorage.getItem('meshQuality') }));
        check(['webgl', 'webgpu'].includes(stored.gpu) && ['high', 'low'].includes(stored.meshQuality), `"Optimise for this device" stored ${JSON.stringify(stored)}`);
        await page.locator('#forget').click();
        check(await page.evaluate(() => localStorage.getItem('gpu')) === null, '"Forget stored settings" removed it');

        // A reload shows the same results; "Run again" starts over.
        await page.reload({ waitUntil: 'load' });
        check(await page.locator('#results:not([hidden])').count() === 1, 'a reload keeps the results');
        await page.locator('#again').click();
        await page.locator('#setup:not([hidden])').waitFor({ timeout: 30000 });
        check(await page.evaluate(() => sessionStorage.getItem('projectm:benchmark')) === null, '"Run again" clears the progress');
        check(errors.length === 0, `no page errors (${JSON.stringify(errors)})`);
    } catch (error) {
        check(false, String(error));
        console.log(`       status: ${await page.locator('#status').textContent().catch(() => '?')}`);
    } finally {
        await browser.close();
    }
}

try {
    await runPage('webgpu', ['webgl', 'webgpu']);
    // Without an adapter the WebGPU half is skipped, not failed.
    await runPage('software', ['webgl']);
} finally {
    server.close();
}

if (failed) {
    console.error('benchmark page smoke FAILED');
    process.exit(1);
}
console.log('benchmark page smoke passed');
