#!/usr/bin/env node
/**
 * The page's ?gpu= switch in a real browser, through ProjectMContext (tests/wasm-smoke/gpu_switch.html),
 * on both render topologies:
 *
 *   - ?gpu=webgpu and ?gpu=auto on a Chromium with a WebGPU adapter (SwiftShader) load the webgpu bundle,
 *     draw a preset with it, and after device.destroy() recover on a new device and draw it again;
 *   - ?gpu=auto on a Chromium without an adapter loads the WebGL 2 bundle only, and the page logs no
 *     warning and no error.
 *
 * What the pictures look like is webgpu.mjs's business; here they only have to be there.
 *
 * Usage:
 *   node tests/wasm-smoke/gpu_switch.mjs [--webgpu-module <glue>] [--webgl-module <glue>] [worker|main ...]
 */

import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { decodePng } from './lib/png.mjs';
import { createStaticServer, detectRepoRoot, launchChromium, listen, loadPlaywright, rootRelative } from './lib/harness-runtime.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
const options = {
    webgpu: 'cmake-build/wasm-smoke-webgpu/projectm-v.030-thread.js',
    webgl: 'cmake-build/wasm-smoke/projectm-v.030-thread.js',
    topologies: [],
};
for (let i = 2; i < process.argv.length; i += 1) {
    const arg = process.argv[i];
    if (arg === '--webgpu-module') options.webgpu = process.argv[++i];
    else if (arg === '--webgl-module') options.webgl = process.argv[++i];
    else if (arg === 'worker' || arg === 'main') options.topologies.push(arg);
    else throw new Error(`Unknown argument: ${arg}`);
}
if (options.topologies.length === 0) options.topologies = ['worker', 'main'];

const { chromium } = loadPlaywright(root);
const server = createStaticServer(root, { smokeSiblings: true });
const port = await listen(server);
const url = (path) => rootRelative(root, resolve(root, path));

let failed = false;

/**
 * Warnings Chromium logs by itself: SwiftShader readbacks, and a requestAdapter() that finds nothing.
 * A bare page gets the last wording from Chromium 131 (Playwright 1.49, what CI installs) and
 * "No available adapters." from newer ones.
 */
const BROWSER_REMARKS = /GL Driver Message|GPU stall|^No available adapters\.$|^Failed to create WebGPU Context Provider$/;

/** The share of the view that is not (nearly) black. */
async function litFraction(page) {
    const { data } = decodePng(await page.locator('#view').screenshot());
    let lit = 0;
    for (let i = 0; i < data.length; i += 4) if (Math.max(data[i], data[i + 1], data[i + 2]) > 24) lit += 1;
    return lit / (data.length / 4);
}

/** Waits for a picture: frames keep coming, and a preset takes a few to draw one. */
async function showsPicture(page) {
    for (let attempt = 0; attempt < 40; attempt += 1) {
        if (await litFraction(page) > 0.02) return true;
        await page.waitForTimeout(250);
    }
    return false;
}

/** One page load. `gpu` is its ?gpu=, `expected` the backend that has to draw. */
async function runCase(browser, { gpu, topology, expected }) {
    const label = `?gpu=${gpu} ${topology}`;
    const check = (ok, what) => {
        console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${label}: ${what}`);
        failed ||= !ok;
    };
    const page = await browser.newPage();
    const complaints = [];
    const glue = new Set();
    page.on('request', (request) => {
        const bundle = /(wasm-smoke[\w-]*)\/projectm-v\.\w+-thread\.js$/.exec(new URL(request.url()).pathname);
        if (bundle) glue.add(bundle[1]);
    });
    page.on('console', (message) => {
        if (['error', 'warning'].includes(message.type()) && !BROWSER_REMARKS.test(message.text())) complaints.push(message.text());
        if (process.env.PM_DEBUG_CONSOLE) console.log(`    [${message.type()}] ${message.text()}`);
    });
    page.on('pageerror', (error) => {
        // The page has no audio, so the engine's AudioWorklet module is not there to load.
        if (error.message !== "Unable to load a worklet's module.") complaints.push(error.message);
    });
    try {
        const query = new URLSearchParams({
            gpu, topology, webgl: url(options.webgl), webgpu: url(options.webgpu), preset: url('presets/tests/250-wavecode.milk'),
        });
        // localhost is a secure context, which navigator.gpu needs.
        await page.goto(`http://localhost:${port}${url('tests/wasm-smoke/gpu_switch.html')}?${query}`, { waitUntil: 'load', timeout: 60000 });
        await page.waitForFunction(() => window.__gpuSwitchReady !== undefined, null, { timeout: 120000 });
        const state = await page.evaluate(() => window.__gpuSwitch.state());
        check(state.backend === expected && state.topology === topology, `draws with ${expected} (${JSON.stringify(state)})`);
        check(state.gpuFallbacks.length === (expected === 'webgl' ? 1 : 0), 'the fallback is reported exactly when there is one');
        check([...glue].every((name) => (name.includes('webgpu') ? 'webgpu' : 'webgl') === expected), `only that bundle was fetched (${[...glue].join(', ')})`);
        check(await showsPicture(page), 'shows a picture');
        check(complaints.length === 0, `nothing on the console (${JSON.stringify(complaints)})`);

        if (expected === 'webgpu') {
            await page.evaluate(() => window.__gpuSwitch.destroyDevice());
            const recovered = await page.waitForFunction(() => window.__gpuSwitch.recovered(), null, { timeout: 30000 }).then(() => true, () => false);
            check(recovered, 'device.destroy(): the overlay came and went, and the context was read again');
            check(await page.evaluate(() => window.__gpuSwitch.engineHandle()) > 0, 'device.destroy(): the engine was rebuilt');
            check(await showsPicture(page), 'device.destroy(): shows a picture again');
            const after = await page.evaluate(() => window.__gpuSwitch.state());
            check(after.backend === 'webgpu' && after.errors.length === 0, `device.destroy(): no errors (${JSON.stringify(after.errors)})`);
        }
    } catch (error) {
        check(false, String(error));
    } finally {
        await page.close();
    }
}

try {
    // One browser with an adapter, one without; each case is a page of its own.
    await Promise.all([
        ['webgpu', ['webgpu', 'auto'], 'webgpu'],
        ['software', ['auto'], 'webgl'],
    ].map(async ([mode, values, expected]) => {
        const browser = await launchChromium(chromium, mode);
        try {
            for (const topology of options.topologies) {
                // `auto` picks what `webgpu` names, so one topology is enough for it.
                for (const gpu of values) {
                    if (gpu === 'auto' && expected === 'webgpu' && topology !== options.topologies[0]) continue;
                    await runCase(browser, { gpu, topology, expected });
                }
            }
        } finally {
            await browser.close();
        }
    }));
} finally {
    server.close();
}

if (failed) {
    console.error('?gpu= switch smoke FAILED');
    process.exit(1);
}
console.log('?gpu= switch smoke passed');
