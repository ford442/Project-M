// The page's half of mash-ups: the commands (app-shell/mashup.js) and the panel
// (app-shell/mashup-ui.js), over a fake context and a fake DOM. The session
// behind them is projectm-mashup-session.test.mjs's.

import assert from 'node:assert/strict';
import test from 'node:test';

import { createMashupHandlers } from '../../html/app-shell/mashup.js';
import { createClipHandlers } from '../../html/app-shell/clips.js';
import { createPerformanceHandlers } from '../../html/app-shell/commands.js';
import { createContextMashups } from '../../html/context/mashup.js';
import { createCommandRegistry } from '../../html/projectm-commands.js';
import { bytesToText, parseMilk } from '../../html/projectm-mashup.js';
import { describeDonor } from '../../html/projectm-mashup-recipe.js';
import { SWITCH_TIMEOUT_MS } from '../../html/projectm-mashup-session.js';
import { resolveParams } from '../../html/projectm-params.js';
import { notePresetUrl, presetSwitched, resetSceneForTests } from '../../html/projectm-scene.js';
import { installFakeIndexedDb, resetFakeIndexedDb } from './helpers/fake-indexeddb.mjs';
import { createFakeDocument } from './helpers/fake-dom.mjs';

const milk = (n) => [`fDecay=0.9${n}`, `zoom=1.0${n}`, `per_frame_1=q1 = ${n};`, `wavecode_0_enabled=1`].join('\n');
const CORPUS = {
    version: 'c0',
    presets: [1, 2, 3].map((n) => ({
        file: `p${n}.milk`,
        base: 'custom_milk_fixed',
        ...describeDonor(parseMilk(milk(n))),
    })),
};

const settle = async () => {
    for (let i = 0; i < 5; i += 1) await new Promise((resolve) => setImmediate(resolve));
};

/** Serves the manifest and the donors. */
function installFetch() {
    const previous = globalThis.fetch;
    globalThis.fetch = async (url) => {
        const body = String(url).endsWith('.json')
            ? JSON.stringify(CORPUS)
            : milk(Number(/p(\d)\.milk$/.exec(String(url))?.[1] ?? 1));
        return new Response(body, { headers: { 'content-type': 'text/plain' } });
    };
    return () => {
        globalThis.fetch = previous;
    };
}

function setup() {
    resetSceneForTests();
    notePresetUrl('/presets/custom_p1.milk', 'https://x.test/custom_milk_fixed/p1.milk', 'p1');
    presetSwitched('/presets/custom_p1.milk');

    const page = { statuses: [], writes: [], calls: [], limiter: [], fallbacks: 0, changes: 0, downloads: [] };
    const state = { flashLimit: false, locked: false };
    const rhythm = new Map();
    let mashups;
    let frame = 0;
    const transport = {
        writePreset(vfsPath, bytes) {
            page.writes.push({ vfsPath, text: bytesToText(bytes) });
            queueMicrotask(() => mashups.presetSwitched(vfsPath));
        },
        async captureFrame() {
            frame += 1;
            const data = new Uint8ClampedArray(64 * 4);
            for (let i = 0; i < 64; i += 1) data.set((i + frame) % 2 ? [220, 60, 60, 255] : [10, 10, 80, 255], i * 4);
            return { width: 8, height: 8, data };
        },
        callVoid(name, vfsPath) {
            page.calls.push([name, vfsPath]);
            queueMicrotask(() => mashups.presetSwitched(vfsPath));
        },
    };
    let ready = true;
    const context = {
        get ready() {
            return ready;
        },
        transport,
        setFlashLimit: (on) => page.limiter.push(on),
        on(type, listener) {
            rhythm.set(type, listener);
            return () => rhythm.delete(type);
        },
    };

    const { document } = createFakeDocument();
    const createElement = document.createElement;
    document.createElement = (tag) => {
        const element = createElement(tag);
        if (tag === 'a') element.click = () => page.downloads.push({ name: element.download, href: element.href });
        return element;
    };
    const windowRef = {
        URL: { createObjectURL: () => 'blob:x', revokeObjectURL: () => page.downloads.push('revoked') },
        Blob,
        setTimeout: (callback) => callback(),
    };

    mashups = createMashupHandlers({
        state,
        getContext: () => context,
        blockedByLock: () => state.locked,
        fallback: () => {
            page.fallbacks += 1;
        },
        showStatus: (message) => page.statuses.push(message),
        onChange: () => {
            page.changes += 1;
        },
        documentRef: document,
        windowRef,
        corpusUrl: 'https://x.test/mashup_corpus.json',
        sleep: (ms) => (ms === SWITCH_TIMEOUT_MS ? new Promise(() => {}) : Promise.resolve()),
    });
    const commands = createCommandRegistry();
    commands.bind(mashups.handlers);

    return {
        mashups,
        commands,
        page,
        state,
        rhythm,
        document,
        context,
        notReady: () => {
            ready = false;
        },
    };
}

