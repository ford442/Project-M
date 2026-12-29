// Reading two benchmark-page records (tests/wasm-smoke/lib/frame-budget-matrix.mjs,
// scripts/compare_frame_budget.mjs). The records are built by the page's own code,
// so the reader and the writer cannot drift apart.

import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';

import { buildGroups, buildRecord, createCellCollector, createProgress, recordCell } from '../../html/projectm-benchmark-suite.js';
import {
    compareBackends, describeRecord, formatMatrixComparison, frameCostMs, matrixRecordProblems, pairRuns,
} from '../wasm-smoke/lib/frame-budget-matrix.mjs';

const script = fileURLToPath(new URL('../../scripts/compare_frame_budget.mjs', import.meta.url));

function record({ device = { class: 'integrated', vendor: 'intel', software: false }, backends, cost = () => [2, 3], gpuTimed = () => true } = {}) {
    const environment = {
        device, platform: 'linux', browser: 'chrome 131', cores: 8, refreshHz: 60,
        screen: { width: 1920, height: 1080, devicePixelRatio: 1 }, webgpu: true, gpuTimerWebgl: true, gpuTimerWebgpu: true, bundle: '040',
    };
    let progress = createProgress({ groups: buildGroups({ backends }), environment, startedAt: '2026-01-01T00:00:00.000Z' });
    for (const group of progress.groups) {
        for (const preset of progress.presets) {
            const [cpu, gpu] = cost(group, preset);
            const collector = createCellCollector();
            for (let frame = 0; frame <= 50; frame += 1) {
                collector.add({ totalMs: cpu, gpuMs: gpuTimed(group) ? gpu : -1, gpuFresh: true }, frame * (group.resolution === '4k' ? 33 : 16));
            }
            progress = recordCell(progress, group.id, preset.id, collector.finish());
        }
    }
    return buildRecord(progress, { capturedAt: '2026-01-02T00:00:00.000Z' });
}

test('a page record is accepted, other frame-budget records are refused with the reason', () => {
    assert.deepEqual(matrixRecordProblems(record()), []);
    assert.deepEqual(matrixRecordProblems(null), ['not a JSON object']);
    assert.match(matrixRecordProblems({ schema: 'x' }).join(), /schema is "x"/);
    // The CI harness's record has no matrix fields.
    const ci = JSON.parse(readFileSync(new URL('../../benchmark-results/d5c616c3a640817bd4744507a3d73e33d854f147.json', import.meta.url), 'utf8'));
    assert.match(matrixRecordProblems(ci)[0], /no backend \(not a benchmark-page record\?\)/);
    const doubled = record();
    doubled.presets.push(doubled.presets[0]);
    assert.ok(matrixRecordProblems(doubled).includes('two runs share a key'));
});

test('runs pair by key, and a run only one device has is kept', () => {
    const both = record();
    const glOnly = record({ backends: ['webgl'] });
    const { rows, shared } = pairRuns(glOnly, both);
    assert.equal(rows.length, 60);
    assert.equal(shared, 30);
    assert.ok(rows.filter((row) => row.a === null).every((row) => row.b.backend === 'webgpu'));
});

test('backends are compared on CPU plus GPU time, where both were timed', () => {
    const rows = compareBackends(record({ cost: (group) => (group.backend === 'webgpu' ? [1, 2] : [2, 4]) }));
    assert.equal(rows.length, 30);
    assert.equal(frameCostMs(rows[0].webgl), 6);
    assert.equal(rows[0].costDeltaPct, -50);
    assert.equal(rows[0].cpuDeltaPct, -50);

    const untimed = compareBackends(record({ gpuTimed: (group) => group.backend === 'webgl' }));
    assert.equal(untimed[0].costDeltaPct, null, 'CPU time alone would call the GPU work free');
    assert.equal(untimed[0].cpuDeltaPct, 0);
});

test('the report names both devices and never claims to gate', () => {
    const a = record({ cost: (group) => (group.backend === 'webgpu' ? [1, 2] : [2, 4]) });
    const b = record({ device: { class: 'software', vendor: 'google', software: true }, backends: ['webgl'] });
    assert.equal(describeRecord(a), 'integrated intel, linux, chrome 131, 60 Hz, bundle-040, 2026-01-02');
    const text = formatMatrixComparison(a, b, { labelA: 'laptop', labelB: 'ci' });
    assert.match(text, /\*\*ci\*\*: software google.*SOFTWARE RENDERING/);
    assert.match(text, /They are not a regression gate/);
    assert.match(text, /30 of 60 runs are in both/);
    assert.match(text, /`milk008\.milk @ webgl 4k 8-bit` \| 33\.00 \| 33\.00 \| 33\.00 \| 100\.0% \| 2\.00 \| 4\.00 \|/);
    assert.match(text, /laptop: WebGPU against WebGL 2[\s\S]*WebGPU is cheaper in 30 of 30 runs/);
    assert.match(text, /ci: WebGPU against WebGL 2\n\n_No run on both backends\._/);

    const partly = formatMatrixComparison(record({ gpuTimed: (group) => group.backend === 'webgl' }), a);
    assert.match(partly, /30 of 30 runs have no GPU time on both backends/);
});

test('the script prints the comparison and exits 0; a record of another kind exits 2', () => {
    const dir = mkdtempSync(join(tmpdir(), 'frame-budget-'));
    const a = join(dir, 'a.json');
    const b = join(dir, 'b.json');
    const out = join(dir, 'out.md');
    writeFileSync(a, JSON.stringify(record()));
    writeFileSync(b, JSON.stringify(record({ backends: ['webgl'] })));
    const text = execFileSync(process.execPath, [script, a, b, '--markdown', out], { encoding: 'utf8' });
    assert.match(text, /## Frame budget, two devices/);
    assert.equal(readFileSync(out, 'utf8'), text);

    const single = execFileSync(process.execPath, [script, a], { encoding: 'utf8' });
    assert.doesNotMatch(single, /Run by run/);
    assert.equal(single.match(/WebGPU against WebGL 2/g).length, 1);
    assert.match(single, /## Frame budget, one device/);

    const other = spawnSync(process.execPath, [script, a, fileURLToPath(new URL('../../benchmark-results/d5c616c3a640817bd4744507a3d73e33d854f147.json', import.meta.url))], { encoding: 'utf8' });
    assert.equal(other.status, 2);
    assert.match(other.stderr, /is not a benchmark-page record/);
    assert.equal(spawnSync(process.execPath, [script], { encoding: 'utf8' }).status, 2);
    assert.equal(spawnSync(process.execPath, [script, join(dir, 'missing.json')], { encoding: 'utf8' }).status, 2);
});
