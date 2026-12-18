// The floating remote: the visualizer's listener (html/projectm-remote-listener.ts),
// the remote page (html/projectm-remote.ts) and the protocol they share
// (html/projectm-remote-protocol.ts, packages/types/src/remote.ts). Both halves
// run against an in-memory BroadcastChannel that delivers to every other open
// channel of the same name, as the real one does across tabs.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import { REMOTE_PROMPT_TIMEOUT_MS, setupRemoteListener } from '../../html/projectm-remote-listener.js';
import {
    REMOTE_CHANNEL_NAME,
    REMOTE_COMMANDS,
    REMOTE_HELLO_INTERVAL_MS,
    REMOTE_PROTOCOL_VERSION,
    REMOTE_STALE_MS,
    buildRemoteUrl,
    createInstanceId,
    listRemoteCommands,
    parseRemoteToVisualizer,
    parseVisualizerToRemote,
    readRemoteTarget,
    runRemoteCommand,
} from '../../html/projectm-remote-protocol.js';
import { bootRemote } from '../../html/projectm-remote.js';
import { createFakeDocument } from './helpers/fake-dom.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (path) => readFileSync(join(root, path), 'utf8');

// ---- harness --------------------------------------------------------------------

/** One origin's BroadcastChannels: a post reaches every other open channel of the name. */
function createBus() {
    const open = new Set();
    const log = [];
    class Channel {
        constructor(name) {
            this.name = name;
            this.onmessage = null;
            this.closed = false;
            open.add(this);
        }
        postMessage(data) {
            if (this.closed) throw new Error('InvalidStateError');
            const copy = structuredClone(data);
            log.push({ from: this, data: copy });
            for (const other of [...open]) {
                if (other !== this && other.name === this.name && other.onmessage)
                    other.onmessage({ data: structuredClone(copy) });
            }
        }
        close() {
            this.closed = true;
            open.delete(this);
        }
    }
    return {
        Channel,
        open,
        /** Messages posted by channels matching `predicate`. */
        posted: (predicate = () => true) => log.filter((entry) => predicate(entry.data)).map((entry) => entry.data),
        clear: () => (log.length = 0),
    };
}

/** A hand-driven clock and the timers the pages take as options. */
function createClock() {
    let time = 1_000_000;
    const timers = new Map();
    let nextId = 1;
    return {
        now: () => time,
        setTimeoutFn: (fn, ms) => {
            const id = nextId++;
            timers.set(id, { fn, at: time + ms, every: 0 });
            return id;
        },
        clearTimeoutFn: (id) => timers.delete(id),
        setIntervalFn: (fn, ms) => {
            const id = nextId++;
            timers.set(id, { fn, at: time + ms, every: ms });
            return id;
        },
        clearIntervalFn: (id) => timers.delete(id),
        pending: () => timers.size,
        advance(ms) {
            const end = time + ms;
            for (;;) {
                const due = [...timers.entries()]
                    .filter(([, timer]) => timer.at <= end)
                    .sort((a, b) => a[1].at - b[1].at)[0];
                if (!due) break;
                const [id, timer] = due;
                time = timer.at;
                if (timer.every) timer.at += timer.every;
                else timers.delete(id);
                timer.fn();
            }
            time = end;
        },
    };
}

/** A window's event surface: listeners by type, and dispatch. */
function createWindow(href) {
    const listeners = new Map();
    return {
        location: { href },
        addEventListener: (type, fn) => listeners.set(type, (listeners.get(type) ?? new Set()).add(fn)),
        removeEventListener: (type, fn) => listeners.get(type)?.delete(fn),
        listenerCount: (type) => listeners.get(type)?.size ?? 0,
        emit: (type, event = {}) => [...(listeners.get(type) ?? [])].forEach((fn) => fn({ type, ...event })),
        presetLoaded: (name, path = `/presets/${name}`) =>
            [...(listeners.get('pm:preset-loaded') ?? [])].forEach((fn) => fn({ detail: { name, path } })),
    };
}

