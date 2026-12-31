// projectm-mashup-session.ts
//
// Mash-ups on a running engine: pick the donors, load the result, look at it,
// and keep only what passes. No DOM: the page (app-shell/mashup.js), the SDK
// (ProjectMContext#mashup()) and the tests hand in the engine, the files and a
// way to say things. docs/MASHUP.md.
//
// A candidate is judged on screen. A second, hidden engine would cost more than
// the frame-time budget allows just to create (docs/MASHUP.md "The check"), so
// the candidate is loaded with a hard cut (the running preset keeps playing
// while it is prepared), looked at for about a second, and replaced quickly
// when it is black, white, flat, not moving, or logged an error. The flash
// limiter is on for as long as a generated preset is up.

import { CORE_SLOTS, MAX_MILK_BYTES, bytesToText, parseMilk, textToBytes, type ParsedMilk } from './projectm-mashup.js';
import { isFading, judgeFrames, shrinkFrame, type Fault, type Frame } from './projectm-mashup-judge.js';
import {
    HAS,
    SLOTS,
    addMutation,
    composeRecipe,
    decodeRecipe,
    donorId,
    encodeRecipe,
    parseCorpus,
    recipeDonors,
    recipeName,
    rerollSlot,
    rollRecipe,
    type Corpus,
    type CorpusEntry,
    type Locks,
    type Recipe,
    type Slot,
} from './projectm-mashup-recipe.js';
import { defaultBasesForBase } from './projectm-preset-sources.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('mashup');

/** A candidate and four retries, then a normal preset. */
export const MAX_ATTEMPTS = 5;
/** How long a load may take to reach the screen before it counts as failed. */
export const SWITCH_TIMEOUT_MS = 10_000;
/** After the cut: time for the previous picture to fade out of the feedback loop. */
export const SETTLE_MS = 500;
export const SAMPLE_COUNT = 7;
export const SAMPLE_GAP_MS = 160;
/**
 * The most further samples taken while the picture is still fading: the flash
 * limiter needs about 6 s to take a white screen to black.
 */
export const MAX_FADE_SAMPLES = 32;
export const HISTORY_LIMIT = 20;
const CAPTURE_TIMEOUT_MS = 2000;
/** VFS names are reused after this many loads, so files do not pile up. */
const VFS_SLOTS = 16;

/** `setEvolve()`: off, or one slot again at every section change; a positive number is a count of bars. */
export const EVOLVE_OFF = 0;
export const EVOLVE_SECTIONS = -1;

export interface CapturedPixels {
    width: number;
    height: number;
    data: Uint8ClampedArray;
}

/** The part of a RenderTransport a session drives. */
export interface MashupTransport {
    writePreset(vfsPath: string, bytes: Uint8Array, mode: 'load-hard', seed?: number): void;
    captureFrame(options?: { timeoutMs?: number }): Promise<CapturedPixels>;
    callVoid(name: 'loadPresetFileHard', vfsPath: string): void;
    onEngineError?: (listener: (message: string) => void) => () => void;
}

export interface GeneratedPreset {
    kind: 'mashup';
    vfsPath: string;
    name: string;
    text: string;
    /** Null for a saved mash-up whose donors the collection no longer has: it plays, but cannot be re-rolled. */
    recipe: Recipe | null;
}

export interface PlainPreset {
    kind: 'preset';
    vfsPath: string;
    name: string;
    url: string | null;
}

export type Shown = GeneratedPreset | PlainPreset;

/** What the check made of a candidate. 'unjudged': nothing to look at (hidden tab, no frame capture). */
export type CheckResult = 'pass' | 'unjudged' | Fault | 'error';

/** How an operation ended. */
export type MashupOutcome = 'shown' | 'rejected' | 'superseded';

export interface SlotView {
    slot: Slot;
    /** The donor's file name, or null for a slot with none. */
    file: string | null;
    base: string | null;
    locked: boolean;
}

export interface MashupSnapshot {
    /** The mash-up on screen, or null when a normal preset is. */
    name: string | null;
    slots: SlotView[];
    evolve: number;
    busy: boolean;
    canUndo: boolean;
}