/** Every element below `root`, itself included. */
const all = (root) => [root, ...root.children.flatMap(all)];
const buttonsNamed = (root, text) => all(root).filter((el) => el.tagName === 'BUTTON' && el.textContent === text);
const press = async (element) => {
    element.dispatch('click');
    await settle();
};

async function withBrowser(run) {
    resetFakeIndexedDb();
    const restoreIdb = installFakeIndexedDb();
    const restoreFetch = installFetch();
    try {
        await run();
    } finally {
        restoreFetch();
        restoreIdb();
        resetSceneForTests();
    }
}

test('nothing is loaded or changed until a mash-up command runs', async () => {
    await withBrowser(async () => {
        const { mashups, document, page } = setup();
        mashups.presetSwitched('/presets/a.milk');
        mashups.cancel();
        assert.equal(mashups.isGenerated(), false);
        assert.equal(mashups.linkText(), null);
        assert.equal(document.getElementById('pm-mashup'), null);
        assert.deepEqual(page.limiter, []);
        mashups.dispose();
    });
});

test('the commands make, mutate, keep and undo a mash-up, and open the panel once', async () => {
    await withBrowser(async () => {
        const { mashups, commands, page, document } = setup();
        assert.deepEqual(await commands.run('keepMashup'), {
            status: 'rejected',
            message: 'There is no mash-up to keep: press Mash-up first.',
        });
        assert.equal((await commands.run('undoMashup')).status, 'rejected');

        assert.equal((await commands.run('mashup')).status, 'done');
        const panel = document.getElementById('pm-mashup');
        assert.equal(panel.hidden, false);
        assert.equal(mashups.isGenerated(), true);
        assert.deepEqual(page.limiter, [true]);
        assert.match(mashups.linkText(), /^1\.c0\./);

        assert.equal((await commands.run('showMashup')).status, 'done');
        assert.equal(panel.hidden, true);
        assert.equal((await commands.run('mutateMashup')).status, 'done');
        assert.equal(panel.hidden, true, 'a closed panel stays closed');
        assert.equal((await commands.run('keepMashup')).status, 'done');
        assert.match(page.statuses.at(-1), /^Saved ★ mash-up/);

        assert.equal((await commands.run('undoMashup')).status, 'done');
        await settle();
        assert.equal((await commands.run('undoMashup')).status, 'done');
        await settle();
        assert.deepEqual(page.calls, [['loadPresetFileHard', '/presets/custom_p1.milk']]);
        assert.equal(mashups.isGenerated(), false);
        assert.deepEqual(page.limiter.at(-1), false);
        mashups.dispose();
        await settle();
        assert.equal(document.getElementById('pm-mashup'), null);
    });
});

test('parts are kept and re-rolled by their number', async () => {
    await withBrowser(async () => {
        const { commands, page, document } = setup();
        await commands.run('mashup');
        const panel = document.getElementById('pm-mashup');
        assert.equal((await commands.run('lockMashupSlot', 3)).status, 'done');
        const [keepWarp] = buttonsNamed(panel, 'Keep').slice(3);
        assert.equal(keepWarp.getAttribute('aria-pressed'), 'true');
        const before = page.writes.length;
        assert.equal((await commands.run('rerollMashup', 4)).status, 'done');
        assert.equal(page.writes.length, before + 1);
        assert.equal((await commands.run('rerollMashup', 99)).status, 'rejected', 'not one of the choices');
        // No slot named (a page button): the panel.
        const hidden = panel.hidden;
        await commands.run('rerollMashup');
        assert.equal(panel.hidden, !hidden);
        assert.equal((await commands.run('lockMashupSlot')).status, 'done');
    });
});

