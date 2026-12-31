#!/usr/bin/env node
// Make mash-ups in bulk with projectm-render, keep those that pass the check
// the page runs (html/projectm-mashup-judge.ts), for a person to look through
// and curate into presets/.
//
//   node scripts/mashup_batch.mjs <projectm-render> [options]
//     --count N        presets to make (default 20)
//     --seed N         the same seed gives the same presets (default 1)
//     --attempts N     tries per preset before giving up on it (default 5, as on the page)
//     --mutate A       also mutate each one by A, 0..1 (default 0)
//     --out DIR        write the passing .milk files and report.json here
//     --min-pass N     exit 1 if fewer than N of --count pass
//     --originals      judge the corpus presets themselves instead (calibration)
//     --write-faults   with --originals: record which parts of which presets the
//                      engine rejects in scripts/mashup_faulty_parts.json, which
//                      scripts/generate_mashup_corpus.mjs leaves out of mash-ups
//
// Frames are rendered at 160x120 and 30 fps to tests/tools/data/beat-10s.flac.

import { execFile } from 'node:child_process';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { availableParallelism, tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs, promisify } from 'node:util';

import { bytesToText, hashText, parseMilk, textToBytes } from '../html/projectm-mashup.js';
import { judgeFrames } from '../html/projectm-mashup-judge.js';
import { addMutation, composeRecipe, parseCorpus, recipeDonors, rollRecipe } from '../html/projectm-mashup-recipe.js';
import { MAX_ATTEMPTS } from '../html/projectm-mashup-session.js';

const run = promisify(execFile);
const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const DIRECTORY = {
    custom_milk_fixed: join(root, 'presets', 'custom'),
    weeks_presets: join(root, 'presets', 'weeks'),
};
const FAULTS_PATH = join(root, 'scripts', 'mashup_faulty_parts.json');
export const RENDER = Object.freeze({ width: 160, height: 120, fps: 30, seconds: 2 });
/** Frames judged: the preset gets a second to build up, then every fifth frame of the next. */
export const JUDGED_FRAMES = Object.freeze([30, 35, 40, 45, 50, 55, 59]);

/** Which slot a logged error or warning comes from. */
const FAULTY_PART = [
    ['warp', /\[PerPixelMesh\] Error compiling warp|warp shader/i],
    ['comp', /\[FinalComposite\]|composite shader/i],
    [
        'waves',
        /\[(?:ShapePerFrameContext|WaveformPerFrameContext|WaveformPerPointContext|CustomShape|CustomWaveform)\]|custom (?:shape|wave)/i,
    ],
    ['motion', /\[(?:PerFrameContext|PerPixelContext)\]/],
];

/** @param {string} log stderr of projectm-render --log */
export function faultyParts(log) {
    const lines = log.split('\n').filter((line) => /^projectm: \[(?:error|warn)\]/.test(line));
    return FAULTY_PART.filter(([, pattern]) =>
        lines.some((line) => pattern.test(line) && /error|could not/i.test(line))
    ).map(([slot]) => slot);
}

/**
 * Renders one preset and judges it.
 *
 * @param {string} tool projectm-render
 * @param {string} preset path of the .milk file
 * @param {string} work a scratch directory
 * @returns {Promise<{ pass: boolean, fault: string | null, brightness?: number, contrast?: number, motion?: number }>}
 */
export async function judgePreset(tool, preset, work) {
    const output = join(work, `${hashText(preset)}-${process.hrtime.bigint()}.rgba`);
    const args = [
        ['--preset', preset],
        ['--audio', join(root, 'tests', 'tools', 'data', 'beat-10s.flac')],
        ['--duration', String(RENDER.seconds)],
        ['--width', String(RENDER.width)],
        ['--height', String(RENDER.height)],
        ['--fps', String(RENDER.fps)],
        ['--seed', '7'],
        ['--texture-path', DIRECTORY.custom_milk_fixed],
        ['--output', output],
    ].flat();
    try {
        const { stderr } = await run(tool, [...args, '--log'], { timeout: 120000, maxBuffer: 1 << 24 });
        if (/^projectm: \[error\]/m.test(stderr)) return { pass: false, fault: 'error', parts: faultyParts(stderr) };
        const bytes = readFileSync(output);
        const size = RENDER.width * RENDER.height * 4;
        const frames = JUDGED_FRAMES.filter((n) => (n + 1) * size <= bytes.length).map((n) => ({
            width: RENDER.width,
            height: RENDER.height,
            data: bytes.subarray(n * size, (n + 1) * size),
        }));
        return judgeFrames(frames);
    } catch {
        return { pass: false, fault: 'error' };
    } finally {
        rmSync(output, { force: true });
    }
}

