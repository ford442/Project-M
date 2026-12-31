// Records what the visualizer shows and plays into a video file, live
// (docs/HOST_LAYER.md "Recording a clip"): the canvas's captureStream() plus the
// page's sound (projectm-clip-audio.ts) into a MediaRecorder. Nothing leaves the
// browser: the result is a Blob.
//
// This module is loaded the first time somebody records (app-shell/clips.js
// imports it on demand), so it costs a page that never does nothing.
//
// The picture is recorded from a copy: each frame of the engine's canvas is drawn
// onto a plain canvas whose size never changes. The engine's own canvas can be
// captured too (Chromium does it even for the render worker's placeholder), but it
// changes size whenever the quality governor, the window or fullscreen says so, and
// an H.264 MP4 cannot: players stop at the change. The copy is also what makes odd
// sizes, a see-through canvas (Glass Layer) and a 4K window recordable.

import type { ProjectMCapturedFrame } from '@projectm/types/context';

import { openClipAudio } from './projectm-clip-audio.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('recorder');

/** Recording formats, best first: MP4 with H.264 and AAC plays everywhere, WebM where a browser cannot write that. */
export const CLIP_MIME_TYPES: readonly string[] = [
    'video/mp4;codecs=avc1.640033,mp4a.40.2',
    'video/mp4;codecs=avc1,mp4a.40.2',
    'video/webm;codecs=vp8,opus',
    'video/webm;codecs=vp9,opus',
    'video/webm',
    'video/mp4',
];

/** The same without a sound track. */
export const SILENT_CLIP_MIME_TYPES: readonly string[] = [
    'video/mp4;codecs=avc1.640033',
    'video/mp4;codecs=avc1',
    'video/webm;codecs=vp8',
    'video/webm;codecs=vp9',
    'video/webm',
    'video/mp4',
];

/** "Until stopped" stops here on its own: the clip is held in the browser until it is saved. */
export const MAX_CLIP_SECONDS = 600;
/** The copy canvas's longest side. */
export const MAX_COPY_SIDE = 1920;
const DEFAULT_CLIP_FPS = 60;
/** MediaRecorder hands over what it has this often, so a long clip is not one allocation at the end. */
const TIMESLICE_MS = 1000;

export type ClipErrorCode = 'unsupported' | 'failed' | 'empty';

export class ClipError extends Error {
    code: ClipErrorCode;
    constructor(code: ClipErrorCode, message: string) {
        super(message);
        this.name = 'ClipError';
        this.code = code;
    }
}

export interface ClipOptions {
    /** The canvas on screen (`context.canvas`). */
    canvas: HTMLCanvasElement;
    /** Stops by itself after this long; {@link MAX_CLIP_SECONDS} at most, and when omitted. */
    seconds?: number | undefined;
    fps?: number | undefined;
    /** False records no sound. Defaults to true: whatever the visualizer is playing. */
    audio?: boolean | undefined;
    videoBitsPerSecond?: number | undefined;
    documentRef?: Document | undefined;
}

export interface Clip {
    blob: Blob;
    /** The container without parameters: `video/mp4` or `video/webm`. */
    mimeType: string;
    extension: 'mp4' | 'webm';
    /** Seconds from the first to the last recorded moment, by the wall clock. */
    seconds: number;
    width: number;
    height: number;
    hasAudio: boolean;
}

export interface ClipRecording {
    /** Settles once the file is complete. Rejects with a {@link ClipError}. */
    readonly finished: Promise<Clip>;
    readonly hasAudio: boolean;
    /** When it stops by itself, in seconds. */
    readonly limitSeconds: number;
    elapsedSeconds(): number;
    /** Ends the recording and keeps it. */
    stop(): void;
}

type TypeProbe = Pick<typeof MediaRecorder, 'isTypeSupported'>;

/** The first format of the preference list this browser can record, or null. */
export function pickClipMimeType(withAudio: boolean, recorder: TypeProbe | undefined = globalThis.MediaRecorder) {
    if (typeof recorder?.isTypeSupported !== 'function') return null;
    const types = withAudio ? CLIP_MIME_TYPES : SILENT_CLIP_MIME_TYPES;
    return types.find((type) => recorder.isTypeSupported(type)) ?? null;
}

/** Whether this browser can record a clip at all. */
export function supportsClips(canvasCtor: typeof HTMLCanvasElement | undefined = globalThis.HTMLCanvasElement) {
    return typeof canvasCtor?.prototype?.captureStream === 'function' && pickClipMimeType(false) !== null;
}

