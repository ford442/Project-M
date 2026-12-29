// @ts-check
// projectm-benchmark-suite.js
//
// The benchmark page's bookkeeping (html/projectm-benchmark.html): which runs
// make up the matrix, the progress that survives the reloads between them,
// the `projectm.frame-budget/1` record the page hands out, and what "Optimise
// for this device" stores. Pure functions: no DOM, no engine, no storage.
// The page that drives an engine with them is projectm-benchmark.js; the
// method is in docs/GRAPHICS_BENCHMARK_HARNESS.md "The benchmark page".

/** The schema tests/wasm-smoke/lib/frame-budget.mjs reads. */
export const BENCHMARK_SCHEMA = 'projectm.frame-budget/1';

/** sessionStorage key of a run in progress. */
export const BENCHMARK_STORAGE_KEY = 'projectm:benchmark';

/** Bumped when the stored progress changes shape; an older one is discarded. */
export const BENCHMARK_PROGRESS_VERSION = 1;

/**
 * A frame that took longer than this counts as dropped: one and a half frames
 * at 60 Hz. Fixed, not derived from the display, so records of a 60 Hz and a
 * 144 Hz screen count the same thing.
 */
export const DROPPED_FRAME_MS = 25;

/** A run passes while no more than this share of its frames was dropped. */
export const PASS_DROPPED_SHARE = 0.05;

/** Page reloads a group may cause (a lost device, a crashed tab) before it is skipped. */
export const MAX_GROUP_ATTEMPTS = 2;

/**
 * One preset per kind of load, all from presets/custom (deployed as
 * custom_milk_fixed/). `category` is what the preset is in the set for.
 *
 * @typedef {{ id: string, file: string, category: string, label: string }} BenchmarkPreset
 * @type {ReadonlyArray<BenchmarkPreset>}
 */
export const BENCHMARK_PRESETS = Object.freeze([
    { id: 'light', file: 'milk008.milk', category: 'light', label: 'Light (no shaders)' },
    { id: 'per-pixel', file: 'milk011.milk', category: 'per-pixel', label: 'Per-pixel equations + blur' },
    { id: 'shader', file: 'milk001_variant.milk', category: 'shader', label: 'Heavy composite shader' },
    { id: 'particles', file: 'shader_swarm_confetti.milk', category: 'particles', label: 'Particles' },
    { id: 'raymarch', file: 'orbital_rave_gyroid.milk', category: 'raymarch', label: 'Raymarch pass' },
]);

/**
 * @typedef {{ id: string, width: number, height: number }} BenchmarkResolution
 * @type {ReadonlyArray<BenchmarkResolution>}
 */
export const BENCHMARK_RESOLUTIONS = Object.freeze([
    { id: '1080p', width: 1920, height: 1080 },
    { id: '1440p', width: 2560, height: 1440 },
    { id: '4k', width: 3840, height: 2160 },
]);

/** @typedef {'webgl' | 'webgpu'} BenchmarkBackend */
/** @type {ReadonlyArray<BenchmarkBackend>} */
export const BENCHMARK_BACKENDS = Object.freeze(['webgl', 'webgpu']);

/** @type {ReadonlyArray<8 | 16>} */
export const BENCHMARK_FEEDBACK_BITS = Object.freeze([8, 16]);

/**
 * One engine: a backend, a canvas size and a feedback precision. The page is
 * reloaded between groups, and every preset of the set runs in each.
 *
 * @typedef {object} BenchmarkGroup
 * @property {string} id
 * @property {BenchmarkBackend} backend
 * @property {string} resolution
 * @property {number} width
 * @property {number} height
 * @property {8 | 16} feedbackBits
 */

/**
 * @typedef {object} SampleSummary
 * @property {number} count
 * @property {number} mean
 * @property {number} min
 * @property {number} p50
 * @property {number} p95
 * @property {number} p99
 * @property {number} max
 */

