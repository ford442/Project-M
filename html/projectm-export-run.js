// GENERATED from projectm-export-run.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { CONTEXT_CONFIG_FLAGS } from './projectm-context-config.js';
import * as wasm from './generated/projectm-wasm-api.js';
import { createLogger } from './projectm-log.js';
import { feedPcm } from './projectm-pcm-ring.js';
const logger = createLogger('export-run');
const MESH = [80, 60];
const CROSSFADE_BEATS = 4;
const FALLBACK_BPM = 120;
const PRESET_TIMEOUT_MS = 6e4;
const YIELD_EVERY_MS = 50;
const PROGRESS_EVERY_MS = 250;
const MEMORY_PAGE_BYTES = 4 * 1024 * 1024;
export const sampleAt = (frame, fps, sampleRate) => Math.round((frame * sampleRate) / fps);
export class BarCounter {
    constructor(barsPerPreset) {
        this.barsPerPreset = barsPerPreset;
        this.bars = 0;
        this.lastPhase = 0;
    }
    /** One frame later. True on the downbeat (or at a steady 120 BPM) a switch is due. */
    step(bpm, barPhase, frameSeconds) {
        if (this.barsPerPreset <= 0) return false;
        const downbeat = bpm > 0 && this.lastPhase - barPhase > 0.5;
        this.lastPhase = barPhase;
        if (bpm > 0) this.bars += downbeat ? 1 : 0;
        else this.bars += (frameSeconds * FALLBACK_BPM) / 240;
        if (this.bars < this.barsPerPreset - 1e-6 || (bpm > 0 && !downbeat)) return false;
        this.bars = 0;
        return true;
    }
}
export class MemoryFile {
    constructor() {
        this.pages = [];
        this.size = 0;
        this.writable = new WritableStream({
            write: ({ data, position }) => this.write(data, position),
            abort: () => {
                this.pages = [];
            },
        });
    }
    write(data, position) {
        for (let done = 0; done < data.length;) {
            const at = position + done;
            const index = Math.floor(at / MEMORY_PAGE_BYTES);
            const offset = at % MEMORY_PAGE_BYTES;
            const part = data.subarray(done, done + MEMORY_PAGE_BYTES - offset);
            while (this.pages.length <= index) this.pages.push(new Uint8Array(MEMORY_PAGE_BYTES));
            this.pages[index]?.set(part, offset);
            done += part.length;
        }
        this.size = Math.max(this.size, position + data.length);
    }
    blob(type) {
        const parts = this.pages.map((page, index) => page.subarray(0, this.size - index * MEMORY_PAGE_BYTES));
        this.pages = [];
        return new Blob(parts, { type });
    }
}
export function hashPixels(pixels) {
    const words = new Uint32Array(pixels.buffer, pixels.byteOffset, pixels.byteLength >> 2);
    let hash = 2166136261;
    for (let i = 0; i < words.length; i += 1) hash = Math.imul(hash ^ (words[i] ?? 0), 16777619);
    return (hash >>> 0).toString(16).padStart(8, '0');
}
const nextTask = (ms = 0) => new Promise((resolve) => setTimeout(resolve, ms));
function createEngine(module, canvas, job) {
    if (!module.specialHTMLTargets || typeof module._set_deterministic_clock !== 'function') {
        throw new Error('This visualizer build is too old to export video.');
    }
    module.specialHTMLTargets['#mcanvas'] = canvas;
    wasm.setDeterministicSeed(module, true, job.presets[0]?.seed ?? 0);
    const { flags, powerPreference, fboPrecision } = job.contextConfig;
    const opaque = flags & ~(CONTEXT_CONFIG_FLAGS.contextAlpha | CONTEXT_CONFIG_FLAGS.hdrOutput);
    const host = wasm.createHostWithConfig(module, '#mcanvas', '', opaque, powerPreference, fboPrecision);
    if (!host) throw new Error(`The export's engine could not start (code ${wasm.getLastInitError(module)}).`);
    const engine = wasm.bindModuleToHost(module, host);
    wasm.setQualityGovernor(engine, false);
    if (job.flashLimit) {
        if (job.flashLimit.threshold !== void 0) wasm.setFlashLimitThreshold(engine, job.flashLimit.threshold);
        wasm.setFlashLimitEnabled(engine, job.flashLimit.enabled);
    }
    if (job.feedbackPrecision !== null) wasm.setFeedbackPrecision(engine, job.feedbackPrecision);
    if (job.lines?.mode !== void 0) wasm.setLineMode(engine, job.lines.mode);
    if (job.lines?.scale !== void 0) wasm.setLineScale(engine, job.lines.scale);
    wasm.setMesh(engine, MESH[0], MESH[1]);
    wasm.setTargetFps(engine, job.fps);
    wasm.setPresetLocked(engine, true);
    wasm.setRhythmHint(engine, job.rhythmHint);
    wasm.transitionSetDurationBeats(engine, CROSSFADE_BEATS);
    wasm.startRender(engine, job.width, job.height);
    wasm.setRenderLoopPaused(module, true);
    wasm.setDeterministicClock(module, true, job.fps);
    engine._render_frame();
    wasm.setDeterministicClock(module, true, job.fps);
    if (canvas.width !== job.width || canvas.height !== job.height) {
        throw new Error(`This device cannot draw at ${job.width} × ${job.height}.`);
    }
    return engine;
}
export function wantsTextures(presets) {
    const own = /^(main|noise|noisevol|blur[123]|pm|pw_|pc_|fw_|fc_)/;
    return presets.some(({ bytes }) => {
        const text = new TextDecoder().decode(bytes);
        return [...text.matchAll(/sampler_((?:[fp][wc]_)?)(\w+)/g)].some((match) => !own.test(match[2] ?? ''));
    });
}
async function loadTextures(module, job) {
    if (!job.textureDirectory || !module.FS || !wantsTextures(job.presets)) return;
    const { FS } = module;
    try {
        const { loadTextureDirectory } = await import('./projectm-textures.js');
        FS.mkdirTree?.('/textures');
        await loadTextureDirectory({
            baseUrl: job.textureDirectory,
            writeFile: (name, bytes) => FS.writeFile(`/textures/${name}`, bytes),
        });
    } catch (error) {
        logger.warn('no textures for this export:', error);
    }
}
async function loadPreset(engine, path, seed, hard, signal) {
    if (typeof engine._set_next_preset_seed === 'function') wasm.setNextPresetSeed(engine, seed);
    if (hard) wasm.loadPresetFileHard(engine, path);
    else wasm.loadPresetFile(engine, path);
    const deadline = performance.now() + PRESET_TIMEOUT_MS;
    while (!wasm.isPresetReady(engine, 0)) {
        if (wasm.presetSwitchFailed(engine)) return false;
        if (performance.now() > deadline) throw new Error('A preset took too long to load.');
        await nextTask();
        signal.throwIfAborted();
    }
    return !wasm.presetSwitchFailed(engine);
}
export async function renderExport({
    module,
    canvas,
    job,
    signal,
    onFrame,
    loadMedia = () => import('./vendor/mediabunny.js'),
}) {
    const media = await loadMedia();
    signal.throwIfAborted();
    const engine = createEngine(module, canvas, job);
    await loadTextures(module, job);
    module.FS?.mkdirTree?.('/presets');
    const paths = job.presets.map((preset, index) => {
        const path = `/presets/export_${index}.milk`;
        module.FS?.writeFile(path, preset.bytes);
        return path;
    });
    let shown = 0;
    if (!(await loadPreset(engine, paths[0] ?? '', job.presets[0]?.seed ?? 0, true, signal))) {
        throw new Error(`${job.presets[0]?.name ?? 'The preset'} does not work in this engine.`);
    }
    for (const [name, value] of Object.entries(job.evalVars)) wasm.evalSet(engine, name, value);
    const memory = job.file ? null : new MemoryFile();
    const writable = memory?.writable ?? (await openFile(job));
    const output = new media.Output({
        // Metadata last: nothing has to be kept back or rewritten, whatever the length.
        format:
            job.format.container === 'mp4'
                ? new media.Mp4OutputFormat({ fastStart: false })
                : new media.WebMOutputFormat(),
        target: new media.StreamTarget(writable, { chunked: true, chunkSize: MEMORY_PAGE_BYTES }),
    });
    const { audioCodec, videoCodec } = job.format;
    const audioCarried = job.channels.length > 0 && audioCodec !== null;
    const frameHashes = job.hashFrames ? [] : null;
    try {
        const video = new media.CanvasSource(canvas, {
            codec: videoCodec,
            quality: new media.Quality({ bitrate: job.videoBitrate }),
            keyFrameInterval: 2,
            latencyMode: 'quality',
        });
        output.addVideoTrack(video, { frameRate: job.fps });
        const audio = audioCarried
            ? new media.AudioSampleSource({
                  codec: audioCodec,
                  quality: new media.Quality({ bitrate: job.audioBitrate }),
              })
            : null;
        if (audio) output.addAudioTrack(audio);
        await output.start();
        const addAudio = async (from, to) => {
            if (!audio) return;
            const start = sampleAt(from, job.fps, job.sampleRate);
            const length = sampleAt(to, job.fps, job.sampleRate) - start;
            const data = new Float32Array(length * job.channels.length);
            job.channels.forEach((channel, index) => data.set(channel.subarray(start, start + length), index * length));
            const sample = new media.AudioSample({
                data,
                format: 'f32-planar',
                numberOfChannels: job.channels.length,
                sampleRate: job.sampleRate,
                timestamp: start / job.sampleRate,
            });
            try {
                await audio.add(sample);
            } finally {
                sample.close();
            }
        };
        const bars = new BarCounter(paths.length > 1 ? job.switchBars : 0);
        let audioFrame = 0;
        let lastYield = performance.now();
        let lastProgress = lastYield;
        for (let frame = 0; frame < job.frames; frame += 1) {
            feedPcm({ module, host: 0 }, engineSamples(job, frame), { channels: 2 });
            engine._render_frame();
            const gl = canvas.getContext('webgl2');
            if (!gl || gl.isContextLost()) throw new Error('The graphics device was lost during the export.');
            frameHashes?.push(hashPixels(readPixels(gl)));
            await video.add(frame / job.fps, 1 / job.fps);
            if ((frame + 1) % Math.ceil(job.fps) === 0 || frame + 1 === job.frames) {
                await addAudio(audioFrame, frame + 1);
                audioFrame = frame + 1;
            }
            const bpm = wasm.getRhythmBpm(engine);
            if (bars.step(bpm, wasm.getRhythmBarPhase(engine), 1 / job.fps) && frame + 1 < job.frames) {
                shown = (shown + 1) % paths.length;
                const next = job.presets[shown];
                if (!(await loadPreset(engine, paths[shown] ?? '', next?.seed ?? 0, bpm <= 0, signal))) {
                    logger.warn(`${next?.name} does not work; the last preset stays.`);
                }
            }
            const now = performance.now();
            if (now - lastProgress > PROGRESS_EVERY_MS) {
                lastProgress = now;
                onFrame(frame + 1);
            }
            if (now - lastYield > YIELD_EVERY_MS) {
                await nextTask();
                lastYield = performance.now();
            }
            signal.throwIfAborted();
        }
        await output.finalize();
    } catch (error) {
        await output.cancel().catch((failure) => logger.debug('cancel:', failure));
        throw error;
    }
    return { blob: memory?.blob(job.format.mimeType) ?? null, hasAudio: audioCarried, frameHashes };
}
async function openFile(job) {
    if (!job.file) throw new Error('no file to write to');
    return await job.file.createWritable();
}
function engineSamples(job, frame) {
    const start = sampleAt(frame, job.fps, job.sampleRate);
    const length = sampleAt(frame + 1, job.fps, job.sampleRate) - start;
    const out = new Float32Array(length * 2);
    const left = job.channels[0];
    const right = job.channels[1] ?? left;
    if (!left || !right) return out;
    for (let i = 0; i < length; i += 1) {
        out[i * 2] = left[start + i] ?? 0;
        out[i * 2 + 1] = right[start + i] ?? 0;
    }
    return out;
}
function readPixels(gl) {
    const { drawingBufferWidth: width, drawingBufferHeight: height } = gl;
    const pixels = new Uint8Array(width * height * 4);
    const bound = gl.getParameter(gl.READ_FRAMEBUFFER_BINDING);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
    gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, bound);
    return pixels;
}
