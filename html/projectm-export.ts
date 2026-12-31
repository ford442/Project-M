// Renders a stretch of a song into a video file, frame by frame, at any size and
// at the encoder's own pace (docs/HOST_LAYER.md "Exporting a video"). Nothing
// leaves the browser: the result is a Blob, or a file on disk.
//
// This is the page's half: what the device can encode, how long a video may be,
// the song's samples, and the worker's life. The worker (projectm-export-worker.ts)
// has an engine of its own, so the live view keeps running, at its lowest quality
// tier. Loaded on demand by ProjectMContext.exportVideo() and the page's
// Export Video dialog.

import { contextConfigFor, resolveBundlePaths } from './context/boot.js';
import {
    qualityTierCeilingFor,
    resolveFeedbackPrecision,
    resolveFlashLimit,
    resolveLineSettings,
} from './projectm-context-config.js';
import { resolveWasmScriptUrl } from './projectm-init.js';
import { fetchPresetBytes } from './projectm-presets.js';
import { resolveTextureDirectory } from './projectm-textures.js';
import type { ProjectMContextControls } from './context/controls.js';
import type { PresetSource } from './projectm-scene.js';
import type { ReplayRecord } from './context/replay.js';
import type { ProjectMResolvedContextOptions } from '@projectm/types/context';
import type {
    DecodedSong,
    ExportFormat,
    ExportJob,
    ExportPreset,
    ExportResult,
    ExportVideoOptions,
    ExportWorkerMessage,
    ExportWorkerRequest,
} from '@projectm/types/export';

export interface ExportSize {
    id: string;
    label: string;
    width: number;
    height: number;
    fps: number;
}

/** The sizes the dialog offers. */
export const EXPORT_SIZES: readonly ExportSize[] = Object.freeze([
    { id: '1080p60', label: '1080p, 60 fps', width: 1920, height: 1080, fps: 60 },
    { id: '4k30', label: '4K, 30 fps', width: 3840, height: 2160, fps: 30 },
    { id: 'vertical', label: 'Vertical 1080 × 1920, 60 fps', width: 1080, height: 1920, fps: 60 },
    { id: 'square', label: 'Square 1080 × 1080, 60 fps', width: 1080, height: 1080, fps: 60 },
]);

/** The most a video held in memory may take; a browser that writes to disk has no limit. */
export const MEMORY_FILE_BYTES = 512 * 1024 * 1024;
/** Bits per pixel and frame. Visualizers are all motion and fine detail, which takes more than film. */
const BITS_PER_PIXEL = 0.12;
const AUDIO_BITRATE = 192_000;
/** What a song is decoded at; every encoder takes it, and Opus takes nothing else. */
const DECODE_RATE = 48_000;
/** How long a cancelled worker has to discard its file before it is stopped anyway. */
const CANCEL_TIMEOUT_MS = 3000;
const LOWEST_TIER = 2;

export class ExportError extends Error {
    constructor(message: string) {
        super(message);
        this.name = 'ExportError';
    }
}

const abortError = (): DOMException => new DOMException('The export was cancelled.', 'AbortError');

type FrameSize = Pick<ExportVideoOptions, 'width' | 'height' | 'fps'>;

export const videoBitrate = ({ width, height, fps }: FrameSize): number =>
    Math.round(Math.min(80e6, Math.max(2e6, width * height * fps * BITS_PER_PIXEL)));

/** The longest video of this size that fits in memory, in whole seconds. */
export const maxSecondsInMemory = (size: FrameSize): number =>
    Math.floor((MEMORY_FILE_BYTES * 8) / (videoBitrate(size) + AUDIO_BITRATE));

/** Whether this browser can write the file to disk while it is made (showSaveFilePicker()). */
export const canStreamToDisk = (windowRef: Window = window): boolean => 'showSaveFilePicker' in windowRef;

/** Why this browser cannot export at all, or null. */
export function exportUnsupportedReason(scope: object = globalThis): string | null {
    const needs = ['Worker', 'OffscreenCanvas', 'VideoEncoder', 'VideoFrame'];
    return needs.every((name) => name in scope) ? null : 'This browser cannot encode video files.';
}