test('evolve asks for beat events only while it is on', async () => {
    await withBrowser(async () => {
        const { mashups, commands, page, rhythm } = setup();
        assert.equal((await commands.run('evolveMashup', 4)).status, 'done');
        assert.deepEqual([...rhythm.keys()], ['bar', 'section']);
        for (let i = 0; i < 4; i += 1) rhythm.get('bar')({});
        rhythm.get('section')({});
        await settle();
        assert.equal(page.writes.length, 1);
        mashups.presetSwitched(page.writes[0].vfsPath);
        assert.equal((await commands.run('evolveMashup', 0)).status, 'done');
        assert.equal(rhythm.size, 0);
        mashups.dispose();
    });
});

test('the panel drives the same commands, and lists what was kept', async () => {
    await withBrowser(async () => {
        const { commands, page, document } = setup();
        await commands.run('showMashup');
        const panel = document.getElementById('pm-mashup');
        const one = (text) => buttonsNamed(panel, text)[0];
        await press(one('Mash-up'));
        assert.equal(page.writes.length, 1);
        assert.equal(one('★ Keep').disabled, false);
        await press(one('Mutate'));
        await press(buttonsNamed(panel, '↻')[1]);
        await press(buttonsNamed(panel, 'Keep')[0]);
        assert.equal(buttonsNamed(panel, 'Keep')[0].getAttribute('aria-pressed'), 'true');
        await press(one('★ Keep'));
        await press(one('Download .milk'));
        assert.match(page.downloads[0].name, /^mash-up_[0-9a-f]{8}\.milk$/);
        assert.equal(page.downloads[1], 'revoked');

        const select = all(panel).find((el) => el.tagName === 'SELECT');
        select.value = '8';
        select.dispatch('change');
        await settle();
        assert.equal(select.value, '8');

        const kept = buttonsNamed(panel, 'Play');
        assert.equal(kept.length, 1);
        const written = page.writes.length;
        kept[0].onclick();
        await settle();
        assert.equal(page.writes.length, written + 1);

        await press(one('Undo'));
        buttonsNamed(panel, 'Delete')[0].onclick();
        await settle();
        assert.equal(buttonsNamed(panel, 'Play').length, 0);

        await press(one('×'));
        assert.equal(panel.hidden, true);
    });
});

test('the lock and an engine that is still starting refuse, with the reason', async () => {
    await withBrowser(async () => {
        const locked = setup();
        locked.state.locked = true;
        assert.deepEqual(await locked.commands.run('mashup'), { status: 'rejected', message: 'The preset is locked.' });
        assert.equal((await locked.commands.run('undoMashup')).status, 'rejected');

        const starting = setup();
        starting.notReady();
        assert.match((await starting.commands.run('mashup')).message, /still starting/);
    });
});

test('a link opens its mash-up; a bad one does not', async () => {
    await withBrowser(async () => {
        const from = setup();
        await from.commands.run('mashup');
        const link = from.mashups.linkText();

        const to = setup();
        assert.equal(await to.mashups.openLink(link), true);
        assert.equal(to.page.writes[0].text, from.page.writes[0].text);
        assert.equal(await setup().mashups.openLink('junk'), false);
    });
});

