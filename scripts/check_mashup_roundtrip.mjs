#!/usr/bin/env node
// Every preset must survive split -> compose (html/projectm-mashup.ts) with the
// same picture: render the file and its recomposed form with projectm-render
// and compare the frame hashes.
//
//   node scripts/check_mashup_roundtrip.mjs <projectm-render> [preset-dir ...]
//
// The default directories are presets/custom and presets/weeks. A preset whose
// own two renders differ is reported as flaky, not as a failure.

import { execFile } from 'node:child_process';
import { mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { availableParallelism, tmpdir } from 'node:os';
import { basename, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { promisify } from 'node:util';

import { bytesToText, composeMilk, parseMilk, samePresetParts, textToBytes } from '../html/projectm-mashup.js';

const run = promisify(execFile);
const root = resolve(fileURLToPath(new URL('..', import.meta.url)));
const [tool, ...dirs] = process.argv.slice(2);
if (!tool) {
    console.error('usage: check_mashup_roundtrip.mjs <projectm-render> [preset-dir ...]');
    process.exit(2);
}
const presetDirs = dirs.length ? dirs : [join(root, 'presets/custom'), join(root, 'presets/weeks')];
const work = mkdtempSync(join(tmpdir(), 'mashup-roundtrip-'));

/** @param {string} preset @param {string} textures */
async function render(preset, textures) {
    const args = [
        ['--preset', preset],
        ['--audio', join(root, 'tests/tools/data/beat-10s.flac')],
        ['--duration', '1.5'],
        ['--width', '160'],
        ['--height', '120'],
        ['--fps', '30'],
        ['--seed', '7'],
        ['--texture-path', textures],
    ].flat();
    try {
        const { stdout } = await run(tool, [...args, '--hash'], { timeout: 120000 });
        return stdout.trim();
    } catch (error) {
        return `exit ${/** @type {any} */ (error).code ?? 'unknown'}`;
    }
}

const jobs = presetDirs.flatMap((dir) =>
    readdirSync(dir, { recursive: true, encoding: 'utf8' })
        .filter((name) => name.endsWith('.milk'))
        .sort()
        .map((name) => ({ dir, name }))
);

const different = [];
const flaky = [];
let next = 0;
async function worker() {
    while (next < jobs.length) {
        const index = next++;
        const { dir, name } = jobs[index];
        const path = join(dir, name);
        const label = `${basename(dir)}/${name}`;
        let composed;
        try {
            const preset = parseMilk(bytesToText(readFileSync(path)));
            composed = join(work, `${index}.milk`);
            writeFileSync(composed, textToBytes(composeMilk(samePresetParts(preset))));
        } catch (error) {
            different.push(`${label}: ${error}`);
            continue;
        }
        const [before, after] = [await render(path, dir), await render(composed, dir)];
        if (before !== after) {
            const again = await render(path, dir);
            if (again !== before) flaky.push(label);
            else different.push(`${label}: ${before} -> ${after}`);
        }
        rmSync(composed, { force: true });
    }
}

await Promise.all(Array.from({ length: availableParallelism() }, worker));
rmSync(work, { recursive: true, force: true });

for (const line of flaky.sort()) console.log(`flaky (two renders of the original differ): ${line}`);
for (const line of different.sort()) console.log(`DIFFERENT ${line}`);
console.log(`${jobs.length} presets: ${different.length} differ after a round trip, ${flaky.length} flaky.`);
process.exit(different.length ? 1 : 0);
