// @ts-check
// projectm-benchmark.js
//
// html/projectm-benchmark.html: measures this device. It runs a fixed set of
// presets on every backend, canvas size and feedback precision, one engine per
// combination with a page reload between them, and ends with a
// `projectm.frame-budget/1` record to copy or download. Nothing is uploaded.
//
// The bookkeeping (matrix, progress, record, recommendation) is
// projectm-benchmark-suite.js; this file is the part that needs a page.
// docs/GRAPHICS_BENCHMARK_HARNESS.md "The benchmark page" has the method.

import { ProjectMContext } from './projectm-context.js';
import { createLogger } from './projectm-log.js';
import { backendOf } from './projectm-perf.js';
import { fetchPresetBytes, presetUrlTarget } from './projectm-presets.js';
import { feedPcmToModule, generateDeterministicBlock } from './projectm-synthetic-audio.js';
import { PROJECTM_WASM_VERSION } from './projectm-wasm-version.js';
import { findWebGpuAdapter } from './projectm-webgpu.js';
import {
    BENCHMARK_BACKENDS,
    BENCHMARK_FEEDBACK_BITS,
    BENCHMARK_PRESETS,
    BENCHMARK_RESOLUTIONS,
    BENCHMARK_STORAGE_KEY,
    beginGroup,
    buildGroups,
    buildRecord,
    classifyAdapter,
    createCellCollector,
    createProgress,
    describeDevice,
    describeUserAgent,
    nextGroup,
    parseProgress,
    pendingPresets,
    progressCount,
    recommendSettings,
    recommendationStorage,
    recordCell,
    runPasses,
    skipBackend,
    skipGroup,
} from './projectm-benchmark-suite.js';

/**
 * @typedef {import('./projectm-benchmark-suite.js').BenchmarkProgress} BenchmarkProgress
 * @typedef {import('./projectm-benchmark-suite.js').BenchmarkGroup} BenchmarkGroup
 * @typedef {import('./projectm-benchmark-suite.js').BenchmarkPreset} BenchmarkPreset
 * @typedef {import('./projectm-benchmark-suite.js').BenchmarkCell} BenchmarkCell
 * @typedef {import('./projectm-benchmark-suite.js').BenchmarkEnvironment} BenchmarkEnvironment
 * @typedef {import('./projectm-benchmark-suite.js').BenchmarkBackend} BenchmarkBackend
 */

const logger = createLogger('benchmark');

/**
 * What a test puts in `window.__projectMBenchmark` before the page loads (like
 * `__projectMCaptureMode`): bundles that are not deployed, a preset directory, a smaller matrix.
 *
 * @typedef {object} BenchmarkOverrides
 * @property {string} [wasmScriptUrl]
 * @property {string} [webgpuWasmScriptUrl]
 * @property {string[]} [presetBases]
 * @property {number} [frames]
 * @property {number} [warmupFrames]
 * @property {import('./projectm-benchmark-suite.js').BenchmarkResolution[]} [resolutions] Replaces the checked sizes.
 */

/** Where the preset set is, by layout: the deployed site, then a checkout served from its root. */
const PRESET_BASES = ['./custom_milk_fixed/', '../presets/custom/'];

/** A preset that has not produced its frames after this long is recorded as failed. */
const PRESET_TIMEOUT_MS = 120000;

/** Frames are only sampled once the preset has been on screen this long. */
const WARMUP_MIN_MS = 1000;

/**
 * @param {Storage | null} storage
 * @returns {BenchmarkProgress | null}
 */
function loadProgress(storage) {
    try {
        return parseProgress(storage?.getItem(BENCHMARK_STORAGE_KEY));
    } catch {
        return null; // storage blocked
    }
}

/**
 * @param {Storage | null} storage
 * @param {BenchmarkProgress | null} progress
 */
function saveProgress(storage, progress) {
    try {
        if (progress) storage?.setItem(BENCHMARK_STORAGE_KEY, JSON.stringify(progress));
        else storage?.removeItem(BENCHMARK_STORAGE_KEY);
    } catch (error) {
        logger.warn('could not store progress; a reload will start over:', error);
    }
}

/**
 * The display's frame rate: the median of a second of animation frames.
 *
 * @param {Window} windowRef
 * @returns {Promise<number>}
 */