/**
 * What this device can encode at this size, best first: MP4 with H.264 plays
 * everywhere, WebM where there is no H.264 encoder.
 */
export async function exportFormats(size: FrameSize): Promise<ExportFormat[]> {
    if (exportUnsupportedReason()) return [];
    const { getFirstEncodableVideoCodec, getFirstEncodableAudioCodec, Quality } =
        await import('./vendor/mediabunny.js');
    const video = {
        width: size.width,
        height: size.height,
        frameRate: size.fps,
        quality: new Quality({ bitrate: videoBitrate(size) }),
    };
    const audio = {
        numberOfChannels: 2,
        sampleRate: DECODE_RATE,
        quality: new Quality({ bitrate: AUDIO_BITRATE }),
    };
    const [mp4Video, mp4Audio, webmVideo, webmAudio] = await Promise.all([
        getFirstEncodableVideoCodec(['avc', 'av1', 'vp9'], video),
        getFirstEncodableAudioCodec(['aac', 'opus'], audio),
        getFirstEncodableVideoCodec(['vp9', 'av1', 'vp8'], video),
        getFirstEncodableAudioCodec(['opus'], audio),
    ]);
    const formats: ExportFormat[] = [];
    if (webmVideo) {
        formats.push({
            container: 'webm',
            videoCodec: webmVideo as ExportFormat['videoCodec'],
            audioCodec: webmAudio as ExportFormat['audioCodec'],
            mimeType: 'video/webm',
        });
    }
    if (mp4Video) {
        const mp4: ExportFormat = {
            container: 'mp4',
            videoCodec: mp4Video as ExportFormat['videoCodec'],
            audioCodec: mp4Audio as ExportFormat['audioCodec'],
            mimeType: 'video/mp4',
        };
        // Without H.264 an MP4 is the less portable of the two.
        if (mp4Video === 'avc') formats.unshift(mp4);
        else formats.push(mp4);
    }
    return formats;
}

/** A song file as samples. */
export function decodeSong(bytes: ArrayBuffer): Promise<AudioBuffer> {
    return new OfflineAudioContext(2, 1, DECODE_RATE).decodeAudioData(bytes).catch(() => {
        throw new ExportError('This browser cannot decode that song.');
    });
}

/** `seconds` of the song from `startAt`, one array per channel (two at most), silence after its end. */
export function cutSong(song: DecodedSong, startAt: number, seconds: number): Float32Array[] {
    const length = Math.round(seconds * song.sampleRate);
    const start = Math.round(startAt * song.sampleRate);
    return Array.from({ length: Math.min(2, song.numberOfChannels) }, (_, index) => {
        const out = new Float32Array(length);
        out.set(song.getChannelData(index).subarray(start, start + length));
        return out;
    });
}

/** Reads a preset the page has loaded (projectm-scene.js) again. */
export async function readPreset(source: PresetSource, signal?: AbortSignal): Promise<ExportPreset> {
    const { name, seed, bytes, url } = source;
    if (bytes) return { name, seed, bytes };
    return { name, seed, bytes: await fetchPresetBytes(url ?? '', { signal }) };
}

/** What the export takes from the context it was started on (ProjectMContext.exportVideo()). */
export interface ExportSource {
    options: ProjectMResolvedContextOptions;
    /** What bundle URLs resolve against, as for the context's own engine. */
    baseUrl: string;
    transport: ProjectMContextControls['transport'];
    /** What the context has set since it started. */
    live: Pick<ReplayRecord, 'flashLimit' | 'evalVars'>;
    /** The preset on screen, when it can be read again. */
    preset: PresetSource | null;
    /** Its `destroy` event ends the export. */
    events: EventTarget;
}

