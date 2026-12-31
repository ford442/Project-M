// The command registry (html/projectm-commands.ts) that the panel buttons, the
// keyboard shortcuts and the floating remote all run through, and the
// preset-library / live-control handlers bound to it (html/app-shell/commands.js).

import assert from 'node:assert/strict';
import test from 'node:test';

import { createPerformanceHandlers, DEFAULT_SWITCH_BARS } from '../../html/app-shell/commands.js';
import { CommandRefused, REMOTE_Q_COUNT, SHELL_COMMANDS, createCommandRegistry } from '../../html/projectm-commands.js';

const quietly = async (body) => {
    const warn = console.warn;
    console.warn = () => {};
    try {
        return await body();
    } finally {
        console.warn = warn;
    }
};

// ---- the table ---------------------------------------------------------------------

test('the command table has unique ids and shortcuts, and every gesture command can say what its prompt offers', () => {
    const ids = SHELL_COMMANDS.map((command) => command.id);
    assert.equal(new Set(ids).size, ids.length);
    const shortcuts = SHELL_COMMANDS.filter((command) => command.shortcut).map((command) => command.shortcut);
    assert.equal(new Set(shortcuts).size, shortcuts.length);
    for (const command of SHELL_COMMANDS) {
        if (command.remote && command.needsGesture) assert.ok(command.gestureHint, `${command.id} needs a gestureHint`);
        if (command.toggles) {
            assert.ok(!command.arg || command.arg.kind === 'choice', `${command.id} is a toggle, not a value`);
        }
    }
    assert.equal(REMOTE_Q_COUNT, 8);
    for (let i = 1; i <= REMOTE_Q_COUNT; i += 1) {
        const q = SHELL_COMMANDS.find((command) => command.id === `q${i}`);
        assert.deepEqual(q?.arg, { kind: 'number', min: 0, max: 1, step: 0.01 }, `q${i} is a 0..1 slider`);
        assert.equal(q?.group, 'performance');
    }
    assert.throws(() => createCommandRegistry([SHELL_COMMANDS[0], SHELL_COMMANDS[0]]), /listed twice/);
});

test('the keyboard shortcuts are the ones the panel always had, and the capture commands', () => {
    const registry = createCommandRegistry();
    registry.bind(Object.fromEntries(SHELL_COMMANDS.map((command) => [command.id, () => {}])));
    assert.deepEqual(
        [' ', 'l', 'h', 'a', 'escape', 'r', 's', 'm', 'x', 'z', 'k', 'q'].map((key) => registry.shortcutFor(key)),
        [
            'randomPreset',
            'lockPreset',
            'hidePanel',
            'cycleAudioPlayer',
            'closeAudioPlayer',
            'recordClip',
            'saveImage',
            'mashup',
            'mutateMashup',
            'undoMashup',
            'keepMashup',
            undefined,
        ]
    );
});

// ---- binding and describing -----------------------------------------------------------

test('bind() refuses an id that is not in the table, and ignores a missing handler', () => {
    const registry = createCommandRegistry();
    assert.throws(() => registry.bind({ ranDomPreset() {} }), /no command "ranDomPreset"/);
    registry.bind({ randomPreset: undefined });
    assert.equal(registry.has('randomPreset'), false);
});

test('only bound commands exist: not listed, not runnable, no shortcut', async () => {
    const registry = createCommandRegistry();
    registry.bind({ hidePanel() {} });
    assert.deepEqual(registry.describe(), [
        { id: 'hidePanel', label: 'Hide Main Panel', group: 'panel', needsGesture: false },
    ]);
    assert.equal(registry.shortcutFor('l'), undefined, 'lock is not bound on this page');
    assert.deepEqual(await registry.run('lockPreset'), {
        status: 'rejected',
        message: 'The visualizer has no such command.',
    });
    assert.equal(registry.meta('lockPreset'), undefined);
    assert.equal(registry.meta('hidePanel')?.shortcut, 'h');
});

test('describe() leaves out what only the page runs, and what it returns is a copy', () => {
    const registry = createCommandRegistry();
    registry.bind({ randomPreset() {}, openRemote() {}, closeAudioPlayer() {} });
    assert.deepEqual(
        registry.describe().map((command) => command.id),
        ['randomPreset']
    );
    registry.describe()[0].label = 'changed';
    assert.equal(registry.describe()[0].label, 'Random Preset');
    assert.equal(registry.has('openRemote'), true, 'but the page can still run them');
});

