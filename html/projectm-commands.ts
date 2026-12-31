// The one command registry. A shell command (random preset, lock, fullscreen, a
// q-variable slider) is defined once, here, and every way of running it goes
// through `run(id, arg)`: the panel's `data-pm-action` buttons, the keyboard
// shortcuts, and the floating remote (projectm-remote-listener.ts), which draws
// its controls from `describe()` so a command added here shows up there without
// editing projectm-remote.html.
//
// The table below is the metadata (label, group, whether it needs a user
// gesture, its shortcut, its argument); the page supplies a handler per id with
// `bind()`, because a handler closes over the page's own state. A page binds
// only the commands it can run (the Glass Layer needs transparency, Next Preset
// needs the preset library), and only bound commands exist: not listed, not
// runnable, not offered to a remote.

import type {
    RemoteCommandArg,
    RemoteCommandDescriptor,
    RemoteCommandStatus,
    RemoteCommandValue,
} from '@projectm/types/remote';

import { createLogger } from './projectm-log.js';

const logger = createLogger('commands');

/** A command's table entry: what the remote knows, plus what only the page needs. */
export interface CommandMeta extends RemoteCommandDescriptor {
    /** Offered to a remote. False for what only the page itself should drive (closing a player, opening the remote). */
    remote: boolean;
    /** A keyboard key (lowercase `KeyboardEvent.key`) that runs it. */
    shortcut?: string;
}

/** Runs a command; the argument is checked against `arg` before it gets here. Throw {@link CommandRefused} to decline. */
export type CommandHandler = (arg?: RemoteCommandValue) => void | Promise<void>;

/** What became of a run. */
export interface CommandOutcome {
    status: Exclude<RemoteCommandStatus, 'needs-gesture'>;
    /** For a rejection or failure: what to tell the person. */
    message?: string;
}

/** A handler throws this when the command cannot run right now and the reason is the person's to read. */
export class CommandRefused extends Error {
    constructor(message: string) {
        super(message);
        this.name = 'CommandRefused';
    }
}

const slider = (min: number, max: number, step: number): RemoteCommandArg => ({ kind: 'number', min, max, step });

/** The mash-up slots as a command argument: the index into SLOTS (projectm-mashup.ts). */
const MASHUP_SLOT_OPTIONS = ['General', 'Motion', 'Waves', 'Warp', 'Composite', 'Layers'].map((label, value) => ({
    value,
    label,
}));

/** The q-variables a remote can drive: q1..q8, set through `projectm_eval_set` (docs/LIVE_INPUT.md). */
export const REMOTE_Q_COUNT = 8;
const Q_COMMANDS: CommandMeta[] = Array.from({ length: REMOTE_Q_COUNT }, (_, index) => ({
    id: `q${index + 1}`,
    label: `q${index + 1}`,
    group: 'performance',
    needsGesture: false,
    remote: true,
    arg: slider(0, 1, 0.01),
}));

/**
 * Every command the shell can run. Order is the order the remote draws them
 * within a group.
 */