/**
 * What one preset measured in one group.
 *
 * @typedef {object} BenchmarkCell
 * @property {SampleSummary} frameMs The engine's CPU time per frame.
 * @property {SampleSummary} intervalMs Time between two frames on the page: what the eye sees.
 * @property {number} droppedFrames Intervals over DROPPED_FRAME_MS.
 * @property {SampleSummary} [gpuMs] GPU time, where the browser has timer queries.
 * @property {Record<string, SampleSummary>} [gpuStagesMs] Per stage; they sum to gpuMs.
 * @property {SampleSummary} [perPixelEvalMs]
 * @property {'gpu' | 'cpu' | 'mixed' | null} [perPixelEvalPath]
 * @property {number[]} [feedbackBits] What the engine reported, if it did.
 * @property {string} [error] The preset did not run; the summaries are absent.
 */

/**
 * @typedef {object} BenchmarkDevice
 * @property {'integrated' | 'discrete' | 'apple' | 'mobile' | 'software' | 'unknown'} class
 * @property {string} vendor Lower case: intel, amd, nvidia, apple, qualcomm, arm, ... or unknown.
 * @property {string} [architecture] WebGPU's adapter architecture (`gen-12lp`, `ampere`), if any.
 * @property {boolean} software
 */

/**
 * @typedef {object} BenchmarkEnvironment
 * @property {BenchmarkDevice} device
 * @property {string} platform windows, macos, linux, android, ios, chromeos or unknown.
 * @property {string} browser Family and major version only, e.g. `chrome 131`.
 * @property {number} cores navigator.hardwareConcurrency.
 * @property {number} refreshHz The display's frame rate as the page measured it, rounded.
 * @property {{ width: number, height: number, devicePixelRatio: number }} screen CSS pixels.
 * @property {boolean} webgpu Whether the browser has a WebGPU adapter.
 * @property {boolean} gpuTimerWebgl EXT_disjoint_timer_query_webgl2.
 * @property {boolean} gpuTimerWebgpu timestamp-query.
 * @property {string} bundle The WASM bundle version.
 */

/**
 * @typedef {object} BenchmarkProgress
 * @property {number} version
 * @property {string} startedAt ISO timestamp.
 * @property {number} frames Frames sampled per preset.
 * @property {number} warmupFrames Frames skipped after a preset loaded.
 * @property {BenchmarkGroup[]} groups
 * @property {BenchmarkPreset[]} presets
 * @property {BenchmarkEnvironment} environment
 * @property {Record<string, Record<string, BenchmarkCell>>} cells By group id, then preset id.
 * @property {Record<string, string>} skipped Group id to the reason it did not run.
 * @property {Record<string, number>} attempts Group id to the times the page started it.
 */

/**
 * @param {object} [options]
 * @param {ReadonlyArray<BenchmarkBackend>} [options.backends]
 * @param {ReadonlyArray<BenchmarkResolution>} [options.resolutions]
 * @param {ReadonlyArray<8 | 16>} [options.feedbackBits]
 * @returns {BenchmarkGroup[]} Backend outermost, so the bundle changes once.
 */
export function buildGroups({
    backends = BENCHMARK_BACKENDS,
    resolutions = BENCHMARK_RESOLUTIONS,
    feedbackBits = BENCHMARK_FEEDBACK_BITS,
} = {}) {
    /** @type {BenchmarkGroup[]} */
    const groups = [];
    for (const backend of backends) {
        for (const bits of feedbackBits) {
            for (const resolution of resolutions) {
                groups.push({
                    id: `${backend}-${resolution.id}-${bits}`,
                    backend,
                    resolution: resolution.id,
                    width: resolution.width,
                    height: resolution.height,
                    feedbackBits: bits,
                });
            }
        }
    }
    return groups;
}

/**
 * @param {object} fields
 * @param {BenchmarkGroup[]} fields.groups
 * @param {BenchmarkEnvironment} fields.environment
 * @param {ReadonlyArray<BenchmarkPreset>} [fields.presets]
 * @param {number} [fields.frames]
 * @param {number} [fields.warmupFrames]
 * @param {string} [fields.startedAt]
 * @returns {BenchmarkProgress}
 */
export function createProgress({
    groups,
    environment,
    presets = BENCHMARK_PRESETS,
    frames = 600,
    warmupFrames = 120,
    startedAt = new Date().toISOString(),
}) {
    return {
        version: BENCHMARK_PROGRESS_VERSION,
        startedAt,
        frames,
        warmupFrames,
        groups: groups.map((group) => ({ ...group })),
        presets: presets.map((preset) => ({ ...preset })),
        environment,
        cells: {},
        skipped: {},
        attempts: {},
    };
}

