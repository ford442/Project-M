#!/usr/bin/env node
/**
 * Mash-ups on the real page (docs/MASHUP.md), with the engine in the render
 * worker and on the main thread:
 *   - mash-ups from the shipped collection pass the live check and show a
 *     picture; undo, Download .milk and Copy Link work on them, and so does
 *     context.mashup() of the SDK;
 *   - mash-ups that can only be black are all rejected, although they start from
 *     a bright preset's picture with the flash limiter slowing the fade, and the
 *     page gives up after the last attempt.
 * On projectm_panel2.1ink, the page with keyboard shortcuts, M makes one.
 * With the engine on the main thread it also reports the longest frame while the
 * mash-ups are prepared. On software GL a plain frame is already slow, so that
 * number is gated only with --max-frame-ms (use it on a GPU run).
 * Nothing may be requested from another host.
 *
 * Usage:
 *   node tests/wasm-smoke/mashup_page.mjs --module cmake-build/wasm-smoke/projectm-v.030-thread.js
 *     [--count 5] [--max-frame-ms 50] [--gpu]
 */

import { readFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { parseMilk } from '../../html/projectm-mashup.js';
import { describeDonor } from '../../html/projectm-mashup-recipe.js';
import { MAX_ATTEMPTS } from '../../html/projectm-mashup-session.js';
import { detectRepoRoot, launchChromium, listen, loadPlaywright } from './lib/harness-runtime.mjs';
import { createSiteServer, keepLocal } from './lib/site-server.mjs';

const root = resolve(process.env.PROJECTM_ROOT || detectRepoRoot(dirname(fileURLToPath(import.meta.url))));
const options = {
    module: process.env.PROJECTM_WASM_JS || 'cmake-build/wasm-smoke/projectm-v.030-thread.js',
    count: 5,
    maxFrameMs: 0,
    gpu: false,
};
for (let i = 2; i < process.argv.length; i += 1) {
    const arg = process.argv[i];
    if (arg === '--module') options.module = process.argv[++i];
    else if (arg === '--count') options.count = Number(process.argv[++i]);
    else if (arg === '--max-frame-ms') options.maxFrameMs = Number(process.argv[++i]);
    else if (arg === '--gpu') options.gpu = true;
    else throw new Error(`Unknown argument: ${arg}`);
}

const preset = (extra, comp) =>
    [
        'MILKDROP_PRESET_VERSION=201',
        'PSVERSION=2',
        'PSVERSION_WARP=2',
        'PSVERSION_COMP=2',
        '[preset00]',
        ...extra,
        'comp_1=`shader_body {',
        `comp_2=\`${comp}`,
        'comp_3=`}',
        '',
    ].join('\n');
const BRIGHT = preset(['fDecay=0.98'], 'ret = 0.8 + 0.2*sin(time*3 + uv.x*10);');
const BLACK = preset(['fDecay=0.5', 'fWaveAlpha=0'], 'ret = 0;');

/** A collection whose every part comes from a preset that shows nothing. */
const duds = Array.from({ length: 6 }, (_, i) => `dud${i}.milk`);
const dudFiles = {
    'mashup_corpus.json': JSON.stringify({
        version: 'duds',
        presets: duds.map((file) => ({ file, base: 'custom_milk_fixed', ...describeDonor(parseMilk(BLACK)) })),
    }),
    ...Object.fromEntries(duds.map((file) => [`custom_milk_fixed/${file}`, BLACK])),
};

let failed = false;
const check = (ok, message) => {
    if (ok) return;
    console.error(`FAIL: ${message}`);
    failed = true;
};

const modulePath = resolve(root, options.module);
const browser = await launchChromium(loadPlaywright(root).chromium, options.gpu ? 'gpu' : 'software', {});

/** A server, a context on it, and a way to open the page showing the bright preset. */
async function site(extraFiles) {
    const server = createSiteServer(root, modulePath, { 'replay/bright.milk': BRIGHT, ...extraFiles });
    const port = await listen(server);
    const origin = `http://127.0.0.1:${port}`;
    const context = await browser.newContext({ viewport: { width: 640, height: 480 }, acceptDownloads: true });
    await context.grantPermissions(['clipboard-read', 'clipboard-write'], { origin });
    const outside = await keepLocal(context);
    return {
        outside,
        async open(topology, query = 'replay=/replay/bright.milk', expect = 'bright', file = 'projectm-core.html') {
            const page = await context.newPage();
            page.setDefaultTimeout(120_000);
            const rejected = [];
            page.on('pageerror', (error) => check(false, `${topology}: page error: ${error.message}`));
            page.on('console', (message) => {
                const found = /rejected: (\w+)/.exec(message.text());
                if (found) rejected.push(found[1]);
                if (process.env.PM_DEBUG_CONSOLE) console.log('[browser]', message.text());
            });
            const worker = topology === 'worker' ? '' : '&renderWorker=0';
            await page.goto(`${origin}/${file}?${query}${worker}`);
            await page.waitForFunction(
                (name) => document.querySelector('#preset-name')?.textContent?.includes(name),
                expect
            );
            return { page, rejected };
        },
        async close() {
            await context.close();
            server.close();
        },
    };
}

const title = (page) => page.evaluate(() => document.querySelector('#pm-mashup h2')?.textContent ?? '');

/** Opens the panel with the page's button. */
async function openPanel(page) {
    await page.click('[data-pm-action="showMashup"]');
    await page.waitForSelector('#pm-mashup', { state: 'visible' });
}

const panelButton = (page, label) => page.click(`#pm-mashup button:text-is("${label}")`);

/** Runs `act` and waits for the panel to settle on another name. */
async function change(page, act) {
    const before = await title(page);
    await act();
    await page.waitForFunction((previous) => {
        const now = document.querySelector('#pm-mashup h2')?.textContent;
        return now && now !== previous && !now.includes('checking');
    }, before);
    return title(page);
}

const brightness = (page) =>
    page.evaluate(async () => {
        const { data } = await window.projectMContext.captureFrame();
        let sum = 0;
        for (let i = 0; i < data.length; i += 4) sum += Math.max(data[i], data[i + 1], data[i + 2]);
        return sum / (data.length / 4);
    });

/** Records the time between animation frames; returns a reader that stops it. */
const watchFrames = async (page) => {
    await page.evaluate(() => {
        const times = [];
        let last = performance.now();
        window.__pmFrames = { times, on: true };
        const tick = (now) => {
            times.push(now - last);
            last = now;
            if (window.__pmFrames.on) requestAnimationFrame(tick);
        };
        requestAnimationFrame(tick);
    });
    return async () => {
        const times = await page.evaluate(() => {
            window.__pmFrames.on = false;
            return window.__pmFrames.times.slice(1);
        });
        const sorted = [...times].sort((a, b) => a - b);
        return { median: sorted[sorted.length >> 1] ?? 0, max: sorted.at(-1) ?? 0 };
    };
};

try {
    const real = await site({});
    for (const topology of ['worker', 'main']) {
        const { page, rejected } = await real.open(topology);
        await page.waitForTimeout(1500);
        let idle;
        let stop;
        if (topology === 'main') {
            const stopIdle = await watchFrames(page);
            await page.waitForTimeout(3000);
            idle = await stopIdle();
            stop = await watchFrames(page);
        }
        await openPanel(page);
        const names = [];
        const started = Date.now();
        for (let i = 0; i < options.count; i += 1) {
            const name = await change(page, () => panelButton(page, 'Mash-up'));
            check(/^mash-up [0-9a-f]{8}$/.test(name), `${topology}: mash-up ${i} ended as "${name}"`);
            const lit = await brightness(page);
            check(lit > 3.5, `${topology}: ${name} is on screen and black (${lit.toFixed(1)})`);
            names.push(name);
        }
        const each = (Date.now() - started) / options.count / 1000;
        console.log(
            `${topology}: ${options.count} mash-ups, ${each.toFixed(1)} s each, rejected: ${rejected.join() || 'none'}`
        );
        if (stop) {
            const during = await stop();
            console.log(
                `${topology}: frame ms idle median ${idle.median.toFixed(0)} max ${idle.max.toFixed(0)}; ` +
                    `while mashing median ${during.median.toFixed(0)} max ${during.max.toFixed(0)}`
            );
            if (options.maxFrameMs > 0) {
                check(during.max <= options.maxFrameMs, `a frame took ${during.max.toFixed(0)} ms`);
            }
        }
        check((await page.textContent('#preset-name')).includes(names.at(-1)), `${topology}: preset name not shown`);

        const undone = await change(page, () => panelButton(page, 'Undo'));
        check(undone === names.at(-2), `${topology}: undo showed "${undone}", not "${names.at(-2)}"`);

        const [download] = await Promise.all([
            page.waitForEvent('download'),
            page.click('#pm-mashup button:has-text("Download .milk")'),
        ]);
        const text = readFileSync(await download.path(), 'utf8');
        check(text.includes('made by projectM from parts'), `${topology}: the download credits no donors`);

        await page.bringToFront();
        await page.click('[data-pm-action="copyLink"]');
        await page.waitForFunction(() => document.querySelector('#stat')?.textContent?.startsWith('Link copied'));
        const link = new URL(await page.evaluate(() => navigator.clipboard.readText()));
        check(link.searchParams.has('mashup'), `${topology}: the link has no mash-up: ${link}`);
        // The SDK's way in, on the same engine: a mash-up, and the same one again from its recipe.
        const sdk = await page.evaluate(async () => {
            const first = await window.projectMContext.mashup();
            if (!first) return null;
            const again = await window.projectMContext.mashup({ recipe: first.recipe });
            return { name: first.name, same: again?.text === first.text };
        });
        check(sdk?.same === true, `${topology}: context.mashup() gave ${JSON.stringify(sdk)}`);
        console.log(`${topology}: context.mashup() showed ${sdk?.name}, and again from its recipe`);
        await page.close();

        const linked = await real.open(topology, `mashup=${link.searchParams.get('mashup')}`, names.at(-2));
        check((await brightness(linked.page)) > 0, `${topology}: the linked mash-up shows nothing`);
        console.log(`${topology}: undo, download and link ok for ${names.at(-2)}`);
        await linked.page.close();
    }

    // The other page has the keyboard shortcuts.
    const { page: panel } = await real.open('worker', '', 'Preset', 'projectm_panel2.1ink');
    await panel.waitForFunction(() => window.projectMContext?.ready);
    const keyed = await change(panel, () => panel.keyboard.press('m'));
    check(/^mash-up [0-9a-f]{8}$/.test(keyed), `projectm_panel2: M ended as "${keyed}"`);
    console.log(`projectm_panel2: M made ${keyed}`);
    await panel.close();

    // Both pages ask other hosts for their preset and song lists; none may be for a mash-up.
    const stray = real.outside.filter((url) => /mashup|\.milk/.test(url));
    check(stray.length === 0, `mash-up requests left this machine: ${stray.join()}`);
    await real.close();

    const dud = await site(dudFiles);
    for (const topology of ['worker', 'main']) {
        const { page, rejected } = await dud.open(topology);
        await page.waitForTimeout(1500);
        const started = Date.now();
        await openPanel(page);
        await panelButton(page, 'Mash-up');
        await page.waitForFunction(() => document.querySelector('#stat')?.textContent?.includes('normal preset'));
        console.log(
            `${topology}: black mash-ups rejected (${rejected.join()}) after ${((Date.now() - started) / 1000).toFixed(0)} s`
        );
        check(
            rejected.length === MAX_ATTEMPTS && rejected.every((fault) => fault === 'black'),
            `${topology}: expected ${MAX_ATTEMPTS} black rejections, got ${rejected.join() || 'none'}`
        );
        await page.close();
    }
    await dud.close();
} finally {
    await browser.close();
}
if (failed) process.exit(1);
console.log('mash-up page: OK');
