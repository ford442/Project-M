// The video export (@projectm/types/export): what exportVideo() takes and gives
// back, and the messages between the page (html/projectm-export.ts) and the export
// worker (html/projectm-export-worker.ts), which has an engine of its own.
//
// Types only, like render-worker.ts: both sides post through functions typed with
// the unions below.

import type { FeedbackPrecisionBits, FlashLimitSettings, LineSettings, WasmContextConfig } from './render-worker.js';

/** One preset of an export's timeline. */
export interface ExportPreset {
    /** File name, for messages. */
    name: string;
    /** The .milk file. */
    bytes: Uint8Array;
    /** Where its random values start; the same seed gives the same scene. */
    seed: number;
}

export type ExportContainer = 'mp4' | 'webm';

/** What this device can encode at one size and frame rate. */
export interface ExportFormat {
    container: ExportContainer;
    videoCodec: 'avc' | 'hevc' | 'vp9' | 'av1' | 'vp8';
    /** null: this device has no encoder for a sound track in this container. */
    audioCodec: 'aac' | 'opus' | null;
    mimeType: string;
}

export interface ExportProgress {
    frame: number;
    frames: number;
    /** Seconds until the end at the rate so far; null before there is one. */
    secondsLeft: number | null;
}

export interface ExportResult {
    /** The file, or null when it was written to `ExportVideoOptions.file`. */
    blob: Blob | null;
    mimeType: string;
    extension: ExportContainer;
    width: number;
    height: number;
    frames: number;
    seconds: number;
    hasAudio: boolean;
    /** With `hashFrames`: a hash of every frame's pixels, before encoding. */
    frameHashes?: string[];
}

/** The parts of an AudioBuffer an export reads (a worker has no such type). */
export interface DecodedSong {
    readonly sampleRate: number;
    readonly numberOfChannels: number;
    getChannelData(channel: number): Float32Array;
}

export interface ExportVideoOptions {
    /** The presets, in order. More than one needs `switchBars`. Default: the one on screen, as it started. */
    presets?: readonly ExportPreset[];
    width: number;
    height: number;
    fps: number;
    seconds: number;
    /**
     * The song: decoded, or a file the browser can decode. The engine hears, and the
     * file carries, these samples from `startAt` on; silence after its end. None: no
     * sound track, and the engine hears silence.
     */
    audio?: DecodedSong | ArrayBuffer | null;
    /** Second of the song the video starts at. */
    startAt?: number;
    /** Bars (of four beats) per preset. */
    switchBars?: number;
    /** From exportFormats(); the first one by default. */
    format?: ExportFormat;
    /** A file from showSaveFilePicker(): the video goes to disk as it is made, at any length. */
    file?: FileSystemFileHandle | null;
    /** Values held for per-frame variables (`{ q1: 0.5 }`). Default: the ones setEvalVar() holds now. */
    evalVars?: Readonly<Record<string, number>>;
    /** The flash limiter. Default: as it is on the live view. */
    flashLimit?: boolean;
    /** Aborting stops the export, frees its engine and rejects with an AbortError. */
    signal?: AbortSignal;
    onProgress?: (progress: ExportProgress) => void;
    /** For tests: also hash each frame's pixels. Reads every frame back, so it is slow. */
    hashFrames?: boolean;
}

/** Everything the worker needs, in values that can be posted. */
export interface ExportJob {
    /** The Emscripten glue to importScripts(): a WebGL 2 build, absolute URL. */
    scriptSrc: string;
    /** projectm-export-run.js, which the worker import()s. */
    runUrl: string;
    contextConfig: WasmContextConfig;
    width: number;
    height: number;
    fps: number;
    frames: number;
    videoBitrate: number;
    audioBitrate: number;
    format: ExportFormat;
    presets: ExportPreset[];
    switchBars: number;
    /** Planar samples of exactly the exported range, one array per channel; empty without a song. */
    channels: Float32Array[];
    sampleRate: number;
    file: FileSystemFileHandle | null;
    evalVars: Record<string, number>;
    flashLimit: FlashLimitSettings | null;
    feedbackPrecision: FeedbackPrecisionBits | null;
    lines: LineSettings | null;
    rhythmHint: number;
    /** Directory listing of the page's textures, absolute URL. */
    textureDirectory: string | null;
    hashFrames: boolean;
}

/** Page → worker. */
export type ExportWorkerRequest = { type: 'start'; job: ExportJob } | { type: 'cancel' };

/** Worker → page. `failed` with `cancelled` answers a 'cancel'. */
export type ExportWorkerMessage =
    | { type: 'progress'; frame: number }
    | { type: 'done'; blob: Blob | null; hasAudio: boolean; frameHashes: string[] | null }
    | { type: 'failed'; message: string; cancelled: boolean };
