/**
 * Synthetic PCM generators and direct WASM feed helpers for audio reactivity testing.
 * Used by ?audioTest=1 debug panel and tests/wasm-smoke/audio_reactivity.html.
 */

import { createDisposables } from './projectm-disposables.js';
import { paramsFrom } from './projectm-params.js';
import { feedPcm } from './projectm-pcm-ring.js';
import { DEFAULT_HOST } from './generated/projectm-wasm-api.js';

// projectM's internal analysis buffer size (AudioBufferSamples). Kept as the
// generators' default chunk length — it is a convenient, engine-shaped block
// size for tests — not as a cap on what may be fed: the PCM ring takes whatever
// a producer writes.
export const PROJECTM_ANALYSIS_WINDOW = 576;
export const DEFAULT_SAMPLE_RATE = 44100;

/**
 * @typedef {import('@projectm/types/host').ProjectMModuleLike} ProjectMModuleLike
 * @typedef {import('./generated/projectm-wasm-api.js').ProjectMModule} ProjectMModule
 */

/** @typedef {'silence' | 'bass' | 'mid' | 'treble' | 'beat' | 'sweep'} SyntheticFeedMode */

/**
 * @param {number} sampleCount
 * @returns {Float32Array}
 */
export function generateSilence(sampleCount) {
    return new Float32Array(sampleCount);
}

/**
 * @param {number} sampleCount
 * @param {object} [options]
 * @param {number} [options.frequencyHz]
 * @param {number} [options.sampleRate]
 * @param {number} [options.amplitude]
 * @param {number} [options.phase]
 * @returns {Float32Array}
 */
export function generateSine(sampleCount, {
    frequencyHz = 440,
    sampleRate = DEFAULT_SAMPLE_RATE,
    amplitude = 0.7,
    phase = 0,
} = {}) {
    const out = new Float32Array(sampleCount);
    for (let i = 0; i < sampleCount; i += 1) {
        const t = (i + phase) / sampleRate;
        out[i] = amplitude * Math.sin(2 * Math.PI * frequencyHz * t);
    }
    return out;
}

/**
 * Stepped frequency sweep for manual/visual verification.
 *
 * @param {number} sampleCount
 * @param {object} [options]
 * @param {number} [options.startHz]
 * @param {number} [options.endHz]
 * @param {number} [options.sampleRate]
 * @param {number} [options.amplitude]
 * @returns {Float32Array}
 */
export function generateFrequencySweep(sampleCount, {
    startHz = 80,
    endHz = 8000,
    sampleRate = DEFAULT_SAMPLE_RATE,
    amplitude = 0.6,
} = {}) {
    const out = new Float32Array(sampleCount);
    for (let i = 0; i < sampleCount; i += 1) {
        const progress = i / Math.max(1, sampleCount - 1);
        const freq = startHz * Math.pow(endHz / startHz, progress);
        const t = i / sampleRate;
        out[i] = amplitude * Math.sin(2 * Math.PI * freq * t);
    }
    return out;
}

/**
 * Impulse train at BPM for beat-detection checks.
 *
 * @param {number} sampleCount
 * @param {object} [options]
 * @param {number} [options.bpm]
 * @param {number} [options.sampleRate]
 * @param {number} [options.amplitude]
 * @returns {Float32Array}
 */
export function generateBeatPulse(sampleCount, {
    bpm = 120,
    sampleRate = DEFAULT_SAMPLE_RATE,
    amplitude = 0.9,
} = {}) {
    const out = new Float32Array(sampleCount);
    const interval = Math.round(sampleRate * 60 / bpm);
    for (let i = 0; i < sampleCount; i += interval) {
        const len = Math.min(80, sampleCount - i);
        for (let j = 0; j < len; j += 1) {
            const env = 1 - j / len;
            out[i + j] = amplitude * env * Math.sin(2 * Math.PI * 60 * j / sampleRate);
        }
    }
    return out;
}

/**
 * One block of the deterministic capture signal.
 *
 * Every sample is a pure function of its **absolute** index
 * (`frameIndex * frames + i`), not of any accumulated phase, so block N is
 * identical no matter when — or whether — blocks 0..N-1 were generated. That is
 * what makes a golden-image capture reproducible: the audio history behind
 * frame N is fixed by N alone, where an RAF-sampled feed makes it a function of
 * how the machine happened to schedule the browser that run.
 *
 * The signal deliberately drives all three analysis bands plus beat detection,
 * so a capture exercises bass/mid/treble reactivity and the beat-driven parts
 * of a preset rather than sitting on one tone.
 *
 * @param {number} frameIndex Zero-based render frame this block belongs to.
 * @param {object} [options]
 * @param {number} [options.frames] Samples per block.
 * @param {number} [options.sampleRate]
 * @param {number} [options.bpm] Beat rate of the pulse component.
 * @returns {Float32Array} Mono PCM.
 */
