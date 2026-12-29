// The benchmark page's bookkeeping (html/projectm-benchmark-suite.js): the matrix,
// progress across reloads, the frame-budget record and the stored recommendation.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
    BENCHMARK_PRESETS,
    BENCHMARK_SCHEMA,
    DROPPED_FRAME_MS,
    MAX_GROUP_ATTEMPTS,
    beginGroup,
    buildGroups,
    buildRecord,
    cellKey,
    classifyAdapter,
    createCellCollector,
    createProgress,
    describeUserAgent,
    nextGroup,
    parseProgress,
    pendingPresets,
    progressCount,
    recommendSettings,
    recommendationStorage,
    recordCell,
    skipBackend,
    summarizeSamples,
} from '../../html/projectm-benchmark-suite.js';
import { BENCHMARK_SCHEMA as GATE_SCHEMA, compareBenchmarks } from '../wasm-smoke/lib/frame-budget.mjs';
import { PARAM_DEFS } from '../../html/projectm-params.js';

const environment = {
    device: { class: 'integrated', vendor: 'intel', software: false },
    platform: 'linux',
    browser: 'chrome 131',
    cores: 8,
    refreshHz: 60,
    screen: { width: 1920, height: 1080, devicePixelRatio: 2 },
    webgpu: true,
    gpuTimerWebgl: true,
    gpuTimerWebgpu: true,
    bundle: '040',
};

/** A cell whose frames all took `interval` ms, `cpu` ms of it on the CPU and `gpu` on the GPU. */
function cell(interval, cpu = 2, gpu = 3) {
    const collector = createCellCollector();
    for (let frame = 0; frame <= 100; frame += 1) {
        collector.add(
            {
                totalMs: cpu,
                gpuMs: gpu,
                gpuWarpMs: gpu,
                gpuFresh: true,
                perPixelEvalMs: 1,
                perPixelEvalPath: 'gpu',
                feedbackBits: 8,
            },
            frame * interval
        );
    }
    return collector.finish();
}

/** Progress with every run filled in by `intervalOf(group, preset)`. */
function filled(intervalOf, options = {}) {
    let progress = createProgress({ groups: buildGroups(options), environment, startedAt: '2026-01-01T00:00:00.000Z' });
    for (const group of progress.groups) {
        for (const preset of progress.presets) {
            const value = intervalOf(group, preset);
            progress = recordCell(progress, group.id, preset.id, typeof value === 'number' ? cell(value) : value);
        }
    }
    return progress;
}

test('the matrix is backends x precisions x sizes, one bundle after the other', () => {
    const groups = buildGroups();
    assert.equal(groups.length, 12);
    assert.deepEqual(
        groups.map((group) => group.backend),
        [...Array(6).fill('webgl'), ...Array(6).fill('webgpu')]
    );
    assert.equal(new Set(groups.map((group) => group.id)).size, 12);
    assert.deepEqual(groups[2], {
        id: 'webgl-4k-8',
        backend: 'webgl',
        resolution: '4k',
        width: 3840,
        height: 2160,
        feedbackBits: 8,
    });
});

test('the preset set covers each kind of load once, from the deployed corpus', async () => {
    const { existsSync } = await import('node:fs');
    assert.deepEqual(
        BENCHMARK_PRESETS.map((preset) => preset.category),
        ['light', 'per-pixel', 'shader', 'particles', 'raymarch']
    );
    for (const preset of BENCHMARK_PRESETS) {
        assert.ok(existsSync(new URL(`../../presets/custom/${preset.file}`, import.meta.url)), preset.file);
    }
});

test('progress survives a round trip and resumes at the first unfinished group', () => {
    let progress = createProgress({ groups: buildGroups(), environment });
    assert.equal(nextGroup(progress).id, 'webgl-1080p-8');
    for (const preset of progress.presets.slice(0, 2)) {
        progress = recordCell(progress, 'webgl-1080p-8', preset.id, cell(16));
    }
    const restored = parseProgress(JSON.stringify(progress));
    assert.deepEqual(restored, progress);
    assert.equal(nextGroup(restored).id, 'webgl-1080p-8');
    assert.deepEqual(
        pendingPresets(restored, restored.groups[0]).map((preset) => preset.id),
        ['shader', 'particles', 'raymarch']
    );
    assert.deepEqual(progressCount(restored), { done: 2, total: 60 });
});