test('actions() are the argument-less commands as callbacks that go through run()', async () => {
    const registry = createCommandRegistry();
    const ran = [];
    registry.bind({ randomPreset: () => ran.push('randomPreset'), q1: (value) => ran.push(['q1', value]) });
    const actions = registry.actions();
    assert.deepEqual(Object.keys(actions), ['randomPreset'], 'a command with a value is not a button action');
    const seen = [];
    registry.onRan((id) => seen.push(id));
    actions.randomPreset();
    assert.deepEqual(ran, ['randomPreset'], 'the action started synchronously');
    await Promise.resolve();
    assert.deepEqual(seen, ['randomPreset'], 'and went through the registry');
});

test('a choice may be left to the page: it is a button action, and takes only its own options', async () => {
    const registry = createCommandRegistry();
    const ran = [];
    registry.bind({ recordClip: (seconds) => ran.push(seconds) });
    registry.actions().recordClip();
    assert.deepEqual(await registry.run('recordClip', 30), { status: 'done' });
    assert.equal((await registry.run('recordClip', 31)).status, 'rejected');
    assert.equal((await registry.run('recordClip', '30')).status, 'rejected');
    assert.deepEqual(ran, [undefined, 30]);
});

// ---- run ---------------------------------------------------------------------------------

test('run() starts the handler synchronously, so a click that needs a gesture can run it', () => {
    const registry = createCommandRegistry();
    let started = false;
    registry.bind({ toggleFullscreen: () => (started = true) });
    const outcome = registry.run('toggleFullscreen');
    assert.equal(started, true, 'the handler ran before run() returned');
    return outcome.then((result) => assert.deepEqual(result, { status: 'done' }));
});

test('run() reports a refusal with its reason, any other throw as a failure, and never rejects', async () => {
    const registry = createCommandRegistry();
    registry.bind({
        randomPreset() {
            throw new CommandRefused('Not now.');
        },
        randomCustom() {
            throw new Error('internal detail');
        },
        showPanel: async () => {
            throw new CommandRefused('Later.');
        },
        hidePanel: async () => {
            throw new TypeError('x is undefined');
        },
    });
    await quietly(async () => {
        assert.deepEqual(await registry.run('randomPreset'), { status: 'rejected', message: 'Not now.' });
        assert.deepEqual(
            await registry.run('randomCustom'),
            { status: 'failed', message: 'Random Custom failed.' },
            'an internal message is not shown'
        );
        assert.deepEqual(await registry.run('showPanel'), { status: 'rejected', message: 'Later.' });
        assert.deepEqual(await registry.run('hidePanel'), { status: 'failed', message: 'Hide Main Panel failed.' });
    });
});

test('run() waits for an async handler before it reports', async () => {
    const registry = createCommandRegistry();
    let finished = false;
    registry.bind({
        showPanel: async () => {
            await new Promise((resolve) => setTimeout(resolve, 5));
            finished = true;
        },
    });
    assert.deepEqual(await registry.run('showPanel'), { status: 'done' });
    assert.equal(finished, true);
});

test('a number argument is clamped into range, text is trimmed, and anything else is refused', async () => {
    const registry = createCommandRegistry();
    const got = [];
    registry.bind({
        q1: (value) => got.push(value),
        findPreset: (value) => got.push(value),
        randomPreset: (value) => got.push(value),
    });
    assert.equal((await registry.run('q1', 0.5)).status, 'done');
    await registry.run('q1', 9);
    await registry.run('q1', -9);
    for (const bad of [undefined, 'x', NaN, Infinity, null, {}]) {
        assert.equal((await registry.run('q1', bad)).status, 'rejected', `q1 with ${String(bad)}`);
    }
    await registry.run('findPreset', '  swirl  ');
    for (const bad of [undefined, 5, '', '   ', 'x'.repeat(201)]) {
        assert.equal((await registry.run('findPreset', bad)).status, 'rejected', `findPreset with ${String(bad)}`);
    }
    await registry.run('randomPreset', 'ignored');
    assert.deepEqual(got, [0.5, 1, 0, 'swirl', undefined], 'a command without an argument is never handed one');
});