export interface SavedMashup {
    id: string;
    name: string;
    seed: number;
    donors: { slot: Slot; base: string; file: string }[];
    /** encodeRecipe(), or null when the collection changed under it. */
    recipe: string | null;
    text: string;
    savedAt: number;
}

export interface MashupDeps {
    getTransport: () => MashupTransport | null;
    loadCorpus: () => Promise<Corpus>;
    loadDonor: (entry: CorpusEntry) => Promise<ParsedMilk>;
    /** The preset on screen as the page knows it, or null before the first one. */
    getScene?: () => { vfsPath: string; url: string | null; name: string | undefined } | null;
    /** Called with a generated preset's display name before it loads. */
    nameScene?: (vfsPath: string, name: string) => void;
    /** A generated preset is (true) or is no longer (false) on screen: the flash limiter follows. */
    setGenerated?: (generated: boolean) => void;
    /** No candidate passed: show a normal preset. */
    fallback?: () => void;
    /** The preset lock: nothing is switched while it is on. */
    isLocked?: () => boolean;
    status?: (message: string, tone?: 'error' | 'warn' | 'info', ms?: number) => void;
    onChange?: () => void;
    sleep?: (ms: number) => Promise<void>;
    /** A fresh 32-bit seed. */
    newSeed?: () => number;
    now?: () => number;
    /** Where generated presets are written on the VFS; default `/presets/mashup_`. */
    vfsPrefix?: string;
    /** A hidden page draws nothing, so there is nothing to look at. */
    isHidden?: () => boolean;
}

export interface OpenOptions {
    /** Judge it like a new candidate. A shared link is shown as sent. */
    check?: boolean;
}

export interface MashupSession {
    /** A new mash-up of the unlocked parts. */
    mashup(seed?: number): Promise<MashupOutcome>;
    /** Another donor for one slot, the rest as they are. */
    reroll(slot: Slot): Promise<MashupOutcome>;
    /** Changes numbers and colours of what is on screen; `amount` is 0..1. */
    mutate(amount: number): Promise<MashupOutcome>;
    /** Shows the recipe in `text` (encodeRecipe()). */
    open(text: string, options?: OpenOptions): Promise<MashupOutcome>;
    /** Shows a saved mash-up again. */
    showSaved(saved: SavedMashup): Promise<MashupOutcome>;
    /** Back to what was on screen before the last change. False when there is nothing. */
    undo(): boolean;
    toggleLock(slot: Slot): boolean;
    /** EVOLVE_OFF, EVOLVE_SECTIONS, or a number of bars between changes. */
    setEvolve(mode: number): void;
    onBar(): void;
    onSection(): void;
    /** The engine switched to this preset (by VFS path), whoever asked for it. */
    presetSwitched(vfsPath: string): void;
    /** Stops an operation under way: the person asked for another preset. */
    cancel(): void;
    snapshot(): MashupSnapshot;
    /** The generated preset on screen, or null. */
    current(): GeneratedPreset | null;
    /** The recipe of the mash-up on screen, for a link. */
    recipeText(): string | null;
    /** The mash-up on screen as a record to keep, or null. */
    record(): SavedMashup | null;
}

/** Fetches and parses donors, once each. */
export function createDonorLoader({
    fetchImpl = (url: string) => fetch(url),
    bases = defaultBasesForBase,
}: {
    fetchImpl?: (url: string) => Promise<Response>;
    bases?: (base: string) => string[];
} = {}): (entry: CorpusEntry) => Promise<ParsedMilk> {
    const cache = new Map<string, Promise<ParsedMilk>>();

    async function load(entry: CorpusEntry): Promise<ParsedMilk> {
        const path = entry.file.split('/').map(encodeURIComponent).join('/');
        let failure: unknown = new Error(`no place to fetch ${entry.file} from`);
        for (const base of bases(entry.base)) {
            const url = `${base}${base.endsWith('/') ? '' : '/'}${path}`;
            try {
                const response = await fetchImpl(url);
                if (!response.ok) throw new Error(`HTTP ${response.status}: ${url}`);
                // A host that answers every path with its front page is not a preset.
                if (response.headers?.get('content-type')?.includes('text/html')) {
                    throw new Error(`not a preset: ${url}`);
                }
                const bytes = new Uint8Array(await response.arrayBuffer());
                if (bytes.length > MAX_MILK_BYTES) throw new Error(`preset is larger than 1 MiB: ${url}`);
                return parseMilk(bytesToText(bytes));
            } catch (error) {
                failure = error;
            }
        }
        throw failure;
    }

    return (entry) => {
        const id = donorId(entry);
        let loading = cache.get(id);
        if (!loading) {
            loading = load(entry);
            cache.set(id, loading);
            loading.catch(() => cache.delete(id));
        }
        return loading;
    };
}

