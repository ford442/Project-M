#!/usr/bin/env node
/**
 * The webgpu flavor of the bundle in a real browser (tests/wasm-smoke/webgpu.html), on Chromium's
 * SwiftShader WebGPU adapter.
 *
 *   - presets/tests/000-empty.milk and presets with waves, warp and composite shaders, blur and
 *     noise textures render, and with --webgl-module every captured frame must be the WebGL 2
 *     bundle's picture (MIN_SSIM and MAX_MEAN_DELTA below). The 1/255 gate is native
 *     (scripts/check_wgpu_parity.py), where both APIs draw on one rasterizer; in Chromium, ANGLE
 *     and Dawn put pixels along lines and edges differently, and feedback spreads that.
 *   - what the page shows is what capture_frame_*() reads back: the final flip into the canvas.
 *   - hdrOutput gives a 16-bit float Display P3 canvas with extended tone mapping, says so in the
 *     snapshot, and leaves the picture that is captured alone. A browser without such canvases
 *     has to end up with an 8-bit one and a snapshot that says that.
 *   - a crossfade between two presets goes through the host's own compositor.
 *   - device.destroy() while a host renders: the host refuses to come back without a new device
 *     and renders again with one.
 *   - a canvas without a device is init code 10.
 *   - the context snapshot says webgpu, and neither the device nor the console reports an error.
 *
 * Usage:
 *   node tests/wasm-smoke/webgpu.mjs --module cmake-build/wasm-smoke-webgpu/projectm-v.030-thread.js \
 *     [--webgl-module cmake-build/wasm-smoke/projectm-v.030-thread.js]
 */

import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { compareImages } from './lib/image-diff.mjs';
import {
    createStaticServer, detectRepoRoot, launchChromium, listen, loadPlaywright, rootRelative,
} from './lib/harness-runtime.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
const options = { module: 'cmake-build/wasm-smoke-webgpu/projectm-v.030-thread.js', webglModule: '', presets: [] };
for (let i = 2; i < process.argv.length; i += 1) {
    const arg = process.argv[i];
    if (arg === '--module') options.module = process.argv[++i];
    else if (arg === '--webgl-module') options.webglModule = process.argv[++i];
    else if (arg === '--preset') options.presets.push(process.argv[++i]);
    else throw new Error(`Unknown argument: ${arg}`);
}

const PRESETS = options.presets.length > 0 ? options.presets : [
    'presets/tests/000-empty.milk',
    'presets/tests/110-per_pixel.milk',
    'presets/tests/250-wavecode.milk',
    'presets/tests/260-compshader-noise_lq.milk',
    'presets/tests/310-shaderpass-two-pass-warp.milk',
    'presets/tests/280-compshader-blur3.milk',
];
const FRAMES = [0, 30, 60];
const WIDTH = 96;
const HEIGHT = 72;
// Measured on PRESETS: the right pictures score 0.967 and up, the same pictures one pixel off
// 0.958 and down, flipped ones 0.86 and down. SSIM is on luma, so the mean of each channel is
// checked too, in levels of 255.
const MIN_SSIM = 0.96;
const MAX_MEAN_DELTA = 3;
const BACKEND_WEBGPU = 1;

const { chromium } = loadPlaywright(root);
const server = createStaticServer(root);
const port = await listen(server);
const url = (path) => rootRelative(root, resolve(root, path));

let failed = false;
/** @param {string} message */
const fail = (message) => {
    console.error(`FAIL: ${message}`);
    failed = true;
};

/** Runs the page on one bundle and returns its result. */
async function run(gpu, module) {
    const browser = await launchChromium(chromium, gpu === 'webgpu' ? 'webgpu' : 'software');
    try {
        const page = await browser.newPage();
        page.on('pageerror', (error) => console.error(`[${gpu}:pageerror]`, error.message));
        if (process.env.PM_DEBUG_CONSOLE) page.on('console', (m) => console.log(`[${gpu}]`, m.text()));
        const query = new URLSearchParams({ gpu, module: url(module), frames: FRAMES.join(',') });
        // Both sides evaluate per-pixel code on the CPU, which is all the WebGPU device does.
        query.set('perPixelEval', 'cpu');
        for (const preset of PRESETS) query.append('preset', url(preset));
        // localhost is a secure context, which navigator.gpu needs.
        await page.goto(`http://localhost:${port}${url('tests/wasm-smoke/webgpu.html')}?${query}`, { waitUntil: 'load', timeout: 60000 });
        const handle = await page.waitForFunction(() => window.__projectMWebGpuResult, null, { timeout: 240000 });
        return await handle.jsonValue();
    } finally {
        await browser.close();
    }
}

const image = (pixels) => ({ width: WIDTH, height: HEIGHT, data: Uint8Array.from(pixels) });
const compare = (a, b, pixelThreshold) => compareImages(image(a), image(b), { pixelThreshold });