test('Copy Link links the mash-up, and the limiter stays on over one', async () => {
    const { document } = createFakeDocument();
    document.querySelectorAll = () => [];
    let copied = '';
    const params = resolveParams('?flashLimit=0', null);
    const windowRef = {
        location: { href: 'https://x.test/projectm-core.html?old=1' },
        navigator: {
            clipboard: {
                writeText: async (text) => {
                    copied = text;
                },
            },
        },
        localStorage: { getItem: () => null },
    };
    resetSceneForTests();
    const clips = createClipHandlers({
        state: { recording: false, flashLimit: false, transparent: false, qValues: {} },
        params,
        getContext: () => null,
        getPresetName: () => 'x',
        showStatus: () => {},
        onChange: () => {},
        documentRef: document,
        windowRef,
        getMashupLink: () => '1.c0.1.a.b.c.d.e..0',
    });
    clips.refreshLinkButton();
    await clips.handlers.copyLink();
    assert.equal(copied, 'https://x.test/projectm-core.html?mashup=1.c0.1.a.b.c.d.e..0');

    const limiter = [];
    const statuses = [];
    const state = { flashLimit: true, switchOnBars: false, qValues: {} };
    const handlers = createPerformanceHandlers({
        state,
        getContext: () => ({ ready: true, setFlashLimit: (on) => limiter.push(on) }),
        getPicker: () => null,
        blockedByLock: () => false,
        weeksOnFire: false,
        weeksPreset: () => false,
        flashLimitForced: () => true,
        showStatus: (message) => statuses.push(message),
    });
    await handlers.flashLimit();
    assert.equal(state.flashLimit, false, 'the setting changes');
    assert.deepEqual(limiter, [true], 'the limiter does not, while a generated preset is up');
    assert.match(statuses[0], /stays on for generated presets/);
    await handlers.flashLimit();
    assert.deepEqual(limiter, [true, true]);
});

test('context.mashup(): shows one, gives it again from its recipe, and holds the limiter on', async () => {
    await withBrowser(async () => {
        const limiter = [];
        const written = [];
        const listeners = new Map();
        let frame = 0;
        const context = {
            flashLimitForced: false,
            transport: {
                writePreset(vfsPath, bytes) {
                    written.push({ vfsPath, text: bytesToText(bytes) });
                    queueMicrotask(() => listeners.get('preset-changed')({ path: vfsPath }));
                },
                async captureFrame() {
                    frame += 1;
                    const data = new Uint8ClampedArray(64 * 4);
                    for (let i = 0; i < 64; i += 1) data.set((i + frame) % 2 ? [220, 60, 60] : [10, 10, 80], i * 4);
                    return { width: 8, height: 8, data };
                },
                callVoid() {},
                setFlashLimit: (enabled, threshold) => limiter.push([enabled, threshold]),
            },
            on(type, listener) {
                listeners.set(type, listener);
                return () => listeners.delete(type);
            },
        };
        let wanted = null;
        const mashups = createContextMashups({
            context,
            options: { documentRef: { visibilityState: 'visible' }, flashLimit: false },
            corpusUrl: new URL('https://x.test/mashup_corpus.json'),
            wantedFlashLimit: () => wanted,
        });

        const made = await mashups.mashup({ seed: 3 });
        assert.match(made.name, /^mash-up [0-9a-f]{8}$/);
        assert.equal(made.seed, 3);
        assert.equal(made.text, written[0].text);
        assert.equal(context.flashLimitForced, true);
        assert.deepEqual(limiter.at(-1), [true, undefined]);

        const again = await mashups.mashup({ recipe: made.recipe });
        assert.equal(again.text, made.text);

        // Another context's mash-up on a shared Module is not this engine's switch.
        listeners.get('preset-changed')({ path: '/presets/mashup_ctx99_0.milk' });
        listeners.get('preset-changed')({});
        assert.equal(context.flashLimitForced, true);

        // Another preset: the limiter goes back to what the host asked for.
        wanted = { enabled: false, threshold: 0.1 };
        listeners.get('preset-changed')({ path: '/presets/theirs.milk' });
        assert.equal(context.flashLimitForced, false);
        assert.deepEqual(limiter.at(-1), [false, 0.1]);

        // Another collection starts a new session; one that cannot be read gives null.
        assert.ok(await mashups.mashup({ corpusUrl: 'https://x.test/other.json', presetBases: () => ['./'] }));
        assert.equal(await mashups.mashup({ recipe: 'junk' }), null);

        mashups.dispose();
        assert.equal(listeners.size, 0);
        assert.equal(context.flashLimitForced, false);
    });
});