/** The shell's actions, recording what ran. */
function createActions(extra = {}) {
    const ran = [];
    const record = (name) => () => ran.push(name);
    const actions = {
        randomPreset: record('randomPreset'),
        randomCustom: record('randomCustom'),
        lockPreset: record('lockPreset'),
        fullWindow: record('fullWindow'),
        toggleFullscreen: record('toggleFullscreen'),
        startChangeSong: record('startChangeSong'),
        cycleAudioPlayer: record('cycleAudioPlayer'),
        hidePanel: record('hidePanel'),
        showPanel: record('showPanel'),
        // Shell actions that are not remote commands:
        openRemote: record('openRemote'),
        closeAudioPlayer: record('closeAudioPlayer'),
        openFlacPlayer: record('openFlacPlayer'),
        ...extra,
    };
    return { actions, ran };
}

/** A visualizer: its listener on `bus`, over a fake page. */
function createVisualizer(
    bus,
    clock,
    { instanceId = 'viz-a', actions = createActions(), locked = { value: false } } = {}
) {
    const windowRef = createWindow('https://projectm.test/');
    const { document } = createFakeDocument();
    const listener = setupRemoteListener({
        instanceId,
        commands: {
            list: () => listRemoteCommands(actions.actions),
            run: (id) => runRemoteCommand(actions.actions, id),
        },
        getLocked: () => locked.value,
        windowRef,
        documentRef: document,
        channelCtor: bus.Channel,
        now: clock.now,
        setTimeoutFn: clock.setTimeoutFn,
        clearTimeoutFn: clock.clearTimeoutFn,
    });
    return { listener, windowRef, document, locked, ...actions, instanceId };
}

/** A remote page opened for `target` (or without one). */
function createRemote(bus, clock, target = 'viz-a') {
    const { document, elementsById } = createFakeDocument();
    for (const id of ['status', 'preset', 'note', 'controls', 'remote', 'header']) {
        const element = document.createElement('div');
        element.id = id;
        document.body.appendChild(element);
    }
    const windowRef = createWindow(
        target === null
            ? 'https://projectm.test/projectm-remote.html'
            : `https://projectm.test/projectm-remote.html?target=${target}`
    );
    const page = bootRemote(document, {
        windowRef,
        channelCtor: bus.Channel,
        now: clock.now,
        setIntervalFn: clock.setIntervalFn,
        clearIntervalFn: clock.clearIntervalFn,
    });
    const el = (id) => elementsById.get(id);
    return {
        page,
        windowRef,
        document,
        status: () => el('status').textContent,
        statusClass: () => el('status').className,
        preset: () => el('preset').textContent,
        note: () => el('note').textContent,
        buttons: () => el('controls').children,
        button: (command) => el('controls').children.find((button) => button.dataset.command === command),
        press: (command) =>
            el('controls')
                .children.find((button) => button.dataset.command === command)
                .dispatch('click', {}),
    };
}

const envelope = (target = 'viz-a') => ({ v: REMOTE_PROTOCOL_VERSION, target });
const from = (type, target, extra = {}) => ({
    ...envelope(target),
    type,
    from: type === 'HELLO' || type === 'BYE' || type === 'CMD' ? 'remote' : 'main',
    ...extra,
});

// ---- protocol -----------------------------------------------------------------------

test('the allowlist names no action twice, and a gesture command says what the prompt offers', () => {
    const ids = REMOTE_COMMANDS.map((command) => command.id);
    assert.equal(new Set(ids).size, ids.length);
    for (const command of REMOTE_COMMANDS) {
        if (command.needsGesture) assert.ok(command.gestureHint, `${command.id} needs a gestureHint for the prompt`);
    }
    assert.deepEqual(
        REMOTE_COMMANDS.filter((command) => command.needsGesture)
            .map((command) => command.id)
            .sort(),
        ['cycleAudioPlayer', 'startChangeSong', 'toggleFullscreen'],
        'the commands whose browser APIs refuse without a click'
    );
});

test('the allowlist offers own, callable actions only', () => {
    const { actions } = createActions();
    const listed = listRemoteCommands(actions).map((command) => command.id);
    assert.ok(
        !listed.includes('openRemote') && !listed.includes('closeAudioPlayer'),
        'shell actions outside the allowlist are not offered'
    );
    assert.ok(!listed.includes('toggleTransparencyMode'), 'an action the page lacks is not offered');
    assert.ok(
        listRemoteCommands({ ...actions, toggleTransparencyMode() {} }).some(
            (command) => command.id === 'toggleTransparencyMode'
        )
    );
    const inherited = Object.create({ randomPreset() {} });
    assert.deepEqual(listRemoteCommands(inherited), [], 'an inherited function is not an own action');
    assert.deepEqual(listRemoteCommands({ randomPreset: 'not a function' }), []);
});