function validate({ preset }: ExportSource, options: ExportVideoOptions): number {
    const { width, height, fps, seconds, switchBars = 0, file } = options;
    const presets = options.presets ?? [preset].filter(Boolean);
    for (const side of [width, height]) {
        // Video codecs halve the colour planes.
        if (!Number.isInteger(side) || side < 64 || side > 4096 || side % 2 !== 0) {
            throw new ExportError(`${width} × ${height}: both sides must be even numbers from 64 to 4096.`);
        }
    }
    if (!Number.isInteger(fps) || fps < 10 || fps > 120) throw new ExportError('fps must be from 10 to 120.');
    if (!(seconds > 0)) throw new ExportError('The video has no length.');
    if (presets.length === 0) throw new ExportError('There is no preset to export: load one first.');
    if (presets.length > 1 && !(switchBars >= 1)) throw new ExportError('More than one preset needs switchBars.');
    if (!file && seconds > maxSecondsInMemory(options)) {
        throw new ExportError(
            `This browser keeps the video in memory, so at this size it can be ${maxSecondsInMemory(options)} seconds at most.`
        );
    }
    return Math.max(1, Math.round(fps * seconds));
}

/** The glue the worker loads: always a WebGL 2 build, whose frames do not depend on what the page draws with. */
async function resolveGlue({ options, baseUrl }: ExportSource, signal?: AbortSignal): Promise<string> {
    const { wasmScriptUrl, wasmVersion, documentRef } = options;
    if (wasmScriptUrl) return new URL(wasmScriptUrl, baseUrl).href;
    const paths = await resolveBundlePaths({
        baseUrl,
        ...(wasmVersion ? { wasmVersion } : {}),
        ...(signal ? { signal } : {}),
    });
    const url = await resolveWasmScriptUrl({
        ...(documentRef ? { documentRef } : {}),
        baseUrl,
        ...(paths ? { pmScript: paths.pmScript, rootScript: paths.rootScript } : {}),
        ...(signal ? { signal } : {}),
    });
    return new URL(url, baseUrl).href;
}

async function buildJob(source: ExportSource, request: ExportVideoOptions, frames: number): Promise<ExportJob> {
    const { audio = null, startAt = 0, signal } = request;
    const { options, live } = source;
    const { width, height, fps } = request;
    const [scriptSrc, presets, song, formats] = await Promise.all([
        resolveGlue(source, signal),
        request.presets ?? Promise.all(source.preset ? [readPreset(source.preset, signal)] : []),
        audio instanceof ArrayBuffer ? decodeSong(audio) : audio,
        request.format ? [request.format] : exportFormats({ width, height, fps }),
    ]);
    const format = formats[0];
    if (!format) throw new ExportError(`This device cannot encode video at ${width} × ${height}.`);
    const { enabled = false, threshold } = live.flashLimit ?? resolveFlashLimit(options) ?? {};
    return {
        scriptSrc,
        runUrl: new URL('./projectm-export-run.js', import.meta.url).href,
        contextConfig: contextConfigFor(options),
        width,
        height,
        fps,
        frames,
        videoBitrate: videoBitrate(request),
        audioBitrate: AUDIO_BITRATE,
        format,
        presets: presets.map(({ name, bytes, seed }) => ({ name, bytes, seed: seed >>> 0 })),
        switchBars: request.switchBars ?? 0,
        channels: song ? cutSong(song, startAt, frames / fps) : [],
        sampleRate: song?.sampleRate ?? DECODE_RATE,
        file: request.file ?? null,
        evalVars: request.evalVars ? { ...request.evalVars } : Object.fromEntries(live.evalVars),
        flashLimit: {
            enabled: request.flashLimit ?? enabled,
            ...(threshold === undefined ? {} : { threshold }),
        },
        feedbackPrecision: resolveFeedbackPrecision(options),
        lines: resolveLineSettings(options),
        rhythmHint: options.rhythmHint ?? 0,
        textureDirectory: resolveTextureDirectory(options.documentRef),
        hashFrames: request.hashFrames ?? false,
    };
}

