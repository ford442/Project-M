// projectm-mashup-recipe.ts
//
// What a generated preset is made of, and how one is chosen: the corpus manifest
// (html/mashup_corpus.json), a seeded pick of one donor per slot, the recipe that
// rebuilds the same preset again, and the short text of it that goes in a link.
// Pure; the files themselves are read by the caller. docs/MASHUP.md.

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
    type ConsumerSlot,
    type CoreSlot,
    type MilkParts,
    type ParsedMilk,
    type Slot,
} from './projectm-mashup.js';

export const SLOT_LABELS: Readonly<Record<Slot, string>> = Object.freeze({
    general: 'General',
    motion: 'Motion',
    waves: 'Waves and shapes',
    warp: 'Warp shader',
    comp: 'Composite shader',
    ext: 'Layers',
});

export type CorpusBase = 'custom_milk_fixed' | 'weeks_presets';
const BASES: readonly string[] = ['custom_milk_fixed', 'weeks_presets'];

/** Which parts a preset has something of its own for. */
export const HAS = Object.freeze({ motion: 1, waves: 2, warp: 4, comp: 8, ext: 16 });

/** The consuming slots, in the order of CorpusEntry.reads. */
const CONSUMERS: readonly ConsumerSlot[] = ['waves', 'warp', 'comp', 'ext'];

export interface CorpusEntry {
    /** Path under the base, such as `wof/wof_fire_wheel.milk`. */
    file: string;
    base: CorpusBase;
    /** HAS bits. */
    has: number;
    /** q1..q32 the per-frame equations set: bit N-1 is qN. */
    writes: number;
    /** q1..q32 read by each of CONSUMERS. */
    reads: number[];
    /** HAS bits of parts the engine rejects: never taken. */
    bad?: number;
}

export interface Corpus {
    /** Changes when a preset is added, removed or edited: a recipe then gives another picture. */
    version: string;
    presets: CorpusEntry[];
}

function qMask(names: Iterable<string>): number {
    let mask = 0;
    for (const name of names) {
        const match = /^q(\d+)$/.exec(name);
        if (match) mask |= 1 << (Number(match[1]) - 1);
    }
    return mask >>> 0;
}

/**
 * A preset's line in the corpus manifest, or null for one that cannot be a
 * donor: it needs a depth map or a live texture that mash-ups do not set up.
 */
