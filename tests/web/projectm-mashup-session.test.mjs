// Mash-ups on a running engine (projectm-mashup-session.js): the check, the
// retries, undo, locks, evolve, links and saved mash-ups, against a fake
// engine that "renders" whatever picture a test asks for. Plus the store
// (projectm-mashup-store.js) against the fake IndexedDB.

import assert from 'node:assert/strict';
import test from 'node:test';

import { bytesToText, parseMilk } from '../../html/projectm-mashup.js';
import { describeDonor, parseCorpus } from '../../html/projectm-mashup-recipe.js';
import {
    EVOLVE_SECTIONS,
    HISTORY_LIMIT,
    MAX_ATTEMPTS,
    MAX_FADE_SAMPLES,
    SAMPLE_COUNT,
    SWITCH_TIMEOUT_MS,
    corpusIndexOfUrl,
    createCorpusLoader,
    createDonorLoader,
    createMashupSession,
} from '../../html/projectm-mashup-session.js';
import { listMashups, removeMashup, saveMashup } from '../../html/projectm-mashup-store.js';
import { installFakeIndexedDb, resetFakeIndexedDb } from './helpers/fake-indexeddb.mjs';

const milk = (n) =>
    [
        'MILKDROP_PRESET_VERSION=201',
        'PSVERSION_WARP=2',
        'PSVERSION_COMP=2',
        `fDecay=0.9${n}`,
        `zoom=1.0${n}`,
        `wavecode_0_enabled=1`,
        `per_frame_1=q1 = ${n};`,
        `wave_0_per_point1=x = sample * q1;`,
        `warp_1=\`shader_body { ret = uv.xyy * ${n}; }`,
        `comp_1=\`shader_body { ret = uv.yxx * ${n}; }`,
    ].join('\n');

const FILES = [1, 2, 3, 4, 5, 6].map((n) => parseMilk(milk(n)));
const CORPUS = parseCorpus({
    version: 'c0',
    presets: FILES.map((file, i) => ({ file: `p${i}.milk`, base: 'custom_milk_fixed', ...describeDonor(file) })),
});

/** An 8x8 picture: 'moving' passes; 'black' does not. */
function picture(kind, frameNumber) {
    const data = new Uint8ClampedArray(8 * 8 * 4);
    if (kind === 'moving') {
        for (let i = 0; i < 64; i += 1) data.set((i + frameNumber) % 2 ? [200, 40, 40, 255] : [20, 20, 90, 255], i * 4);
    }
    return { width: 8, height: 8, data, frameIndex: frameNumber };
}

/** An 8x8 picture of stripes at `level` brightness. */
function dimming(level, frameNumber) {
    const data = new Uint8ClampedArray(8 * 8 * 4);
    for (let i = 0; i < 64; i += 1) {
        data.set((i + frameNumber) % 2 ? [level, level, level, 255] : [level / 2, level / 2, level / 2, 255], i * 4);
    }
    return { width: 8, height: 8, data, frameIndex: frameNumber };
}

/**
 * A session on a fake engine. `engine.looks` says what each load shows, by load
 * number: 'moving' (default), 'black', 'error' (a logged shader error), 'stuck'
 * (never switches) or 'nocapture'.
 */