test('onRan() hears every run, whoever started it, and a failing listener harms nothing', async () => {
    const registry = createCommandRegistry();
    registry.bind({ randomPreset() {}, hidePanel() {} });
    const heard = [];
    registry.onRan(() => {
        throw new Error('listener bug');
    });
    const off = registry.onRan((id, outcome) => heard.push([id, outcome.status]));
    await quietly(async () => {
        await registry.run('randomPreset');
        await registry.run('nope');
        off();
        await registry.run('hidePanel');
    });
    assert.deepEqual(heard, [['randomPreset', 'done']], 'an unknown id is not a run; a removed listener hears nothing');
});

// ---- the preset-library and live-control handlers -------------------------------------------

/** Handlers over fakes. `over` replaces any dependency. */
function createFixture(over = {}) {
    const calls = [];
    const context = {
        ready: true,
        setFlashLimit: (on) => calls.push(['setFlashLimit', on]),
        setPresetSwitchPolicy: (policy, bars) => calls.push(['setPresetSwitchPolicy', policy, bars]),
        setEvalVar: async (name, value) => {
            calls.push(['setEvalVar', name, value]);
            return true;
        },
        clearEvalVar: async (name) => {
            calls.push(['clearEvalVar', name]);
            return true;
        },
    };
    const presets = [
        { file: 'alpha-swirl.milk', label: 'Alpha Swirl', tags: ['swirl'] },
        { file: 'beta-tunnel.milk', label: 'Beta Tunnel', tags: ['tunnel'] },
        { file: 'gamma-swirl.milk', label: 'Gamma Swirl', tags: ['swirl'] },
    ];
    const picker = {
        ready: Promise.resolve(presets),
        step: (delta) => calls.push(['step', delta]),
        loadByEntry: async (entry) => calls.push(['loadByEntry', entry.file]),
    };
    const state = { flashLimit: false, switchOnBars: false, qValues: {} };
    const deps = {
        state,
        getContext: () => context,
        getPicker: () => picker,
        blockedByLock: () => false,
        weeksOnFire: false,
        weeksPreset: () => false,
        ...over,
    };
    const registry = createCommandRegistry();
    registry.bind(createPerformanceHandlers(deps));
    return { registry, calls, state, context };
}

test('the handlers cover exactly the library and live-control commands', () => {
    const { registry } = createFixture();
    const bound = SHELL_COMMANDS.filter((command) => registry.has(command.id)).map((command) => command.id);
    assert.deepEqual(bound, [
        'previousPreset',
        'nextPreset',
        'findPreset',
        'flashLimit',
        'switchOnBars',
        ...Array.from({ length: 8 }, (_, i) => `q${i + 1}`),
        'releaseQ',
    ]);
});

test('next and previous step the preset library; the lock stops them with a reason', async () => {
    const f = createFixture();
    assert.equal((await f.registry.run('nextPreset')).status, 'done');
    await f.registry.run('previousPreset');
    assert.deepEqual(f.calls, [
        ['step', 1],
        ['step', -1],
    ]);

    const locked = createFixture({ blockedByLock: () => true });
    assert.deepEqual(await locked.registry.run('nextPreset'), { status: 'rejected', message: 'The preset is locked.' });
    assert.deepEqual(locked.calls, []);

    let weeksLoaded = 0;
    const weeks = createFixture({ weeksOnFire: true, weeksPreset: () => (weeksLoaded += 1) > 0 });
    assert.equal((await weeks.registry.run('nextPreset')).status, 'done');
    assert.equal(weeksLoaded, 1, 'Weeks on Fire loads one of its own');
    assert.deepEqual(weeks.calls, []);

    const none = createFixture({ getPicker: () => null });
    assert.deepEqual(await none.registry.run('previousPreset'), {
        status: 'rejected',
        message: 'This page has no preset library.',
    });
});

