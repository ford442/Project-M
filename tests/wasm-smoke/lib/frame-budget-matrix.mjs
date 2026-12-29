/**
 * Reading the records of the benchmark page (html/projectm-benchmark.html):
 * `projectm.frame-budget/1` records whose presets are the runs of a matrix of
 * backend x canvas size x feedback precision, each measured on somebody's own
 * device.
 *
 * Two such records are never a gate. They come from different machines, so
 * comparing them answers "how does this class of GPU do", not "did this change
 * regress". compareBenchmarks() (frame-budget.mjs) stays the gate for two runs
 * of one runner; what is here only describes.
 *
 * Pure functions, tested in tests/graphics-harness/frame-budget-matrix.test.mjs.
 */

import { BENCHMARK_SCHEMA } from './frame-budget.mjs';

/**
 * @typedef {import('./frame-budget.mjs').SampleSummary} SampleSummary
 *
 * @typedef {object} MatrixRun
 * @property {string} preset The run's key: `<file> @ <backend> <size> <bits>-bit`.
 * @property {string} file
 * @property {'webgl' | 'webgpu'} backend
 * @property {string} resolution
 * @property {number} width
 * @property {number} height
 * @property {number} feedbackBits
 * @property {SampleSummary} frameMs CPU time per frame.
 * @property {SampleSummary} intervalMs Time between frames.
 * @property {number} droppedFrames
 * @property {number} droppedShare
 * @property {SampleSummary} [gpuMs]
 */

/**
 * Why `record` is not a benchmark-page record, or [] if it is one.
 *
 * @param {unknown} record
 * @returns {string[]}
 */
export function matrixRecordProblems(record) {
    if (!record || typeof record !== 'object') {
        return ['not a JSON object'];
    }
    const candidate = /** @type {Record<string, any>} */ (record);
    const problems = [];
    if (candidate.schema !== BENCHMARK_SCHEMA) {
        problems.push(`schema is ${JSON.stringify(candidate.schema)}, not ${JSON.stringify(BENCHMARK_SCHEMA)}`);
    }
    if (!Array.isArray(candidate.presets)) {
        problems.push('no presets array');
        return problems;
    }
    const summary = (/** @type {any} */ value) => !!value && ['count', 'p50', 'p95', 'p99'].every((key) => typeof value[key] === 'number');
    candidate.presets.forEach((/** @type {any} */ run, /** @type {number} */ index) => {
        const name = typeof run?.preset === 'string' ? run.preset : `presets[${index}]`;
        if (run?.backend !== 'webgl' && run?.backend !== 'webgpu') problems.push(`${name}: no backend (not a benchmark-page record?)`);
        if (typeof run?.file !== 'string' || typeof run?.resolution !== 'string') problems.push(`${name}: no file or resolution`);
        if (run?.feedbackBits !== 8 && run?.feedbackBits !== 16) problems.push(`${name}: feedbackBits is not 8 or 16`);
        if (!summary(run?.frameMs)) problems.push(`${name}: no frameMs summary`);
        if (!summary(run?.intervalMs)) problems.push(`${name}: no intervalMs summary`);
        if (typeof run?.droppedShare !== 'number') problems.push(`${name}: no droppedShare`);
    });
    const keys = candidate.presets.map((/** @type {any} */ run) => run?.preset);
    if (new Set(keys).size !== keys.length) problems.push('two runs share a key');
    return problems;
}

/**
 * @param {Record<string, any>} record
 * @returns {string} One line that says what the record was measured on.
 */
export function describeRecord(record) {
    const environment = record?.source?.environment ?? {};
    return [
        record.gpu ?? 'unknown GPU',
        environment.platform,
        environment.browser,
        environment.refreshHz ? `${environment.refreshHz} Hz` : null,
        record.commit,
        typeof record.capturedAt === 'string' ? record.capturedAt.slice(0, 10) : null,
        record.softwareGl ? 'SOFTWARE RENDERING' : null,
    ].filter(Boolean).join(', ');
}

