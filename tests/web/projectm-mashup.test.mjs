// The mash-up engine: parsing untrusted preset text, taking presets apart and
// putting parts of them together (projectm-mashup.js), choosing donors and
// writing links (projectm-mashup-recipe.js), and judging frames
// (projectm-mashup-judge.js). That every preset in the collection renders the
// same after split and compose is scripts/check_mashup_roundtrip.mjs's job (it
// needs projectm-render); here the parsed parts are compared.

import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import {
    MAX_MILK_BYTES,
    MilkError,
    bytesToText,
    composeMilk,
    createRandom,
    engineFloat,
    engineInt,
    equationStatements,
    motionWrites,
    mutateMilk,
    parseMilk,
    samePresetParts,
    slotUsage,
    textToBytes,
} from '../../html/projectm-mashup.js';
import {
    HAS,
    MAX_MUTATIONS,
    addMutation,
    composeRecipe,
    decodeRecipe,
    describeDonor,
    donorId,
    encodeRecipe,
    parseCorpus,
    recipeDonors,
    recipeName,
    rerollSlot,
    rollRecipe,
} from '../../html/projectm-mashup-recipe.js';
import { LIMITS, isFading, judgeFrames, shrinkFrame } from '../../html/projectm-mashup-judge.js';

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..', '..');

/** A preset with a part of its own in every slot; `n` tells two apart. */
const preset = (n, extra = []) =>
    [
        'MILKDROP_PRESET_VERSION=201',
        'PSVERSION_WARP=2',
        'PSVERSION_COMP=2',
        '[preset00]',
        `fDecay=0.9${n}`,
        `zoom=1.0${n}`,
        `wavecode_0_enabled=1`,
        `wavecode_0_r=0.${n}`,
        `per_frame_1=q1 = ${n};`,
        `per_frame_2=zoom = zoom + 0.0${n};`,
        `wave_0_per_point1=x = sample * q1;`,
        `warp_1=\`shader_body`,
        `warp_2=\`{ ret = tex2D(sampler_main, uv).xyz * ${n}; }`,
        `comp_1=\`shader_body`,
        `comp_2=\`{ ret = GetPixel(uv) * q1; }`,
        ...extra,
    ].join('\r\n');

const parts = (preset) => {
    const { general, motion, perFrameInit, perFrame, perPixel, waveValues, waveCode, warp, comp, ext } = preset;
    return { general, motion, perFrameInit, perFrame, perPixel, waveValues, waveCode, warp, comp, ext };
};

// ---- numbers and bytes --------------------------------------------------------------

test('values are read as the engine reads them', () => {
    assert.equal(engineInt('3abc', 0), 3);
    assert.equal(engineInt('abc', 7), 7);
    assert.equal(engineInt(undefined, 7), 7);
    assert.equal(engineFloat('1.5e2xyz', 0), 150);
    assert.equal(engineFloat('.5', 0), 0.5);
    assert.equal(engineFloat('', 2), 2);
    assert.equal(bytesToText(textToBytes('a=ÿé')), 'a=ÿé');
});

test('the seeded random stream repeats', () => {
    const a = createRandom(5);
    const b = createRandom(5);
    const c = createRandom(6);
    const first = [a(), a(), a()];
    assert.deepEqual(first, [b(), b(), b()]);
    assert.notDeepEqual(first, [c(), c(), c()]);
    assert.ok(first.every((value) => value >= 0 && value < 1));
});

// ---- untrusted text -----------------------------------------------------------------

test('text that is not a preset is refused', () => {
    assert.throws(() => parseMilk(''), MilkError);
    assert.throws(() => parseMilk('\r\n\r\n'), MilkError);
    assert.throws(() => parseMilk('zoom=1\0'), /NUL/);
    assert.throws(() => parseMilk(`zoom=1\n${'x'.repeat(MAX_MILK_BYTES)}`), /1 MiB/);
});

test('malformed lines do not break the parser or the composer', () => {
    const odd = [
        '=nothing',
        '====',
        ' leading=space',
        'novalue',
        'zoom',
        'zoom=abc',
        'ZOOM=2',
        'per_frame_1=/* never closed',
        'per_frame_2=q1 = 1',
        'per_frame_9=after a gap',
        'per_pixel_1=((((((((',
        'warp_1=`',
        'warp_nPasses=-5',
        'comp_nPasses=1e9',
        'wavecode_99_enabled=1',
        'shapecode_x=1',
        'MILKDROP_PRESET_VERSION=999999999999999999',
        'PSVERSION_WARP=nan',
        '[pm_ext',
        '[pm_ext]',
        'pm_ext_version=-1',
        'particles_count=1e30',
        '\u00ff\u00fe=\u00fd',
    ].join('\n');
    const parsed = parseMilk(odd);
    const composed = composeMilk(samePresetParts(parsed));
    // Composing is stable: what it writes parses to what it wrote from.
    assert.deepEqual(parts(parseMilk(composed)), parts(parseMilk(composeMilk(samePresetParts(parseMilk(composed))))));
    assert.doesNotThrow(() => mutateMilk(parsed, 1, 3));
    assert.doesNotThrow(() => slotUsage(parsed, 'waves'));
});