export function describeDonor(preset: ParsedMilk): Pick<CorpusEntry, 'has' | 'writes' | 'reads'> | null {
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

/** The manifest, checked: anything that is not a plain preset path under a known base is left out. */
export function parseCorpus(json: unknown): Corpus {
    const data = json as { version?: unknown; presets?: unknown } | null;
    if (typeof data?.version !== 'string' || !Array.isArray(data.presets)) {
        throw new Error('not a mash-up corpus manifest');
    }
    const presets = (data.presets as Partial<CorpusEntry>[]).filter(
        (entry): entry is CorpusEntry =>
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

/** How a preset is named in a link: stays the same when other presets are added. */
export function donorId(entry: Pick<CorpusEntry, 'base' | 'file'>): string {
    return hashText(`${entry.base}/${entry.file}`).toString(36);
}

// ---------------------------------------------------------------- recipes

export interface Mutation {
    amount: number;
    seed: number;
}

export interface Recipe {
    seed: number;
    /** Index into Corpus.presets for each slot; null for `ext` is "no layers". */
    donors: Record<CoreSlot, number> & { ext: number | null };
    mutations: Mutation[];
}

export type Locks = Partial<Record<Slot, boolean>>;

/** How often a slot comes from a preset that has something of its own for it. */
const OWN_PART_CHANCE: Readonly<Record<CoreSlot, number>> = {
    general: 1,
    motion: 0.9,
    waves: 0.85,
    warp: 0.85,
    comp: 0.9,
};
/** How often a mash-up gets particles, meshes or a raymarch pass. */
const LAYER_CHANCE = 0.2;
/** Candidates looked at, to find one whose shader and waves get the q values they read. */
const CANDIDATES = 4;
/** Mutations a recipe keeps; the oldest go first. */
export const MAX_MUTATIONS = 24;

function bitCount(value: number): number {
    let n = 0;
    for (let rest = value >>> 0; rest; rest &= rest - 1) n += 1;
    return n;
}

function at<T>(list: readonly T[], random: () => number): T {
    const item = list[Math.floor(random() * list.length)];
    if (item === undefined) throw new Error('the mash-up corpus is empty');
    return item;
}

function chooseDonor(corpus: Corpus, slot: CoreSlot, random: () => number, motion: number, not?: number): number {
    const all = corpus.presets
        .map((_, i) => i)
        .filter((i) => i !== not && (slot === 'general' || ((corpus.presets[i]?.bad ?? 0) & HAS[slot]) === 0));
    // A collection with nothing else to offer keeps what it has.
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

function chooseLayers(corpus: Corpus, random: () => number, chance: number, not: number | null): number | null {
    const own = corpus.presets
        .map((entry, i) => ((entry.has & HAS.ext & ~(entry.bad ?? 0)) !== 0 && i !== not ? i : -1))
        .filter((i) => i >= 0);
    return own.length && random() < chance ? at(own, random) : null;
}

const slotRandom = (seed: number, slot: Slot): (() => number) => createRandom(hashText(`${seed}:${slot}`));

/**
 * A new recipe: a donor per slot, chosen by `seed`, except that locked slots
 * keep the previous recipe's.
 */
export function rollRecipe(
    corpus: Corpus,
    seed: number,
    { previous, locks = {} }: { previous?: Recipe | null; locks?: Locks } = {}
): Recipe {
    const kept = <S extends Slot>(slot: S): Recipe['donors'][S] | undefined =>
        locks[slot] && previous ? previous.donors[slot] : undefined;
    const motion = kept('motion') ?? chooseDonor(corpus, 'motion', slotRandom(seed, 'motion'), 0);
    const other = (slot: CoreSlot): number => kept(slot) ?? chooseDonor(corpus, slot, slotRandom(seed, slot), motion);
    const layers = kept('ext');
    return {
        seed: seed >>> 0,
        donors: {
            general: other('general'),
            motion,
            waves: other('waves'),
            warp: other('warp'),
            comp: other('comp'),
            ext: layers !== undefined ? layers : chooseLayers(corpus, slotRandom(seed, 'ext'), LAYER_CHANCE, null),
        },
        mutations: [],
    };
}

/** The same recipe with another donor in one slot. */
export function rerollSlot(corpus: Corpus, recipe: Recipe, slot: Slot, seed: number): Recipe {
    const random = slotRandom(seed, slot);
    const donors = { ...recipe.donors };
    if (slot === 'ext') {
        // From no layers to some; from some to others, or back to none.
        donors.ext = chooseLayers(corpus, random, donors.ext === null ? 1 : 0.66, donors.ext);
    } else {
        donors[slot] = chooseDonor(corpus, slot, random, donors.motion, donors[slot]);
    }
    return { seed: recipe.seed, donors, mutations: recipe.mutations };
}

export function addMutation(recipe: Recipe, amount: number, seed: number): Recipe {
    const mutations = [...recipe.mutations, { amount, seed: seed >>> 0 }].slice(-MAX_MUTATIONS);
    return { ...recipe, mutations };
}

/** The corpus indices a recipe needs, each once. */
export function recipeDonors(recipe: Recipe): number[] {
    return [...new Set(SLOTS.map((slot) => recipe.donors[slot]).filter((i): i is number => i !== null))];
}

/** A short, stable name: two equal recipes get the same one. */
export function recipeName(corpus: Corpus, recipe: Recipe): string {
    return `mash-up ${hashText(encodeRecipe(corpus, recipe)).toString(16).padStart(8, '0')}`;
}

/** The preset a recipe describes. `donors` holds the parsed file of every index in recipeDonors(). */
export function composeRecipe(corpus: Corpus, recipe: Recipe, donors: ReadonlyMap<number, ParsedMilk>): string {
    const donor = (index: number): ParsedMilk => {
        const preset = donors.get(index);
        if (!preset) throw new Error(`donor ${corpus.presets[index]?.file ?? index} was not loaded`);
        return preset;
    };
    const parts: MilkParts = {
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
            const entry = index === null ? undefined : corpus.presets[index];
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

// ---------------------------------------------------------------- links

const LINK_FORMAT = '1';

/** `1.<corpus>.<seed>.<general>.<motion>.<waves>.<warp>.<comp>.<ext>.<locks>[.<amount%>-<seed>]*` */
export function encodeRecipe(corpus: Corpus, recipe: Recipe, locks: Locks = {}): string {
    const id = (index: number | null): string => {
        const entry = index === null ? undefined : corpus.presets[index];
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

export interface DecodedRecipe {
    recipe: Recipe;
    locks: Locks;
    /** False: the presets changed since the link was made, and it may look different. */
    sameCorpus: boolean;
}

/** @returns null for a text that is not a recipe, or names a preset the corpus no longer has. */
export function decodeRecipe(corpus: Corpus, text: string): DecodedRecipe | null {
    if (text.length > 1024) return null;
    const [format, version, seed, ...rest] = text.split('.');
    const ids = rest.slice(0, SLOTS.length);
    const locked = rest[SLOTS.length];
    const mutations = rest.slice(SLOTS.length + 1);
    if (format !== LINK_FORMAT || !version || ids.length !== SLOTS.length || locked === undefined) return null;
    if (mutations.length > MAX_MUTATIONS) return null;
    const number = (value: string | undefined): number | null => {
        if (value === undefined || !/^[0-9a-z]{1,7}$/.test(value)) return null;
        const n = parseInt(value, 36);
        return n <= 0xffffffff ? n : null;
    };

    const byId = new Map(corpus.presets.map((entry, i) => [donorId(entry), i]));
    const donors: Partial<Record<Slot, number | null>> = {};
    for (const [i, slot] of SLOTS.entries()) {
        const id = ids[i] ?? '';
        const index = slot === 'ext' && id === '' ? null : byId.get(id);
        if (index === undefined) return null;
        donors[slot] = index;
    }
    const parsedSeed = number(seed);
    const lockMask = number(locked);
    const parsedMutations: Mutation[] = [];
    for (const mutation of mutations) {
        const [amount, mutationSeed] = mutation.split('-');
        const value = number(mutationSeed);
        if (!amount || !/^\d{1,3}$/.test(amount) || Number(amount) > 100 || value === null) return null;
        parsedMutations.push({ amount: Number(amount) / 100, seed: value });
    }
    if (parsedSeed === null || lockMask === null) return null;
    const locks: Locks = {};
    for (const [bit, slot] of SLOTS.entries()) {
        if (lockMask & (1 << bit)) locks[slot] = true;
    }
    return {
        recipe: { seed: parsedSeed, donors: donors as Recipe['donors'], mutations: parsedMutations },
        locks,
        sameCorpus: version === corpus.version,
    };
}

export { CORE_SLOTS, SLOTS };
export type { CoreSlot, Slot };