/**
 * Stored progress, or null for anything that is not one: sessionStorage is
 * shared with whatever else the origin serves, and an old page version may
 * have left a different shape behind.
 *
 * @param {string | null | undefined} json
 * @returns {BenchmarkProgress | null}
 */
export function parseProgress(json) {
    if (!json) return null;
    /** @type {unknown} */
    let value;
    try {
        value = JSON.parse(json);
    } catch {
        return null;
    }
    if (!value || typeof value !== 'object') return null;
    const progress = /** @type {Partial<BenchmarkProgress>} */ (value);
    const isRecord = (/** @type {unknown} */ entry) => !!entry && typeof entry === 'object' && !Array.isArray(entry);
    if (
        progress.version !== BENCHMARK_PROGRESS_VERSION ||
        !Array.isArray(progress.groups) ||
        !Array.isArray(progress.presets) ||
        !isRecord(progress.cells) ||
        !isRecord(progress.skipped) ||
        !isRecord(progress.attempts) ||
        !isRecord(progress.environment) ||
        typeof progress.frames !== 'number' ||
        typeof progress.warmupFrames !== 'number'
    ) {
        return null;
    }
    const groupsValid = progress.groups.every(
        (group) =>
            isRecord(group) &&
            typeof group.id === 'string' &&
            (group.backend === 'webgl' || group.backend === 'webgpu') &&
            Number.isInteger(group.width) &&
            Number.isInteger(group.height) &&
            group.width > 0 &&
            group.height > 0 &&
            (group.feedbackBits === 8 || group.feedbackBits === 16)
    );
    const presetsValid = progress.presets.every(
        (preset) => isRecord(preset) && typeof preset.id === 'string' && /^[\w.-]+\.milk$/.test(String(preset.file))
    );
    return groupsValid && presetsValid ? /** @type {BenchmarkProgress} */ (progress) : null;
}

/**
 * @param {BenchmarkProgress} progress
 * @param {BenchmarkGroup} group
 * @returns {BenchmarkPreset[]} The presets of the group that have no result yet.
 */
export function pendingPresets(progress, group) {
    if (progress.skipped[group.id]) return [];
    const done = progress.cells[group.id] ?? {};
    return progress.presets.filter((preset) => !done[preset.id]);
}

/**
 * @param {BenchmarkProgress} progress
 * @returns {BenchmarkGroup | null} The first group with work left, or null when the run is complete.
 */
export function nextGroup(progress) {
    return progress.groups.find((group) => pendingPresets(progress, group).length > 0) ?? null;
}

/**
 * Counts a start of `groupId`. A group the page already started
 * MAX_GROUP_ATTEMPTS times without finishing took the page down each time, so
 * it is skipped instead of looping.
 *
 * @param {BenchmarkProgress} progress
 * @param {string} groupId
 * @returns {BenchmarkProgress}
 */
export function beginGroup(progress, groupId) {
    const attempts = (progress.attempts[groupId] ?? 0) + 1;
    const next = { ...progress, attempts: { ...progress.attempts, [groupId]: attempts } };
    if (attempts > MAX_GROUP_ATTEMPTS) {
        return skipGroup(next, groupId, `the page reloaded ${MAX_GROUP_ATTEMPTS} times while running it`);
    }
    return next;
}

/**
 * @param {BenchmarkProgress} progress
 * @param {string} groupId
 * @param {string} presetId
 * @param {BenchmarkCell} cell
 * @returns {BenchmarkProgress}
 */
export function recordCell(progress, groupId, presetId, cell) {
    return {
        ...progress,
        cells: { ...progress.cells, [groupId]: { ...(progress.cells[groupId] ?? {}), [presetId]: cell } },
    };
}

/**
 * @param {BenchmarkProgress} progress
 * @param {string} groupId
 * @param {string} reason
 * @returns {BenchmarkProgress}
 */
export function skipGroup(progress, groupId, reason) {
    return { ...progress, skipped: { ...progress.skipped, [groupId]: reason } };
}

/**
 * Skips every group of `backend` that has not run: it turned out not to exist
 * here, and each group would only find that out again after a reload.
 *
 * @param {BenchmarkProgress} progress
 * @param {BenchmarkBackend} backend
 * @param {string} reason
 * @returns {BenchmarkProgress}
 */