function setup(overrides = {}) {
    const engine = {
        looks: () => 'moving',
        writes: [],
        calls: [],
        frames: 0,
        listener: null,
        onFrame: null,
    };
    const events = { statuses: [], generated: [], fallbacks: 0, changes: 0 };
    let locked = false;
    let hidden = false;
    let seed = 0;
    let scene = { vfsPath: '/presets/custom_p5.milk', url: 'https://x.test/custom_milk_fixed/p5.milk', name: 'p5' };
    let session;
    const transport = {
        writePreset(vfsPath, bytes, mode, loadSeed) {
            engine.writes.push({ vfsPath, text: bytesToText(bytes), mode, seed: loadSeed });
            const look = engine.looks(engine.writes.length - 1);
            if (look === 'error') engine.listener?.('warp shader: syntax error');
            if (look === 'stuck') return;
            queueMicrotask(() => session.presetSwitched(vfsPath));
        },
        async captureFrame() {
            if (engine.capture) return engine.capture();
            const look = engine.looks(engine.writes.length - 1);
            if (look === 'nocapture') throw new Error('predates frame capture');
            engine.frames += 1;
            engine.onFrame?.();
            return picture(look === 'black' ? 'black' : 'moving', engine.frames);
        },
        callVoid(name, vfsPath) {
            engine.calls.push([name, vfsPath]);
            queueMicrotask(() => session.presetSwitched(vfsPath));
        },
        onEngineError(listener) {
            engine.listener = listener;
            return () => {
                engine.listener = null;
            };
        },
    };
    session = createMashupSession({
        getTransport: () => transport,
        loadCorpus: async () => CORPUS,
        loadDonor: async (entry) => FILES[CORPUS.presets.indexOf(entry)],
        getScene: () => scene,
        nameScene: () => {},
        setGenerated: (on) => events.generated.push(on),
        fallback: () => {
            events.fallbacks += 1;
        },
        isLocked: () => locked,
        isHidden: () => hidden,
        status: (message) => events.statuses.push(message),
        onChange: () => {
            events.changes += 1;
        },
        sleep: (ms) => (ms === SWITCH_TIMEOUT_MS ? engine.timeout() : Promise.resolve()),
        newSeed: () => (seed += 1),
        now: () => 1234,
        ...overrides,
    });
    // A switch that never comes times out at once; otherwise the timer never fires.
    engine.timeout = () => (engine.looks(engine.writes.length) === 'stuck' ? Promise.resolve() : new Promise(() => {}));
    return {
        session,
        engine,
        events,
        lock: (on) => {
            locked = on;
        },
        hide: (on) => {
            hidden = on;
        },
        setScene: (value) => {
            scene = value;
        },
    };
}

/** Lets queued operations run. */
const settle = () => new Promise((resolve) => setImmediate(resolve));

const donors = (session) => session.snapshot().slots.map((slot) => slot.file);

test('a mash-up that moves is kept, hard-cut, with the flash limiter on', async () => {
    const { session, engine, events } = setup();
    assert.equal(await session.mashup(), 'shown');
    assert.equal(engine.writes.length, 1);
    assert.equal(engine.writes[0].mode, 'load-hard');
    assert.match(engine.writes[0].text, /made by projectM from parts/);
    assert.deepEqual(events.generated, [true]);
    const snapshot = session.snapshot();
    assert.match(snapshot.name, /^mash-up [0-9a-f]{8}$/);
    assert.equal(snapshot.busy, false);
    assert.equal(snapshot.canUndo, true);
    assert.equal(snapshot.slots.filter((slot) => slot.file).length >= 5, true);
    assert.equal(events.statuses.at(-1), snapshot.name);
    assert.ok(events.changes > 0);
});

test('the same seed gives the same mash-up', async () => {
    const one = setup();
    const two = setup();
    await one.session.mashup(77);
    await two.session.mashup(77);
    assert.equal(one.engine.writes[0].text, two.engine.writes[0].text);
    assert.equal(one.engine.writes[0].seed, 77);
});

test('a black candidate is replaced; after five the page shows a normal preset', async () => {
    const some = setup();
    some.engine.looks = (load) => (load < 2 ? 'black' : 'moving');
    assert.equal(await some.session.mashup(), 'shown');
    assert.equal(some.engine.writes.length, 3);

    const none = setup();
    none.engine.looks = () => 'black';
    assert.equal(await none.session.mashup(), 'rejected');
    assert.equal(none.engine.writes.length, MAX_ATTEMPTS);
    assert.equal(none.events.fallbacks, 1);
    assert.match(none.events.statuses.at(-1), /normal preset/);
    assert.equal(none.session.snapshot().canUndo, false);
});

test('a black preset that is still fading from the last picture is waited out, then rejected', async () => {
    const { session, engine } = setup();
    let since = 0;
    let loaded = 0;
    const captureFrame = async () => {
        if (engine.writes.length !== loaded) {
            loaded = engine.writes.length;
            since = 0;
        }
        since += 1;
        engine.frames += 1;
        // The first candidate is black, seen through the flash limiter.
        return loaded === 1 ? dimming(Math.max(0, 200 - since * 20), since) : picture('moving', since);
    };
    engine.capture = captureFrame;
    assert.equal(await session.mashup(), 'shown');
    assert.equal(engine.writes.length, 2);
    assert.ok(engine.frames > 2 * SAMPLE_COUNT);
});

test('a fade that never ends is judged after a while', async () => {
    const { session, engine } = setup();
    engine.capture = async () => {
        engine.frames += 1;
        return dimming(40 + engine.frames * 4, engine.frames);
    };
    assert.equal(await session.mashup(), 'shown');
    assert.equal(engine.frames, SAMPLE_COUNT + MAX_FADE_SAMPLES);
});