export function generateDeterministicBlock(frameIndex, {
    frames = PROJECTM_ANALYSIS_WINDOW,
    sampleRate = DEFAULT_SAMPLE_RATE,
    bpm = 120,
} = {}) {
    const out = new Float32Array(frames);
    const beatInterval = Math.round(sampleRate * 60 / bpm);
    const beatDecaySamples = Math.round(sampleRate * 0.12);

    for (let i = 0; i < frames; i += 1) {
        const n = frameIndex * frames + i;
        const t = n / sampleRate;
        const sinceBeat = n % beatInterval;
        const beatEnvelope = sinceBeat < beatDecaySamples
            ? (1 - sinceBeat / beatDecaySamples) ** 2
            : 0;
        // Component amplitudes sum to 0.93, so the worst case where every
        // component peaks together still cannot clip.
        out[i] = 0.40 * Math.sin(2 * Math.PI * 80 * t)
            + 0.20 * Math.sin(2 * Math.PI * 523.25 * t)
            + 0.08 * Math.sin(2 * Math.PI * 4186 * t)
            + 0.25 * beatEnvelope * Math.sin(2 * Math.PI * 55 * t);
    }
    return out;
}

/**
 * Trims interleaved PCM to the trailing `window` frames projectM analyses.
 *
 * @param {Float32Array} buffer Interleaved PCM.
 * @param {number} samplesPerChannel Frames present in `buffer`.
 * @param {number} [window] Frames to keep.
 * @returns {{ buffer: Float32Array, samplesPerChannel: number }}
 */
export function trimToAnalysisWindow(buffer, samplesPerChannel, window = PROJECTM_ANALYSIS_WINDOW) {
    const frames = Math.min(samplesPerChannel, window);
    const trimmedLength = frames * (buffer.length / samplesPerChannel);
    if (trimmedLength >= buffer.length) return { buffer, samplesPerChannel: frames };
    return {
        buffer: buffer.subarray(buffer.length - trimmedLength),
        samplesPerChannel: frames,
    };
}

/**
 * @param {ProjectMModuleLike | null | undefined} module
 * @param {Float32Array} buffer Interleaved PCM.
 * @param {number} [channels]
 * @param {number} [samplesPerChannel]
 * @param {import('./generated/projectm-wasm-api.js').HostHandle} [host] The
 *   engine to feed (create_host*()'s handle); DEFAULT_HOST (0) is the module's
 *   active host.
 * @returns {boolean} true if the chunk was handed to the engine.
 */
export function feedPcmToModule(module, buffer, channels = 1, samplesPerChannel, host = DEFAULT_HOST) {
    if (!module) return false;
    const frames = samplesPerChannel ?? (channels === 1 ? buffer.length : buffer.length / 2);
    // The same ingest the worklet and external PCM use, so a synthetic feed
    // exercises the real path rather than a test-only shortcut. Trimmed to the
    // analysis window: a test signal longer than that only costs a copy.
    const { buffer: trimmed } = trimToAnalysisWindow(buffer, frames);
    return feedPcm({ module, host }, trimmed, { channels });
}

/**
 * Continuous synthetic feed loop driven by requestAnimationFrame.
 *
 * @param {ProjectMModuleLike | null | undefined} module
 * @param {SyntheticFeedMode} [mode]
 * @param {object} [options]
 * @param {number} [options.channels]
 * @param {import('./generated/projectm-wasm-api.js').HostHandle} [options.host] The engine to feed; DEFAULT_HOST (0) is the module's active host.
 * @param {(frame: number, mode: SyntheticFeedMode) => void} [options.onFrame]
 * @returns {() => void} Stops the feed.
 */