/** The size of the copy: the canvas's shape, even on both sides (H.264 needs it), at most `maxSide` long. */
export function copySize(width: number, height: number, maxSide = MAX_COPY_SIDE): { width: number; height: number } {
    const scale = Math.min(1, maxSide / Math.max(width, height, 1));
    const even = (value: number) => Math.max(2, Math.round((value * scale) / 2) * 2);
    return { width: even(width), height: even(height) };
}

/** 0.1 bits per pixel, within what a phone can still store and a preset's noise still needs. */
export function clipBitrate(width: number, height: number, fps: number): number {
    return Math.round(Math.min(25e6, Math.max(4e6, width * height * fps * 0.1)));
}

/** Seconds within 1..{@link MAX_CLIP_SECONDS}; the maximum for "until stopped". */
export function clipLimitSeconds(seconds: number | undefined): number {
    return seconds && seconds > 0 ? Math.min(MAX_CLIP_SECONDS, Math.max(1, seconds)) : MAX_CLIP_SECONDS;
}

interface Picture {
    stream: MediaStream;
    width: number;
    height: number;
    dispose(): void;
}

const stopTracks = (stream: MediaStream): void => {
    for (const track of stream.getTracks()) track.stop();
};

function openCopy(canvas: HTMLCanvasElement, fps: number, documentRef: Document): Picture {
    const { width, height } = copySize(canvas.width, canvas.height);
    const copy = documentRef.createElement('canvas');
    copy.width = width;
    copy.height = height;
    const context2d = copy.getContext('2d', { alpha: false });
    if (!context2d) throw new ClipError('unsupported', 'This browser cannot copy the picture to record it.');
    let handle = 0;
    const draw = (): void => {
        // The canvas may change shape while it is recorded (fullscreen); the clip keeps its own.
        const scale = Math.min(width / Math.max(1, canvas.width), height / Math.max(1, canvas.height));
        const w = canvas.width * scale;
        const h = canvas.height * scale;
        context2d.fillStyle = '#000';
        context2d.fillRect(0, 0, width, height);
        context2d.drawImage(canvas, (width - w) / 2, (height - h) / 2, w, h);
        handle = requestAnimationFrame(draw);
    };
    draw();
    const stream = copy.captureStream(fps);
    return {
        stream,
        width,
        height,
        dispose() {
            cancelAnimationFrame(handle);
            stopTracks(stream);
        },
    };
}

/**
 * Starts recording. Resolves once the recorder runs; `finished` settles when the
 * clip is complete.
 */