test('findPreset loads the first library match for the text, and says when there is none', async () => {
    const f = createFixture();
    assert.equal((await f.registry.run('findPreset', 'swirl')).status, 'done');
    assert.deepEqual(f.calls, [['loadByEntry', 'alpha-swirl.milk']]);
    await f.registry.run('findPreset', 'TUNNEL');
    assert.deepEqual(
        f.calls.at(-1),
        ['loadByEntry', 'beta-tunnel.milk'],
        "the search is the picker's: case-insensitive over label, file and tags"
    );
    assert.deepEqual(await f.registry.run('findPreset', 'zzz'), {
        status: 'rejected',
        message: 'No preset matches “zzz”.',
    });
    assert.equal(f.calls.length, 2, 'nothing loaded for it');

    assert.equal(
        (await createFixture({ blockedByLock: () => true }).registry.run('findPreset', 'swirl')).message,
        'The preset is locked.'
    );
    assert.equal(
        (await createFixture({ weeksOnFire: true }).registry.run('findPreset', 'swirl')).message,
        'Weeks on Fire picks its own presets.'
    );
});

test("the flash limiter and bar switching toggle, and their state is the page's record of it", async () => {
    const f = createFixture();
    await f.registry.run('flashLimit');
    assert.equal(f.state.flashLimit, true);
    await f.registry.run('flashLimit');
    assert.equal(f.state.flashLimit, false);
    assert.deepEqual(f.calls, [
        ['setFlashLimit', true],
        ['setFlashLimit', false],
    ]);

    const g = createFixture({ switchBars: 8 });
    await g.registry.run('switchOnBars');
    assert.equal(g.state.switchOnBars, true);
    await g.registry.run('switchOnBars');
    assert.equal(g.state.switchOnBars, false);
    assert.deepEqual(g.calls, [
        ['setPresetSwitchPolicy', 'bars', 8],
        ['setPresetSwitchPolicy', 'timer', 8],
    ]);

    const h = createFixture();
    await h.registry.run('switchOnBars');
    assert.deepEqual(h.calls[0], ['setPresetSwitchPolicy', 'bars', DEFAULT_SWITCH_BARS], 'bars per preset default');
});

test('a toggle does not claim to have changed when the engine is not running', async () => {
    const f = createFixture({ getContext: () => ({ ready: false }) });
    assert.deepEqual(await f.registry.run('flashLimit'), {
        status: 'rejected',
        message: 'The visualizer is still starting.',
    });
    assert.equal(f.state.flashLimit, false);
    const none = createFixture({ getContext: () => null });
    assert.equal((await none.registry.run('switchOnBars')).status, 'rejected');
    assert.equal(none.state.switchOnBars, false);
});

test('a q slider sets that variable through the engine and records the value it was given', async () => {
    const f = createFixture();
    assert.equal((await f.registry.run('q3', 0.4)).status, 'done');
    assert.equal((await f.registry.run('q3', 5)).status, 'done');
    assert.deepEqual(
        f.calls,
        [
            ['setEvalVar', 'q3', 0.4],
            ['setEvalVar', 'q3', 1],
        ],
        'clamped to the slider range before the engine sees it'
    );
    assert.deepEqual(f.state.qValues, { q3: 1 });
});

test('a q slider the engine refuses, or cannot take, reports why and records nothing', async () => {
    const refused = createFixture();
    refused.context.setEvalVar = async () => false;
    assert.deepEqual(await refused.registry.run('q1', 0.5), {
        status: 'rejected',
        message: 'The engine did not accept q1.',
    });
    assert.deepEqual(refused.state.qValues, {});

    const old = createFixture();
    old.context.setEvalVar = async () => {
        throw new Error('setEvalVar(): this projectM bundle predates live input (evalSet)');
    };
    assert.match((await old.registry.run('q1', 0.5)).message, /predates live input/);
    assert.deepEqual(old.state.qValues, {});
});

test('Release q1–q8 clears only the variables the remote set', async () => {
    const f = createFixture();
    await f.registry.run('q1', 0.2);
    await f.registry.run('q5', 0.9);
    f.calls.length = 0;
    assert.equal((await f.registry.run('releaseQ')).status, 'done');
    assert.deepEqual(
        f.calls,
        [
            ['clearEvalVar', 'q1'],
            ['clearEvalVar', 'q5'],
        ],
        'not a bare clear, which would drop every host value'
    );
    assert.deepEqual(f.state.qValues, {});
    f.calls.length = 0;
    await f.registry.run('releaseQ');
    assert.deepEqual(f.calls, [], 'nothing set, nothing cleared');
});