test('random bytes parse or are refused, never anything else', () => {
    const random = createRandom(11);
    const alphabet = ['=', '\n', '[', ']', 'q', '1', '_', ' ', '/', '*', '\\', '`', 'per_frame', 'warp', ';', '(', 'z'];
    for (let round = 0; round < 300; round += 1) {
        let text = '';
        const length = Math.floor(random() * 200);
        for (let i = 0; i < length; i += 1) text += alphabet[Math.floor(random() * alphabet.length)];
        let parsed;
        try {
            parsed = parseMilk(text);
        } catch (error) {
            assert.ok(error instanceof MilkError, `${JSON.stringify(text)}: ${error}`);
            continue;
        }
        const composed = composeMilk(samePresetParts(parsed));
        assert.doesNotThrow(() => parseMilk(composed), JSON.stringify(text));
    }
});

test('a comment from a donor cannot become a directive', () => {
    const text = composeMilk(samePresetParts(parseMilk(preset(1))), {
        comments: ['pm:experimental depth', 'feedback: 16bit', 'two\nlines=1'],
    });
    const parsed = parseMilk(text);
    assert.equal(parsed.experimental, null);
    assert.equal(parsed.feedback, null);
    assert.equal(parsed.general.has('lines'), false);
});

// ---- the collection -----------------------------------------------------------------

test('every preset in the collection splits and composes back to the same parts', () => {
    let count = 0;
    for (const folder of ['presets/custom', 'presets/weeks', 'presets/weeks/wof']) {
        for (const name of readdirSync(join(ROOT, folder))) {
            if (!name.endsWith('.milk')) continue;
            count += 1;
            const original = parseMilk(bytesToText(readFileSync(join(ROOT, folder, name))));
            const composed = parseMilk(composeMilk(samePresetParts(original)));
            assert.deepEqual(parts(composed), parts(original), `${folder}/${name}`);
        }
    }
    assert.ok(count >= 470, `${count} presets`);
});

// ---- mixing -------------------------------------------------------------------------

test('each slot of a mash-up comes from its donor', () => {
    const [a, b, c] = [1, 2, 3].map((n) => parseMilk(preset(n)));
    const mixed = parseMilk(composeMilk({ general: a, motion: b, waves: c, warp: a, comp: b, ext: null }));
    assert.equal(mixed.general.get('fdecay'), '0.91');
    assert.equal(mixed.motion.get('zoom'), '1.02');
    assert.equal(mixed.waveValues.get('wavecode_0_r'), '0.3');
    assert.match(mixed.warp.code.join('\n'), /\* 1;/);
    assert.match(mixed.comp.code.join('\n'), /\* q1;/);
});

test('a variable a donor shader reads keeps the value its own motion code gave it', () => {
    const motion = parseMilk(['zoom=1', 'per_frame_1=q1 = 5;', 'per_frame_2=zoom = 1 + q1 * 0.001;'].join('\n'));
    const waves = parseMilk(
        [
            'wavecode_0_enabled=1',
            'per_frame_1=t = t + 0.1;',
            'per_frame_2=q1 = sin(t);',
            'wave_0_per_point1=y = q1;',
        ].join('\n')
    );
    const mixed = parseMilk(composeMilk({ general: motion, motion, waves, warp: motion, comp: motion, ext: null }));
    const perFrame = equationStatements(mixed.perFrame).join('\n');
    const point = mixed.waveCode.get('wave_0_per_point').join('\n');
    // Both q1s cannot be q1: the waves' one is renamed, and its equations come along.
    assert.match(perFrame, /q1 = 5/);
    assert.doesNotMatch(point, /\bq1\b/);
    const carried = /y = (q\d+|reg\d+)/.exec(point)?.[1];
    assert.ok(carried, point);
    assert.match(perFrame, new RegExp(`\\b${carried} = sin\\(`));
    assert.ok(motionWrites(mixed).has(carried));
});

// ---- mutation -----------------------------------------------------------------------