function measureRefreshHz(windowRef) {
    return new Promise((resolve) => {
        /** @type {number[]} */
        const intervals = [];
        let last = 0;
        const tick = (/** @type {number} */ now) => {
            if (last) intervals.push(now - last);
            last = now;
            if (intervals.length < 60) {
                windowRef.requestAnimationFrame(tick);
                return;
            }
            intervals.sort((a, b) => a - b);
            resolve(Math.round(1000 / intervals[30]));
        };
        windowRef.requestAnimationFrame(tick);
    });
}

/**
 * What this browser draws with, reduced to a class (classifyAdapter()): the
 * renderer string itself never leaves this function.
 *
 * @param {Document} documentRef
 * @param {Window} windowRef
 * @returns {Promise<BenchmarkEnvironment>}
 */
async function detectEnvironment(documentRef, windowRef) {
    const agent = describeUserAgent(windowRef.navigator.userAgent);
    let renderer = '';
    let vendor = '';
    let gpuTimerWebgl = false;
    const probe = documentRef.createElement('canvas');
    const gl = probe.getContext('webgl2');
    if (gl) {
        const info = gl.getExtension('WEBGL_debug_renderer_info');
        renderer = String(
            (info && gl.getParameter(info.UNMASKED_RENDERER_WEBGL)) || gl.getParameter(gl.RENDERER) || ''
        );
        vendor = String((info && gl.getParameter(info.UNMASKED_VENDOR_WEBGL)) || gl.getParameter(gl.VENDOR) || '');
        gpuTimerWebgl = (gl.getSupportedExtensions() ?? []).includes('EXT_disjoint_timer_query_webgl2');
        gl.getExtension('WEBGL_lose_context')?.loseContext();
    }

    let architecture = '';
    let description = '';
    let fallbackAdapter = false;
    let gpuTimerWebgpu = false;
    const found = await findWebGpuAdapter(2);
    const webgpu = 'adapter' in found;
    if ('adapter' in found) {
        const adapter =
            /** @type {typeof found.adapter & { info?: Record<string, unknown>, isFallbackAdapter?: boolean }} */ (
                found.adapter
            );
        gpuTimerWebgpu = adapter.features.has('timestamp-query');
        architecture = String(adapter.info?.architecture ?? '');
        description = `${String(adapter.info?.vendor ?? '')} ${String(adapter.info?.description ?? '')}`;
        fallbackAdapter = adapter.isFallbackAdapter === true || adapter.info?.isFallbackAdapter === true;
    }

    return {
        device: classifyAdapter({
            renderer,
            vendor,
            architecture,
            description,
            // Without WebGL there is only the WebGPU adapter to go by.
            fallbackAdapter: fallbackAdapter && !renderer,
            mobile: agent.mobile,
        }),
        platform: agent.platform,
        browser: agent.browser,
        cores: windowRef.navigator.hardwareConcurrency || 1,
        refreshHz: await measureRefreshHz(windowRef),
        screen: {
            width: windowRef.screen.width,
            height: windowRef.screen.height,
            devicePixelRatio: windowRef.devicePixelRatio || 1,
        },
        webgpu,
        gpuTimerWebgl,
        gpuTimerWebgpu,
        bundle: PROJECTM_WASM_VERSION,
    };
}

/**
 * @param {string} file
 * @param {string[]} [bases]
 * @returns {Promise<Uint8Array>}
 */
async function fetchBenchmarkPreset(file, bases = PRESET_BASES) {
    /** @type {unknown} */
    let lastError = null;
    for (const base of bases) {
        try {
            return await fetchPresetBytes(new URL(base + file, import.meta.url).href);
        } catch (error) {
            lastError = error;
        }
    }
    throw lastError instanceof Error ? lastError : new Error(`Preset not found: ${file}`);
}

/**
 * Feeds the engine one deterministic block of audio per animation frame, so
 * every run hears the same thing.
 *
 * @param {Window} windowRef
 * @param {() => unknown} getModule
 * @returns {() => void} Stops the feed.
 */
function startAudio(windowRef, getModule) {
    let frame = 0;
    let handle = 0;
    const tick = () => {
        const module = getModule();
        if (module) {
            try {
                feedPcmToModule(/** @type {any} */ (module), generateDeterministicBlock(frame), 1);
            } catch (error) {
                logger.warn('synthetic audio stopped:', error);
                return;
            }
            frame += 1;
        }
        handle = windowRef.requestAnimationFrame(tick);
    };
    handle = windowRef.requestAnimationFrame(tick);
    return () => windowRef.cancelAnimationFrame(handle);
}