export function skipBackend(progress, backend, reason) {
    let next = progress;
    for (const group of progress.groups) {
        if (group.backend === backend && pendingPresets(next, group).length > 0) {
            next = skipGroup(next, group.id, reason);
        }
    }
    return next;
}

/**
 * @param {BenchmarkProgress} progress
 * @returns {{ done: number, total: number }} In presets run or skipped.
 */
export function progressCount(progress) {
    const perGroup = progress.presets.length;
    let done = 0;
    for (const group of progress.groups) {
        done += progress.skipped[group.id] ? perGroup : perGroup - pendingPresets(progress, group).length;
    }
    return { done, total: progress.groups.length * perGroup };
}

/**
 * Nearest-rank percentiles, like tests/wasm-smoke/lib/frame-budget.mjs: a
 * reported p95 is a frame that happened.
 *
 * @param {ReadonlyArray<number>} values
 * @returns {SampleSummary}
 */
export function summarizeSamples(values) {
    const sorted = values.filter((value) => typeof value === 'number' && Number.isFinite(value)).sort((a, b) => a - b);
    if (sorted.length === 0) {
        return { count: 0, mean: 0, min: 0, p50: 0, p95: 0, p99: 0, max: 0 };
    }
    const rank = (/** @type {number} */ p) =>
        sorted[Math.min(sorted.length - 1, Math.max(0, Math.ceil(p * sorted.length) - 1))];
    return {
        count: sorted.length,
        mean: sorted.reduce((a, b) => a + b, 0) / sorted.length,
        min: sorted[0],
        p50: rank(0.5),
        p95: rank(0.95),
        p99: rank(0.99),
        max: sorted[sorted.length - 1],
    };
}

/** The stats keys of the GPU stages and the record's name for each. */
export const GPU_STAGE_KEYS = Object.freeze({
    gpuWarpMs: 'warp',
    gpuBlurMs: 'blur',
    gpuShapesMs: 'shapes',
    gpuCopyMs: 'copy',
    gpuCompositeMs: 'composite',
    gpuPresentMs: 'present',
    gpuOtherMs: 'other',
});

/**
 * Collects the frames of one preset. `add()` takes each perf frame with the
 * time it arrived; `finish()` gives the cell.
 *
 * @returns {{
 *   add: (stats: Record<string, unknown>, now: number) => number,
 *   reset: () => void,
 *   finish: () => BenchmarkCell,
 * }} `add` returns the frames collected so far.
 */
export function createCellCollector() {
    /** @type {number[]} */
    let frameMs = [];
    /** @type {number[]} */
    let intervalMs = [];
    /** @type {number[]} */
    let gpuMs = [];
    /** @type {number[]} */
    let perPixelEvalMs = [];
    /** @type {Record<string, number[]>} */
    let stages = {};
    /** @type {Set<string>} */
    let paths = new Set();
    /** @type {Set<number>} */
    let bits = new Set();
    /** @type {number | null} */
    let last = null;

    const reset = () => {
        frameMs = [];
        intervalMs = [];
        gpuMs = [];
        perPixelEvalMs = [];
        stages = {};
        paths = new Set();
        bits = new Set();
        last = null;
    };
    const number = (/** @type {unknown} */ value) => (typeof value === 'number' && value >= 0 ? value : null);

    return {
        add(stats, now) {
            const total = number(stats.totalMs);
            if (total !== null) frameMs.push(total);
            if (last !== null) intervalMs.push(now - last);
            last = now;
            const perPixel = number(stats.perPixelEvalMs);
            if (perPixel !== null) perPixelEvalMs.push(perPixel);
            if (stats.perPixelEvalPath === 'gpu' || stats.perPixelEvalPath === 'cpu') paths.add(stats.perPixelEvalPath);
            if (typeof stats.feedbackBits === 'number' && stats.feedbackBits > 0) bits.add(stats.feedbackBits);
            // A GPU result arrives a frame or two late and repeats until the next one.
            if (stats.gpuFresh !== false) {
                const gpu = number(stats.gpuMs);
                if (gpu !== null) {
                    gpuMs.push(gpu);
                    for (const [key, stage] of Object.entries(GPU_STAGE_KEYS)) {
                        const value = number(stats[key]);
                        if (value !== null) (stages[stage] ??= []).push(value);
                    }
                }
            }
            return frameMs.length;
        },
        reset,
        finish() {
            /** @type {BenchmarkCell} */
            const cell = {
                frameMs: summarizeSamples(frameMs),
                intervalMs: summarizeSamples(intervalMs),
                droppedFrames: intervalMs.filter((value) => value > DROPPED_FRAME_MS).length,
                perPixelEvalPath: paths.size === 0 ? null : paths.size > 1 ? 'mixed' : paths.has('gpu') ? 'gpu' : 'cpu',
                feedbackBits: [...bits].sort((a, b) => a - b),
            };
            if (perPixelEvalMs.length > 0) cell.perPixelEvalMs = summarizeSamples(perPixelEvalMs);
            if (gpuMs.length > 0) {
                cell.gpuMs = summarizeSamples(gpuMs);
                cell.gpuStagesMs = Object.fromEntries(
                    Object.entries(stages).map(([stage, values]) => [stage, summarizeSamples(values)])
                );
            }
            return cell;
        },
    };
}