test('a logged engine error rejects a candidate, and so does one that never appears', async () => {
    const { session, engine } = setup();
    engine.looks = (load) => (load === 0 ? 'error' : load === 1 ? 'stuck' : 'moving');
    assert.equal(await session.mashup(), 'shown');
    assert.equal(engine.writes.length, 3);
    assert.equal(engine.listener, null, 'the error subscription is given back');
});

test('with nothing to look at a candidate is accepted', async () => {
    const hidden = setup();
    hidden.hide(true);
    hidden.engine.looks = () => 'black';
    assert.equal(await hidden.session.mashup(), 'shown');

    const old = setup();
    old.engine.looks = () => 'nocapture';
    assert.equal(await old.session.mashup(), 'shown');
});

test('another preset arriving drops the check and gives the limiter back', async () => {
    const { session, engine, events } = setup();
    engine.looks = () => 'black';
    engine.onFrame = () => {
        if (engine.frames === 2) session.presetSwitched('/presets/theirs.milk');
    };
    assert.equal(await session.mashup(), 'superseded');
    assert.equal(engine.writes.length, 1, 'no further candidate over the person’s choice');
    assert.equal(events.generated.at(-1), false);
    assert.equal(session.current(), null);
    assert.equal(events.fallbacks, 0);
    assert.equal(session.snapshot().busy, false);
});

test('pressing again, or cancel(), supersedes a check under way', async () => {
    const { session, engine } = setup();
    const first = session.mashup();
    const second = session.mashup();
    assert.deepEqual(await Promise.all([first, second]), ['superseded', 'shown']);
    assert.equal(engine.writes.length, 1);

    const third = session.mashup();
    session.cancel();
    assert.equal(await third, 'superseded');
    session.cancel();
});

test('a candidate that arrives after its operation was dropped is still the one on screen', async () => {
    const { session, engine, events } = setup();
    await session.mashup();
    const { vfsPath } = engine.writes[0];
    session.presetSwitched('/presets/theirs.milk');
    assert.equal(session.current(), null);
    session.presetSwitched(vfsPath);
    assert.equal(session.current().vfsPath, vfsPath);
    assert.equal(events.generated.at(-1), true);
});

test('undo steps back to the mash-up before, then to the preset that was playing', async () => {
    const { session, engine, events } = setup();
    assert.equal(session.undo(), false);
    await session.mashup();
    const first = engine.writes[0].text;
    await session.mashup();
    assert.equal(session.undo(), true);
    await settle();
    assert.equal(engine.writes.at(-1).text, first);
    assert.equal(session.current().text, first);
    assert.equal(session.undo(), true);
    await settle();
    assert.deepEqual(engine.calls, [['loadPresetFileHard', '/presets/custom_p5.milk']]);
    assert.equal(events.generated.at(-1), false);
    assert.equal(session.current(), null);
    assert.equal(session.snapshot().canUndo, false);
});

test('undo never goes back to a rejected candidate, and history is bounded', async () => {
    const { session, engine } = setup();
    await session.mashup();
    const kept = engine.writes[0].text;
    // The second is pressed away before it is judged.
    engine.looks = (load) => (load === 1 ? 'black' : 'moving');
    engine.onFrame = () => {
        if (engine.writes.length === 2) void session.mashup();
    };
    await session.mashup();
    engine.onFrame = null;
    await settle();
    await settle();
    session.undo();
    await settle();
    assert.equal(engine.writes.at(-1).text, kept);

    for (let i = 0; i < HISTORY_LIMIT + 3; i += 1) await session.mashup();
    let steps = 0;
    while (session.undo()) steps += 1;
    assert.equal(steps, HISTORY_LIMIT);
});

test('a kept part stays through new mash-ups; re-roll changes one; mutate keeps the donors', async () => {
    const { session, engine } = setup();
    await session.mashup();
    const before = donors(session);
    assert.equal(session.toggleLock('warp'), true);
    for (let i = 0; i < 4; i += 1) {
        await session.mashup();
        assert.equal(donors(session)[3], before[3]);
    }
    assert.equal(session.snapshot().slots[3].locked, true);
    assert.equal(session.toggleLock('warp'), false);

    const now = donors(session);
    assert.equal(await session.reroll('comp'), 'shown');
    const after = donors(session);
    assert.notEqual(after[4], now[4]);
    assert.deepEqual(after.slice(0, 4), now.slice(0, 4));

    assert.equal(await session.mutate(0.5), 'shown');
    assert.deepEqual(donors(session), after);
    assert.match(engine.writes.at(-1).text, /mutations 1,/);
});