/** One worker, from start to its last message; it is gone, engine and all, when the promise settles. */
function runWorker(job: ExportJob, { signal, onProgress }: ExportVideoOptions): Promise<ExportResult> {
    return new Promise((resolve, reject) => {
        const worker = new Worker(new URL('./projectm-export-worker.js', import.meta.url));
        const post = (message: ExportWorkerRequest, transfer: Transferable[] = []): void =>
            worker.postMessage(message, transfer);
        let killTimer: ReturnType<typeof setTimeout> | undefined;
        let first: { frame: number; at: number } | null = null;

        const cancel = (): void => {
            post({ type: 'cancel' });
            killTimer = setTimeout(() => finish(() => reject(abortError())), CANCEL_TIMEOUT_MS);
        };
        const finish = (settle: () => void): void => {
            clearTimeout(killTimer);
            signal?.removeEventListener('abort', cancel);
            worker.terminate();
            settle();
        };

        worker.onmessage = ({ data }: MessageEvent<ExportWorkerMessage>) => {
            switch (data.type) {
                case 'progress': {
                    const now = performance.now();
                    first ??= { frame: data.frame, at: now };
                    const rate = (data.frame - first.frame) / (now - first.at);
                    const left = rate > 0 ? (job.frames - data.frame) / rate / 1000 : null;
                    onProgress?.({ frame: data.frame, frames: job.frames, secondsLeft: left });
                    return;
                }
                case 'done': {
                    const { width, height, fps, frames, format } = job;
                    onProgress?.({ frame: frames, frames, secondsLeft: 0 });
                    finish(() =>
                        resolve({
                            blob: data.blob,
                            mimeType: format.mimeType,
                            extension: format.container,
                            width,
                            height,
                            frames,
                            seconds: frames / fps,
                            hasAudio: data.hasAudio,
                            ...(data.frameHashes ? { frameHashes: data.frameHashes } : {}),
                        })
                    );
                    return;
                }
                case 'failed':
                    finish(() => reject(data.cancelled ? abortError() : new ExportError(data.message)));
            }
        };
        worker.onerror = (event) => {
            finish(() => reject(new ExportError(`The export stopped: ${event.message || 'its worker did not load'}`)));
        };
        signal?.addEventListener('abort', cancel);
        post(
            { type: 'start', job },
            job.channels.map((channel) => channel.buffer as ArrayBuffer)
        );
    });
}

let running = false;

/**
 * Renders and encodes a video. One at a time: each has an engine of its own.
 * Rejects with an AbortError after `signal`, else with an {@link ExportError} whose
 * message can be shown.
 */
export async function exportVideo(source: ExportSource, request: ExportVideoOptions): Promise<ExportResult> {
    const reason = exportUnsupportedReason();
    if (reason) throw new ExportError(reason);
    const frames = validate(source, request);
    if (running) throw new ExportError('A video is already being exported.');
    running = true;

    const stop = new AbortController();
    const abort = (): void => stop.abort(abortError());
    request.signal?.addEventListener('abort', abort);
    source.events.addEventListener('destroy', abort);
    if (request.signal?.aborted) abort();
    const { signal } = stop;
    const { transport } = source;
    const canCap = transport?.supports('setQualityTierCeiling') ?? false;
    try {
        signal.throwIfAborted();
        const job = await buildJob(source, { ...request, signal }, frames);
        signal.throwIfAborted();
        // The live view gives its share of the GPU to the export.
        if (canCap) transport?.callVoid('setQualityTierCeiling', LOWEST_TIER);
        return await runWorker(job, { ...request, signal });
    } catch (error) {
        await discard(request.file);
        throw signal.aborted ? signal.reason : error;
    } finally {
        running = false;
        request.signal?.removeEventListener('abort', abort);
        source.events.removeEventListener('destroy', abort);
        if (canCap) transport?.callVoid('setQualityTierCeiling', qualityTierCeilingFor(source.options) ?? 0);
    }
}

/** The save dialog leaves an empty file behind; one that had contents before is not touched. */
async function discard(file: ExportVideoOptions['file']): Promise<void> {
    try {
        if (file && (await file.getFile()).size === 0) {
            await (file as FileSystemFileHandle & { remove?: () => Promise<void> }).remove?.();
        }
    } catch {
        // Gone, or not ours to remove.
    }
}
