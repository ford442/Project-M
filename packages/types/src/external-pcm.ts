/**
 * The external-PCM wire protocol: what a player (FLAC, MOD, the PCM bridge, the
 * test sender) posts to the projectM host, and what the host's receiver
 * (html/projectm-external-pcm.ts) accepts.
 *
 * Senders: `window.postMessage` to the opener/parent (cross-origin safe) or the
 * same-origin `BroadcastChannel('projectm-audio')`. Both carry the same message.
 * The receiver treats every field as untrusted input (it is page-origin data),
 * so these types describe what a well-behaved sender posts, not what arrives.
 *
 * Every member of {@link ExternalPcmWireMessage} must be posted by some sender
 * and handled by the receiver: tests/web/external-pcm-protocol.test.mjs reads
 * the sources and fails when either side lags the union.
 */

/** A PCM chunk queued for, or fed to, the engine. */
export interface ExternalPcmChunk {
    buffer: Float32Array;
    channels: number;
    sampleRate: number | undefined;
}

/**
 * One block of PCM. Interleaved when `channels` is 2, mono when 1.
 *
 * `producer` and `seq` are the bridge's tagging: the receiver drops untagged
 * PCM while a tagged producer is active (the player bundle's own senders cannot
 * be turned off) and drops repeated sequence numbers.
 */
export interface ExternalPcmMessage {
    type: 'pcm';
    buffer: Float32Array;
    channels: number;
    sampleRate?: number | undefined;
    producer?: string | undefined;
    seq?: number | undefined;
}

/** Everything that crosses the external-PCM channel. Add new message types here. */
export type ExternalPcmWireMessage = ExternalPcmMessage;