test('mutating is seeded, scaled by the amount and stays in range', () => {
    const original = parseMilk(preset(3, ['wave_r=1', 'wave_g=0', 'wave_b=0', 'fVideoEchoAlpha=0.5']));
    assert.deepEqual(parts(mutateMilk(original, 0, 1)), parts(original));
    const once = mutateMilk(original, 1, 7);
    assert.deepEqual(parts(mutateMilk(original, 1, 7)), parts(once));
    assert.notDeepEqual(parts(mutateMilk(original, 1, 8)), parts(once));
    assert.deepEqual(parts(mutateMilk(original, Number.NaN, 7)), parts(original));
    for (let seed = 0; seed < 100; seed += 1) {
        const mutated = mutateMilk(original, 1, seed);
        const decay = engineFloat(mutated.general.get('fdecay'), -1);
        assert.ok(decay >= 0.85 && decay <= 1, `fdecay ${decay}`);
        for (const key of ['wave_r', 'wave_g', 'wave_b']) {
            const value = engineFloat(mutated.general.get(key), -1);
            assert.ok(value >= 0 && value <= 1, `${key} ${value}`);
        }
    }
});

// ---- corpus, recipes and links -------------------------------------------------------

/** A corpus of four presets and their parsed files. */
function library() {
    const files = [1, 2, 3, 4].map((n) => parseMilk(preset(n)));
    const corpus = parseCorpus({
        version: 'abc123',
        presets: files.map((file, i) => ({ file: `p${i}.milk`, base: 'custom_milk_fixed', ...describeDonor(file) })),
    });
    return { corpus, files };
}

const donorsFor = (recipe, files) => new Map(recipeDonors(recipe).map((i) => [i, files[i]]));

test('a donor is described by what it has and what it shares', () => {
    const described = describeDonor(parseMilk(preset(1)));
    assert.equal(described.has, HAS.motion | HAS.waves | HAS.warp | HAS.comp);
    assert.equal(described.writes, 1);
    assert.deepEqual(described.reads, [1, 0, 1, 0]);
    assert.equal(describeDonor(parseMilk(preset(1, ['// pm:experimental depth']))), null);
});

test('the corpus manifest is checked entry by entry', () => {
    const good = { file: 'a.milk', base: 'custom_milk_fixed', has: 0, writes: 0, reads: [0, 0, 0, 0] };
    const bad = [
        { ...good, file: '../a.milk' },
        { ...good, file: '/etc/passwd.milk' },
        { ...good, file: 'a\\b.milk' },
        { ...good, file: 'a.txt' },
        { ...good, base: 'http://elsewhere' },
        { ...good, has: '1' },
        null,
    ];
    const corpus = parseCorpus({ version: '1', presets: [good, ...bad] });
    assert.deepEqual(corpus.presets, [good]);
    assert.throws(() => parseCorpus({ version: '1', presets: bad }), /empty/);
    assert.throws(() => parseCorpus(null), /manifest/);
    assert.throws(() => parseCorpus({ presets: [good] }), /manifest/);
});

test('the shipped manifest is current and complete', () => {
    const corpus = parseCorpus(JSON.parse(readFileSync(join(ROOT, 'html', 'mashup_corpus.json'), 'utf8')));
    assert.ok(corpus.presets.length >= 470);
    assert.equal(new Set(corpus.presets.map(donorId)).size, corpus.presets.length, 'donor ids must be unique');
    for (const entry of corpus.presets) {
        const folder = entry.base === 'weeks_presets' ? 'presets/weeks' : 'presets/custom';
        assert.doesNotThrow(() => readFileSync(join(ROOT, folder, entry.file)), entry.file);
    }
});

test('the same seed and collection give the same preset; locks keep their donor', () => {
    const { corpus, files } = library();
    const recipe = rollRecipe(corpus, 99);
    assert.deepEqual(rollRecipe(corpus, 99), recipe);
    const text = composeRecipe(corpus, recipe, donorsFor(recipe, files));
    assert.equal(composeRecipe(corpus, recipe, donorsFor(recipe, files)), text);
    assert.match(text, /made by projectM from parts of these presets/);
    assert.match(text, /warp: custom_milk_fixed\/p\d\.milk/);

    const previous = { ...recipe, donors: { ...recipe.donors, warp: 2 } };
    for (let seed = 0; seed < 20; seed += 1) {
        assert.equal(rollRecipe(corpus, seed, { previous, locks: { warp: true } }).donors.warp, 2);
    }
    const rerolled = rerollSlot(corpus, recipe, 'comp', 5);
    assert.notEqual(rerolled.donors.comp, recipe.donors.comp);
    assert.deepEqual({ ...rerolled.donors, comp: 0 }, { ...recipe.donors, comp: 0 });
    assert.throws(() => composeRecipe(corpus, recipe, new Map()), /was not loaded/);
});

