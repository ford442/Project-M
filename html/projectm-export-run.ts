// The video export's frame loop, run by projectm-export-worker.ts on an engine of
// its own (docs/HOST_LAYER.md "Exporting a video").
//
// Nothing here looks at a clock. Frame n is rendered at n / fps on the engine's
// virtual clock, after exactly the samples between n / fps and (n + 1) / fps, and
// goes to the encoder with that timestamp, however long any of it takes. A preset
// is waited for before the next frame. So the same job gives the same frames.

import { CONTEXT_CONFIG_FLAGS } from './projectm-context-config.js';
import * as wasm from './generated/projectm-wasm-api.js';
import type { ProjectMModule } from './generated/projectm-wasm-api.js';
import { createLogger } from './projectm-log.js';
import { feedPcm } from './projectm-pcm-ring.js';
import type { ExportJob, ExportPreset } from '@projectm/types/export';
import type * as Mediabunny from './vendor/mediabunny.js';

const logger = createLogger('export-run');

/** The high-quality mesh of the live view (projectm-render-worker.ts). */
const MESH = [80, 60] as const;
/** A crossfade's length when the tempo is known; without one, presets cut. */
const CROSSFADE_BEATS = 4;
/** The tempo bars are counted at while the engine has not found one. */
const FALLBACK_BPM = 120;
const PRESET_TIMEOUT_MS = 60_000;
/** The worker answers messages (a cancel) at least this often. */
const YIELD_EVERY_MS = 50;
const PROGRESS_EVERY_MS = 250;
const MEMORY_PAGE_BYTES = 4 * 1024 * 1024;

type ExportModule = ProjectMModule & {
    FS?: { writeFile(path: string, bytes: Uint8Array): void; mkdirTree?(path: string): void };
    specialHTMLTargets?: Record<string, unknown>;
};

/** The first sample of frame `n`: the samples of a frame start where the last frame's ended. */
export const sampleAt = (frame: number, fps: number, sampleRate: number): number =>
    Math.round((frame * sampleRate) / fps);

/** Counts bars from the engine's readouts, and says when a preset has had its `barsPerPreset`. */
export class BarCounter {
    private bars = 0;
    private lastPhase = 0;

    constructor(private readonly barsPerPreset: number) {}

    /** One frame later. True on the downbeat (or at a steady 120 BPM) a switch is due. */
    step(bpm: number, barPhase: number, frameSeconds: number): boolean {
        if (this.barsPerPreset <= 0) return false;
        const downbeat = bpm > 0 && this.lastPhase - barPhase > 0.5;
        this.lastPhase = barPhase;
        if (bpm > 0) this.bars += downbeat ? 1 : 0;
        else this.bars += (frameSeconds * FALLBACK_BPM) / 240;
        // The epsilon: 480 additions of 1/960 fall short of 0.5.
        if (this.bars < this.barsPerPreset - 1e-6 || (bpm > 0 && !downbeat)) return false;
        this.bars = 0;
        return true;
    }
}

/**
 * The file in memory, for a browser that cannot write it to disk as it is made. In
 * pages, so it never needs more than its own size: a growing buffer is copied, and
 * for a moment held twice.
 */
export class MemoryFile {
    private pages: Uint8Array<ArrayBuffer>[] = [];
    private size = 0;

    readonly writable = new WritableStream<Mediabunny.StreamTargetChunk>({
        write: ({ data, position }) => this.write(data, position),
        abort: () => {
            this.pages = [];
        },
    });