export function startSyntheticFeed(module, mode = 'bass', {
    channels = 1,
    host = DEFAULT_HOST,
    onFrame,
} = {}) {
    let frame = 0;
    let running = true;
    let rafId = 0;

    /** @type {Record<SyntheticFeedMode, () => Float32Array>} */
    const generators = {
        silence: () => generateSilence(PROJECTM_ANALYSIS_WINDOW),
        bass: () => generateSine(PROJECTM_ANALYSIS_WINDOW, { frequencyHz: 80, amplitude: 0.85 }),
        mid: () => generateSine(PROJECTM_ANALYSIS_WINDOW, { frequencyHz: 800, amplitude: 0.85 }),
        treble: () => generateSine(PROJECTM_ANALYSIS_WINDOW, { frequencyHz: 5000, amplitude: 0.85 }),
        beat: () => generateBeatPulse(PROJECTM_ANALYSIS_WINDOW, { bpm: 120 }),
        sweep: () => generateFrequencySweep(PROJECTM_ANALYSIS_WINDOW, { startHz: 60, endHz: 10000 }),
    };

    const tick = () => {
        if (!running) return;
        const gen = generators[mode] || generators.bass;
        const mono = gen();
        const buf = channels === 1
            ? mono
            : (() => {
                const stereo = new Float32Array(mono.length * 2);
                for (let i = 0; i < mono.length; i += 1) {
                    stereo[i * 2] = mono[i];
                    stereo[i * 2 + 1] = mono[i];
                }
                return stereo;
            })();
        feedPcmToModule(module, buf, channels, undefined, host);
        onFrame?.(frame, mode);
        frame += 1;
        rafId = requestAnimationFrame(tick);
    };
    rafId = requestAnimationFrame(tick);
    return () => {
        running = false;
        if (rafId) cancelAnimationFrame(rafId);
        rafId = 0;
    };
}

/**
 * Installs the `?audioTest=1` debug panel.
 *
 * @param {ProjectMModuleLike | (() => ProjectMModuleLike | null | undefined) | null} moduleRef
 *   The module, or a getter re-read on each click (it may not exist yet at setup).
 * @param {object} [options]
 * @param {Document} [options.documentRef]
 * @param {() => import('./generated/projectm-wasm-api.js').HostHandle} [options.hostRef] The engine the feed is for, re-read on
 *   each click (create_host*()'s handle; 0 or absent is the active host).
 * @param {import('./projectm-params.js').ParamsSource} [options.params] The page's resolved parameters (`?audioTest=1`); left out, the page's own.
 * @returns {{ element: HTMLDivElement | null, dispose: () => void }} `element`
 *   is null when the panel is not enabled. `dispose()` stops the feed and
 *   removes the panel.
 */
export function setupAudioTestPanel(moduleRef, {
    documentRef = document,
    hostRef,
    params: paramsSource,
} = {}) {
    const params = paramsFrom(paramsSource);
    if (!params.audioTest) return { element: null, dispose() {} };

    const owned = createDisposables({ label: 'projectM audio test panel' });
    // One panel per page: a second setup replaces the first.
    documentRef.getElementById?.('pm-audio-test')?.remove();

    const panel = documentRef.createElement('div');
    panel.id = 'pm-audio-test';
    panel.style.cssText = 'position:fixed;top:8px;left:8px;z-index:99998;background:#111;color:#7dd3fc;font:11px/1.4 monospace;padding:8px 10px;border:1px solid #38bdf8;border-radius:6px;max-width:14rem';
    // eslint-disable-next-line no-restricted-syntax -- the mode names are a constant list
    panel.innerHTML = `
      <div style="font-weight:bold;margin-bottom:6px">Audio Reactivity Test</div>
      <div style="display:flex;flex-wrap:wrap;gap:4px">
        ${['silence', 'bass', 'mid', 'treble', 'beat', 'sweep'].map((m) =>
        `<button data-mode="${m}" style="font-size:10px;padding:2px 6px;cursor:pointer">${m}</button>`).join('')}
      </div>
      <div id="pm-audio-test-status" style="margin-top:6px;opacity:0.8">stopped</div>
    `;
    owned.append(documentRef.body, panel);

    /** @type {(() => void) | null} */
    let stopFeed = null;
    owned.add(() => {
        stopFeed?.();
        stopFeed = null;
    });
    const handle = { element: panel, dispose: () => owned.dispose() };
    const status = panel.querySelector('#pm-audio-test-status');
    if (!status) {
        return handle;
    }

    const buttons = /** @type {NodeListOf<HTMLButtonElement>} */ (
        panel.querySelectorAll('button[data-mode]')
    );
    buttons.forEach((btn) => {
        owned.listen(btn, 'click', () => {
            const module = typeof moduleRef === 'function' ? moduleRef() : moduleRef;
            if (!module) {
                status.textContent = 'module not ready';
                return;
            }
            if (stopFeed) stopFeed();
            const mode = /** @type {SyntheticFeedMode} */ (btn.dataset.mode);
            status.textContent = `feeding: ${mode}`;
            stopFeed = startSyntheticFeed(module, mode, {
                host: hostRef?.() ?? DEFAULT_HOST,
                onFrame: (f) => { status.textContent = `feeding: ${mode} (frame ${f})`; },
            });
        });
    });

    return handle;
}