/** @param {MatrixRun} run */
const gpuP50 = (run) => (run.gpuMs && run.gpuMs.count > 0 ? run.gpuMs.p50 : null);

/**
 * What a frame cost: CPU plus GPU time. Null without a GPU time, because CPU
 * time alone ranks a backend that moved work to the GPU as free.
 *
 * @param {MatrixRun} run
 * @returns {number | null}
 */
export function frameCostMs(run) {
    const gpu = gpuP50(run);
    return gpu === null ? null : run.frameMs.p50 + gpu;
}

/**
 * The runs two records have in common, side by side.
 *
 * @param {{ presets: MatrixRun[] }} a
 * @param {{ presets: MatrixRun[] }} b
 * @returns {{ rows: Array<{ key: string, a: MatrixRun | null, b: MatrixRun | null }>, shared: number }}
 */
export function pairRuns(a, b) {
    const byKeyB = new Map(b.presets.map((run) => [run.preset, run]));
    const seen = new Set();
    const rows = [];
    for (const run of a.presets) {
        seen.add(run.preset);
        rows.push({ key: run.preset, a: run, b: byKeyB.get(run.preset) ?? null });
    }
    for (const run of b.presets) {
        if (!seen.has(run.preset)) rows.push({ key: run.preset, a: null, b: run });
    }
    return { rows, shared: rows.filter((row) => row.a && row.b).length };
}

/**
 * WebGPU against WebGL 2 inside one record: for each preset, size and
 * precision that ran on both.
 *
 * @param {{ presets: MatrixRun[] }} record
 * @returns {Array<{ file: string, resolution: string, feedbackBits: number, webgl: MatrixRun, webgpu: MatrixRun,
 *   costDeltaPct: number | null, cpuDeltaPct: number | null }>} Negative: WebGPU is cheaper.
 */
export function compareBackends(record) {
    const keyOf = (/** @type {MatrixRun} */ run) => `${run.file}|${run.resolution}|${run.feedbackBits}`;
    const webgpu = new Map(record.presets.filter((run) => run.backend === 'webgpu').map((run) => [keyOf(run), run]));
    const pct = (/** @type {number | null} */ from, /** @type {number | null} */ to) =>
        from === null || to === null || from <= 0 ? null : ((to - from) / from) * 100;
    const rows = [];
    for (const run of record.presets) {
        if (run.backend !== 'webgl') continue;
        const other = webgpu.get(keyOf(run));
        if (!other) continue;
        rows.push({
            file: run.file,
            resolution: run.resolution,
            feedbackBits: run.feedbackBits,
            webgl: run,
            webgpu: other,
            costDeltaPct: pct(frameCostMs(run), frameCostMs(other)),
            cpuDeltaPct: pct(run.frameMs.p50, other.frameMs.p50),
        });
    }
    return rows;
}

const ms = (/** @type {number | null | undefined} */ value) => (typeof value === 'number' ? value.toFixed(2) : '—');
const pct = (/** @type {number | null} */ value) => (value === null ? '—' : `${value > 0 ? '+' : ''}${value.toFixed(0)}%`);
const share = (/** @type {number} */ value) => `${(value * 100).toFixed(1)}%`;

/** @param {MatrixRun | null} run */
function cells(run) {
    return run
        ? `${ms(run.intervalMs.p50)} | ${ms(run.intervalMs.p95)} | ${ms(run.intervalMs.p99)} | ${share(run.droppedShare)} | ${ms(run.frameMs.p50)} | ${ms(gpuP50(run))}`
        : '— | — | — | — | — | —';
}

/**
 * @param {Record<string, any>} record
 * @param {string} label
 * @returns {string[]} Markdown lines: WebGPU against WebGL 2 in one record.
 */