test('runRemoteCommand runs an allowlisted action and refuses everything else', () => {
    const { actions, ran } = createActions();
    assert.equal(runRemoteCommand(actions, 'randomPreset'), true);
    for (const name of [
        'openRemote',
        'closeAudioPlayer',
        'toString',
        'constructor',
        '__proto__',
        'hasOwnProperty',
        'nope',
    ]) {
        assert.equal(runRemoteCommand(actions, name), false, name);
    }
    assert.deepEqual(ran, ['randomPreset']);
});

test('buildRemoteUrl pairs the remote page beside the visualizer with its instance id', () => {
    const url = new URL(buildRemoteUrl('https://projectm.test/app/projectm-core.html?mode=x#h', 'abc 1'));
    assert.equal(url.pathname, '/app/projectm-remote.html');
    assert.equal(url.searchParams.get('target'), 'abc 1');
    assert.equal(url.search, '?target=abc+1', "the visualizer's own query is not passed on");
    assert.equal(url.hash, '');
    assert.equal(readRemoteTarget(url.href), 'abc 1');
    assert.equal(readRemoteTarget('https://projectm.test/projectm-remote.html'), null);
    assert.equal(readRemoteTarget('https://projectm.test/projectm-remote.html?target='), null);
    assert.equal(readRemoteTarget('not a url'), null);
});

test('instance ids differ per call, with and without crypto.randomUUID', () => {
    assert.notEqual(createInstanceId(), createInstanceId());
    const fallback = createInstanceId({});
    assert.match(fallback, /^pm-/);
    assert.notEqual(fallback, createInstanceId({}));
    assert.equal(createInstanceId({ randomUUID: () => 'u-1' }), 'u-1');
});

test('the validators accept well-formed messages for their target and drop everything else', () => {
    const hello = from('HELLO', 'viz-a');
    assert.deepEqual(parseRemoteToVisualizer(hello, 'viz-a'), hello);
    assert.equal(parseRemoteToVisualizer(hello, 'viz-b'), null, 'another target');
    assert.equal(parseRemoteToVisualizer({ ...hello, v: 2 }, 'viz-a'), null, 'another protocol version');
    assert.equal(parseRemoteToVisualizer({ ...hello, from: 'main' }, 'viz-a'), null, 'the wrong direction');
    assert.equal(
        parseRemoteToVisualizer({ ...hello, type: 'WELCOME' }, 'viz-a'),
        null,
        'a type of the other direction'
    );
    assert.equal(parseRemoteToVisualizer({ ...hello, type: 'SHUTDOWN' }, 'viz-a'), null, 'an unknown type');
    for (const junk of [null, undefined, 'HELLO', 42, [], {}])
        assert.equal(parseRemoteToVisualizer(junk, 'viz-a'), null);
    // The old protocol: no version, no target, a payload.
    assert.equal(
        parseRemoteToVisualizer({ type: 'CMD', from: 'remote', payload: { action: 'randomPreset' } }, 'viz-a'),
        null
    );
    assert.equal(parseRemoteToVisualizer(from('CMD', 'viz-a', { id: 1 }), 'viz-a'), null, 'a CMD without a command');
    assert.equal(
        parseRemoteToVisualizer(from('CMD', 'viz-a', { id: 'x', command: 'randomPreset' }), 'viz-a'),
        null,
        'a CMD without a numeric id'
    );
    assert.equal(parseVisualizerToRemote(from('WELCOME', 'viz-a', { commands: 'x', state: {} }), 'viz-a'), null);
    assert.equal(parseVisualizerToRemote(from('STATE', 'viz-a'), 'viz-a'), null, 'a STATE without state');
    assert.equal(parseVisualizerToRemote(from('ACK', 'viz-a', { id: 1 }), 'viz-a'), null, 'an ACK without a command');
    assert.ok(parseVisualizerToRemote(from('ACK', 'viz-a', { id: 1, command: 'x', status: 'done' }), 'viz-a'));
});

// ---- pairing, targets, traffic ---------------------------------------------------------