    private write(data: Uint8Array, position: number): void {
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

    blob(type: string): Blob {
        const parts = this.pages.map((page, index) => page.subarray(0, this.size - index * MEMORY_PAGE_BYTES));
        this.pages = [];
        return new Blob(parts, { type });
    }
}

/** FNV-1a over the pixels, a word at a time. */
export function hashPixels(pixels: Uint8Array): string {
    const words = new Uint32Array(pixels.buffer, pixels.byteOffset, pixels.byteLength >> 2);
    let hash = 0x811c9dc5;
    for (let i = 0; i < words.length; i += 1) hash = Math.imul(hash ^ (words[i] ?? 0), 0x01000193);
    return (hash >>> 0).toString(16).padStart(8, '0');
}

const nextTask = (ms = 0): Promise<void> => new Promise((resolve) => setTimeout(resolve, ms));

/** Creates the engine as the live one is, except for what follows the device: the clock, the seed and the governor. */
function createEngine(module: ExportModule, canvas: OffscreenCanvas, job: ExportJob): ProjectMModule {
    if (!module.specialHTMLTargets || typeof module._set_deterministic_clock !== 'function') {
        throw new Error('This visualizer build is too old to export video.');
    }
    module.specialHTMLTargets['#mcanvas'] = canvas;
    // Before the engine exists: it draws random numbers (hue offsets, noise textures) while it is made.
    wasm.setDeterministicSeed(module, true, job.presets[0]?.seed ?? 0);
    const { flags, powerPreference, fboPrecision } = job.contextConfig;
    // Video has no alpha, and only a screen shows HDR.
    const opaque = flags & ~(CONTEXT_CONFIG_FLAGS.contextAlpha | CONTEXT_CONFIG_FLAGS.hdrOutput);
    const host = wasm.createHostWithConfig(module, '#mcanvas', '', opaque, powerPreference, fboPrecision);
    if (!host) throw new Error(`The export's engine could not start (code ${wasm.getLastInitError(module)}).`);
    const engine = wasm.bindModuleToHost(module, host);

    wasm.setQualityGovernor(engine, false);
    if (job.flashLimit) {
        if (job.flashLimit.threshold !== undefined) wasm.setFlashLimitThreshold(engine, job.flashLimit.threshold);
        wasm.setFlashLimitEnabled(engine, job.flashLimit.enabled);
    }
    if (job.feedbackPrecision !== null) wasm.setFeedbackPrecision(engine, job.feedbackPrecision);
    if (job.lines?.mode !== undefined) wasm.setLineMode(engine, job.lines.mode);
    if (job.lines?.scale !== undefined) wasm.setLineScale(engine, job.lines.scale);
    wasm.setMesh(engine, MESH[0], MESH[1]);
    wasm.setTargetFps(engine, job.fps);
    // Only the loop below switches presets.
    wasm.setPresetLocked(engine, true);
    wasm.setRhythmHint(engine, job.rhythmHint);
    wasm.transitionSetDurationBeats(engine, CROSSFADE_BEATS);

    wasm.startRender(engine, job.width, job.height);
    // start_render() starts the engine's own loop; the frames are driven from here.
    wasm.setRenderLoopPaused(module, true);
    wasm.setDeterministicClock(module, true, job.fps);
    // The engine takes over the virtual time inside a frame, so one has to run before the
    // first preset is stamped with its start time. Then the count starts over.
    engine._render_frame();
    wasm.setDeterministicClock(module, true, job.fps);

    if (canvas.width !== job.width || canvas.height !== job.height) {
        throw new Error(`This device cannot draw at ${job.width} × ${job.height}.`);
    }
    return engine;
}

/** Sampler names in a preset that are not textures of the page (`sampler_fw_main`, `sampler_noise_lq`, ...). */
export function wantsTextures(presets: readonly ExportPreset[]): boolean {
    const own = /^(main|noise|noisevol|blur[123]|pm|pw_|pc_|fw_|fc_)/;
    return presets.some(({ bytes }) => {
        const text = new TextDecoder().decode(bytes);
        return [...text.matchAll(/sampler_((?:[fp][wc]_)?)(\w+)/g)].some((match) => !own.test(match[2] ?? ''));
    });
}

/** The page's textures and meshes, in the engine's file system before a preset looks for them. */
async function loadTextures(module: ExportModule, job: ExportJob): Promise<void> {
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

/**
 * Loads a preset and waits until the engine has switched to it. The clock stands
 * still meanwhile, so how long it takes does not show. False when the preset does
 * not work: the engine keeps the one it has.
 */
async function loadPreset(
    engine: ProjectMModule,
    path: string,
    seed: number,
    hard: boolean,
    signal: AbortSignal
): Promise<boolean> {
    if (typeof engine._set_next_preset_seed === 'function') wasm.setNextPresetSeed(engine, seed);
    if (hard) wasm.loadPresetFileHard(engine, path);
    else wasm.loadPresetFile(engine, path);
    const deadline = performance.now() + PRESET_TIMEOUT_MS;
    while (!wasm.isPresetReady(engine, 0)) {
        if (wasm.presetSwitchFailed(engine)) return false;
        if (performance.now() > deadline) throw new Error('A preset took too long to load.');
        // The switch is made from a timer, so this has to be a task, not a microtask.
        await nextTask();
        signal.throwIfAborted();
    }
    return !wasm.presetSwitchFailed(engine);
}

export interface RenderExportOptions {
    module: ExportModule;
    canvas: OffscreenCanvas;
    job: ExportJob;
    signal: AbortSignal;
    onFrame: (frame: number) => void;
    /** Tests replace it. */
    loadMedia?: () => Promise<typeof Mediabunny>;
}

export interface RenderedExport {
    blob: Blob | null;
    hasAudio: boolean;
    frameHashes: string[] | null;
}

/** Renders and encodes the whole job. Rejects, with nothing left behind in the file, on an abort or a failure. */
export async function renderExport({
    module,
    canvas,
    job,
    signal,
    onFrame,
    loadMedia = () => import('./vendor/mediabunny.js'),
}: RenderExportOptions): Promise<RenderedExport> {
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
    const writable: WritableStream<Mediabunny.StreamTargetChunk> = memory?.writable ?? (await openFile(job));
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
    const frameHashes: string[] | null = job.hashFrames ? [] : null;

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

        /** The samples of frames [from, to), planar, into the file. */
        const addAudio = async (from: number, to: number): Promise<void> => {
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
            feedPcm({ module, host: 0 as wasm.HostHandle }, engineSamples(job, frame), { channels: 2 });
            engine._render_frame();
            const gl = canvas.getContext('webgl2');
            if (!gl || gl.isContextLost()) throw new Error('The graphics device was lost during the export.');
            frameHashes?.push(hashPixels(readPixels(gl)));
            // Takes the canvas before it returns, and resolves when the encoder has room.
            await video.add(frame / job.fps, 1 / job.fps);

            // The sound goes in a second at a time, next to its pictures.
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
        // Closes the encoders and discards what was written.
        await output.cancel().catch((failure: unknown) => logger.debug('cancel:', failure));
        throw error;
    }
    return { blob: memory?.blob(job.format.mimeType) ?? null, hasAudio: audioCarried, frameHashes };
}

async function openFile(job: ExportJob): Promise<WritableStream<Mediabunny.StreamTargetChunk>> {
    if (!job.file) throw new Error('no file to write to');
    return (await job.file.createWritable()) as unknown as WritableStream<Mediabunny.StreamTargetChunk>;
}

/** Frame `n`'s samples as the engine takes them: interleaved stereo. */
function engineSamples(job: ExportJob, frame: number): Float32Array {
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

function readPixels(gl: WebGL2RenderingContext): Uint8Array {
    const { drawingBufferWidth: width, drawingBufferHeight: height } = gl;
    const pixels = new Uint8Array(width * height * 4);
    const bound = gl.getParameter(gl.READ_FRAMEBUFFER_BINDING) as WebGLFramebuffer | null;
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
    gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, bound);
    return pixels;
}