test('re-roll and mutate that only fail leave what was playing', async () => {
    const { session, engine, events } = setup();
    await session.mashup();
    const kept = session.current().text;
    engine.looks = () => 'black';
    assert.equal(await session.mutate(1), 'rejected');
    assert.equal(events.fallbacks, 0);
    await settle();
    assert.equal(engine.writes.at(-1).text, kept);
});

test('a preset of the collection can be bred; any other says so', async () => {
    const bred = setup();
    assert.equal(await bred.session.reroll('warp'), 'shown');
    assert.deepEqual(donors(bred.session).filter((file) => file === 'p5').length >= 4, true);

    const local = setup();
    local.setScene({ vfsPath: '/presets/local_x.milk', url: null, name: undefined });
    assert.equal(await local.session.mutate(0.5), 'rejected');
    assert.match(local.events.statuses.at(-1), /Make a mash-up first/);
    assert.equal(local.engine.writes.length, 0);

    const empty = setup();
    empty.setScene(null);
    assert.equal(await empty.session.reroll('warp'), 'rejected');
});

test('a preset URL is found in the collection whichever folder name served it', () => {
    assert.equal(corpusIndexOfUrl(CORPUS, 'https://glsl.test/custom_milk/p2.milk'), 2);
    assert.equal(corpusIndexOfUrl(CORPUS, '../custom_milk_fixed/p3.milk'), 3);
    assert.equal(corpusIndexOfUrl(CORPUS, 'https://glsl.test/weeks_presets/p3.milk'), -1);
    assert.equal(corpusIndexOfUrl(CORPUS, 'https://glsl.test/custom_milk/%E0.milk'), -1);
});

test('the lock stops every change and undo', async () => {
    const { session, engine, lock } = setup();
    await session.mashup();
    lock(true);
    assert.equal(await session.mashup(), 'rejected');
    assert.equal(session.undo(), false);
    assert.equal(engine.writes.length, 1);
});

test('a link gives the same preset again, locked or not, without judging it', async () => {
    const from = setup();
    await from.session.mashup();
    from.session.toggleLock('motion');
    const link = from.session.recipeText();

    const to = setup();
    to.lock(true);
    to.engine.looks = () => 'black';
    assert.equal(await to.session.open(link), 'shown');
    assert.equal(to.engine.writes[0].text, from.engine.writes[0].text);
    assert.equal(to.engine.frames, 0);
    assert.equal(to.session.snapshot().slots[1].locked, true);

    const stale = setup();
    assert.equal(await stale.session.open(link.replace('.c0.', '.c1.')), 'shown');
    assert.ok(stale.events.statuses.some((message) => /changed since/.test(message)));

    const bad = setup();
    assert.equal(await bad.session.open('nonsense'), 'rejected');
    assert.match(bad.events.statuses.at(-1), /does not name a mash-up/);
    assert.equal(bad.engine.writes.length, 0);
});

test('evolve re-rolls one unlocked part every n bars, or at a section', async () => {
    const { session, engine, hide, lock } = setup();
    await session.mashup();
    session.setEvolve(4);
    assert.equal(session.snapshot().evolve, 4);
    for (let bar = 0; bar < 3; bar += 1) session.onBar();
    session.onSection();
    await settle();
    assert.equal(engine.writes.length, 1);
    session.onBar();
    await settle();
    await settle();
    assert.equal(engine.writes.length, 2);

    session.setEvolve(EVOLVE_SECTIONS);
    session.onBar();
    session.onSection();
    await settle();
    await settle();
    assert.equal(engine.writes.length, 3);

    hide(true);
    session.onSection();
    hide(false);
    lock(true);
    session.onSection();
    lock(false);
    for (const slot of ['general', 'motion', 'waves', 'warp', 'comp']) session.toggleLock(slot);
    session.onSection();
    await settle();
    assert.equal(engine.writes.length, 3);

    session.setEvolve(99.5);
    assert.equal(session.snapshot().evolve, 0);
});

test('evolve with nothing to breed from starts with a mash-up', async () => {
    const { session, engine, setScene } = setup();
    setScene(null);
    session.setEvolve(EVOLVE_SECTIONS);
    session.onSection();
    await settle();
    await settle();
    assert.equal(engine.writes.length, 1);
});