test('a part the engine rejects is never chosen', () => {
    const { corpus } = library();
    for (const entry of corpus.presets.slice(1)) entry.bad = HAS.warp;
    for (let seed = 0; seed < 30; seed += 1) assert.equal(rollRecipe(corpus, seed).donors.warp, 0);
});

test('a recipe survives its link, mutations and locks included', () => {
    const { corpus, files } = library();
    let recipe = rollRecipe(corpus, 0xfedcba98);
    for (let i = 0; i < MAX_MUTATIONS + 3; i += 1) recipe = addMutation(recipe, 0.4, i);
    assert.equal(recipe.mutations.length, MAX_MUTATIONS);
    const link = encodeRecipe(corpus, recipe, { motion: true, ext: true });
    const decoded = decodeRecipe(corpus, link);
    assert.deepEqual(decoded, { recipe, locks: { motion: true, ext: true }, sameCorpus: true });
    assert.equal(
        composeRecipe(corpus, decoded.recipe, donorsFor(recipe, files)),
        composeRecipe(corpus, recipe, donorsFor(recipe, files))
    );
    assert.equal(recipeName(corpus, decoded.recipe), recipeName(corpus, recipe));
    assert.equal(decodeRecipe({ ...corpus, version: 'other' }, link).sameCorpus, false);
});

test('a link that is not a recipe is refused', () => {
    const { corpus } = library();
    const link = encodeRecipe(corpus, rollRecipe(corpus, 1));
    const fields = link.split('.');
    const without = (index, value) => fields.map((field, i) => (i === index ? value : field)).join('.');
    for (const text of [
        '',
        '2.' + link.slice(2),
        without(3, 'zzzzzz'),
        without(2, '!'),
        without(2, 'zzzzzzz'),
        fields.slice(0, 6).join('.'),
        `${link}.200-1`,
        `${link}.40`,
        `${link}${'.40-1'.repeat(MAX_MUTATIONS + 1)}`,
        'x'.repeat(2000),
    ]) {
        assert.equal(decodeRecipe(corpus, text), null, text.slice(0, 80));
    }
});

// ---- the check ----------------------------------------------------------------------

/** A frame whose pixels are `colour(i)`. */
const frame = (colour, width = 8, height = 8) => {
    const data = new Uint8Array(width * height * 4);
    for (let i = 0; i < width * height; i += 1) data.set([...colour(i), 255], i * 4);
    return { width, height, data };
};
const solid = (level) => frame(() => [level, level, level]);
const stripes = (shift) => frame((i) => ((i + shift) % 2 ? [200, 40, 40] : [20, 20, 90]));

test('black, white, flat and frozen pictures fail; a moving one passes', () => {
    assert.equal(judgeFrames([solid(0), solid(0)]).fault, 'black');
    assert.equal(judgeFrames([solid(2), solid(3)]).fault, 'black');
    assert.equal(judgeFrames([solid(255), solid(250)]).fault, 'white');
    assert.equal(judgeFrames([solid(90), solid(120)]).fault, 'flat');
    assert.equal(judgeFrames([stripes(0), stripes(0)]).fault, 'frozen');
    const moving = judgeFrames([stripes(0), stripes(1)]);
    assert.equal(moving.pass, true);
    assert.ok(moving.motion > LIMITS.motion && moving.contrast > LIMITS.contrast);
    // One look cannot say whether it moves.
    assert.equal(judgeFrames([stripes(0)]).pass, true);
    assert.equal(judgeFrames([]).fault, 'black');
});

test('a frame is shrunk to a grid of its own pixels', () => {
    const big = frame((i) => [i % 256, 0, 0], 320, 240);
    const small = shrinkFrame(big);
    assert.deepEqual([small.width, small.height, small.data.length], [80, 60, 80 * 60 * 4]);
    const tiny = shrinkFrame(solid(7), 80, 60);
    assert.deepEqual([tiny.width, tiny.height, tiny.data[0], tiny.data[3]], [8, 8, 7, 255]);
    assert.equal(shrinkFrame({ width: 0, height: 0, data: new Uint8Array(0) }).data.length, 4);
});

test('a picture still going one way is fading; a flickering or steady one is not', () => {
    assert.equal(isFading([solid(200), solid(120), solid(60), solid(0)]), true);
    assert.equal(isFading([solid(0), solid(40), solid(40), solid(90)]), true);
    assert.equal(isFading([solid(0), solid(0), solid(0)]), false);
    assert.equal(isFading([solid(10), solid(200), solid(10), solid(200)]), false);
    assert.equal(isFading([solid(100), solid(101), solid(102)]), false);
    // A dim picture going out slowly: 2 levels is a quarter of it.
    assert.equal(isFading([solid(8), solid(7), solid(6)]), true);
    assert.equal(isFading([solid(9)]), false);
});