test('a remote paired to a visualizer gets its commands and state, and runs a command there', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    viz.windowRef.presetLoaded('first.milk', '/presets/first.milk');
    const remote = createRemote(bus, clock);

    assert.equal(remote.status(), 'Connected');
    assert.equal(remote.statusClass(), 'connected');
    assert.equal(remote.preset(), 'Preset: first.milk', 'the preset comes from pm:preset-loaded');
    const labels = remote.buttons().map((button) => button.textContent);
    assert.ok(
        labels.includes('Random Preset') && labels.includes('Fullscreen'),
        'buttons are drawn from the WELCOME list'
    );
    assert.ok(!remote.button('openRemote'), 'a command outside the allowlist has no button');
    assert.equal(remote.button('randomPreset').classList.contains('primary'), true);

    remote.press('randomPreset');
    assert.deepEqual(viz.ran, ['randomPreset']);
    assert.equal(remote.note(), '');
});

test('a visualizer ignores messages for another target, and a remote ignores another visualizer', () => {
    const bus = createBus();
    const clock = createClock();
    const a = createVisualizer(bus, clock, { instanceId: 'viz-a' });
    const b = createVisualizer(bus, clock, { instanceId: 'viz-b' });
    const c = createVisualizer(bus, clock, { instanceId: 'viz-c' });
    const remote = createRemote(bus, clock, 'viz-b');

    remote.press('randomPreset');
    remote.press('lockPreset');
    assert.deepEqual(a.ran, [], 'tab A did not hear the remote paired to B');
    assert.deepEqual(c.ran, []);
    assert.deepEqual(b.ran, ['randomPreset', 'lockPreset']);
    assert.equal(a.listener.isAttached() || c.listener.isAttached(), false);
    assert.equal(b.listener.isAttached(), true);

    // Only B ever answered.
    const fromVisualizers = bus.posted((m) => m.from === 'main');
    assert.ok(fromVisualizers.length > 0);
    assert.ok(fromVisualizers.every((m) => m.target === 'viz-b'));
    // A foreign visualizer's state never reaches the remote.
    a.windowRef.presetLoaded('other.milk');
    assert.equal(remote.preset(), 'Preset: --');
});

test('a remote opened with no target is not paired and posts nothing', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock, null);
    assert.equal(remote.status(), 'Not paired');
    assert.match(remote.note(), /Remote button on the visualizer/);
    assert.equal(bus.posted().length, 0);
    assert.equal(bus.open.size, 1, 'the remote opened no channel');
    clock.advance(60_000);
    assert.equal(bus.posted().length, 0);
    assert.equal(viz.listener.isAttached(), false);
    remote.page.dispose();
});

test('the visualizer posts nothing until a remote says HELLO, and no timer wakes it', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    viz.locked.value = true;
    viz.listener.notifyStateChanged();
    viz.windowRef.presetLoaded('a.milk');
    viz.windowRef.presetLoaded('b.milk');
    clock.advance(10 * 60_000);
    assert.equal(bus.posted().length, 0, 'no STATE while no remote is open');
    assert.equal(clock.pending(), 0, 'the listener keeps no interval');
});

test('STATE is pushed on change only, and WELCOME is the answer to each HELLO', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    bus.clear();

    viz.listener.notifyStateChanged();
    assert.equal(bus.posted().length, 0, 'nothing changed since WELCOME');

    viz.windowRef.presetLoaded('next.milk');
    viz.windowRef.presetLoaded('next.milk', '/presets/next.milk');
    const states = bus.posted((m) => m.type === 'STATE');
    assert.equal(states.length, 1, 'a repeat of the same preset is not a change');
    assert.deepEqual(states[0].state, { locked: false, preset: { name: 'next.milk', path: '/presets/next.milk' } });
    assert.equal(remote.preset(), 'Preset: next.milk');

    viz.locked.value = true; // flipped from the panel or a key, outside any remote command
    viz.listener.notifyStateChanged();
    assert.equal(bus.posted((m) => m.type === 'STATE').length, 2);
    assert.equal(remote.button('lockPreset').getAttribute('aria-pressed'), 'true');

    bus.clear();
    clock.advance(REMOTE_HELLO_INTERVAL_MS);
    assert.deepEqual(
        bus.posted().map((m) => m.type),
        ['HELLO', 'WELCOME'],
        'the heartbeat is HELLO, answered by WELCOME'
    );
    clock.advance(REMOTE_HELLO_INTERVAL_MS * 10);
    assert.equal(bus.posted((m) => m.type === 'STATE').length, 0, 'no STATE without a change');
});