/** Reads html/mashup_corpus.json (or a host's own) once. */
export function createCorpusLoader(
    url: string | URL,
    fetchImpl: (url: string) => Promise<Response> = (target) => fetch(target)
): () => Promise<Corpus> {
    let loading: Promise<Corpus> | null = null;
    return () => {
        if (!loading) {
            loading = fetchImpl(String(url)).then(async (response) => {
                if (!response.ok) throw new Error(`mash-up corpus: HTTP ${response.status}`);
                return parseCorpus(await response.json());
            });
            loading.catch(() => {
                loading = null;
            });
        }
        return loading;
    };
}

/** The corpus entry a preset URL is, or -1: what lets a library preset be mutated or bred. */
export function corpusIndexOfUrl(corpus: Corpus, url: string): number {
    let path: string;
    try {
        path = decodeURIComponent(new URL(url, 'http://localhost/').pathname);
    } catch {
        return -1;
    }
    return corpus.presets.findIndex((entry) => {
        // The CDN serves presets/custom as custom_milk/, the site as custom_milk_fixed/.
        const folders = entry.base === 'weeks_presets' ? ['weeks_presets'] : ['custom_milk_fixed', 'custom_milk'];
        return folders.some((folder) => path.endsWith(`/${folder}/${entry.file}`));
    });
}

/** The recipe that is one preset, whole. */
function wholeRecipe(corpus: Corpus, index: number, seed: number): Recipe {
    const layers = (corpus.presets[index]?.has ?? 0) & HAS.ext;
    return {
        seed,
        donors: {
            general: index,
            motion: index,
            waves: index,
            warp: index,
            comp: index,
            ext: layers ? index : null,
        },
        mutations: [],
    };
}

const fileTitle = (file: string): string => (file.split('/').pop() ?? file).replace(/\.milk$/i, '');

type Switched = 'shown' | 'superseded' | 'timeout';

interface Candidate {
    text: string;
    name: string;
    recipe: Recipe | null;
    seed: number;
}

