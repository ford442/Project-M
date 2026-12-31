// app-shell/mashup.js
//
// The mash-up commands (projectm-commands.js). The page pays only for this
// file: the engine (projectm-mashup-session.js), the panel (mashup-ui.js), the
// store and the preset collection's manifest are loaded by the first mash-up.
// docs/MASHUP.md.

import { CommandRefused } from '../projectm-commands.js';
import { createLogger } from '../projectm-log.js';
import { currentScene, notePresetName, presetNameOf } from '../projectm-scene.js';

const logger = createLogger('app-shell/mashup');

/** How much `mutateMashup` changes, 0..1. */
export const MUTATE_AMOUNT = 0.4;

/**
 * @typedef {import('../projectm-commands.js').CommandHandler} CommandHandler
 * @typedef {import('../projectm-context.js').ProjectMContext} ProjectMContext
 * @typedef {import('../projectm-mashup-session.js').MashupSession} MashupSession
 * @typedef {import('../projectm-mashup-session.js').SavedMashup} SavedMashup
 * @typedef {import('../projectm-mashup-session.js').MashupOutcome} MashupOutcome
 * @typedef {import('../projectm-mashup-recipe.js').Slot} Slot
 *
 * @typedef {object} MashupModules What the first mash-up loads.
 * @property {typeof import('../projectm-mashup-session.js')} session
 * @property {typeof import('../projectm-mashup-recipe.js')} recipe
 * @property {typeof import('./mashup-ui.js')} ui
 * @property {typeof import('../projectm-mashup-store.js')} store
 *
 * @typedef {object} MashupHandlerDeps
 * @property {{ flashLimit: boolean, locked: boolean }} state
 * @property {() => ProjectMContext | null} getContext
 * @property {() => boolean} blockedByLock True (after telling the person) when the lock stops a preset switch.
 * @property {() => void} fallback Shows a normal preset.
 * @property {(message: string, tone?: 'error' | 'warn' | 'info', ms?: number) => void} showStatus
 * @property {() => void} onChange Something a remote or the panel shows changed outside a command.
 * @property {Document} documentRef
 * @property {Window & typeof globalThis} windowRef
 * @property {string | URL} [corpusUrl] Defaults to mashup_corpus.json next to the page's modules.
 * @property {() => Promise<MashupModules>} [loadModules] Tests replace these two.
 * @property {(ms: number) => Promise<void>} [sleep]
 */

/** @returns {Promise<MashupModules>} */
async function importModules() {
    const [session, recipe, ui, store] = await Promise.all([
        import('../projectm-mashup-session.js'),
        import('../projectm-mashup-recipe.js'),
        import('./mashup-ui.js'),
        import('../projectm-mashup-store.js'),
    ]);
    return { session, recipe, ui, store };
}

/**
 * @param {MashupHandlerDeps} deps
 * @returns {{
 *   handlers: Record<string, CommandHandler>,
 *   presetSwitched: (vfsPath: string) => void,
 *   cancel: () => void,
 *   isGenerated: () => boolean,
 *   linkText: () => string | null,
 *   openLink: (text: string) => Promise<boolean>,
 *   dispose: () => void,
 * }}
 */
