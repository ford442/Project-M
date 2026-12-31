// GENERATED from projectm-mashup-recipe.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import {
    CORE_SLOTS,
    SLOTS,
    composeMilk,
    createRandom,
    hashText,
    motionWrites,
    mutateMilk,
    parseMilk,
    samePresetParts,
    slotUsage,
} from './projectm-mashup.js';
export const SLOT_LABELS = Object.freeze({
    general: 'General',
    motion: 'Motion',
    waves: 'Waves and shapes',
    warp: 'Warp shader',
    comp: 'Composite shader',
    ext: 'Layers',
});
const BASES = ['custom_milk_fixed', 'weeks_presets'];
export const HAS = Object.freeze({ motion: 1, waves: 2, warp: 4, comp: 8, ext: 16 });
const CONSUMERS = ['waves', 'warp', 'comp', 'ext'];
function qMask(names) {
    let mask = 0;
    for (const name of names) {
        const match = /^q(\d+)$/.exec(name);
        if (match) mask |= 1 << (Number(match[1]) - 1);
    }
    return mask >>> 0;
}
export function describeDonor(preset) {
    if (preset.experimental !== null) return null;
    let has = 0;
    if (preset.perFrame.length || preset.perPixel.length) has |= HAS.motion;
    const enabled = [...preset.waveValues].some(([key, value]) => key.endsWith('_enabled') && parseInt(value, 10) > 0);
    if (enabled) has |= HAS.waves;
    if (preset.warp.version > 0 && preset.warp.code.length) has |= HAS.warp;
    if (preset.comp.version > 0 && preset.comp.code.length) has |= HAS.comp;
    if ([...(preset.ext?.keys() ?? [])].some((key) => /^(?:particles|mesh|raymarch)_/.test(key))) has |= HAS.ext;
    return {
        has,
        writes: qMask(motionWrites(preset)),
        reads: CONSUMERS.map((slot) => qMask(slotUsage(preset, slot).refs)),
    };
}
export function parseCorpus(json) {
    const data = json;
    if (typeof data?.version !== 'string' || !Array.isArray(data.presets)) {
        throw new Error('not a mash-up corpus manifest');
    }
    const presets = data.presets.filter(
        (entry) =>
            typeof entry?.file === 'string' &&
            /^(?:[^/\\]+\/)*[^/\\]+\.milk$/i.test(entry.file) &&
            !entry.file.split('/').includes('..') &&
            BASES.includes(entry.base ?? '') &&
            typeof entry.has === 'number' &&
            typeof entry.writes === 'number' &&
            Array.isArray(entry.reads)
    );
    if (presets.length === 0) throw new Error('the mash-up corpus is empty');
    return { version: data.version, presets };
}
export function donorId(entry) {
    return hashText(`${entry.base}/${entry.file}`).toString(36);
}
const OWN_PART_CHANCE = {
    general: 1,
    motion: 0.9,
    waves: 0.85,
    warp: 0.85,
    comp: 0.9,
};
const LAYER_CHANCE = 0.2;
const CANDIDATES = 4;
export const MAX_MUTATIONS = 24;
function bitCount(value) {
    let n = 0;
    for (let rest = value >>> 0; rest; rest &= rest - 1) n += 1;
    return n;
}
function at(list, random) {
    const item = list[Math.floor(random() * list.length)];
    if (item === void 0) throw new Error('the mash-up corpus is empty');
    return item;
}
function chooseDonor(corpus, slot, random, motion, not) {
    const all = corpus.presets
        .map((_, i) => i)
        .filter((i) => i !== not && (slot === 'general' || ((corpus.presets[i]?.bad ?? 0) & HAS[slot]) === 0));
    if (all.length === 0) return not ?? 0;
    if (slot === 'general') return at(all, random);
    const own = all.filter((i) => ((corpus.presets[i]?.has ?? 0) & HAS[slot]) !== 0);
    const pool = own.length && random() < OWN_PART_CHANCE[slot] ? own : all;
    if (slot === 'motion') return at(pool, random);
    const written = corpus.presets[motion]?.writes ?? 0;
    let best = at(pool, random);
    let fewest = Infinity;
    for (let n = 0; n < CANDIDATES; n += 1) {
        const candidate = n === 0 ? best : at(pool, random);
        const entry = corpus.presets[candidate];
        const reads = entry?.reads[CONSUMERS.indexOf(slot)] ?? 0;
        const missing = bitCount(reads & ~(written | (entry?.writes ?? 0)));
        if (missing < fewest) {
            best = candidate;
            fewest = missing;
        }
    }
    return best;
}
function chooseLayers(corpus, random, chance, not) {
    const own = corpus.presets
        .map((entry, i) => ((entry.has & HAS.ext & ~(entry.bad ?? 0)) !== 0 && i !== not ? i : -1))
        .filter((i) => i >= 0);
    return own.length && random() < chance ? at(own, random) : null;
}
const slotRandom = (seed, slot) => createRandom(hashText(`${seed}:${slot}`));
export function rollRecipe(corpus, seed, { previous, locks = {} } = {}) {
    const kept = (slot) => (locks[slot] && previous ? previous.donors[slot] : void 0);
    const motion = kept('motion') ?? chooseDonor(corpus, 'motion', slotRandom(seed, 'motion'), 0);
    const other = (slot) => kept(slot) ?? chooseDonor(corpus, slot, slotRandom(seed, slot), motion);
    const layers = kept('ext');
    return {
        seed: seed >>> 0,
        donors: {
            general: other('general'),
            motion,
            waves: other('waves'),
            warp: other('warp'),
            comp: other('comp'),
            ext: layers !== void 0 ? layers : chooseLayers(corpus, slotRandom(seed, 'ext'), LAYER_CHANCE, null),
        },
        mutations: [],
    };
}
export function rerollSlot(corpus, recipe, slot, seed) {
    const random = slotRandom(seed, slot);
    const donors = { ...recipe.donors };
    if (slot === 'ext') {
        donors.ext = chooseLayers(corpus, random, donors.ext === null ? 1 : 0.66, donors.ext);
    } else {
        donors[slot] = chooseDonor(corpus, slot, random, donors.motion, donors[slot]);
    }
    return { seed: recipe.seed, donors, mutations: recipe.mutations };
}
export function addMutation(recipe, amount, seed) {
    const mutations = [...recipe.mutations, { amount, seed: seed >>> 0 }].slice(-MAX_MUTATIONS);
    return { ...recipe, mutations };
}
export function recipeDonors(recipe) {
    return [...new Set(SLOTS.map((slot) => recipe.donors[slot]).filter((i) => i !== null))];
}
export function recipeName(corpus, recipe) {
    return `mash-up ${hashText(encodeRecipe(corpus, recipe)).toString(16).padStart(8, '0')}`;
}
export function composeRecipe(corpus, recipe, donors) {
    const donor = (index) => {
        const preset = donors.get(index);
        if (!preset) throw new Error(`donor ${corpus.presets[index]?.file ?? index} was not loaded`);
        return preset;
    };
    const parts = {
        general: donor(recipe.donors.general),
        motion: donor(recipe.donors.motion),
        waves: donor(recipe.donors.waves),
        warp: donor(recipe.donors.warp),
        comp: donor(recipe.donors.comp),
        ext: recipe.donors.ext === null ? null : donor(recipe.donors.ext),
    };
    const comments = [
        `${recipeName(corpus, recipe)}, made by projectM from parts of these presets:`,
        ...SLOTS.flatMap((slot) => {
            const index = recipe.donors[slot];
            const entry = index === null ? void 0 : corpus.presets[index];
            return entry ? [`  ${slot}: ${entry.base}/${entry.file}`] : [];
        }),
        `seed ${recipe.seed}, mutations ${recipe.mutations.length}, preset collection ${corpus.version}`,
    ];
    let text = composeMilk(parts, { comments });
    if (recipe.mutations.length) {
        let preset = parseMilk(text);
        for (const { amount, seed } of recipe.mutations) preset = mutateMilk(preset, amount, seed);
        text = composeMilk(samePresetParts(preset), { comments });
    }
    return text;
}
const LINK_FORMAT = '1';
export function encodeRecipe(corpus, recipe, locks = {}) {
    const id = (index) => {
        const entry = index === null ? void 0 : corpus.presets[index];
        return entry ? donorId(entry) : '';
    };
    const locked = SLOTS.reduce((mask, slot, bit) => (locks[slot] ? mask | (1 << bit) : mask), 0);
    return [
        LINK_FORMAT,
        corpus.version,
        recipe.seed.toString(36),
        ...SLOTS.map((slot) => id(recipe.donors[slot])),
        locked.toString(36),
        ...recipe.mutations.map((m) => `${Math.round(m.amount * 100)}-${m.seed.toString(36)}`),
    ].join('.');
}
export function decodeRecipe(corpus, text) {
    if (text.length > 1024) return null;
    const [format, version, seed, ...rest] = text.split('.');
    const ids = rest.slice(0, SLOTS.length);
    const locked = rest[SLOTS.length];
    const mutations = rest.slice(SLOTS.length + 1);
    if (format !== LINK_FORMAT || !version || ids.length !== SLOTS.length || locked === void 0) return null;
    if (mutations.length > MAX_MUTATIONS) return null;
    const number = (value) => {
        if (value === void 0 || !/^[0-9a-z]{1,7}$/.test(value)) return null;
        const n = parseInt(value, 36);
        return n <= 4294967295 ? n : null;
    };
    const byId = new Map(corpus.presets.map((entry, i) => [donorId(entry), i]));
    const donors = {};
    for (const [i, slot] of SLOTS.entries()) {
        const id = ids[i] ?? '';
        const index = slot === 'ext' && id === '' ? null : byId.get(id);
        if (index === void 0) return null;
        donors[slot] = index;
    }
    const parsedSeed = number(seed);
    const lockMask = number(locked);
    const parsedMutations = [];
    for (const mutation of mutations) {
        const [amount, mutationSeed] = mutation.split('-');
        const value = number(mutationSeed);
        if (!amount || !/^\d{1,3}$/.test(amount) || Number(amount) > 100 || value === null) return null;
        parsedMutations.push({ amount: Number(amount) / 100, seed: value });
    }
    if (parsedSeed === null || lockMask === null) return null;
    const locks = {};
    for (const [bit, slot] of SLOTS.entries()) {
        if (lockMask & (1 << bit)) locks[slot] = true;
    }
    return {
        recipe: { seed: parsedSeed, donors, mutations: parsedMutations },
        locks,
        sameCorpus: version === corpus.version,
    };
}
export { CORE_SLOTS, SLOTS };