function backendSection(record, label) {
    const backends = compareBackends(record);
    const lines = [`### ${label}: WebGPU against WebGL 2`, ''];
    if (backends.length === 0) {
        lines.push('_No run on both backends._');
        return lines;
    }
    lines.push('| Preset | Size | Bits | WebGL 2 CPU+GPU p50 | WebGPU CPU+GPU p50 | Δ | CPU only Δ | dropped WebGL 2 | dropped WebGPU |');
    lines.push('|---|---|---:|---:|---:|---:|---:|---:|---:|');
    for (const row of backends) {
        lines.push(
            `| \`${row.file}\` | ${row.resolution} | ${row.feedbackBits} | ${ms(frameCostMs(row.webgl))} | ${ms(frameCostMs(row.webgpu))} `
            + `| ${pct(row.costDeltaPct)} | ${pct(row.cpuDeltaPct)} | ${share(row.webgl.droppedShare)} | ${share(row.webgpu.droppedShare)} |`,
        );
    }
    const measured = backends.filter((row) => row.costDeltaPct !== null);
    if (measured.length < backends.length) {
        lines.push('', `_${backends.length - measured.length} of ${backends.length} runs have no GPU time on both backends. There only CPU time is compared, `
            + 'and a backend that moved work to the GPU looks cheaper than it is._');
    }
    if (measured.length > 0) {
        const cheaper = measured.filter((row) => /** @type {number} */ (row.costDeltaPct) < 0).length;
        lines.push('', `_WebGPU is cheaper in ${cheaper} of ${measured.length} runs with GPU times on both. Negative Δ: WebGPU is cheaper._`);
    }
    return lines;
}

/**
 * @param {Record<string, any>} record
 * @param {string} label
 * @returns {string[]} Markdown lines: what the record did not run, or nothing.
 */
function notRunSection(record, label) {
    const notes = [
        ...(record.skipped ?? []).map((/** @type {any} */ entry) => `skipped ${entry.group}: ${entry.reason}`),
        ...(record.failed ?? []).map((/** @type {any} */ entry) => `failed ${entry.run}: ${entry.reason}`),
    ];
    return notes.length > 0 ? ['', `### ${label}: not run`, '', ...notes.map((note) => `- ${note}`)] : [];
}

const SOFTWARE_NOTE = '> Drawn without a GPU: the timings are not a measurement of a device.';

/**
 * One record on its own: its backends against each other.
 *
 * @param {Record<string, any>} record
 * @param {{ label?: string }} [options]
 * @returns {string} Markdown.
 */
export function formatMatrixRecord(record, { label = 'record' } = {}) {
    return [
        '## Frame budget, one device', '',
        `- **${label}**: ${describeRecord(record)}`,
        ...(record.softwareGl ? ['', SOFTWARE_NOTE] : []),
        '',
        ...backendSection(record, label),
        ...notRunSection(record, label),
    ].join('\n');
}

/**
 * @param {Record<string, any>} a
 * @param {Record<string, any>} b
 * @param {{ labelA?: string, labelB?: string }} [options]
 * @returns {string} Markdown.
 */
export function formatMatrixComparison(a, b, { labelA = 'A', labelB = 'B' } = {}) {
    const lines = ['## Frame budget, two devices', ''];
    lines.push(`- **${labelA}**: ${describeRecord(a)}`);
    lines.push(`- **${labelB}**: ${describeRecord(b)}`);
    lines.push('');
    lines.push('> Two records from two machines describe those machines. They are not a regression gate.');
    if (a.softwareGl || b.softwareGl) {
        lines.push('> At least one record was drawn without a GPU; its timings are not a measurement of a device.');
    }
    lines.push('');

    const { rows, shared } = pairRuns(a, b);
    const columns = 'interval p50 | p95 | p99 | dropped | CPU p50 | GPU p50';
    lines.push(`### Run by run (ms; ${shared} of ${rows.length} runs are in both)`, '');
    lines.push(`| Run | ${labelA}: ${columns} | ${labelB}: ${columns} |`);
    lines.push(`|---|${'---:|'.repeat(12)}`);
    for (const row of rows) {
        lines.push(`| \`${row.key}\` | ${cells(row.a)} | ${cells(row.b)} |`);
    }
    lines.push('', ...backendSection(a, labelA), '', ...backendSection(b, labelB));
    lines.push(...notRunSection(a, labelA), ...notRunSection(b, labelB));
    return lines.join('\n');
}