test('anything else in storage is not progress', () => {
    const good = createProgress({ groups: buildGroups(), environment });
    for (const bad of [
        null,
        '',
        '{',
        '[]',
        '{"version":1}',
        JSON.stringify({ ...good, version: 99 }),
        JSON.stringify({ ...good, groups: [{ ...good.groups[0], backend: 'metal' }] }),
        JSON.stringify({ ...good, groups: [{ ...good.groups[0], width: 0 }] }),
        JSON.stringify({ ...good, presets: [{ id: 'x', file: '../../etc/passwd' }] }),
        JSON.stringify({ ...good, cells: [] }),
    ]) {
        assert.equal(parseProgress(bad), null, String(bad).slice(0, 60));
    }
});

test('a group that keeps taking the page down is skipped', () => {
    let progress = createProgress({ groups: buildGroups(), environment });
    for (let attempt = 0; attempt < MAX_GROUP_ATTEMPTS; attempt += 1) {
        progress = beginGroup(progress, 'webgl-1080p-8');
        assert.equal(progress.skipped['webgl-1080p-8'], undefined);
    }
    progress = beginGroup(progress, 'webgl-1080p-8');
    assert.match(progress.skipped['webgl-1080p-8'], /reloaded 2 times/);
    assert.equal(nextGroup(progress).id, 'webgl-1440p-8');
});

test('a backend that is not there is skipped whole, keeping what already ran', () => {
    let progress = filled((group) => (group.backend === 'webgl' ? 16 : undefined), { backends: ['webgl'] });
    progress = { ...progress, groups: buildGroups() };
    progress = skipBackend(progress, 'webgpu', 'this browser has no WebGPU');
    assert.equal(nextGroup(progress), null);
    assert.equal(Object.keys(progress.skipped).length, 6);
    assert.deepEqual(progressCount(progress), { done: 60, total: 60 });
    const record = buildRecord(progress);
    assert.equal(record.presets.length, 30);
    assert.equal(record.skipped.length, 6);
});

test('percentiles are frames that happened', () => {
    const summary = summarizeSamples([5, 1, 3, 2, 4, Number.NaN, Infinity]);
    assert.deepEqual(summary, { count: 5, mean: 3, min: 1, p50: 3, p95: 5, p99: 5, max: 5 });
    assert.equal(summarizeSamples([]).count, 0);
});

test('the collector counts intervals, dropped frames and only fresh GPU results', () => {
    const collector = createCellCollector();
    const times = [0, 16, 32, 80, 96];
    times.forEach((now, index) => {
        collector.add(
            {
                totalMs: 4,
                gpuMs: index === 2 ? 9 : 5,
                gpuWarpMs: 5,
                gpuBlurMs: -1,
                gpuFresh: index % 2 === 0,
                perPixelEvalPath: 'cpu',
                feedbackBits: 16,
            },
            now
        );
    });
    const result = collector.finish();
    assert.equal(result.frameMs.count, 5);
    assert.equal(result.intervalMs.count, 4);
    assert.equal(result.intervalMs.max, 48);
    assert.equal(result.droppedFrames, 1);
    assert.ok(48 > DROPPED_FRAME_MS);
    assert.equal(result.gpuMs.count, 3);
    assert.equal(result.gpuMs.max, 9);
    assert.deepEqual(Object.keys(result.gpuStagesMs), ['warp']);
    assert.equal(result.perPixelEvalPath, 'cpu');
    assert.deepEqual(result.feedbackBits, [16]);

    collector.reset();
    collector.add({ totalMs: 1, gpuMs: -1 }, 1000);
    const empty = collector.finish();
    assert.equal(empty.intervalMs.count, 0, 'the frame before a reset is not an interval');
    assert.equal(empty.gpuMs, undefined);
});