test('BYE stops the pushes at once, and a closed remote page says BYE', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    assert.equal(viz.listener.isAttached(), true);

    remote.windowRef.emit('pagehide');
    assert.equal(viz.listener.isAttached(), false, 'pagehide posts BYE');
    bus.clear();
    viz.windowRef.presetLoaded('x.milk');
    assert.equal(bus.posted().length, 0, 'no STATE after BYE');

    const again = createRemote(bus, clock);
    assert.equal(viz.listener.isAttached(), true, 'a new remote attaches');
    again.page.dispose();
    assert.equal(viz.listener.isAttached(), false, 'dispose() says BYE too');
});

test('a remote that stops heartbeating goes stale', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    // A bare HELLO with no page behind it: nothing will say HELLO again.
    const probe = new bus.Channel(REMOTE_CHANNEL_NAME);
    probe.postMessage(from('HELLO', 'viz-a'));
    assert.equal(viz.listener.isAttached(), true);
    clock.advance(REMOTE_STALE_MS - 1);
    assert.equal(viz.listener.isAttached(), true);
    clock.advance(2);
    assert.equal(viz.listener.isAttached(), false);
    bus.clear();
    viz.windowRef.presetLoaded('late.milk');
    assert.equal(bus.posted().length, 0, 'a stale remote gets no state');
    probe.postMessage(from('HELLO', 'viz-a'));
    assert.equal(viz.listener.isAttached(), true, 'a new HELLO attaches again');
});

// ---- the allowlist over the wire ------------------------------------------------------------

test('a CMD for a command outside the allowlist is rejected and runs nothing', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const probe = new bus.Channel(REMOTE_CHANNEL_NAME);
    probe.postMessage(from('HELLO', 'viz-a'));
    bus.clear();
    for (const [index, command] of [
        'openRemote',
        'closeAudioPlayer',
        'toString',
        'constructor',
        'toggleTransparencyMode',
        '',
    ].entries()) {
        probe.postMessage(from('CMD', 'viz-a', { id: index + 1, command }));
    }
    assert.deepEqual(viz.ran, []);
    const acks = bus.posted((m) => m.type === 'ACK');
    assert.equal(acks.length, 6);
    assert.ok(acks.every((ack) => ack.status === 'rejected'));
    assert.equal(viz.document.body.children.length, 0, 'no prompt either');
});

test('a command that throws is acknowledged as failed and does not take the listener down', () => {
    const bus = createBus();
    const clock = createClock();
    const actions = createActions({
        randomPreset() {
            throw new Error('boom');
        },
    });
    const viz = createVisualizer(bus, clock, { actions });
    const remote = createRemote(bus, clock);
    const warn = console.warn;
    console.warn = () => {};
    try {
        remote.press('randomPreset');
    } finally {
        console.warn = warn;
    }
    assert.match(remote.note(), /Random Preset failed/);
    remote.press('lockPreset');
    assert.deepEqual(viz.ran, ['lockPreset'], 'the next command still runs');
});

// ---- the gesture path ---------------------------------------------------------------------------

test('a gesture command waits for a click on the visualizer, then runs inside it', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);

    remote.press('toggleFullscreen');
    assert.deepEqual(viz.ran, [], 'fullscreen is not requested from a message');
    const prompt = viz.document.body.children[0];
    assert.ok(prompt, 'the visualizer shows a one-click prompt');
    assert.equal(prompt.textContent, 'Tap to go fullscreen');
    assert.equal(prompt.getAttribute('data-pm-remote-prompt'), 'toggleFullscreen');
    assert.equal(remote.note(), 'Waiting for a click on the visualizer to go fullscreen…');
    assert.equal(remote.button('toggleFullscreen').getAttribute('data-waiting'), 'true');

    prompt.dispatch('click', { stopPropagation() {} });
    assert.deepEqual(viz.ran, ['toggleFullscreen'], 'the click performs it');
    assert.equal(viz.document.body.children.length, 0, 'the prompt goes');
    assert.equal(remote.note(), '');
    assert.equal(remote.button('toggleFullscreen').getAttribute('data-waiting'), null);
    assert.equal(clock.pending() > 0, true, 'the remote heartbeat is the only timer left');
    prompt.dispatch('click', { stopPropagation() {} });
    assert.deepEqual(viz.ran, ['toggleFullscreen'], 'a second click on a removed prompt does nothing');
});