const SOFTWARE_RENDERER = /swiftshader|llvmpipe|lavapipe|softpipe|software|basic render|warp\b/i;

/**
 * The class of GPU a renderer string names, without the string. A record says
 * "integrated Intel", not which laptop it came from.
 *
 * @param {object} info
 * @param {string} [info.renderer] WEBGL_debug_renderer_info's renderer.
 * @param {string} [info.vendor] Its vendor, or WebGPU's adapter vendor.
 * @param {string} [info.architecture] WebGPU's adapter architecture.
 * @param {string} [info.description] WebGPU's adapter description.
 * @param {boolean} [info.fallbackAdapter] WebGPU's isFallbackAdapter.
 * @param {boolean} [info.mobile] The platform is a phone or tablet.
 * @returns {BenchmarkDevice}
 */
export function classifyAdapter({
    renderer = '',
    vendor = '',
    architecture = '',
    description = '',
    fallbackAdapter = false,
    mobile = false,
}) {
    const text = `${vendor} ${renderer} ${description}`.toLowerCase();
    const software = fallbackAdapter || SOFTWARE_RENDERER.test(text);
    /** @type {Array<[RegExp, string]>} */
    const vendors = [
        [/apple/, 'apple'],
        [/nvidia|geforce|quadro|\brtx\b|\bgtx\b/, 'nvidia'],
        [/\bamd\b|\bati\b|radeon/, 'amd'],
        [/intel/, 'intel'],
        [/qualcomm|adreno/, 'qualcomm'],
        [/\barm\b|mali/, 'arm'],
        [/imagination|powervr/, 'imagination'],
        [/samsung|xclipse/, 'samsung'],
        [/google|swiftshader/, 'google'],
        [/mesa|llvmpipe/, 'mesa'],
        [/microsoft/, 'microsoft'],
    ];
    const vendorName = vendors.find(([pattern]) => pattern.test(text))?.[1] ?? 'unknown';

    /** @type {BenchmarkDevice['class']} */
    let deviceClass = 'unknown';
    if (software) deviceClass = 'software';
    else if (vendorName === 'apple') deviceClass = mobile ? 'mobile' : 'apple';
    else if (mobile || ['qualcomm', 'arm', 'imagination', 'samsung'].includes(vendorName)) deviceClass = 'mobile';
    else if (vendorName === 'nvidia') deviceClass = 'discrete';
    else if (vendorName === 'intel')
        deviceClass = /\barc\b/.test(text) && !/arc\(tm\) graphics|arc graphics/.test(text) ? 'discrete' : 'integrated';
    else if (vendorName === 'amd') {
        // Radeon RX / Pro cards are discrete; "Radeon Graphics", Vega and the numbered "Radeon 780M" are in the CPU.
        deviceClass = /radeon (rx|pro)\b|firepro/.test(text) ? 'discrete' : 'integrated';
    }

    /** @type {BenchmarkDevice} */
    const device = { class: deviceClass, vendor: vendorName, software };
    const cleaned = architecture
        .toLowerCase()
        .replace(/[^a-z0-9-]/g, '')
        .slice(0, 32);
    if (cleaned) device.architecture = cleaned;
    return device;
}

/**
 * The operating system and browser family of a user agent, and nothing else of it.
 *
 * @param {string} userAgent
 * @returns {{ platform: string, browser: string, mobile: boolean }}
 */