export function createMashupHandlers(deps) {
    const { state, getContext, showStatus, onChange, documentRef, windowRef } = deps;
    const loadModules = deps.loadModules ?? importModules;

    /** @type {Promise<{ modules: MashupModules, session: MashupSession, ui: import('./mashup-ui.js').MashupUi }> | null} */
    let loading = null;
    /** @type {MashupSession | null} */
    let session = null;
    let generated = false;
    let disposed = false;
    /** The panel opens by itself once; after that the person decides. */
    let offered = false;
    let lastMessage = '';
    /** @type {(() => void)[]} */
    let rhythm = [];
    /** @type {ProjectMContext | null} The context `rhythm` is subscribed to. */
    let rhythmContext = null;

    const engine = () => {
        const context = getContext();
        if (!context || !context.ready) throw new CommandRefused('The visualizer is still starting.');
        return context;
    };

    const unlocked = () => {
        if (deps.blockedByLock()) throw new CommandRefused('The preset is locked.');
    };

    /** @param {boolean} on */
    const setGenerated = (on) => {
        if (on === generated) return;
        generated = on;
        // The flash limiter always applies to generated presets; the person's own setting comes back with theirs.
        getContext()?.setFlashLimit(state.flashLimit || on);
    };

    const unsubscribeRhythm = () => {
        for (const unsubscribe of rhythm) unsubscribe();
        rhythm = [];
        rhythmContext = null;
    };

    /** Beat and section events are only asked for while evolve mode is on. */
    const syncRhythm = () => {
        const context = getContext();
        if (!session || !context || session.snapshot().evolve === 0) {
            unsubscribeRhythm();
            return;
        }
        if (rhythmContext === context) return;
        unsubscribeRhythm();
        const running = session;
        rhythmContext = context;
        rhythm = [context.on('bar', () => running.onBar()), context.on('section', () => running.onSection())];
    };

    const load = () => {
        loading ??= loadModules().then((modules) => {
            const corpusUrl = deps.corpusUrl ?? new URL('../mashup_corpus.json', import.meta.url);
            const made = modules.session.createMashupSession({
                getTransport: () => getContext()?.transport ?? null,
                loadCorpus: modules.session.createCorpusLoader(corpusUrl),
                loadDonor: modules.session.createDonorLoader(),
                getScene: () => {
                    const scene = currentScene();
                    return scene && { ...scene, name: presetNameOf(scene.vfsPath) };
                },
                nameScene: notePresetName,
                setGenerated,
                fallback: () => deps.fallback(),
                isLocked: () => state.locked,
                status: (message, tone, ms) => {
                    lastMessage = message;
                    showStatus(message, tone, ms);
                },
                onChange: () => {
                    ui.update(made.snapshot());
                    onChange();
                },
                isHidden: () => documentRef.visibilityState === 'hidden',
                ...(deps.sleep ? { sleep: deps.sleep } : {}),
            });
            const ui = modules.ui.createMashupUi({
                documentRef,
                actions: {
                    mashup: () => click(handlers.mashup),
                    mutate: () => click(handlers.mutateMashup),
                    undo: () => click(handlers.undoMashup),
                    keep: () => click(handlers.keepMashup),
                    download: () => download(made),
                    reroll: (slot) => click(handlers.rerollMashup, modules.recipe.SLOTS.indexOf(slot)),
                    toggleLock: (slot) => click(handlers.lockMashupSlot, modules.recipe.SLOTS.indexOf(slot)),
                    evolve: (mode) => click(handlers.evolveMashup, mode),
                    show: (saved) => click(() => finish(made.showSaved(saved))),
                    remove: (saved) =>
                        click(async () => {
                            await modules.store.removeMashup(saved.id);
                            await refreshSaved();
                        }),
                },
            });
            if (disposed) ui.dispose();
            session = made;
            return { modules, session: made, ui };
        });
        loading.catch(() => {
            loading = null;
        });
        return loading;
    };

    /**
     * A click in the panel: the command's refusal has been shown already.
     *
     * @param {CommandHandler | undefined} handler
     * @param {number} [arg]
     */
    const click = (handler, arg) => {
        Promise.resolve()
            .then(() => handler?.(arg))
            .catch((error) => {
                if (!(error instanceof CommandRefused)) logger.warn('mash-up:', error);
            })
            .finally(onChange);
    };

    /** @param {Promise<MashupOutcome>} operation */
    const finish = async (operation) => {
        if ((await operation) === 'rejected') throw new CommandRefused(lastMessage || 'The mash-up could not be made.');
    };

    const offerPanel = async () => {
        const { ui, session: running } = await load();
        ui.update(running.snapshot());
        if (!offered) {
            offered = true;
            ui.open();
            await refreshSaved();
        }
        return running;
    };

    const refreshSaved = async () => {
        const { ui, modules } = await load();
        try {
            ui.setSaved(await modules.store.listMashups());
        } catch (error) {
            logger.warn('saved mash-ups are not available:', error);
        }
    };

    /** @param {(running: MashupSession) => Promise<MashupOutcome>} operation */
    const change = async (operation) => {
        engine();
        unlocked();
        await finish(operation(await offerPanel()));
    };

    /** @param {MashupSession} running */
    const download = (running) => {
        const saved = running.record();
        if (!saved) return;
        const link = documentRef.createElement('a');
        link.href = windowRef.URL.createObjectURL(new windowRef.Blob([saved.text], { type: 'text/plain' }));
        link.download = `${saved.name.replace(/[^A-Za-z0-9._-]+/g, '_')}.milk`;
        link.click();
        windowRef.setTimeout(() => windowRef.URL.revokeObjectURL(link.href), 1000);
    };

    /**
     * @param {import('../projectm-mashup-recipe.js').Slot[]} slots
     * @param {unknown} arg An index into them.
     */
    const slotAt = (slots, arg) => (typeof arg === 'number' ? slots[arg] : undefined);

    /** @type {Record<string, CommandHandler>} */
    const handlers = {
        mashup: () => change((running) => running.mashup()),
        mutateMashup: () => change((running) => running.mutate(MUTATE_AMOUNT)),

        undoMashup() {
            engine();
            unlocked();
            if (!session?.undo()) throw new CommandRefused('There is no mash-up to undo.');
        },

        async keepMashup() {
            const saved = session?.record();
            if (!saved) throw new CommandRefused('There is no mash-up to keep: press Mash-up first.');
            const { modules } = await load();
            try {
                await modules.store.saveMashup(saved);
            } catch (error) {
                logger.warn('could not save the mash-up:', error);
                throw new CommandRefused('The mash-up could not be saved in this browser.');
            }
            showStatus(`Saved ★ ${saved.name}`, 'info', 2500);
            await refreshSaved();
        },

        async rerollMashup(arg) {
            const { modules } = await load();
            const slot = slotAt([...modules.recipe.SLOTS], arg);
            if (!slot) {
                await handlers.showMashup?.();
                return;
            }
            await change((running) => running.reroll(slot));
        },

        async lockMashupSlot(arg) {
            const { modules } = await load();
            const slot = slotAt([...modules.recipe.SLOTS], arg);
            const running = await offerPanel();
            if (slot) running.toggleLock(slot);
        },

        async evolveMashup(arg) {
            engine();
            const running = await offerPanel();
            running.setEvolve(typeof arg === 'number' ? arg : 0);
            syncRhythm();
        },

        async showMashup() {
            const { ui, session: running } = await load();
            if (ui.isOpen()) {
                ui.close();
                return;
            }
            offered = true;
            ui.update(running.snapshot());
            ui.open();
            await refreshSaved();
        },
    };

    return {
        handlers,
        presetSwitched(vfsPath) {
            session?.presetSwitched(vfsPath);
            // A context rebuilt since evolve was turned on has to be asked again.
            if (rhythm.length) syncRhythm();
        },
        cancel() {
            session?.cancel();
        },
        isGenerated: () => generated,
        linkText: () => (generated ? (session?.recipeText() ?? null) : null),
        async openLink(text) {
            const running = await offerPanel();
            return (await running.open(text)) === 'shown';
        },
        dispose() {
            disposed = true;
            session?.cancel();
            unsubscribeRhythm();
            void loading?.then(({ ui }) => ui.dispose()).catch(() => {});
        },
    };
}