export async function startClip(options: ClipOptions): Promise<ClipRecording> {
    const documentRef = options.documentRef ?? document;
    const fps = options.fps ?? DEFAULT_CLIP_FPS;
    if (typeof options.canvas.captureStream !== 'function' || pickClipMimeType(false) === null) {
        throw new ClipError('unsupported', 'This browser cannot record video.');
    }
    const picture = openCopy(options.canvas, fps, documentRef);
    const audio = options.audio === false ? null : openClipAudio();
    const release = (): void => {
        picture.dispose();
        audio?.dispose();
    };

    let recorder: MediaRecorder;
    try {
        const mimeType = pickClipMimeType(audio !== null);
        if (!mimeType) throw new ClipError('unsupported', 'This browser cannot record video with sound.');
        recorder = new MediaRecorder(
            new MediaStream([...picture.stream.getVideoTracks(), ...(audio ? [audio.track] : [])]),
            {
                mimeType,
                videoBitsPerSecond: options.videoBitsPerSecond ?? clipBitrate(picture.width, picture.height, fps),
                audioBitsPerSecond: 192_000,
            }
        );
    } catch (error) {
        release();
        if (error instanceof ClipError) throw error;
        logger.warn('MediaRecorder refused:', error);
        throw new ClipError('unsupported', 'This browser could not start recording.');
    }

    const limitSeconds = clipLimitSeconds(options.seconds);
    const chunks: Blob[] = [];
    let startedAt = 0;
    let stoppedAt = 0;
    let failure: ClipError | null = null;
    let limitTimer: ReturnType<typeof setTimeout> | undefined;
    const stop = (): void => {
        if (recorder.state !== 'inactive') recorder.stop();
    };

    const finished = new Promise<Clip>((resolve, reject) => {
        recorder.ondataavailable = (event) => {
            if (event.data.size > 0) chunks.push(event.data);
        };
        recorder.onerror = (event) => {
            logger.warn('recording failed:', event);
            failure = new ClipError('failed', 'The browser stopped recording because of an error.');
            // The spec stops the recorder itself; some browsers leave it running.
            stop();
        };
        recorder.onstop = () => {
            stoppedAt = performance.now();
            clearTimeout(limitTimer);
            release();
            // What was recorded before an error is still a clip.
            const mimeType = (recorder.mimeType || 'video/webm').split(';')[0] ?? 'video/webm';
            const blob = new Blob(chunks, { type: mimeType });
            if (blob.size === 0) {
                reject(failure ?? new ClipError('empty', 'Nothing was recorded.'));
                return;
            }
            resolve({
                blob,
                mimeType,
                extension: mimeType === 'video/mp4' ? 'mp4' : 'webm',
                seconds: (stoppedAt - startedAt) / 1000,
                width: picture.width,
                height: picture.height,
                hasAudio: audio !== null,
            });
        };
    });
    // A caller that only awaits startClip() must not see an unhandled rejection for a clip it never asked about.
    finished.catch(() => {});

    try {
        await new Promise<void>((resolve, reject) => {
            recorder.onstart = () => resolve();
            finished.catch(reject);
            startedAt = performance.now();
            recorder.start(TIMESLICE_MS);
        });
    } catch (error) {
        release();
        if (error instanceof ClipError) throw error;
        logger.warn('MediaRecorder.start() failed:', error);
        throw new ClipError('failed', 'This browser could not start recording.');
    }
    startedAt = performance.now();
    limitTimer = setTimeout(stop, limitSeconds * 1000);

    return {
        finished,
        hasAudio: audio !== null,
        limitSeconds,
        elapsedSeconds: () => ((stoppedAt || performance.now()) - startedAt) / 1000,
        stop,
    };
}

/**
 * A captured frame as a PNG. The engine's canvas is premultiplied, a PNG is not,
 * so a see-through frame (Glass Layer) is divided back.
 */
export async function frameToPng(frame: ProjectMCapturedFrame, documentRef: Document = document): Promise<Blob> {
    const canvas = documentRef.createElement('canvas');
    canvas.width = frame.width;
    canvas.height = frame.height;
    const context2d = canvas.getContext('2d');
    if (!context2d) throw new ClipError('failed', 'This browser could not make the picture.');
    const pixels = context2d.createImageData(frame.width, frame.height);
    pixels.data.set(unpremultiply(frame.data));
    context2d.putImageData(pixels, 0, 0);
    return new Promise((resolve, reject) => {
        canvas.toBlob((blob) => {
            if (blob) resolve(blob);
            else reject(new ClipError('failed', 'This browser could not make the picture.'));
        }, 'image/png');
    });
}

/** Straight-alpha RGBA of premultiplied RGBA; the same array when every pixel is opaque. */
export function unpremultiply(data: Uint8ClampedArray): Uint8ClampedArray {
    let straight: Uint8ClampedArray | null = null;
    for (let i = 3; i < data.length; i += 4) {
        const alpha = data[i] ?? 255;
        if (alpha === 255) continue;
        straight ??= new Uint8ClampedArray(data);
        for (let c = i - 3; c < i; c += 1) straight[c] = alpha === 0 ? 0 : ((data[c] ?? 0) * 255) / alpha;
    }
    return straight ?? data;
}

/** `projectM Geiss - Swirl 2026-12-31 18.05.09.mp4`: the preset's name, safe in a file system, and the time. */
export function clipFileName(presetName: string | undefined, extension: string, date: Date = new Date()): string {
    const base = (presetName ?? '')
        .replace(/\.milk$/i, '')
        // eslint-disable-next-line no-control-regex -- control characters are exactly what a file name must not hold
        .replace(/[\u0000-\u001f<>:"/\\|?*]+/g, ' ')
        .replace(/\s+/g, ' ')
        .trim()
        .slice(0, 80)
        .trim();
    const two = (value: number): string => String(value).padStart(2, '0');
    const stamp =
        `${date.getFullYear()}-${two(date.getMonth() + 1)}-${two(date.getDate())} ` +
        `${two(date.getHours())}.${two(date.getMinutes())}.${two(date.getSeconds())}`;
    return `${['projectM', base, stamp].filter(Boolean).join(' ')}.${extension}`;
}