test('adapters are reduced to a class and a vendor', () => {
    const classify = (renderer, extra = {}) => classifyAdapter({ renderer, ...extra });
    assert.deepEqual(
        classify('ANGLE (Intel, Mesa Intel(R) Xe Graphics (TGL GT2), OpenGL 4.6)', { architecture: 'Gen-12LP' }),
        {
            class: 'integrated',
            vendor: 'intel',
            software: false,
            architecture: 'gen-12lp',
        }
    );
    assert.equal(classify('ANGLE (Intel, Intel(R) Arc(TM) A770 Graphics Direct3D11)').class, 'discrete');
    assert.equal(classify('ANGLE (Intel, Intel(R) Arc(TM) Graphics Direct3D11)').class, 'integrated');
    assert.equal(classify('ANGLE (NVIDIA, NVIDIA GeForce RTX 4070 Direct3D11 vs_5_0)').class, 'discrete');
    assert.equal(classify('ANGLE (AMD, AMD Radeon RX 7800 XT Direct3D11)').class, 'discrete');
    assert.equal(classify('ANGLE (AMD, AMD Radeon(TM) Graphics Direct3D11)').class, 'integrated');
    assert.deepEqual(classify('ANGLE (Apple, ANGLE Metal Renderer: Apple M2, Unspecified Version)'), {
        class: 'apple',
        vendor: 'apple',
        software: false,
    });
    assert.equal(classify('Apple GPU', { mobile: true }).class, 'mobile');
    assert.equal(classify('Adreno (TM) 740').class, 'mobile');
    assert.equal(classify('Mali-G78').vendor, 'arm');
    const software = classify(
        'ANGLE (Google, Vulkan 1.3.0 (SwiftShader Device (Subzero) (0x0000C0DE)), SwiftShader driver)'
    );
    assert.equal(software.class, 'software');
    assert.equal(software.software, true);
    assert.equal(classify('llvmpipe (LLVM 17.0.6, 256 bits)').software, true);
    assert.equal(classify('', { fallbackAdapter: true }).class, 'software');
    assert.deepEqual(classify(''), { class: 'unknown', vendor: 'unknown', software: false });
    // The renderer string itself is not in the result.
    assert.ok(!JSON.stringify(classify('ANGLE (NVIDIA, NVIDIA GeForce RTX 4070 Direct3D11 vs_5_0)')).includes('4070'));
});

test('a user agent is reduced to a platform and a browser major', () => {
    assert.deepEqual(
        describeUserAgent(
            'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.6778.86 Safari/537.36'
        ),
        { platform: 'windows', browser: 'chrome 131', mobile: false }
    );
    assert.deepEqual(
        describeUserAgent(
            'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.1 Safari/605.1.15'
        ),
        { platform: 'macos', browser: 'safari 18', mobile: false }
    );
    assert.deepEqual(describeUserAgent('Mozilla/5.0 (X11; Linux x86_64; rv:133.0) Gecko/20100101 Firefox/133.0'), {
        platform: 'linux',
        browser: 'firefox 133',
        mobile: false,
    });
    assert.equal(
        describeUserAgent(
            'Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 Chrome/131.0.0.0 Mobile Safari/537.36'
        ).mobile,
        true
    );
    assert.equal(
        describeUserAgent(
            'Mozilla/5.0 (Windows NT 10.0) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36 Edg/131.0.0.0'
        ).browser,
        'edge 131'
    );
    assert.deepEqual(describeUserAgent(''), { platform: 'unknown', browser: 'unknown', mobile: false });
});

test('the record is a frame-budget/1 the gate can read, one entry per run', () => {
    assert.equal(BENCHMARK_SCHEMA, GATE_SCHEMA);
    const progress = filled((group, preset) =>
        preset.id === 'raymarch' && group.resolution === '4k' ? { error: 'no 600 frames within 120 s' } : 16
    );
    const record = buildRecord(progress, { capturedAt: '2026-01-02T00:00:00.000Z' });
    assert.equal(record.schema, 'projectm.frame-budget/1');
    assert.equal(record.softwareGl, false);
    assert.equal(record.commit, 'bundle-040');
    assert.equal(record.gpu, 'integrated intel');
    assert.equal(record.presets.length, 56);
    assert.equal(record.failed.length, 4);
    assert.equal(new Set(record.presets.map((run) => run.preset)).size, 56, 'every run has its own key');
    const run = record.presets.find((entry) => entry.preset === 'milk011.milk @ webgpu 1440p 16-bit');
    assert.equal(
        run.preset,
        cellKey(
            progress.groups.find((group) => group.id === 'webgpu-1440p-16'),
            BENCHMARK_PRESETS[1]
        )
    );
    assert.equal(run.width, 2560);
    assert.equal(run.frameMs.p95, 2);
    assert.equal(run.intervalMs.p99, 16);
    assert.equal(run.droppedShare, 0);
    assert.equal(run.gpuStagesMs.warp.p50, 3);
    assert.equal(run.governorTier, 0);
    // No user agent, renderer string or other identifier: only the classes.
    assert.deepEqual(Object.keys(record.source.environment).sort(), Object.keys(environment).sort());

    const comparison = compareBenchmarks(record, record);
    assert.equal(comparison.rows.length, 56);
    assert.ok(comparison.rows.every((row) => row.status === 'unchanged'));
});

