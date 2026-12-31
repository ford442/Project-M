// GENERATED from projectm-recorder.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { openClipAudio } from './projectm-clip-audio.js';
import { createLogger } from './projectm-log.js';
const logger = createLogger('recorder');
export const CLIP_MIME_TYPES = [
    'video/mp4;codecs=avc1.640033,mp4a.40.2',
    'video/mp4;codecs=avc1,mp4a.40.2',
    'video/webm;codecs=vp8,opus',
    'video/webm;codecs=vp9,opus',
    'video/webm',
    'video/mp4',
];
export const SILENT_CLIP_MIME_TYPES = [
    'video/mp4;codecs=avc1.640033',
    'video/mp4;codecs=avc1',
    'video/webm;codecs=vp8',
    'video/webm;codecs=vp9',
    'video/webm',
    'video/mp4',
];
export const MAX_CLIP_SECONDS = 600;
export const MAX_COPY_SIDE = 1920;
const DEFAULT_CLIP_FPS = 60;
const TIMESLICE_MS = 1e3;
export class ClipError extends Error {
    constructor(code, message) {
        super(message);
        this.name = 'ClipError';
        this.code = code;
    }
}
export function pickClipMimeType(withAudio, recorder = globalThis.MediaRecorder) {
    if (typeof recorder?.isTypeSupported !== 'function') return null;
    const types = withAudio ? CLIP_MIME_TYPES : SILENT_CLIP_MIME_TYPES;
    return types.find((type) => recorder.isTypeSupported(type)) ?? null;
}
export function supportsClips(canvasCtor = globalThis.HTMLCanvasElement) {
    return typeof canvasCtor?.prototype?.captureStream === 'function' && pickClipMimeType(false) !== null;
}
export function copySize(width, height, maxSide = MAX_COPY_SIDE) {
    const scale = Math.min(1, maxSide / Math.max(width, height, 1));
    const even = (value) => Math.max(2, Math.round((value * scale) / 2) * 2);
    return { width: even(width), height: even(height) };
}
export function clipBitrate(width, height, fps) {
    return Math.round(Math.min(25e6, Math.max(4e6, width * height * fps * 0.1)));
}
export function clipLimitSeconds(seconds) {
    return seconds && seconds > 0 ? Math.min(MAX_CLIP_SECONDS, Math.max(1, seconds)) : MAX_CLIP_SECONDS;
}
const stopTracks = (stream) => {
    for (const track of stream.getTracks()) track.stop();
};
function openCopy(canvas, fps, documentRef) {
    const { width, height } = copySize(canvas.width, canvas.height);
    const copy = documentRef.createElement('canvas');
    copy.width = width;
    copy.height = height;
    const context2d = copy.getContext('2d', { alpha: false });
    if (!context2d) throw new ClipError('unsupported', 'This browser cannot copy the picture to record it.');
    let handle = 0;
    const draw = () => {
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
export async function startClip(options) {
    const documentRef = options.documentRef ?? document;
    const fps = options.fps ?? DEFAULT_CLIP_FPS;
    if (typeof options.canvas.captureStream !== 'function' || pickClipMimeType(false) === null) {
        throw new ClipError('unsupported', 'This browser cannot record video.');
    }
    const picture = openCopy(options.canvas, fps, documentRef);
    let audio = null;
    const release = () => {
        picture.dispose();
        audio?.dispose();
    };
    let recorder;
    try {
        if (options.audio !== false) audio = await openClipAudio();
        const mimeType = pickClipMimeType(audio !== null);
        if (!mimeType) throw new ClipError('unsupported', 'This browser cannot record video with sound.');
        recorder = new MediaRecorder(
            new MediaStream([...picture.stream.getVideoTracks(), ...(audio ? [audio.track] : [])]),
            {
                mimeType,
                videoBitsPerSecond: options.videoBitsPerSecond ?? clipBitrate(picture.width, picture.height, fps),
                audioBitsPerSecond: 192e3,
            }
        );
    } catch (error) {
        release();
        if (error instanceof ClipError) throw error;
        logger.warn('MediaRecorder refused:', error);
        throw new ClipError('unsupported', 'This browser could not start recording.');
    }
    const limitSeconds = clipLimitSeconds(options.seconds);
    const chunks = [];
    let startedAt = 0;
    let stoppedAt = 0;
    let failure = null;
    let limitTimer;
    const stop = () => {
        if (recorder.state !== 'inactive') recorder.stop();
    };
    const finished = new Promise((resolve, reject) => {
        recorder.ondataavailable = (event) => {
            if (event.data.size > 0) chunks.push(event.data);
        };
        recorder.onerror = (event) => {
            logger.warn('recording failed:', event);
            failure = new ClipError('failed', 'The browser stopped recording because of an error.');
            stop();
        };
        recorder.onstop = () => {
            stoppedAt = performance.now();
            clearTimeout(limitTimer);
            release();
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
                seconds: (stoppedAt - startedAt) / 1e3,
                width: picture.width,
                height: picture.height,
                hasAudio: audio !== null,
            });
        };
    });
    finished.catch(() => {});
    try {
        await new Promise((resolve, reject) => {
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
    limitTimer = setTimeout(stop, limitSeconds * 1e3);
    return {
        finished,
        hasAudio: audio !== null,
        limitSeconds,
        elapsedSeconds: () => ((stoppedAt || performance.now()) - startedAt) / 1e3,
        stop,
    };
}
export async function frameToPng(frame, documentRef = document) {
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
export function unpremultiply(data) {
    let straight = null;
    for (let i = 3; i < data.length; i += 4) {
        const alpha = data[i] ?? 255;
        if (alpha === 255) continue;
        straight ?? (straight = new Uint8ClampedArray(data));
        for (let c = i - 3; c < i; c += 1) straight[c] = alpha === 0 ? 0 : ((data[c] ?? 0) * 255) / alpha;
    }
    return straight ?? data;
}
export function clipFileName(presetName, extension, date = /* @__PURE__ */ new Date()) {
    const base = (presetName ?? '')
        .replace(/\.milk$/i, '')
        .replace(/[\u0000-\u001f<>:"/\\|?*]+/g, ' ')
        .replace(/\s+/g, ' ')
        .trim()
        .slice(0, 80)
        .trim();
    const two = (value) => String(value).padStart(2, '0');
    const stamp = `${date.getFullYear()}-${two(date.getMonth() + 1)}-${two(date.getDate())} ${two(date.getHours())}.${two(date.getMinutes())}.${two(date.getSeconds())}`;
    return `${['projectM', base, stamp].filter(Boolean).join(' ')}.${extension}`;
}