export function loadCorpus() {
    return parseCorpus(JSON.parse(readFileSync(join(root, 'html', 'mashup_corpus.json'), 'utf8')));
}

const presetPath = (entry) => join(DIRECTORY[entry.base], entry.file);

/** Runs `job` over `0..count-1`, one worker per core. */
async function parallel(count, job) {
    let next = 0;
    await Promise.all(
        Array.from({ length: availableParallelism() }, async () => {
            while (next < count) await job(next++);
        })
    );
}

async function main() {
    const { values, positionals } = parseArgs({
        allowPositionals: true,
        options: {
            count: { type: 'string', default: '20' },
            seed: { type: 'string', default: '1' },
            attempts: { type: 'string', default: String(MAX_ATTEMPTS) },
            mutate: { type: 'string', default: '0' },
            out: { type: 'string' },
            'min-pass': { type: 'string' },
            originals: { type: 'boolean', default: false },
            'write-faults': { type: 'boolean', default: false },
        },
    });
    const [tool] = positionals;
    if (!tool) {
        console.error('usage: mashup_batch.mjs <projectm-render> [--count N] [--seed N] [--out DIR] ...');
        process.exit(2);
    }
    const corpus = loadCorpus();
    const work = mkdtempSync(join(tmpdir(), 'mashup-batch-'));
    if (values.out) mkdirSync(values.out, { recursive: true });
    const report = [];

    if (values.originals) {
        await parallel(corpus.presets.length, async (i) => {
            const entry = corpus.presets[i];
            report[i] = {
                preset: `${entry.base}/${entry.file}`,
                ...(await judgePreset(tool, presetPath(entry), work)),
            };
        });
    } else {
        const parsed = new Map();
        const donor = (index) => {
            if (!parsed.has(index)) {
                parsed.set(index, parseMilk(bytesToText(readFileSync(presetPath(corpus.presets[index])))));
            }
            return parsed.get(index);
        };
        const amount = Number(values.mutate);
        await parallel(Number(values.count), async (i) => {
            const faults = [];
            for (let attempt = 0; attempt < Number(values.attempts); attempt += 1) {
                const seed = hashText(`${values.seed}:${i}:${attempt}`);
                let recipe = rollRecipe(corpus, seed);
                if (amount > 0) recipe = addMutation(recipe, amount, seed);
                const text = composeRecipe(corpus, recipe, new Map(recipeDonors(recipe).map((n) => [n, donor(n)])));
                const file = join(work, `candidate-${i}-${attempt}.milk`);
                writeFileSync(file, textToBytes(text));
                const verdict = await judgePreset(tool, file, work);
                if (verdict.pass) {
                    const name = `mashup-${values.seed}-${String(i).padStart(3, '0')}.milk`;
                    if (values.out) writeFileSync(join(values.out, name), textToBytes(text));
                    report[i] = { preset: name, pass: true, attempts: attempt + 1, faults, seed, ...verdict };
                    return;
                }
                faults.push(verdict.fault);
            }
            report[i] = { preset: null, pass: false, attempts: faults.length, faults };
        });
    }
    rmSync(work, { recursive: true, force: true });

    const passed = report.filter((r) => r.pass).length;
    const tally = {};
    for (const fault of report.flatMap((r) => r.faults ?? (r.fault ? [r.fault] : []))) {
        tally[fault] = (tally[fault] ?? 0) + 1;
    }
    if (values.out) writeFileSync(join(values.out, 'report.json'), `${JSON.stringify(report, null, 1)}\n`);
    if (values.originals) {
        for (const r of report.filter((x) => !x.pass)) console.log(`${r.fault}: ${r.preset}`);
        if (values['write-faults']) {
            const faults = Object.fromEntries(
                report
                    .filter((r) => r.parts?.length)
                    .map((r) => [r.preset, r.parts])
                    .sort(([a], [b]) => (a < b ? -1 : 1))
            );
            writeFileSync(FAULTS_PATH, `${JSON.stringify(faults, null, 4)}\n`);
        }
    } else {
        const first = report.filter((r) => r.pass && r.attempts === 1).length;
        console.log(`first try: ${first}/${report.length} pass`);
    }
    console.log(`${passed}/${report.length} pass; rejected: ${JSON.stringify(tally)}`);
    const minimum = values['min-pass'] === undefined ? 0 : Number(values['min-pass']);
    process.exit(passed >= minimum ? 0 : 1);
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    await main();
}