export function describeUserAgent(userAgent) {
    const ua = userAgent || '';
    let platform = 'unknown';
    if (/android/i.test(ua)) platform = 'android';
    else if (/iphone|ipad|ipod/i.test(ua)) platform = 'ios';
    else if (/cros/i.test(ua)) platform = 'chromeos';
    else if (/windows/i.test(ua)) platform = 'windows';
    else if (/mac os x|macintosh/i.test(ua)) platform = 'macos';
    else if (/linux|x11/i.test(ua)) platform = 'linux';

    /** @type {Array<[RegExp, string]>} */
    const browsers = [
        [/edg(?:e|a|ios)?\/(\d+)/i, 'edge'],
        [/opr\/(\d+)/i, 'opera'],
        [/firefox\/(\d+)/i, 'firefox'],
        [/(?:chrome|crios)\/(\d+)/i, 'chrome'],
        [/version\/(\d+)[.\d]* (?:mobile\/\w+ )?safari/i, 'safari'],
    ];
    let browser = 'unknown';
    for (const [pattern, name] of browsers) {
        const match = pattern.exec(ua);
        if (match) {
            browser = `${name} ${match[1]}`;
            break;
        }
    }
    return { platform, browser, mobile: platform === 'android' || platform === 'ios' };
}

/**
 * @param {BenchmarkGroup} group
 * @param {BenchmarkPreset} preset
 * @returns {string} The record's key of one run: unique in a record, the same in every record.
 */
export function cellKey(group, preset) {
    return `${preset.file} @ ${group.backend} ${group.resolution} ${group.feedbackBits}-bit`;
}

/**
 * @param {BenchmarkDevice} device
 * @returns {string}
 */
export function describeDevice(device) {
    return [device.class, device.vendor, device.architecture ? `(${device.architecture})` : '']
        .filter(Boolean)
        .join(' ');
}

/**
 * The record of a run, complete or not: a `projectm.frame-budget/1` whose
 * presets are the matrix's runs. tests/wasm-smoke/lib/frame-budget.mjs and
 * scripts/compare_frame_budget.mjs read it.
 *
 * @param {BenchmarkProgress} progress
 * @param {{ capturedAt?: string }} [options]
 */
export function buildRecord(progress, { capturedAt = new Date().toISOString() } = {}) {
    const environment = progress.environment;
    /** @type {Array<Record<string, unknown>>} */
    const presets = [];
    /** @type {Array<{ run: string, reason: string }>} */
    const failed = [];
    for (const group of progress.groups) {
        for (const preset of progress.presets) {
            const cell = progress.cells[group.id]?.[preset.id];
            if (!cell) continue;
            if (cell.error) {
                failed.push({ run: cellKey(group, preset), reason: cell.error });
                continue;
            }
            const frames = cell.intervalMs.count;
            presets.push({
                preset: cellKey(group, preset),
                file: preset.file,
                label: `${preset.label}, ${group.backend} ${group.resolution} ${group.feedbackBits}-bit`,
                category: preset.category,
                mode: 'steady',
                backend: group.backend,
                resolution: group.resolution,
                width: group.width,
                height: group.height,
                feedbackBits: group.feedbackBits,
                frameMs: cell.frameMs,
                intervalMs: cell.intervalMs,
                droppedFrames: cell.droppedFrames,
                droppedShare: frames > 0 ? cell.droppedFrames / frames : 0,
                ...(cell.gpuMs ? { gpuMs: cell.gpuMs, gpuStagesMs: cell.gpuStagesMs ?? {} } : {}),
                ...(cell.perPixelEvalMs ? { perPixelEvalMs: cell.perPixelEvalMs } : {}),
                perPixelEvalPath: cell.perPixelEvalPath ?? null,
                governorTier: 0,
            });
        }
    }
    return {
        schema: BENCHMARK_SCHEMA,
        capturedAt,
        softwareGl: environment.device.software,
        // The page cannot know a git commit; the bundle version is what it runs.
        commit: `bundle-${environment.bundle}`,
        runner: `browser:${describeDevice(environment.device)}`,
        gpu: describeDevice(environment.device),
        source: {
            page: 'projectm-benchmark',
            startedAt: progress.startedAt,
            framesPerPreset: progress.frames,
            warmupFrames: progress.warmupFrames,
            droppedFrameMs: DROPPED_FRAME_MS,
            governor: false,
            meshQuality: 'high',
            topology: 'main',
            audio: 'synthetic',
            environment,
        },
        presets,
        skipped: Object.entries(progress.skipped).map(([group, reason]) => ({ group, reason })),
        failed,
    };
}