export const SHELL_COMMANDS: readonly CommandMeta[] = [
    { id: 'randomPreset', label: 'Random Preset', group: 'preset', needsGesture: false, remote: true, shortcut: ' ' },
    { id: 'randomCustom', label: 'Random Custom', group: 'preset', needsGesture: false, remote: true },
    { id: 'previousPreset', label: 'Previous Preset', group: 'preset', needsGesture: false, remote: true },
    { id: 'nextPreset', label: 'Next Preset', group: 'preset', needsGesture: false, remote: true },
    {
        id: 'findPreset',
        label: 'Find Preset',
        group: 'preset',
        needsGesture: false,
        remote: true,
        arg: { kind: 'text', placeholder: 'Search the preset library' },
    },
    {
        id: 'lockPreset',
        label: 'Preset Lock',
        group: 'preset',
        needsGesture: false,
        remote: true,
        toggles: 'locked',
        shortcut: 'l',
    },
    { id: 'fullWindow', label: 'Toggle Bezel', group: 'view', needsGesture: false, remote: true },
    {
        id: 'toggleFullscreen',
        label: 'Fullscreen',
        group: 'view',
        needsGesture: true,
        gestureHint: 'go fullscreen',
        remote: true,
    },
    { id: 'toggleTransparencyMode', label: 'Glass Layer', group: 'view', needsGesture: false, remote: true },
    {
        id: 'recordClip',
        label: 'Record Clip',
        group: 'capture',
        needsGesture: false,
        remote: true,
        toggles: 'recording',
        shortcut: 'r',
        arg: {
            kind: 'choice',
            options: [
                { value: 15, label: '15 s' },
                { value: 30, label: '30 s' },
                { value: 60, label: '60 s' },
                { value: 0, label: 'Until stopped' },
            ],
        },
    },
    {
        id: 'copyLink',
        label: 'Copy Link',
        group: 'capture',
        // The clipboard is only writable from a click or key on this page.
        needsGesture: true,
        gestureHint: 'copy the link',
        remote: true,
        shortcut: 'c',
    },
    { id: 'saveImage', label: 'Save Image', group: 'capture', needsGesture: false, remote: true, shortcut: 's' },
    {
        id: 'startChangeSong',
        label: 'Change Song',
        group: 'audio',
        needsGesture: true,
        gestureHint: 'enable audio',
        remote: true,
    },
    {
        id: 'cycleAudioPlayer',
        label: 'Cycle Audio',
        group: 'audio',
        needsGesture: true,
        gestureHint: 'open the audio player',
        remote: true,
        shortcut: 'a',
    },
    {
        id: 'closeAudioPlayer',
        label: 'Close Audio Player',
        group: 'audio',
        needsGesture: false,
        remote: false,
        shortcut: 'escape',
    },
    {
        id: 'openFlacPlayer',
        label: 'Open FLAC Player',
        group: 'audio',
        needsGesture: true,
        gestureHint: 'open the FLAC player',
        remote: false,
    },
    {
        id: 'openModPlayer',
        label: 'Open MOD Player',
        group: 'audio',
        needsGesture: true,
        gestureHint: 'open the MOD player',
        remote: false,
    },
    { id: 'hidePanel', label: 'Hide Main Panel', group: 'panel', needsGesture: false, remote: true, shortcut: 'h' },
    { id: 'showPanel', label: 'Show Main Panel', group: 'panel', needsGesture: false, remote: true },
    {
        id: 'openRemote',
        label: 'Open Remote',
        group: 'panel',
        needsGesture: true,
        gestureHint: 'open the remote',
        remote: false,
    },
    {
        id: 'flashLimit',
        label: 'Flash Limiter',
        group: 'effects',
        needsGesture: false,
        remote: true,
        toggles: 'flashLimit',
    },
    {
        id: 'switchOnBars',
        label: 'Switch on Bars',
        group: 'rhythm',
        needsGesture: false,
        remote: true,
        toggles: 'switchOnBars',
    },
    { id: 'mashup', label: 'Mash-up', group: 'mashup', needsGesture: false, remote: true, shortcut: 'm' },
    { id: 'mutateMashup', label: 'Mutate', group: 'mashup', needsGesture: false, remote: true, shortcut: 'x' },
    { id: 'undoMashup', label: 'Undo Mash-up', group: 'mashup', needsGesture: false, remote: true, shortcut: 'z' },
    { id: 'keepMashup', label: 'Keep Mash-up', group: 'mashup', needsGesture: false, remote: true, shortcut: 'k' },
    {
        id: 'rerollMashup',
        label: 'Re-roll Part',
        group: 'mashup',
        needsGesture: false,
        remote: true,
        arg: { kind: 'choice', options: MASHUP_SLOT_OPTIONS },
    },
    {
        id: 'lockMashupSlot',
        label: 'Keep Part',
        group: 'mashup',
        needsGesture: false,
        remote: true,
        arg: { kind: 'choice', options: MASHUP_SLOT_OPTIONS },
    },
    {
        id: 'evolveMashup',
        label: 'Evolve',
        group: 'mashup',
        needsGesture: false,
        remote: true,
        arg: {
            kind: 'choice',
            options: [
                { value: 0, label: 'Off' },
                { value: 4, label: 'Every 4 bars' },
                { value: 8, label: 'Every 8 bars' },
                { value: 16, label: 'Every 16 bars' },
                { value: -1, label: 'Each section' },
            ],
        },
    },
    { id: 'showMashup', label: 'Mash-up Panel', group: 'mashup', needsGesture: false, remote: true },
    ...Q_COMMANDS,
    { id: 'releaseQ', label: 'Release q1–q8', group: 'performance', needsGesture: false, remote: true },
];

/** A key's longest accepted text, for a text argument. */
const MAX_TEXT_ARG = 200;

