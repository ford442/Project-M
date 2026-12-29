#!/usr/bin/env node
/**
 * Compares two records of the benchmark page (html/projectm-benchmark.html):
 *
 *   node scripts/compare_frame_budget.mjs a.json b.json
 *   node scripts/compare_frame_budget.mjs a.json b.json --markdown out.md
 *   node scripts/compare_frame_budget.mjs a.json            # one record: its backends only
 *
 * Prints every run of both side by side (frame interval p50/p95/p99, dropped
 * frames, CPU and GPU time), and for each record WebGPU against WebGL 2.
 *
 * It describes and never gates: the records come from different machines.
 * Exit 0 when both were read, 2 when one is missing or is not a benchmark-page
 * record. To gate a change, measure base and head on one runner and use
 * scripts/compare_benchmark_results.mjs. See docs/GRAPHICS_BENCHMARK_HARNESS.md
 * "The benchmark page".
 */

import { readFileSync, writeFileSync } from 'node:fs';
import { basename, resolve } from 'node:path';

import { formatMatrixComparison, formatMatrixRecord, matrixRecordProblems } from '../tests/wasm-smoke/lib/frame-budget-matrix.mjs';

const files = [];
let markdown = null;
for (let i = 2; i < process.argv.length; i += 1) {
    const arg = process.argv[i];
    if (arg === '--markdown') markdown = process.argv[++i] ?? null;
    else if (arg.startsWith('--')) {
        console.error(`Unknown argument: ${arg}`);
        process.exit(2);
    } else files.push(arg);
}
if (files.length < 1 || files.length > 2) {
    console.error('usage: node scripts/compare_frame_budget.mjs <a.json> [<b.json>] [--markdown <out.md>]');
    process.exit(2);
}

const records = files.map((file) => {
    let record;
    try {
        record = JSON.parse(readFileSync(resolve(file), 'utf8'));
    } catch (error) {
        console.error(`${file}: ${error instanceof Error ? error.message : error}`);
        process.exit(2);
    }
    const problems = matrixRecordProblems(record);
    if (problems.length > 0) {
        console.error(`${file} is not a benchmark-page record:\n${problems.slice(0, 10).map((line) => `  - ${line}`).join('\n')}`);
        process.exit(2);
    }
    return record;
});

const output = records.length === 1
    ? formatMatrixRecord(records[0], { label: basename(files[0]) })
    : formatMatrixComparison(records[0], records[1], { labelA: basename(files[0]), labelB: basename(files[1]) });
console.log(output);
if (markdown) writeFileSync(resolve(markdown), `${output}\n`);