/**
 * Runs one preset on a started context and measures it.
 *
 * @param {object} run
 * @param {ProjectMContext} run.context
 * @param {BenchmarkPreset} run.preset
 * @param {number} run.frames
 * @param {number} run.warmupFrames
 * @param {Document} run.documentRef
 * @param {Window} run.windowRef
 * @param {(collected: number) => void} run.onFrame
 * @param {string[]} [run.presetBases]
 * @returns {Promise<BenchmarkCell>}
 */
async function measurePreset({ context, preset, frames, warmupFrames, documentRef, windowRef, onFrame, presetBases }) {
    const transport = context.transport;
    if (!transport) throw new Error('the engine is gone');
    const bytes = await fetchBenchmarkPreset(preset.file, presetBases);
    // A hard cut: a blend would measure two presets at once.
    transport.writePreset(presetUrlTarget(preset.file).vfsPath, bytes, 'load-hard');

    const collector = createCellCollector();
    return new Promise((resolve, reject) => {
        const loadedAt = windowRef.performance.now();
        let warm = 0;
        /** @type {() => void} */
        let stop = () => {};
        const timeout = windowRef.setTimeout(() => {
            stop();
            reject(new Error(`no ${frames} frames within ${PRESET_TIMEOUT_MS / 1000} s`));
        }, PRESET_TIMEOUT_MS);
        // A hidden tab gets no animation frames worth measuring: what was collected is dropped
        // and the preset starts over when the tab is back.
        const onVisibility = () => {
            if (documentRef.hidden) {
                warm = 0;
                collector.reset();
                onFrame(0);
            }
        };
        documentRef.addEventListener('visibilitychange', onVisibility);
        const unsubscribe = transport.onPerfFrame((stats) => {
            if (documentRef.hidden) return;
            const now = windowRef.performance.now();
            // Frames that still show the previous preset while this one's shaders link do not count.
            if (stats.shaderLinkPending) {
                warm = 0;
                return;
            }
            if (warm < warmupFrames || now - loadedAt < WARMUP_MIN_MS) {
                warm += 1;
                return;
            }
            const collected = collector.add(
                /** @type {Record<string, unknown>} */ (/** @type {unknown} */ (stats)),
                now
            );
            onFrame(collected);
            if (collected >= frames) {
                stop();
                resolve(collector.finish());
            }
        });
        stop = () => {
            windowRef.clearTimeout(timeout);
            documentRef.removeEventListener('visibilitychange', onVisibility);
            unsubscribe();
        };
    });
}

/**
 * @param {Document} documentRef
 * @param {string} tag
 * @param {string} [text]
 * @param {string} [className]
 * @returns {HTMLElement}
 */
function element(documentRef, tag, text, className) {
    const node = documentRef.createElement(tag);
    if (text !== undefined) node.textContent = text;
    if (className) node.className = className;
    return node;
}

/** @param {number} value */
const ms = (value) => (value >= 100 ? value.toFixed(0) : value.toFixed(1));

/**
 * The result table: one row per preset and canvas size, one column group per backend and precision.
 *
 * @param {Document} documentRef
 * @param {ReturnType<typeof buildRecord>} record
 * @returns {HTMLElement}
 */
function renderResults(documentRef, record) {
    const runs = /** @type {Array<import('./projectm-benchmark-suite.js').RecordRun & { category: string }>} */ (
        /** @type {unknown} */ (record.presets)
    );
    const columns = [...new Set(runs.map((run) => `${run.backend} ${run.feedbackBits}-bit`))];
    const rows = [...new Set(runs.map((run) => `${run.file}|${run.resolution}`))];
    const table = element(documentRef, 'table');
    const head = element(documentRef, 'tr');
    head.append(element(documentRef, 'th', 'Preset'), element(documentRef, 'th', 'Size'));
    for (const column of columns) head.append(element(documentRef, 'th', column));
    table.append(head);
    for (const row of rows) {
        const [file, resolution] = row.split('|');
        const line = element(documentRef, 'tr');
        line.append(element(documentRef, 'td', file), element(documentRef, 'td', resolution));
        for (const column of columns) {
            const run = runs.find(
                (candidate) =>
                    candidate.file === file &&
                    candidate.resolution === resolution &&
                    `${candidate.backend} ${candidate.feedbackBits}-bit` === column
            );
            if (!run) {
                line.append(element(documentRef, 'td', '—'));
                continue;
            }
            const gpu = run.gpuMs && run.gpuMs.count > 0 ? `, GPU ${ms(run.gpuMs.p50)}` : '';
            const text = `${ms(run.intervalMs.p50)} / ${ms(run.intervalMs.p95)} / ${ms(run.intervalMs.p99)} ms, ${(run.droppedShare * 100).toFixed(1)}% dropped, CPU ${ms(run.frameMs.p50)}${gpu}`;
            line.append(element(documentRef, 'td', text, runPasses(run) ? 'pass' : 'fail'));
        }
        table.append(line);
    }
    return table;
}

