// app-shell/commands.js
//
// The shell commands that drive the preset library and the engine's live
// controls, for the command registry (projectm-commands.js): next / previous /
// find a preset, the flash limiter, switching presets on bars, and the q1..q8
// performance sliders. They are the commands a remote is for, kept apart from
// the shell's layout and audio actions because they only need the page's state,
// the preset picker and the engine, all handed in, so a test drives them
// without booting a page.

import { CommandRefused, REMOTE_Q_COUNT } from '../projectm-commands.js';
import { filterPresets } from '../projectm-preset-library.js';

/**
 * @typedef {import('../projectm-commands.js').CommandHandler} CommandHandler
 * @typedef {import('../projectm-context.js').ProjectMContext} ProjectMContext
 *
 * @typedef {object} PerformanceState What the page keeps for what the engine does not report.
 * @property {boolean} flashLimit
 * @property {boolean} switchOnBars
 * @property {Record<string, number>} qValues The last value each q-slider set, by variable.
 *
 * @typedef {object} PerformanceDeps
 * @property {PerformanceState} state
 * @property {() => ProjectMContext | null} getContext
 * @property {() => import('../projectm-preset-picker.js').PresetPicker | null} getPicker
 * @property {() => boolean} blockedByLock True (after telling the person) when the lock stops a preset switch.
 * @property {boolean} weeksOnFire Weeks on Fire mode draws its presets from its own list.
 * @property {() => boolean} weeksPreset Weeks on Fire: loads a random preset from that list and returns true; false in other modes.
 * @property {number} [switchBars] Bars per preset when switching on bars.
 * @property {() => boolean} [flashLimitForced] True while a generated preset is up: the limiter stays on for it.
 * @property {(message: string, tone?: 'error' | 'warn' | 'info', ms?: number) => void} [showStatus]
 */

/** The bars per preset a remote's "Switch on Bars" uses when the URL set none. */
export const DEFAULT_SWITCH_BARS = 16;

/**
 * @param {PerformanceDeps} deps
 * @returns {Record<string, CommandHandler>}
 */
export function createPerformanceHandlers(deps) {
    const { state, getContext, getPicker, blockedByLock, weeksOnFire, weeksPreset } = deps;

    /** The running engine, or a refusal the person can read. */
    const engine = () => {
        const context = getContext();
        if (!context || !context.ready) throw new CommandRefused('The visualizer is still starting.');
        return context;
    };

    const library = () => {
        const picker = getPicker();
        if (!picker) throw new CommandRefused('This page has no preset library.');
        return picker;
    };

    /** The lock stops a switch (the page has told the person); the remote is told too. */
    const unlocked = () => {
        if (blockedByLock()) throw new CommandRefused('The preset is locked.');
    };

    /** @param {number} delta */
    const step = (delta) => () => {
        const picker = library();
        unlocked();
        if (weeksPreset()) return;
        picker.step(delta);
    };

    /** @type {Record<string, CommandHandler>} */
    const handlers = {
        previousPreset: step(-1),
        nextPreset: step(1),

        async findPreset(query) {
            const picker = library();
            unlocked();
            if (weeksOnFire) throw new CommandRefused('Weeks on Fire picks its own presets.');
            const text = String(query ?? '');
            const presets = await picker.ready;
            const match = filterPresets(presets, { query: text })[0];
            if (!match) throw new CommandRefused(`No preset matches “${text}”.`);
            await picker.loadByEntry(match);
        },

        flashLimit() {
            const context = engine();
            const next = !state.flashLimit;
            const forced = !next && deps.flashLimitForced?.() === true;
            context.setFlashLimit(next || forced);
            state.flashLimit = next;
            if (forced) deps.showStatus?.('The flash limiter stays on for generated presets.', 'info', 4000);
        },

        switchOnBars() {
            const context = engine();
            const next = !state.switchOnBars;
            context.setPresetSwitchPolicy(next ? 'bars' : 'timer', deps.switchBars || DEFAULT_SWITCH_BARS);
            state.switchOnBars = next;
        },

        async releaseQ() {
            const context = engine();
            for (const name of Object.keys(state.qValues)) {
                await context.clearEvalVar(name);
                delete state.qValues[name];
            }
        },
    };

    for (let index = 1; index <= REMOTE_Q_COUNT; index += 1) {
        const name = `q${index}`;
        handlers[name] = async (value) => {
            const context = engine();
            let accepted = false;
            try {
                accepted = await context.setEvalVar(name, Number(value));
            } catch (error) {
                // A bundle that predates live input throws; say so rather than "failed".
                throw new CommandRefused(error instanceof Error ? error.message : `${name} is not available.`);
            }
            if (!accepted) throw new CommandRefused(`The engine did not accept ${name}.`);
            state.qValues[name] = Number(value);
        };
    }
    return handlers;
}