test('the recommendation keeps WebGL 2 unless WebGPU holds its frame rate more often', () => {
    const screen = { width: 1280, height: 720, devicePixelRatio: 2 };
    const same = recommendSettings(buildRecord(filled(() => 16)), screen);
    assert.equal(same.gpu, 'webgl');
    assert.equal(same.maxDpr, 0);
    assert.equal(same.meshQuality, 'high');

    const gpuWins = recommendSettings(
        buildRecord(filled((group) => (group.backend === 'webgl' && group.resolution === '4k' ? 40 : 16))),
        screen
    );
    assert.equal(gpuWins.gpu, 'webgpu');
    assert.match(gpuWins.reasons[0], /WebGPU kept its frame rate in 15 of 15 runs, WebGL 2 in 10/);

    const glWins = recommendSettings(buildRecord(filled((group) => (group.backend === 'webgpu' ? 40 : 16))), screen);
    assert.equal(glWins.gpu, 'webgl');
});

test('between equals WebGPU needs a margin, and both GPU timers', () => {
    const screen = { width: 1280, height: 720, devicePixelRatio: 1 };
    const cheaper = filled((group) => (group.backend === 'webgpu' ? cell(16, 1, 2) : cell(16, 2, 3)));
    assert.equal(recommendSettings(buildRecord(cheaper), screen).gpu, 'webgpu');
    const slightly = filled((group) => (group.backend === 'webgpu' ? cell(16, 2, 2.9) : cell(16, 2, 3)));
    assert.equal(recommendSettings(buildRecord(slightly), screen).gpu, 'webgl');
    const untimed = filled((group) => {
        const result = group.backend === 'webgpu' ? cell(16, 1, 2) : cell(16, 2, 3);
        if (group.backend === 'webgl') delete result.gpuMs;
        return result;
    });
    const advice = recommendSettings(buildRecord(untimed), screen);
    assert.equal(advice.gpu, 'webgl');
    assert.match(advice.reasons[0], /does not time the GPU on both/);
});

test('the DPR cap is the largest size every preset held, as a share of the screen', () => {
    const upTo1440 = buildRecord(filled((group) => (group.resolution === '4k' ? 40 : 16), { backends: ['webgl'] }));
    // 2560x1440 on a 1920x1080 CSS screen is 1.33x; the screen's own ratio is 2.
    const capped = recommendSettings(upTo1440, { width: 1920, height: 1080, devicePixelRatio: 2 });
    assert.equal(capped.maxDpr, 1.3);
    assert.equal(capped.meshQuality, 'high');
    assert.deepEqual(recommendationStorage(capped), { gpu: 'webgl', maxDpr: '1.3', meshQuality: 'high' });
    // The same record on a screen that never asks for more than 1080p needs no cap.
    const small = recommendSettings(upTo1440, { width: 1920, height: 1080, devicePixelRatio: 1 });
    assert.equal(small.maxDpr, 0);
    assert.deepEqual(recommendationStorage(small), { gpu: 'webgl', maxDpr: null, meshQuality: 'high' });

    // 1440p failing ends the search even if 4K happened to pass.
    const gap = buildRecord(filled((group) => (group.resolution === '1440p' ? 40 : 16), { backends: ['webgl'] }));
    assert.equal(recommendSettings(gap, { width: 1920, height: 1080, devicePixelRatio: 2 }).maxDpr, 1);

    const nothingHolds = recommendSettings(buildRecord(filled(() => 40, { backends: ['webgl'] })), {
        width: 1920,
        height: 1080,
        devicePixelRatio: 2,
    });
    assert.equal(nothingHolds.maxDpr, 1);
    assert.equal(nothingHolds.meshQuality, 'low');
});

test('16-bit runs and empty records give no recommendation', () => {
    const screen = { width: 1920, height: 1080, devicePixelRatio: 1 };
    assert.equal(recommendSettings(buildRecord(filled(() => 16, { feedbackBits: [16] })), screen), null);
    assert.equal(recommendSettings({ presets: [] }, screen), null);
    assert.equal(recommendSettings({}, screen), null);
});

test('what is stored are the storage keys of the page parameters', () => {
    const stored = recommendationStorage({ gpu: 'webgpu', maxDpr: 1.5, meshQuality: 'low', reasons: [] });
    assert.deepEqual(Object.keys(stored), [
        PARAM_DEFS.gpu.storageKey,
        PARAM_DEFS.maxDpr.storageKey,
        PARAM_DEFS.meshQuality.storageKey,
    ]);
    assert.ok(PARAM_DEFS.gpu.values.includes(stored.gpu));
    assert.ok(PARAM_DEFS.meshQuality.values.includes(stored.meshQuality));
    assert.ok(Number(stored.maxDpr) >= PARAM_DEFS.maxDpr.min && Number(stored.maxDpr) <= PARAM_DEFS.maxDpr.max);
});