test('a mash-up is kept with its name, seed and donors, and plays again', async () => {
    resetFakeIndexedDb();
    const restore = installFakeIndexedDb();
    try {
        const { session, engine } = setup();
        assert.equal(session.record(), null);
        await session.mashup(5);
        const record = session.record();
        assert.equal(record.seed, 5);
        assert.equal(record.savedAt, 1234);
        assert.equal(record.text, engine.writes[0].text);
        assert.ok(record.donors.length >= 5 && record.donors.every((donor) => donor.file.endsWith('.milk')));

        await saveMashup(record);
        await saveMashup({ ...record, id: 'older', savedAt: 1 });
        await saveMashup({ ...record, id: 'broken', text: 7 });
        const listed = await listMashups();
        assert.deepEqual(
            listed.map((saved) => saved.id),
            [record.id, 'older']
        );

        const other = setup();
        assert.equal(await other.session.showSaved(listed[0]), 'shown');
        assert.equal(other.engine.writes[0].text, record.text);
        assert.equal(other.session.recipeText(), record.recipe);

        // A collection that changed since: it plays, but its parts are no longer known.
        const changed = setup();
        await changed.session.showSaved({ ...record, recipe: record.recipe.replace('.c0.', '.c9.') });
        assert.equal(changed.session.recipeText(), null);
        assert.equal(changed.session.record().recipe, null);
        assert.equal(await changed.session.reroll('warp'), 'rejected');

        await removeMashup(record.id);
        assert.equal((await listMashups()).length, 1);
    } finally {
        restore();
    }
});

test('the store says so where there is no IndexedDB', async () => {
    await assert.rejects(listMashups(), /IndexedDB unavailable/);
});

test('failures are reported, not thrown', async () => {
    const stopped = setup({ getTransport: () => null });
    assert.equal(await stopped.session.mashup(), 'rejected');
    assert.match(stopped.events.statuses.at(-1), /could not be made/);

    const noCorpus = setup({
        loadCorpus: async () => {
            throw new Error('offline');
        },
    });
    assert.equal(await noCorpus.session.mashup(), 'rejected');

    const noDonor = setup({
        loadDonor: async () => {
            throw new Error('404');
        },
    });
    assert.equal(await noDonor.session.mashup(), 'rejected');
    assert.equal(noDonor.events.fallbacks, 1);
});

// ---- loading ------------------------------------------------------------------------

const response = (body, { ok = true, status = 200, type = 'text/plain' } = {}) => ({
    ok,
    status,
    headers: { get: () => type },
    arrayBuffer: async () => new TextEncoder().encode(body).buffer,
    json: async () => JSON.parse(body),
});

test('a donor is fetched once, from the first place that has it', async () => {
    const asked = [];
    const load = createDonorLoader({
        bases: () => ['../gone/', './page', './text/'],
        fetchImpl: async (url) => {
            asked.push(url);
            if (url.includes('gone')) return response('', { ok: false, status: 404 });
            if (url.includes('page')) return response('<html></html>', { type: 'text/html' });
            return response('zoom=1.5\n');
        },
    });
    const entry = { base: 'weeks_presets', file: 'wof/a b.milk' };
    const [one, two] = await Promise.all([load(entry), load(entry)]);
    assert.equal(one, two);
    assert.equal(one.motion.get('zoom'), '1.5');
    assert.deepEqual(asked, ['../gone/wof/a%20b.milk', './page/wof/a%20b.milk', './text/wof/a%20b.milk']);
});

test('a donor that cannot be read can be asked for again', async () => {
    let tries = 0;
    const load = createDonorLoader({
        bases: () => ['./'],
        fetchImpl: async () => {
            tries += 1;
            return tries === 1 ? response('x'.repeat(1 << 21)) : response('zoom=2\n');
        },
    });
    await assert.rejects(load({ base: 'custom_milk_fixed', file: 'a.milk' }), /1 MiB/);
    assert.equal((await load({ base: 'custom_milk_fixed', file: 'a.milk' })).motion.get('zoom'), '2');
    await assert.rejects(createDonorLoader({ bases: () => [] })({ base: 'x', file: 'y.milk' }), /no place/);
});

test('the corpus manifest is fetched once, and again after a failure', async () => {
    let tries = 0;
    const load = createCorpusLoader('https://x.test/mashup_corpus.json', async () => {
        tries += 1;
        if (tries === 1) return response('', { ok: false, status: 500 });
        return response(JSON.stringify(CORPUS));
    });
    await assert.rejects(load(), /HTTP 500/);
    assert.equal((await load()).presets.length, FILES.length);
    await load();
    assert.equal(tries, 2);
});