test('the audio and popup commands take the same path as fullscreen', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    remote.press('startChangeSong');
    assert.equal(viz.document.body.children[0].textContent, 'Tap to enable audio');
    remote.press('cycleAudioPlayer');
    assert.equal(viz.document.body.children.length, 1, 'a newer request replaces the prompt');
    assert.equal(viz.document.body.children[0].textContent, 'Tap to open the audio player');
    viz.document.body.children[0].dispatch('click', { stopPropagation() {} });
    assert.deepEqual(viz.ran, ['cycleAudioPlayer'], 'only the prompt on screen runs');
    assert.equal(remote.note(), '', 'the replaced request was reported, then the new one finished');
});

test('an unanswered prompt expires, and the remote is told it was not run', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    remote.press('toggleFullscreen');
    assert.equal(viz.document.body.children.length, 1);
    clock.advance(REMOTE_PROMPT_TIMEOUT_MS + 1);
    assert.equal(viz.document.body.children.length, 0);
    assert.deepEqual(viz.ran, []);
    assert.match(remote.note(), /Fullscreen was not run/);
});

test('closing the remote takes its prompt away', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    remote.press('toggleFullscreen');
    remote.page.dispose();
    assert.equal(viz.document.body.children.length, 0);
    assert.deepEqual(viz.ran, []);
});

test('a page with nowhere to put the prompt refuses a gesture command instead of pretending', () => {
    const bus = createBus();
    const clock = createClock();
    const windowRef = createWindow('https://projectm.test/');
    const { actions, ran } = createActions();
    setupRemoteListener({
        instanceId: 'viz-a',
        commands: { list: () => listRemoteCommands(actions), run: (id) => runRemoteCommand(actions, id) },
        getLocked: () => false,
        windowRef,
        channelCtor: bus.Channel,
        now: clock.now,
    });
    const remote = createRemote(bus, clock);
    remote.press('toggleFullscreen');
    assert.deepEqual(ran, []);
    assert.match(remote.note(), /Fullscreen was not run/);
});

// ---- reconnect, loss, dispose ---------------------------------------------------------------------

test('a reloaded remote reconnects to the same visualizer and sees its current state', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const first = createRemote(bus, clock);
    viz.windowRef.presetLoaded('before.milk');
    first.page.dispose(); // the reload: BYE, then a new page
    assert.equal(viz.listener.isAttached(), false);
    viz.windowRef.presetLoaded('while-away.milk');

    const second = createRemote(bus, clock);
    assert.equal(second.status(), 'Connected');
    assert.equal(second.preset(), 'Preset: while-away.milk');
    assert.ok(second.buttons().length > 0);
    second.press('randomPreset');
    assert.deepEqual(viz.ran, ['randomPreset']);
});

test('the remote reports a lost visualizer, disables its buttons, and recovers when it answers again', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    assert.equal(remote.button('randomPreset').disabled, false);

    viz.listener.dispose(); // the visualizer tab closed
    clock.advance(REMOTE_STALE_MS + REMOTE_HELLO_INTERVAL_MS);
    assert.equal(remote.status(), 'Lost connection');
    assert.equal(remote.statusClass(), 'disconnected');
    assert.equal(remote.button('randomPreset').disabled, true);
    assert.match(remote.note(), /not answering/);

    const back = createVisualizer(bus, clock);
    clock.advance(REMOTE_HELLO_INTERVAL_MS);
    assert.equal(remote.status(), 'Connected');
    assert.equal(remote.button('randomPreset').disabled, false);
    assert.equal(remote.note(), '');
    back.listener.dispose();
});

test('the remote redraws its buttons only when the offered commands change', () => {
    const bus = createBus();
    const clock = createClock();
    const actions = createActions();
    const viz = createVisualizer(bus, clock, { actions });
    const remote = createRemote(bus, clock);
    const before = remote.button('randomPreset');
    clock.advance(REMOTE_HELLO_INTERVAL_MS * 3);
    assert.equal(remote.button('randomPreset'), before, 'a heartbeat WELCOME keeps the same buttons');
    actions.actions.toggleTransparencyMode = () => {};
    clock.advance(REMOTE_HELLO_INTERVAL_MS);
    assert.ok(remote.button('toggleTransparencyMode'), 'a command the page gains appears');
    assert.notEqual(remote.button('randomPreset'), before);
    viz.listener.dispose();
});

