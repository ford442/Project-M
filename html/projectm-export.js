// GENERATED from projectm-export.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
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
export const EXPORT_SIZES = Object.freeze([
    { id: '1080p60', label: '1080p, 60 fps', width: 1920, height: 1080, fps: 60 },
    { id: '4k30', label: '4K, 30 fps', width: 3840, height: 2160, fps: 30 },
    { id: 'vertical', label: 'Vertical 1080 × 1920, 60 fps', width: 1080, height: 1920, fps: 60 },
    { id: 'square', label: 'Square 1080 × 1080, 60 fps', width: 1080, height: 1080, fps: 60 },
]);
export const MEMORY_FILE_BYTES = 512 * 1024 * 1024;
const BITS_PER_PIXEL = 0.12;
const AUDIO_BITRATE = 192e3;
const DECODE_RATE = 48e3;
const CANCEL_TIMEOUT_MS = 3e3;
const LOWEST_TIER = 2;
export class ExportError extends Error {
    constructor(message) {
        super(message);
        this.name = 'ExportError';
    }
}
const abortError = () => new DOMException('The export was cancelled.', 'AbortError');
export const videoBitrate = ({ width, height, fps }) =>
    Math.round(Math.min(8e7, Math.max(2e6, width * height * fps * BITS_PER_PIXEL)));
export const maxSecondsInMemory = (size) => Math.floor((MEMORY_FILE_BYTES * 8) / (videoBitrate(size) + AUDIO_BITRATE));
export const canStreamToDisk = (windowRef = window) => 'showSaveFilePicker' in windowRef;
export function exportUnsupportedReason(scope = globalThis) {
    const needs = ['Worker', 'OffscreenCanvas', 'VideoEncoder', 'VideoFrame'];
    return needs.every((name) => name in scope) ? null : 'This browser cannot encode video files.';
}
export async function exportFormats(size) {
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
    const formats = [];
    if (webmVideo) {
        formats.push({
            container: 'webm',
            videoCodec: webmVideo,
            audioCodec: webmAudio,
            mimeType: 'video/webm',
        });
    }
    if (mp4Video) {
        const mp4 = {
            container: 'mp4',
            videoCodec: mp4Video,
            audioCodec: mp4Audio,
            mimeType: 'video/mp4',
        };
        if (mp4Video === 'avc') formats.unshift(mp4);
        else formats.push(mp4);
    }
    return formats;
}
export function decodeSong(bytes) {
    return new OfflineAudioContext(2, 1, DECODE_RATE).decodeAudioData(bytes).catch(() => {
        throw new ExportError('This browser cannot decode that song.');
    });
}
export function cutSong(song, startAt, seconds) {
    const length = Math.round(seconds * song.sampleRate);
    const start = Math.round(startAt * song.sampleRate);
    return Array.from({ length: Math.min(2, song.numberOfChannels) }, (_, index) => {
        const out = new Float32Array(length);
        out.set(song.getChannelData(index).subarray(start, start + length));
        return out;
    });
}
export async function readPreset(source, signal) {
    const { name, seed, bytes, url } = source;
    if (bytes) return { name, seed, bytes };
    return { name, seed, bytes: await fetchPresetBytes(url ?? '', { signal }) };
}
function validate({ preset }, options) {
    const { width, height, fps, seconds, switchBars = 0, file } = options;
    const presets = options.presets ?? [preset].filter(Boolean);
    for (const side of [width, height]) {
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
async function resolveGlue({ options, baseUrl }, signal) {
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
async function buildJob(source, request, frames) {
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
            ...(threshold === void 0 ? {} : { threshold }),
        },
        feedbackPrecision: resolveFeedbackPrecision(options),
        lines: resolveLineSettings(options),
        rhythmHint: options.rhythmHint ?? 0,
        textureDirectory: resolveTextureDirectory(options.documentRef),
        hashFrames: request.hashFrames ?? false,
    };
}
function runWorker(job, { signal, onProgress }) {
    return new Promise((resolve, reject) => {
        const worker = new Worker(new URL('./projectm-export-worker.js', import.meta.url));
        const post = (message, transfer = []) => worker.postMessage(message, transfer);
        let killTimer;
        let first = null;
        const cancel = () => {
            post({ type: 'cancel' });
            killTimer = setTimeout(() => finish(() => reject(abortError())), CANCEL_TIMEOUT_MS);
        };
        const finish = (settle) => {
            clearTimeout(killTimer);
            signal?.removeEventListener('abort', cancel);
            worker.terminate();
            settle();
        };
        worker.onmessage = ({ data }) => {
            switch (data.type) {
                case 'progress': {
                    const now = performance.now();
                    first ?? (first = { frame: data.frame, at: now });
                    const rate = (data.frame - first.frame) / (now - first.at);
                    const left = rate > 0 ? (job.frames - data.frame) / rate / 1e3 : null;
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
            job.channels.map((channel) => channel.buffer)
        );
    });
}
let running = false;
export async function exportVideo(source, request) {
    const reason = exportUnsupportedReason();
    if (reason) throw new ExportError(reason);
    const frames = validate(source, request);
    if (running) throw new ExportError('A video is already being exported.');
    running = true;
    const stop = new AbortController();
    const abort = () => stop.abort(abortError());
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
async function discard(file) {
    try {
        if (file && (await file.getFile()).size === 0) {
            await file.remove?.();
        }
    } catch {}
}