/**
 * @typedef {object} RecordRun
 * @property {string} preset
 * @property {string} file
 * @property {BenchmarkBackend} backend
 * @property {string} resolution
 * @property {number} width
 * @property {number} height
 * @property {number} feedbackBits
 * @property {SampleSummary} frameMs
 * @property {SampleSummary} intervalMs
 * @property {number} droppedShare
 * @property {SampleSummary} [gpuMs]
 */

/**
 * @param {RecordRun} run
 * @returns {boolean} Whether the run kept its frame rate.
 */
export function runPasses(run) {
    return run.intervalMs.count > 0 && run.droppedShare <= PASS_DROPPED_SHARE && run.intervalMs.p95 <= DROPPED_FRAME_MS;
}

/**
 * What a frame cost: CPU time plus GPU time where it was measured. Frame
 * intervals cannot rank two backends that both keep up, because the display
 * rounds them to its refresh.
 *
 * @param {RecordRun} run
 * @returns {number}
 */
function runCost(run) {
    return run.frameMs.p50 + (run.gpuMs && run.gpuMs.count > 0 ? run.gpuMs.p50 : 0);
}

/**
 * @typedef {object} Recommendation
 * @property {BenchmarkBackend} gpu
 * @property {number} maxDpr The devicePixelRatio cap, 0 for none.
 * @property {'high' | 'low'} meshQuality The governor starts on tier 0 with `high`, tier 1 with `low`.
 * @property {string[]} reasons One sentence per decision, for the page to show.
 */

/** WebGPU has to be this much cheaper than WebGL 2 to be recommended: it is the newer path. */
export const WEBGPU_MARGIN = 0.1;

/**
 * The settings "Optimise for this device" stores, from a record's 8-bit runs
 * (the default precision). Null when the record has no usable run.
 *
 * - Backend: the one that keeps its frame rate in more runs; between equals,
 *   WebGPU only when its frames cost at least WEBGPU_MARGIN less.
 * - DPR cap: the largest canvas on which every preset kept its frame rate,
 *   as a share of this screen's pixels.
 * - Starting tier: 1 when not even 1080p held, else 0.
 *
 * @param {{ softwareGl?: boolean, presets?: unknown[] }} record
 * @param {{ width: number, height: number, devicePixelRatio: number }} screen CSS pixels and the device's ratio.
 * @returns {Recommendation | null}
 */
