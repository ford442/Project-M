// GENERATED from projectm-commands.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createLogger } from './projectm-log.js';
const logger = createLogger('commands');
export class CommandRefused extends Error {
    constructor(message) {
        super(message);
        this.name = 'CommandRefused';
    }
}
const slider = (min, max, step) => ({ kind: 'number', min, max, step });
const MASHUP_SLOT_OPTIONS = ['General', 'Motion', 'Waves', 'Warp', 'Composite', 'Layers'].map((label, value) => ({
    value,
    label,
}));
export const REMOTE_Q_COUNT = 8;
const Q_COMMANDS = Array.from({ length: REMOTE_Q_COUNT }, (_, index) => ({
    id: `q${index + 1}`,
    label: `q${index + 1}`,
    group: 'performance',
    needsGesture: false,
    remote: true,
    arg: slider(0, 1, 0.01),
}));
export const SHELL_COMMANDS = [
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
const MAX_TEXT_ARG = 200;
export function createCommandRegistry(table = SHELL_COMMANDS) {
    const metaById = /* @__PURE__ */ new Map();
    for (const meta of table) {
        if (metaById.has(meta.id)) throw new Error(`command table: "${meta.id}" is listed twice`);
        metaById.set(meta.id, meta);
    }
    const handlers = /* @__PURE__ */ new Map();
    const ranListeners = /* @__PURE__ */ new Set();
    const finish = (id, outcome) => {
        for (const listener of [...ranListeners]) {
            try {
                listener(id, outcome);
            } catch (error) {
                logger.warn('command listener failed', error);
            }
        }
        return outcome;
    };
    const failure = (id, error) => {
        if (error instanceof CommandRefused) return { status: 'rejected', message: error.message };
        logger.warn(`command ${id} failed`, error);
        return { status: 'failed', message: `${metaById.get(id)?.label ?? id} failed.` };
    };
    const run = (id, arg) => {
        const handler = handlers.get(id);
        const meta = metaById.get(id);
        if (!handler || !meta)
            return Promise.resolve({ status: 'rejected', message: 'The visualizer has no such command.' });
        const value = checkArg(meta, arg);
        if (value === INVALID)
            return Promise.resolve(
                finish(id, { status: 'rejected', message: `${meta.label}: that value is not accepted.` })
            );
        let result;
        try {
            result = handler(value);
        } catch (error) {
            return Promise.resolve(finish(id, failure(id, error)));
        }
        if (result && typeof result.then === 'function') {
            return result.then(
                () => finish(id, { status: 'done' }),
                (error) => finish(id, failure(id, error))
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
        meta: (id) => (handlers.has(id) ? metaById.get(id) : void 0),
        describe() {
            const described = [];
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
            return void 0;
        },
        actions() {
            const actions = {};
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
const INVALID = /* @__PURE__ */ Symbol('invalid command argument');
function checkArg(meta, arg) {
    const spec = meta.arg;
    if (!spec) return void 0;
    if (spec.kind === 'number') {
        if (typeof arg !== 'number' || !Number.isFinite(arg)) return INVALID;
        return Math.min(spec.max, Math.max(spec.min, arg));
    }
    if (spec.kind === 'choice') {
        if (arg === void 0) return void 0;
        return spec.options.some((option) => option.value === arg) ? arg : INVALID;
    }
    if (typeof arg !== 'string') return INVALID;
    const text = arg.trim();
    return text && text.length <= MAX_TEXT_ARG ? text : INVALID;
}