test('dispose() leaves no channel, listener or timer behind, and is idempotent', () => {
    const bus = createBus();
    const clock = createClock();
    const viz = createVisualizer(bus, clock);
    const remote = createRemote(bus, clock);
    viz.listener.dispose();
    remote.page.dispose();
    assert.equal(bus.open.size, 0, 'both channels closed');
    assert.equal(viz.windowRef.listenerCount('pm:preset-loaded'), 0);
    assert.equal(remote.windowRef.listenerCount('pagehide'), 0);
    assert.equal(clock.pending(), 0, 'the heartbeat is cleared');
    assert.doesNotThrow(() => {
        viz.listener.dispose();
        remote.page.dispose();
        viz.windowRef.presetLoaded('after.milk');
        viz.listener.notifyStateChanged();
    });
});

test('without BroadcastChannel the listener is inert and the remote says so', () => {
    const clock = createClock();
    const windowRef = createWindow('https://projectm.test/');
    const saved = globalThis.BroadcastChannel;
    delete globalThis.BroadcastChannel; // Node has one; a browser without it does not
    try {
        const inert = setupRemoteListener({
            instanceId: 'viz-a',
            commands: { list: () => [], run: () => false },
            getLocked: () => false,
            windowRef,
        });
        assert.equal(inert.isAttached(), false);
        assert.equal(windowRef.listenerCount('pm:preset-loaded'), 0, 'it listens to nothing');
        assert.doesNotThrow(() => {
            inert.notifyStateChanged();
            inert.dispose();
        });
        const remote = createRemote({ Channel: undefined }, clock);
        assert.equal(remote.status(), 'Unsupported browser');
        assert.match(remote.note(), /no BroadcastChannel/);
    } finally {
        globalThis.BroadcastChannel = saved;
    }
});

// ---- the two sides agree ---------------------------------------------------------------------------------

/** The `type: 'X'` literals of the exported message interfaces in remote.ts, by direction. */
function declaredMessageTypes() {
    const source = read('packages/types/src/remote.ts');
    const types = (name) => {
        const union = new RegExp(`export type ${name} =([^;]+);`).exec(source)?.[1] ?? '';
        return union
            .split('|')
            .map((member) => member.trim())
            .filter(Boolean);
    };
    const typeOf = (interfaceName) =>
        new RegExp(`interface ${interfaceName}\\b[^{]*\\{[^}]*?type: '([A-Z]+)'`).exec(source)?.[1];
    const toVisualizer = types('RemoteToVisualizerMessage').map(typeOf);
    const toRemote = types('VisualizerToRemoteMessage').map(typeOf);
    return { toVisualizer, toRemote };
}

test('every message type is posted by one side and handled by the other', () => {
    const { toVisualizer, toRemote } = declaredMessageTypes();
    assert.deepEqual([...toVisualizer].sort(), ['BYE', 'CMD', 'HELLO'], 'the remote → visualizer union');
    assert.deepEqual([...toRemote].sort(), ['ACK', 'STATE', 'WELCOME'], 'the visualizer → remote union');

    const remoteSource = read('html/projectm-remote.ts');
    const listenerSource = read('html/projectm-remote-listener.ts');
    const posts = (source, type) => new RegExp(`type: '${type}'`).test(source);
    const handles = (source, type) => new RegExp(`case '${type}'`).test(source);
    for (const type of toVisualizer) {
        assert.ok(posts(remoteSource, type), `the remote posts ${type}`);
        assert.ok(handles(listenerSource, type), `the visualizer handles ${type}`);
        assert.ok(!posts(listenerSource, type), `the visualizer does not post ${type}`);
    }
    for (const type of toRemote) {
        assert.ok(posts(listenerSource, type), `the visualizer posts ${type}`);
        assert.ok(handles(remoteSource, type), `the remote handles ${type}`);
        assert.ok(!posts(remoteSource, type), `the remote does not post ${type}`);
    }
});

test('the wire strings live in the protocol module and the types, not in the two pages', () => {
    const channelLiteral = /['"]projectm-remote-channel['"]/;
    assert.ok(channelLiteral.test(read('html/projectm-remote-protocol.ts')));
    assert.ok(channelLiteral.test(read('packages/types/src/remote.ts')));
    assert.ok(!channelLiteral.test(read('html/projectm-remote.ts')));
    assert.ok(!channelLiteral.test(read('html/projectm-remote-listener.ts')));
    assert.ok(!channelLiteral.test(read('html/projectm-app-shell.js')));
});