export function recommendSettings(record, screen) {
    const runs = /** @type {RecordRun[]} */ (record.presets ?? []).filter(
        (run) => run && run.feedbackBits === 8 && run.intervalMs && run.frameMs
    );
    if (runs.length === 0) return null;
    /** @type {string[]} */
    const reasons = [];
    if (record.softwareGl) {
        reasons.push('This browser draws without a GPU, so these numbers say little about the device.');
    }

    /** @type {Record<string, RecordRun[]>} */
    const byBackend = {};
    for (const run of runs) (byBackend[run.backend] ??= []).push(run);
    const webgl = byBackend.webgl ?? [];
    const webgpu = byBackend.webgpu ?? [];

    /** @type {BenchmarkBackend} */
    let gpu = 'webgl';
    if (webgl.length === 0 && webgpu.length > 0) {
        gpu = 'webgpu';
        reasons.push('Only WebGPU ran.');
    } else if (webgpu.length > 0) {
        // Compared on the runs both have, or a backend that skipped 4K would look better for it.
        const keyOf = (/** @type {RecordRun} */ run) => `${run.file}|${run.resolution}`;
        const gpuByKey = new Map(webgpu.map((run) => [keyOf(run), run]));
        const pairs = webgl.flatMap((run) => {
            const other = gpuByKey.get(keyOf(run));
            return other ? [/** @type {[RecordRun, RecordRun]} */ ([run, other])] : [];
        });
        if (pairs.length === 0) {
            reasons.push('WebGL 2 and WebGPU have no run in common to compare.');
        } else {
            const passed = (/** @type {0 | 1} */ index) => pairs.filter((pair) => runPasses(pair[index])).length;
            const cost = (/** @type {0 | 1} */ index) => pairs.reduce((sum, pair) => sum + runCost(pair[index]), 0);
            const [glPassed, gpuPassed] = [passed(0), passed(1)];
            const [glCost, gpuCost] = [cost(0), cost(1)];
            const timed = pairs.every((pair) => (pair[0].gpuMs?.count ?? 0) > 0 && (pair[1].gpuMs?.count ?? 0) > 0);
            if (gpuPassed > glPassed) {
                gpu = 'webgpu';
                reasons.push(
                    `WebGPU kept its frame rate in ${gpuPassed} of ${pairs.length} runs, WebGL 2 in ${glPassed}.`
                );
            } else if (gpuPassed < glPassed) {
                reasons.push(
                    `WebGL 2 kept its frame rate in ${glPassed} of ${pairs.length} runs, WebGPU in ${gpuPassed}.`
                );
            } else if (!timed) {
                reasons.push(
                    'Both kept their frame rate equally often, and the browser does not time the GPU on both, so WebGL 2 stays.'
                );
            } else if (gpuCost < glCost * (1 - WEBGPU_MARGIN)) {
                gpu = 'webgpu';
                reasons.push(`WebGPU frames cost ${Math.round((1 - gpuCost / glCost) * 100)}% less CPU and GPU time.`);
            } else {
                reasons.push(`WebGPU is not at least ${WEBGPU_MARGIN * 100}% cheaper here, so WebGL 2 stays.`);
            }
        }
    } else {
        reasons.push('WebGPU did not run in this browser.');
    }

    const chosen = byBackend[gpu] ?? [];
    /** @type {Map<string, RecordRun[]>} */
    const byResolution = new Map();
    for (const run of chosen) byResolution.set(run.resolution, [...(byResolution.get(run.resolution) ?? []), run]);
    const sizes = [...byResolution.values()]
        .map((list) => ({
            pixels: list[0].width * list[0].height,
            resolution: list[0].resolution,
            ok: list.every(runPasses),
        }))
        .sort((a, b) => a.pixels - b.pixels);
    // The largest size that held with every smaller one: a size that fails ends the search.
    let best = null;
    for (const size of sizes) {
        if (!size.ok) break;
        best = size;
    }

    const cssPixels = Math.max(1, screen.width * screen.height);
    const deviceDpr = screen.devicePixelRatio || 1;
    const capFor = (/** @type {number} */ pixels) => Math.max(0.5, Math.floor(Math.sqrt(pixels / cssPixels) * 20) / 20);
    let maxDpr = 0;
    /** @type {'high' | 'low'} */
    let meshQuality = 'high';
    if (!best) {
        const smallest = sizes[0];
        const cap = capFor(smallest.pixels);
        maxDpr = cap < deviceDpr ? cap : 0;
        meshQuality = 'low';
        reasons.push(
            `Frames were dropped even at ${smallest.resolution}: start on quality tier 1 and let the governor take it from there.`
        );
    } else {
        const cap = capFor(best.pixels);
        const largest = sizes[sizes.length - 1];
        if (best === largest && cap >= deviceDpr) {
            reasons.push(`Every preset kept its frame rate up to ${best.resolution}: no resolution cap.`);
        } else if (cap < deviceDpr) {
            maxDpr = cap;
            reasons.push(
                `Every preset kept its frame rate up to ${best.resolution}, so the canvas is capped at ${cap}x of this screen's CSS size.`
            );
        } else {
            reasons.push(
                `Every preset kept its frame rate up to ${best.resolution}, which is more than this screen shows.`
            );
        }
    }
    return { gpu, maxDpr, meshQuality, reasons };
}

/**
 * The localStorage keys "Optimise for this device" writes, which are the
 * storage keys of `?gpu=`, `?maxDpr=` and `?meshQuality=` (projectm-params.ts).
 *
 * @param {Recommendation} recommendation
 * @returns {Record<string, string | null>} null: remove the key.
 */
export function recommendationStorage(recommendation) {
    return {
        gpu: recommendation.gpu,
        maxDpr: recommendation.maxDpr > 0 ? String(recommendation.maxDpr) : null,
        meshQuality: recommendation.meshQuality,
    };
}