/**
 * @param {Document} [documentRef]
 * @param {Window & typeof globalThis} [windowRef]
 * @returns {Promise<void>}
 */
export async function bootBenchmarkPage(documentRef = document, windowRef = window) {
    const byId = (/** @type {string} */ id) => /** @type {HTMLElement} */ (documentRef.getElementById(id));
    /** @type {BenchmarkOverrides} */
    const overrides = /** @type {{ __projectMBenchmark?: BenchmarkOverrides }} */ (windowRef).__projectMBenchmark ?? {};
    const setup = byId('setup');
    const running = byId('running');
    const results = byId('results');
    const status = byId('status');
    const stage = byId('stage');
    const container = byId('contain1');
    /** @type {Storage | null} */
    let session = null;
    /** @type {Storage | null} */
    let local = null;
    try {
        session = windowRef.sessionStorage;
        local = windowRef.localStorage;
    } catch {
        // Blocked: the run cannot survive a reload, which start() reports.
    }

    const show = (/** @type {HTMLElement} */ visible) => {
        for (const section of [setup, running, results]) section.hidden = section !== visible;
    };

    /** @param {BenchmarkProgress} progress */
    const showResults = (progress) => {
        show(results);
        stage.hidden = true;
        status.textContent = '';
        const record = buildRecord(progress);
        const json = JSON.stringify(record, null, 2);
        const device = describeDevice(progress.environment.device);
        byId('summary').textContent =
            `${device}, ${progress.environment.platform}, ${progress.environment.browser}, ${progress.environment.refreshHz} Hz. ` +
            `${record.presets.length} runs` +
            (record.skipped.length ? `, ${record.skipped.length} groups skipped` : '') +
            (record.failed.length ? `, ${record.failed.length} failed` : '') +
            '. Each cell: time between frames p50 / p95 / p99.';
        byId('table').replaceChildren(renderResults(documentRef, record));
        const notes = byId('notes');
        notes.replaceChildren(
            ...[
                ...record.skipped.map((entry) => `Skipped ${entry.group}: ${entry.reason}`),
                ...record.failed.map((entry) => `Failed ${entry.run}: ${entry.reason}`),
                ...(record.softwareGl
                    ? ['This browser draws without a GPU: the numbers are not a measurement of the device.']
                    : []),
            ].map((line) => element(documentRef, 'li', line))
        );
        /** @type {HTMLTextAreaElement} */ (byId('json')).value = json;

        byId('copy').onclick = () => {
            void windowRef.navigator.clipboard.writeText(json).then(
                () => (status.textContent = 'Copied.'),
                () => (status.textContent = 'Could not copy; select the text below instead.')
            );
        };
        byId('download').onclick = () => {
            const url = URL.createObjectURL(new Blob([json], { type: 'application/json' }));
            const link = documentRef.createElement('a');
            link.href = url;
            link.download = `projectm-benchmark-${device.replace(/[^a-z0-9]+/gi, '-')}-${record.capturedAt.slice(0, 10)}.json`;
            link.click();
            URL.revokeObjectURL(url);
        };

        const recommendation = recommendSettings(record, progress.environment.screen);
        const optimise = /** @type {HTMLButtonElement} */ (byId('optimise'));
        const advice = byId('advice');
        optimise.disabled = !recommendation;
        if (recommendation) {
            advice.replaceChildren(
                element(
                    documentRef,
                    'li',
                    `Would store: ${recommendation.gpu === 'webgpu' ? 'WebGPU' : 'WebGL 2'}, ` +
                        `${recommendation.maxDpr > 0 ? `canvas capped at ${recommendation.maxDpr}x` : 'no resolution cap'}, ` +
                        `starting on quality tier ${recommendation.meshQuality === 'low' ? 1 : 0}.`
                ),
                ...recommendation.reasons.map((reason) => element(documentRef, 'li', reason))
            );
            optimise.onclick = () => {
                try {
                    for (const [key, value] of Object.entries(recommendationStorage(recommendation))) {
                        if (value === null) local?.removeItem(key);
                        else local?.setItem(key, value);
                    }
                    status.textContent =
                        'Stored in this browser. The visualizer uses it from its next load; ?gpu=, ?maxDpr= and ?meshQuality= still override it.';
                } catch {
                    status.textContent = 'This browser does not let the page store settings.';
                }
            };
        } else {
            advice.replaceChildren(element(documentRef, 'li', 'No 8-bit run finished, so there is nothing to go by.'));
        }
        byId('forget').onclick = () => {
            try {
                for (const key of ['gpu', 'maxDpr', 'meshQuality']) local?.removeItem(key);
                status.textContent = 'Stored settings removed.';
            } catch {
                status.textContent = 'This browser does not let the page store settings.';
            }
        };
    };

    /** @param {BenchmarkProgress} progress */
    const updateStatus = (progress, text = '') => {
        const { done, total } = progressCount(progress);
        /** @type {HTMLProgressElement} */ (byId('bar')).max = total;
        /** @type {HTMLProgressElement} */ (byId('bar')).value = done;
        status.textContent = `${done} of ${total} runs. ${text}`;
    };

    /**
     * Runs the next group and reloads, or shows the results when none is left.
     *
     * @param {BenchmarkProgress} initial
     */
    const run = async (initial) => {
        let progress = initial;
        const store = (/** @type {BenchmarkProgress} */ next) => {
            progress = next;
            saveProgress(session, progress);
        };
        show(running);

        /** @type {BenchmarkGroup | null} */
        let group = null;
        // Groups skipped without an engine need no reload.
        for (;;) {
            group = nextGroup(progress);
            if (!group) {
                showResults(progress);
                return;
            }
            store(beginGroup(progress, group.id));
            if (!progress.skipped[group.id]) break;
        }
        const current = group;

        // The box the engine measures has the run's size in CSS pixels, at a ratio of 1. The
        // canvases in it are scaled down to fit the window with a transform of their own: that
        // changes what is shown, not what is drawn, and a transform on the box or above it would
        // change the size the engine reads.
        container.style.width = `${current.width}px`;
        container.style.height = `${current.height}px`;
        const canvases = [byId('mcanvas'), byId('scanvas')];
        const fit = () => {
            const available = stage.parentElement?.clientWidth ?? current.width;
            const scale = Math.min(1, available / current.width, (windowRef.innerHeight * 0.6) / current.height);
            for (const canvas of canvases) {
                canvas.style.transformOrigin = '0 0';
                canvas.style.transform = `scale(${scale})`;
            }
            stage.style.width = `${Math.ceil(current.width * scale)}px`;
            stage.style.height = `${Math.ceil(current.height * scale)}px`;
        };
        fit();
        windowRef.addEventListener('resize', fit);
        updateStatus(
            progress,
            `Starting ${current.backend} at ${current.resolution}, ${current.feedbackBits}-bit feedback…`
        );

        /** @type {string | null} */
        let fallback = null;
        const context = new ProjectMContext({
            canvas: /** @type {HTMLCanvasElement} */ (byId('mcanvas')),
            secondaryCanvas: /** @type {HTMLCanvasElement} */ (byId('scanvas')),
            primaryCanvasSelector: '#mcanvas',
            secondaryCanvasSelector: '#scanvas',
            container,
            gpu: current.backend,
            devicePixelRatio: 1,
            renderTopology: 'main',
            qualityGovernor: false,
            meshQuality: 'high',
            feedbackPrecision: current.feedbackBits,
            audioSource: 'none',
            presetLocked: true,
            wakeLock: true,
            ...(overrides.wasmScriptUrl ? { wasmScriptUrl: overrides.wasmScriptUrl } : {}),
            ...(overrides.webgpuWasmScriptUrl ? { webgpuWasmScriptUrl: overrides.webgpuWasmScriptUrl } : {}),
            onGpuFallback: (reason) => {
                fallback = reason;
            },
            onError: (detail) => logger.warn('engine:', detail),
        });

        let stopAudio = () => {};
        try {
            await context.start();
            const transport = context.transport;
            if (!transport) throw new Error('the engine did not start');
            const actual = backendOf(transport.contextSnapshot(), transport.contextSnapshotExt?.() ?? null);
            if (actual !== current.backend) {
                store(skipBackend(progress, current.backend, fallback ?? `the page drew with ${actual} instead`));
            } else {
                context.resize();
                transport.callVoid('setPerfHud', 1);
                stopAudio = startAudio(windowRef, () => context.module);
                for (const preset of pendingPresets(progress, current)) {
                    /** @type {BenchmarkCell} */
                    let cell;
                    try {
                        cell = await measurePreset({
                            context,
                            preset,
                            frames: progress.frames,
                            warmupFrames: progress.warmupFrames,
                            documentRef,
                            windowRef,
                            presetBases: overrides.presetBases,
                            onFrame: (collected) =>
                                updateStatus(
                                    progress,
                                    `${preset.label}: ${current.backend}, ${current.resolution}, ${current.feedbackBits}-bit, frame ${collected} of ${progress.frames}.`
                                ),
                        });
                    } catch (error) {
                        const message = error instanceof Error ? error.message : String(error);
                        logger.warn(`${preset.file} did not run:`, message);
                        cell = /** @type {BenchmarkCell} */ ({ error: message });
                    }
                    store(recordCell(progress, current.id, preset.id, cell));
                }
            }
        } catch (error) {
            const message = error instanceof Error ? error.message : String(error);
            logger.warn(`group ${current.id} did not start:`, message);
            store(skipGroup(progress, current.id, message));
        }
        stopAudio();
        windowRef.removeEventListener('resize', fit);
        try {
            context.destroy();
        } catch (error) {
            logger.warn('teardown:', error);
        }

        if (!session) {
            // Nothing survives a reload here; the rest would start from nothing.
            for (const rest of progress.groups) {
                if (pendingPresets(progress, rest).length > 0) {
                    progress = skipGroup(
                        progress,
                        rest.id,
                        'this browser blocks sessionStorage, which the reload between groups needs'
                    );
                }
            }
            showResults(progress);
            return;
        }
        if (nextGroup(progress)) {
            // A fresh page per engine: one page cannot hold a WebGL and a WebGPU bundle's canvas
            // in turn, and a reload also clears whatever the last engine left behind.
            windowRef.location.reload();
        } else {
            showResults(progress);
        }
    };

    byId('start').onclick = () => {
        const checked = (/** @type {string} */ name) =>
            Array.from(
                /** @type {NodeListOf<HTMLInputElement>} */ (
                    documentRef.querySelectorAll(`input[name="${name}"]:checked`)
                )
            ).map((input) => input.value);
        const backends = BENCHMARK_BACKENDS.filter((backend) => checked('backend').includes(backend));
        const resolutions =
            overrides.resolutions ??
            BENCHMARK_RESOLUTIONS.filter((resolution) => checked('resolution').includes(resolution.id));
        const feedbackBits = BENCHMARK_FEEDBACK_BITS.filter((bits) => checked('feedback').includes(String(bits)));
        if (backends.length === 0 || resolutions.length === 0 || feedbackBits.length === 0) {
            status.textContent = 'Pick at least one backend, one size and one precision.';
            return;
        }
        const quick = /** @type {HTMLInputElement} */ (byId('quick')).checked;
        /** @type {HTMLButtonElement} */ (byId('start')).disabled = true;
        status.textContent = 'Looking at this device…';
        void detectEnvironment(documentRef, windowRef).then((environment) => {
            const progress = createProgress({
                groups: buildGroups({ backends, resolutions, feedbackBits }),
                environment,
                presets: BENCHMARK_PRESETS,
                frames: overrides.frames ?? (quick ? 200 : 600),
                warmupFrames: overrides.warmupFrames ?? (quick ? 60 : 120),
            });
            // Known before any engine exists; a group would only find it out after a reload.
            const ready = environment.webgpu
                ? progress
                : skipBackend(progress, 'webgpu', 'this browser has no WebGPU adapter for this device');
            saveProgress(session, ready);
            return run(ready);
        });
    };
    const reset = () => {
        saveProgress(session, null);
        windowRef.location.reload();
    };
    byId('cancel').onclick = reset;
    byId('again').onclick = reset;

    const stored = loadProgress(session);
    if (!stored) {
        show(setup);
        return;
    }
    if (nextGroup(stored)) {
        await run(stored);
    } else {
        showResults(stored);
    }
}
