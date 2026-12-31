// Which presets the page starts with (html/app-shell/presets.js), in the one case
// the whole-shell tests do not reach: a replay link already put one on screen.

import assert from 'node:assert/strict';
import test from 'node:test';

import { createShellPresets } from '../../html/app-shell/presets.js';

const LISTING = '<a href="one.milk">one.milk</a><a href="two.milk">two.milk</a>';

async function start({ weeksOnFire }) {
    const written = [];
    const fetched = [];
    const context = {
        transport: {
            supports: () => true,
            writePreset: (path, _bytes, mode, seed) => written.push([path.replace(/\d+/, 'N'), mode, typeof seed]),
        },
    };
    const windowRef = { location: new URL('https://projectm.test/app/projectm-core.html') };
    const savedFetch = globalThis.fetch;
    globalThis.fetch = async (url) => {
        fetched.push(String(url));
        return new Response(String(url).endsWith('.milk') ? 'milk' : LISTING);
    };
    const presets = createShellPresets({
        profile: { requirePresetDir: false },
        windowRef,
        storage: null,
        state: { startupPresetsLoaded: false },
        weeksOnFire,
        getContext: () => context,
        getModule: () => null,
    });
    const settle = async (count) => {
        for (let i = 0; i < 100 && written.length < count; i += 1)
            await new Promise((resolve) => setTimeout(resolve, 2));
    };
    await presets.loadStartupPresets(true);
    await settle(0);
    return { presets, written, fetched, settle, restore: () => (globalThis.fetch = savedFetch) };
}

test('a page opened with a replay link loads no preset over it', async () => {
    const page = await start({ weeksOnFire: false });
    page.restore();
    assert.deepEqual([page.fetched, page.written], [[], []]);
});

test('nor in weeks mode, where Random and Next still have their list', async () => {
    const page = await start({ weeksOnFire: true });
    try {
        assert.deepEqual([page.fetched, page.written], [[], []]);
        assert.equal(page.presets.weeksPreset(), true);
        await page.settle(1);
        assert.deepEqual(page.written, [['/presets/weeks_pick_N.milk', 'load-hard', 'number']]);
    } finally {
        page.restore();
    }
});
