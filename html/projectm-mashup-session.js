// GENERATED from projectm-mashup-session.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { CORE_SLOTS, MAX_MILK_BYTES, bytesToText, parseMilk, textToBytes } from './projectm-mashup.js';
import { isFading, judgeFrames, shrinkFrame } from './projectm-mashup-judge.js';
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
} from './projectm-mashup-recipe.js';
import { defaultBasesForBase } from './projectm-preset-sources.js';
import { createLogger } from './projectm-log.js';
const logger = createLogger('mashup');
export const MAX_ATTEMPTS = 5;
export const SWITCH_TIMEOUT_MS = 1e4;
export const SETTLE_MS = 500;
export const SAMPLE_COUNT = 7;
export const SAMPLE_GAP_MS = 160;
export const MAX_FADE_SAMPLES = 32;
export const HISTORY_LIMIT = 20;
const CAPTURE_TIMEOUT_MS = 2e3;
const VFS_SLOTS = 16;
export const EVOLVE_OFF = 0;
export const EVOLVE_SECTIONS = -1;
export function createDonorLoader({ fetchImpl = (url) => fetch(url), bases = defaultBasesForBase } = {}) {
    const cache = /* @__PURE__ */ new Map();
    async function load(entry) {
        const path = entry.file.split('/').map(encodeURIComponent).join('/');
        let failure = new Error(`no place to fetch ${entry.file} from`);
        for (const base of bases(entry.base)) {
            const url = `${base}${base.endsWith('/') ? '' : '/'}${path}`;
            try {
                const response = await fetchImpl(url);
                if (!response.ok) throw new Error(`HTTP ${response.status}: ${url}`);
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
export function createCorpusLoader(url, fetchImpl = (target) => fetch(target)) {
    let loading = null;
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
export function corpusIndexOfUrl(corpus, url) {
    let path;
    try {
        path = decodeURIComponent(new URL(url, 'http://localhost/').pathname);
    } catch {
        return -1;
    }
    return corpus.presets.findIndex((entry) => {
        const folders = entry.base === 'weeks_presets' ? ['weeks_presets'] : ['custom_milk_fixed', 'custom_milk'];
        return folders.some((folder) => path.endsWith(`/${folder}/${entry.file}`));
    });
}
function wholeRecipe(corpus, index, seed) {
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
const fileTitle = (file) => (file.split('/').pop() ?? file).replace(/\.milk$/i, '');
export function createMashupSession(deps) {
    const sleep = deps.sleep ?? ((ms) => new Promise((resolve) => setTimeout(resolve, ms)));
    const newSeed = deps.newSeed ?? (() => Math.floor(Math.random() * 2 ** 32) >>> 0);
    const now = deps.now ?? (() => Date.now());
    const status = deps.status ?? (() => {});
    let generation = 0;
    let busy = false;
    let loads = 0;
    let shown = null;
    let settled = null;
    let corpus = null;
    const history = [];
    const locks = {};
    let evolve = EVOLVE_OFF;
    let bars = 0;
    const written = /* @__PURE__ */ new Map();
    let waiting = null;
    const changed = () => deps.onChange?.();
    const supersede = () => {
        generation += 1;
        waiting?.settle('superseded');
        busy = false;
        return generation;
    };
    const loadCorpus = async () => {
        corpus = await deps.loadCorpus();
        return corpus;
    };
    const screen = () => {
        if (shown) return shown;
        const scene = deps.getScene?.();
        if (!scene) return null;
        const name = scene.name ?? fileTitle(scene.vfsPath);
        return { kind: 'preset', vfsPath: scene.vfsPath, name, url: scene.url };
    };
    const remember = (entry) => {
        if (!entry) return;
        history.push(entry);
        if (history.length > HISTORY_LIMIT) history.shift();
    };
    const transport = () => {
        const running = deps.getTransport();
        if (!running) throw new Error('The visualizer is still starting.');
        return running;
    };
    const prefix = deps.vfsPrefix ?? '/presets/mashup_';
    const nextPath = () => `${prefix}${loads++ % VFS_SLOTS}.milk`;
    const load = (candidate, vfsPath = nextPath()) => {
        const preset = {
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
    const awaitSwitch = (vfsPath) =>
        new Promise((resolve) => {
            let done = false;
            const settle = (result) => {
                if (done) return;
                done = true;
                waiting = null;
                resolve(result);
            };
            waiting = { vfsPath, settle };
            void sleep(SWITCH_TIMEOUT_MS).then(() => settle('timeout'));
        });
    async function present(candidate, check, mine) {
        const running = transport();
        const errors = [];
        const unsubscribe = running.onEngineError?.((message) => errors.push(message));
        try {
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
            const frames = [];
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
    const compose = async (library, recipe) => {
        const donors = /* @__PURE__ */ new Map();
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
    const restore = (entry) => {
        settled = entry;
        if (entry.kind === 'mashup') {
            shown = load({ text: entry.text, name: entry.name, recipe: entry.recipe, seed: entry.recipe?.seed ?? 0 });
        } else {
            shown = null;
            deps.setGenerated?.(false);
            transport().callVoid('loadPresetFileHard', entry.vfsPath);
        }
    };
    async function change(
        next,
        { check = true, attempts = MAX_ATTEMPTS, onFail = 'fallback', ignoreLock = false } = {}
    ) {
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
                let candidate;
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
                status('No attempt passed the check; kept what was playing.', 'warn', 4e3);
            } else {
                deps.fallback?.();
                status('No mash-up passed the check; showing a normal preset.', 'warn', 4e3);
            }
            return 'rejected';
        } catch (error) {
            if (mine !== generation) return 'superseded';
            logger.warn('mash-up failed:', error);
            status('The mash-up could not be made.', 'error', 4e3);
            return 'rejected';
        } finally {
            if (mine === generation) busy = false;
            changed();
        }
    }
    const recipeOnScreen = (library) => {
        const visible = screen();
        if (!visible) return null;
        if (visible.kind === 'mashup') return visible.recipe;
        const index = visible.url ? corpusIndexOfUrl(library, visible.url) : -1;
        return index < 0 ? null : wholeRecipe(library, index, newSeed());
    };
    const cannotBreed = () => {
        status('This preset is not in the collection. Make a mash-up first.', 'warn', 4e3);
        return null;
    };
    const mashup = (seed) => {
        let previous;
        return change(async (library, attempt) => {
            if (previous === void 0) previous = recipeOnScreen(library);
            const rolled = rollRecipe(library, attempt === 0 && seed !== void 0 ? seed : newSeed(), {
                previous,
                locks,
            });
            return compose(library, rolled);
        });
    };
    const reroll = (slot) => {
        let base = null;
        return change(
            async (library) => {
                base ?? (base = recipeOnScreen(library));
                if (!base) return cannotBreed();
                return compose(library, rerollSlot(library, base, slot, newSeed()));
            },
            { onFail: 'revert' }
        );
    };
    const evolveStep = () => {
        if (busy || deps.isLocked?.() || deps.isHidden?.()) return;
        const open = CORE_SLOTS.filter((slot2) => !locks[slot2]);
        const slot = open[newSeed() % (open.length || 1)];
        if (!slot) return;
        const bred = shown?.recipe ?? (corpus && recipeOnScreen(corpus));
        void (bred ? reroll(slot) : mashup());
    };
    return {
        mashup,
        reroll,
        mutate(amount) {
            let base = null;
            return change(
                async (library) => {
                    base ?? (base = recipeOnScreen(library));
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
                        status('This link does not name a mash-up this collection can make.', 'error', 6e3);
                        return null;
                    }
                    if (!decoded.sameCorpus) {
                        status('The presets changed since this link was made; it may look different.', 'warn', 6e3);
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
                status('Nothing to undo.', 'info', 2e3);
                return false;
            }
            supersede();
            restore(entry);
            status(entry.name, 'info', 2e3);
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
                shown = own;
                settled = own;
                deps.setGenerated?.(true);
                changed();
                return;
            }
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
                              const entry = index === null ? void 0 : corpus?.presets[index];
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
                    const entry = index === null || index === void 0 ? void 0 : corpus?.presets[index];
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