export function createMashupSession(deps: MashupDeps): MashupSession {
    const sleep = deps.sleep ?? ((ms: number) => new Promise<void>((resolve) => setTimeout(resolve, ms)));
    const newSeed = deps.newSeed ?? (() => Math.floor(Math.random() * 2 ** 32) >>> 0);
    const now = deps.now ?? (() => Date.now());
    const status = deps.status ?? (() => {});

    /** Bumped by every new operation; an older one sees it and stops. */
    let generation = 0;
    let busy = false;
    let loads = 0;
    /** The generated preset on screen. */
    let shown: GeneratedPreset | null = null;
    /**
     * The last thing on screen worth going back to: a candidate that passed, or
     * the preset from before the first mash-up. A rejected one never is.
     */
    let settled: Shown | null = null;
    let corpus: Corpus | null = null;
    const history: Shown[] = [];
    const locks: Locks = {};
    let evolve = EVOLVE_OFF;
    let bars = 0;
    /** The generated presets on the engine's VFS, by path. */
    const written = new Map<string, GeneratedPreset>();
    let waiting: { vfsPath: string; settle: (result: Switched) => void } | null = null;

    const changed = () => deps.onChange?.();

    const supersede = (): number => {
        generation += 1;
        waiting?.settle('superseded');
        busy = false;
        return generation;
    };

    const loadCorpus = async (): Promise<Corpus> => {
        corpus = await deps.loadCorpus();
        return corpus;
    };

    /** What is on screen now: the mash-up, or the page's preset. */
    const screen = (): Shown | null => {
        if (shown) return shown;
        const scene = deps.getScene?.();
        if (!scene) return null;
        const name = scene.name ?? fileTitle(scene.vfsPath);
        return { kind: 'preset', vfsPath: scene.vfsPath, name, url: scene.url };
    };

    const remember = (entry: Shown | null) => {
        if (!entry) return;
        history.push(entry);
        if (history.length > HISTORY_LIMIT) history.shift();
    };

    const transport = (): MashupTransport => {
        const running = deps.getTransport();
        if (!running) throw new Error('The visualizer is still starting.');
        return running;
    };

    const prefix = deps.vfsPrefix ?? '/presets/mashup_';
    const nextPath = (): string => `${prefix}${loads++ % VFS_SLOTS}.milk`;

    /** Puts a generated preset on the engine. */
    const load = (candidate: Candidate, vfsPath = nextPath()): GeneratedPreset => {
        const preset: GeneratedPreset = {
            kind: 'mashup',
            vfsPath,
            name: candidate.name,
            text: candidate.text,
            recipe: candidate.recipe,
        };
        written.set(vfsPath, preset);
        deps.nameScene?.(vfsPath, candidate.name);
        deps.setGenerated?.(true);
        transport().writePreset(vfsPath, textToBytes(candidate.text), 'load-hard', candidate.seed);
        return preset;
    };

    const awaitSwitch = (vfsPath: string): Promise<Switched> =>
        new Promise((resolve) => {
            let done = false;
            const settle = (result: Switched) => {
                if (done) return;
                done = true;
                waiting = null;
                resolve(result);
            };
            waiting = { vfsPath, settle };
            void sleep(SWITCH_TIMEOUT_MS).then(() => settle('timeout'));
        });

    /** Loads a candidate and looks at it. */
    async function present(candidate: Candidate, check: boolean, mine: number): Promise<CheckResult | 'superseded'> {
        const running = transport();
        const errors: string[] = [];
        const unsubscribe = running.onEngineError?.((message) => errors.push(message));
        try {
            // Before the load: the engine may name the preset before load() returns.
            const vfsPath = nextPath();
            const switched = awaitSwitch(vfsPath);
            const preset = load(candidate, vfsPath);
            const result = await switched;
            if (mine !== generation || result === 'superseded') return 'superseded';
            if (result === 'timeout') return 'error';
            shown = preset;
            changed();
            if (!check) return 'pass';
            if (errors.length) return 'error';
            if (deps.isHidden?.()) return 'unjudged';

            await sleep(SETTLE_MS);
            // The newest SAMPLE_COUNT frames; more are taken while they still fade.
            const frames: Frame[] = [];
            for (let i = 0; i < SAMPLE_COUNT + MAX_FADE_SAMPLES; i += 1) {
                if (mine !== generation) return 'superseded';
                try {
                    frames.push(shrinkFrame(await running.captureFrame({ timeoutMs: CAPTURE_TIMEOUT_MS })));
                } catch (error) {
                    logger.debug('no frame to judge', error);
                    return 'unjudged';
                }
                if (frames.length > SAMPLE_COUNT) frames.shift();
                if (frames.length === SAMPLE_COUNT && !isFading(frames)) break;
                await sleep(SAMPLE_GAP_MS);
            }
            if (mine !== generation) return 'superseded';
            if (errors.length) return 'error';
            return judgeFrames(frames).fault ?? 'pass';
        } finally {
            unsubscribe?.();
        }
    }

    const compose = async (library: Corpus, recipe: Recipe): Promise<Candidate> => {
        const donors = new Map<number, ParsedMilk>();
        await Promise.all(
            recipeDonors(recipe).map(async (index) => {
                const entry = library.presets[index];
                if (!entry) throw new Error('the recipe names a preset the collection does not have');
                donors.set(index, await deps.loadDonor(entry));
            })
        );
        return {
            text: composeRecipe(library, recipe, donors),
            name: recipeName(library, recipe),
            recipe,
            seed: recipe.seed,
        };
    };

    /** Puts `entry` back on screen without judging it again. */
    const restore = (entry: Shown): void => {
        settled = entry;
        if (entry.kind === 'mashup') {
            shown = load({ text: entry.text, name: entry.name, recipe: entry.recipe, seed: entry.recipe?.seed ?? 0 });
        } else {
            shown = null;
            deps.setGenerated?.(false);
            transport().callVoid('loadPresetFileHard', entry.vfsPath);
        }
    };

    /**
     * One change to the screen: candidates from `next` until one passes.
     * `next` returns null when it cannot make one, with the reason already said.
     */
    async function change(
        next: (library: Corpus, attempt: number) => Promise<Candidate | null>,
        { check = true, attempts = MAX_ATTEMPTS, onFail = 'fallback' as 'fallback' | 'revert', ignoreLock = false } = {}
    ): Promise<MashupOutcome> {
        if (!ignoreLock && deps.isLocked?.()) {
            status('Preset locked — tap lock to unlock', 'warn', 2200);
            return 'rejected';
        }
        const mine = supersede();
        if (!shown) settled = screen();
        const previous = settled ?? screen();
        busy = true;
        changed();
        try {
            const library = await loadCorpus();
            for (let attempt = 0; attempt < attempts; attempt += 1) {
                if (mine !== generation) return 'superseded';
                let candidate: Candidate | null;
                try {
                    candidate = await next(library, attempt);
                } catch (error) {
                    logger.warn('could not build a mash-up:', error);
                    continue;
                }
                if (mine !== generation) return 'superseded';
                if (!candidate) return 'rejected';

                const result = await present(candidate, check, mine);
                if (result === 'superseded') return 'superseded';
                if (result === 'pass' || result === 'unjudged') {
                    remember(previous);
                    settled = shown;
                    status(candidate.name, 'info', 2500);
                    return 'shown';
                }
                logger.log(`${candidate.name} rejected: ${result}`);
            }
            if (onFail === 'revert' && previous) {
                restore(previous);
                status('No attempt passed the check; kept what was playing.', 'warn', 4000);
            } else {
                deps.fallback?.();
                status('No mash-up passed the check; showing a normal preset.', 'warn', 4000);
            }
            return 'rejected';
        } catch (error) {
            if (mine !== generation) return 'superseded';
            logger.warn('mash-up failed:', error);
            status('The mash-up could not be made.', 'error', 4000);
            return 'rejected';
        } finally {
            if (mine === generation) busy = false;
            changed();
        }
    }

    /** The recipe of what is on screen, whole presets included; null when it has none. */
    const recipeOnScreen = (library: Corpus): Recipe | null => {
        const visible = screen();
        if (!visible) return null;
        if (visible.kind === 'mashup') return visible.recipe;
        const index = visible.url ? corpusIndexOfUrl(library, visible.url) : -1;
        return index < 0 ? null : wholeRecipe(library, index, newSeed());
    };

    const cannotBreed = () => {
        status('This preset is not in the collection. Make a mash-up first.', 'warn', 4000);
        return null;
    };

    const mashup = (seed?: number): Promise<MashupOutcome> => {
        // What the locks keep: read once, from the screen before the first candidate.
        let previous: Recipe | null | undefined;
        return change(async (library, attempt) => {
            if (previous === undefined) previous = recipeOnScreen(library);
            const rolled = rollRecipe(library, attempt === 0 && seed !== undefined ? seed : newSeed(), {
                previous,
                locks,
            });
            return compose(library, rolled);
        });
    };

    const reroll = (slot: Slot): Promise<MashupOutcome> => {
        let base: Recipe | null = null;
        return change(
            async (library) => {
                base ??= recipeOnScreen(library);
                if (!base) return cannotBreed();
                return compose(library, rerollSlot(library, base, slot, newSeed()));
            },
            { onFail: 'revert' }
        );
    };

    const evolveStep = (): void => {
        if (busy || deps.isLocked?.() || deps.isHidden?.()) return;
        const open = CORE_SLOTS.filter((slot) => !locks[slot]);
        const slot = open[newSeed() % (open.length || 1)];
        if (!slot) return;
        // Nothing to breed from (a local file, an unknown preset): start from a fresh mash-up.
        const bred = shown?.recipe ?? (corpus && recipeOnScreen(corpus));
        void (bred ? reroll(slot) : mashup());
    };

    return {
        mashup,
        reroll,

        mutate(amount) {
            let base: Recipe | null = null;
            return change(
                async (library) => {
                    base ??= recipeOnScreen(library);
                    if (!base) return cannotBreed();
                    return compose(library, addMutation(base, amount, newSeed()));
                },
                { onFail: 'revert' }
            );
        },

        open(text, { check = false } = {}) {
            return change(
                async (library) => {
                    const decoded = decodeRecipe(library, text);
                    if (!decoded) {
                        status('This link does not name a mash-up this collection can make.', 'error', 6000);
                        return null;
                    }
                    if (!decoded.sameCorpus) {
                        status('The presets changed since this link was made; it may look different.', 'warn', 6000);
                    }
                    for (const slot of SLOTS) delete locks[slot];
                    Object.assign(locks, decoded.locks);
                    return compose(library, decoded.recipe);
                },
                // Like a replay link: the page was opened to show it, locked or not.
                { check, attempts: 1, onFail: 'revert', ignoreLock: true }
            );
        },

        showSaved(saved) {
            return change(
                (library) => {
                    const decoded = saved.recipe ? decodeRecipe(library, saved.recipe) : null;
                    return Promise.resolve({
                        text: saved.text,
                        name: saved.name,
                        recipe: decoded?.sameCorpus ? decoded.recipe : null,
                        seed: saved.seed,
                    });
                },
                { check: false, attempts: 1, onFail: 'revert' }
            );
        },

        undo() {
            if (deps.isLocked?.()) {
                status('Preset locked — tap lock to unlock', 'warn', 2200);
                return false;
            }
            const entry = history.pop();
            if (!entry) {
                status('Nothing to undo.', 'info', 2000);
                return false;
            }
            supersede();
            restore(entry);
            status(entry.name, 'info', 2000);
            changed();
            return true;
        },

        toggleLock(slot) {
            if (locks[slot]) delete locks[slot];
            else locks[slot] = true;
            changed();
            return !!locks[slot];
        },

        setEvolve(mode) {
            evolve = Number.isInteger(mode) && mode >= EVOLVE_SECTIONS ? mode : EVOLVE_OFF;
            bars = 0;
            changed();
        },

        onBar() {
            if (evolve <= 0) return;
            bars += 1;
            if (bars < evolve) return;
            bars = 0;
            evolveStep();
        },

        onSection() {
            if (evolve === EVOLVE_SECTIONS) evolveStep();
        },

        presetSwitched(vfsPath) {
            if (waiting?.vfsPath === vfsPath) {
                waiting.settle('shown');
                return;
            }
            const own = written.get(vfsPath);
            if (own) {
                // Restored by undo, or a candidate that arrived after its operation was dropped.
                shown = own;
                settled = own;
                deps.setGenerated?.(true);
                changed();
                return;
            }
            // Someone else's preset: the person moved on, or the engine's timer did.
            if (busy || waiting) supersede();
            shown = null;
            settled = null;
            deps.setGenerated?.(false);
            changed();
        },

        cancel() {
            if (!busy && !waiting) return;
            supersede();
            changed();
        },

        current: () => shown,

        recipeText: () => (shown?.recipe && corpus ? encodeRecipe(corpus, shown.recipe, locks) : null),

        record() {
            if (!shown) return null;
            const recipe = shown.recipe;
            return {
                id: shown.name,
                name: shown.name,
                seed: recipe?.seed ?? 0,
                donors:
                    recipe && corpus
                        ? SLOTS.flatMap((slot) => {
                              const index = recipe.donors[slot];
                              const entry = index === null ? undefined : corpus?.presets[index];
                              return entry ? [{ slot, base: entry.base, file: entry.file }] : [];
                          })
                        : [],
                recipe: recipe && corpus ? encodeRecipe(corpus, recipe, locks) : null,
                text: shown.text,
                savedAt: now(),
            };
        },

        snapshot() {
            const recipe = shown?.recipe ?? null;
            return {
                name: shown?.name ?? null,
                slots: SLOTS.map((slot) => {
                    const index = recipe?.donors[slot];
                    const entry = index === null || index === undefined ? undefined : corpus?.presets[index];
                    return {
                        slot,
                        file: entry ? fileTitle(entry.file) : null,
                        base: entry?.base ?? null,
                        locked: !!locks[slot],
                    };
                }),
                evolve,
                busy,
                canUndo: history.length > 0,
            };
        },
    };
}
