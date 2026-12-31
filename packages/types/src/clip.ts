// A live recording of what is on screen (@projectm/types/clip):
// ProjectMContext.recordClip() and html/projectm-recorder.ts.

export interface ClipOptions {
    /** The canvas on screen (`context.canvas`). */
    canvas: HTMLCanvasElement;
    /** Stops by itself after this long; 600 at most, and when omitted. */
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
    /** Settles once the file is complete. Rejects with a `ClipError` (`code`: `'unsupported'`, `'failed'` or `'empty'`). */
    readonly finished: Promise<Clip>;
    readonly hasAudio: boolean;
    /** When it stops by itself, in seconds. */
    readonly limitSeconds: number;
    elapsedSeconds(): number;
    /** Ends the recording and keeps it. */
    stop(): void;
}