/** The largest difference between the two pictures' mean colours, in levels of 255. */
function meanDelta(a, b) {
    const sums = [0, 0, 0];
    for (let i = 0; i < a.length; i += 1) if (i % 4 < 3) sums[i % 4] += a[i] - b[i];
    return Math.max(...sums.map((sum) => Math.abs(sum) / (a.length / 4)));
}

const lit = (pixels) => pixels.some((value, i) => i % 4 !== 3 && value > 8);
const name = (path) => path.split('/').pop();

try {
    const [webgpu, webgl] = await Promise.all([
        run('webgpu', options.module),
        options.webglModule ? run('webgl', options.webglModule) : null,
    ]);
    if (!webgpu.ok) throw new Error(`${webgpu.error}\n${[...webgpu.deviceErrors, ...webgpu.consoleErrors].join('\n')}`);
    if (webgl && !webgl.ok) throw new Error(`WebGL 2 bundle: ${webgl.error}`);

    for (const preset of PRESETS) {
        for (const frame of FRAMES) {
            const pixels = webgpu.presets[url(preset)][frame];
            if (!preset.includes('000-empty') && !lit(pixels)) fail(`${name(preset)} frame ${frame} is black`);
            if (webgl) {
                const expected = webgl.presets[url(preset)][frame];
                const { ssim } = compare(expected, pixels, 0);
                const mean = meanDelta(pixels, expected);
                const line = `${name(preset)} frame ${frame} against WebGL 2: SSIM ${ssim.toFixed(3)}, mean colour ${mean.toFixed(2)}/255 off`;
                console.log(line);
                if (!(ssim >= MIN_SSIM) || !(mean <= MAX_MEAN_DELTA)) fail(line);
            }
        }
    }

    if (((webgpu.snapshotExt >>> 16) & 0xf) !== BACKEND_WEBGPU) fail(`context snapshot 0x${webgpu.snapshotExt.toString(16)} does not say webgpu`);
    if (!(webgpu.maxTextureSize >= 8192)) fail(`max texture size ${webgpu.maxTextureSize}`);

    const { before, during, after, allocated, active, stillActive } = webgpu.crossfade;
    if (!allocated || !active || stillActive) fail(`crossfade allocated=${allocated} active=${active} stillActive=${stillActive}`);
    if (compare(before, after, 1).differingFraction < 0.1) fail('the crossfade ends on the preset it started with');
    if (!lit(during)) fail('the frame in the middle of the crossfade is black');

    const shown = compare(webgpu.shown.capture, webgpu.shown.canvas, 1);
    if (!lit(webgpu.shown.canvas) || shown.differingPixels > 0) {
        fail(`the canvas shows something else than the capture: ${shown.differingPixels} pixels differ, at most ${shown.maxChannelDelta}`);
    }

    const { granted, configuration, sdr, hdr } = webgpu.hdr;
    console.log(`HDR canvas: ${granted ? 'yes' : 'no'}, ${JSON.stringify(configuration)}`);
    const isHdr = configuration?.format === 'rgba16float' && configuration.colorSpace === 'display-p3' && configuration.toneMapping === 'extended';
    if (granted !== isHdr) fail('the snapshot and the canvas disagree about hdrOutput');
    const hdrPicture = compare(sdr, hdr, 1);
    if (!lit(hdr) || hdrPicture.differingPixels > 0) {
        fail(`hdrOutput changes the captured frame: ${hdrPicture.differingPixels} pixels differ, at most ${hdrPicture.maxChannelDelta}`);
    }

    if (webgpu.noDevice.host !== 0 || webgpu.noDevice.code !== 10) fail(`a canvas without a device gave ${JSON.stringify(webgpu.noDevice)}`);
    if (webgpu.errorsBeforeLoss.device.length > 0) fail(`device errors:\n  ${webgpu.errorsBeforeLoss.device.join('\n  ')}`);
    if (webgpu.errorsBeforeLoss.console.length > 0) fail(`console errors:\n  ${webgpu.errorsBeforeLoss.console.join('\n  ')}`);

    const { lost } = webgpu;
    if (lost.reason !== 'destroyed' || lost.refused !== 5 || lost.reinit !== 0) {
        fail(`device loss: reason ${lost.reason}, init() without a device ${lost.refused}, with a new one ${lost.reinit}`);
    }
    if (!lit(lost.before) || !lit(lost.after)) fail('no picture before or after the device was replaced');
    if (webgpu.deviceErrors.length > 0) fail(`device errors:\n  ${webgpu.deviceErrors.join('\n  ')}`);
} catch (error) {
    fail(error.stack || String(error));
} finally {
    server.close();
}
console.log(failed ? 'WebGPU smoke FAILED' : 'WebGPU smoke passed');
process.exit(failed ? 1 : 0);