export interface CommandRegistry {
    /** Binds handlers by id. An id that is not in the table is a bug and throws. */
    bind(handlers: Readonly<Record<string, CommandHandler | undefined>>): void;
    has(id: string): boolean;
    /** The table entry of a bound command. */
    meta(id: string): CommandMeta | undefined;
    /** What a remote is offered: the bound `remote` commands, as plain wire-safe descriptors. */
    describe(): RemoteCommandDescriptor[];
    /**
     * Runs a command. The handler starts synchronously, so a command that needs a
     * user gesture still runs inside the click that gave it one. Never rejects.
     */
    run(id: string, arg?: unknown): Promise<CommandOutcome>;
    /** The id of the command a key runs (lowercase `KeyboardEvent.key`). */
    shortcutFor(key: string): string | undefined;
    /** The bound commands that run without an argument, as `data-pm-action` callbacks. */
    actions(): Record<string, () => void>;
    /** Called after each run finishes, whoever started it; for state a remote shows. Returns the unsubscribe. */
    onRan(listener: (id: string, outcome: CommandOutcome) => void): () => void;
}

export function createCommandRegistry(table: readonly CommandMeta[] = SHELL_COMMANDS): CommandRegistry {
    const metaById = new Map<string, CommandMeta>();
    for (const meta of table) {
        if (metaById.has(meta.id)) throw new Error(`command table: "${meta.id}" is listed twice`);
        metaById.set(meta.id, meta);
    }
    const handlers = new Map<string, CommandHandler>();
    const ranListeners = new Set<(id: string, outcome: CommandOutcome) => void>();

    const finish = (id: string, outcome: CommandOutcome): CommandOutcome => {
        for (const listener of [...ranListeners]) {
            try {
                listener(id, outcome);
            } catch (error) {
                logger.warn('command listener failed', error);
            }
        }
        return outcome;
    };

    const failure = (id: string, error: unknown): CommandOutcome => {
        if (error instanceof CommandRefused) return { status: 'rejected', message: error.message };
        logger.warn(`command ${id} failed`, error);
        return { status: 'failed', message: `${metaById.get(id)?.label ?? id} failed.` };
    };

    const run = (id: string, arg?: unknown): Promise<CommandOutcome> => {
        const handler = handlers.get(id);
        const meta = metaById.get(id);
        if (!handler || !meta)
            return Promise.resolve({ status: 'rejected', message: 'The visualizer has no such command.' });
        const value = checkArg(meta, arg);
        if (value === INVALID)
            return Promise.resolve(
                finish(id, { status: 'rejected', message: `${meta.label}: that value is not accepted.` })
            );
        let result: void | Promise<void>;
        try {
            result = handler(value);
        } catch (error) {
            return Promise.resolve(finish(id, failure(id, error)));
        }
        if (result && typeof result.then === 'function') {
            return result.then(
                () => finish(id, { status: 'done' }),
                (error: unknown) => finish(id, failure(id, error))
            );
        }
        return Promise.resolve(finish(id, { status: 'done' }));
    };

    return {
        bind(bound) {
            for (const [id, handler] of Object.entries(bound)) {
                if (!metaById.has(id)) throw new Error(`no command "${id}" in the command table`);
                if (handler) handlers.set(id, handler);
            }
        },
        has: (id) => handlers.has(id),
        meta: (id) => (handlers.has(id) ? metaById.get(id) : undefined),
        describe() {
            const described: RemoteCommandDescriptor[] = [];
            for (const meta of table) {
                if (!meta.remote || !handlers.has(meta.id)) continue;
                const { remote: _remote, shortcut: _shortcut, ...descriptor } = meta;
                described.push(descriptor);
            }
            return described;
        },
        run,
        shortcutFor(key) {
            for (const meta of table) {
                if (meta.shortcut === key && handlers.has(meta.id)) return meta.id;
            }
            return undefined;
        },
        actions() {
            const actions: Record<string, () => void> = {};
            for (const [id] of handlers) {
                const arg = metaById.get(id)?.arg;
                if (arg && arg.kind !== 'choice') continue;
                actions[id] = () => {
                    void run(id);
                };
            }
            return actions;
        },
        onRan(listener) {
            ranListeners.add(listener);
            return () => ranListeners.delete(listener);
        },
    };
}

const INVALID = Symbol('invalid command argument');

/**
 * A command's argument as its descriptor allows it: a number clamped into
 * range, trimmed non-empty text, or one of the choices; undefined for a command
 * without one, and for a choice left to the page.
 */
function checkArg(meta: CommandMeta, arg: unknown): RemoteCommandValue | undefined | typeof INVALID {
    const spec = meta.arg;
    if (!spec) return undefined;
    if (spec.kind === 'number') {
        if (typeof arg !== 'number' || !Number.isFinite(arg)) return INVALID;
        return Math.min(spec.max, Math.max(spec.min, arg));
    }
    if (spec.kind === 'choice') {
        if (arg === undefined) return undefined;
        return spec.options.some((option) => option.value === arg) ? (arg as number) : INVALID;
    }
    if (typeof arg !== 'string') return INVALID;
    const text = arg.trim();
    return text && text.length <= MAX_TEXT_ARG ? text : INVALID;
}
