// The sound of a clip recording (projectm-recorder.ts): one audio track that
// carries what the visualizer is playing.
//
// Two producers feed the engine, and both end up on a
// MediaStreamAudioDestinationNode here, never on the speakers a second time:
//
//   - the page's worklet node (songs it plays itself, media elements connected to
//     it: projectm-worklet-playback.js), whose output is what is heard;
//   - external players (the FLAC / MOD shells, tab capture), which post PCM to the
//     page and play in their own window; their chunks are scheduled one after the
//     other as they arrive (addExternalPcmTap(), projectm-external-pcm.ts).
//
// A media element from another origin that was loaded without CORS gives Web Audio
// digital silence, so a clip of it would be silent without saying so:
// clipAudioSource() reports it as 'blocked' and the page asks what to do.

import { getAudioContext } from './projectm-audio-bootstrap.js';
import { findMutedMediaElement } from './projectm-audio-element-source.js';
import { addExternalPcmTap, externalPcmActive } from './projectm-external-pcm.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('clip-audio');

/** What there is to record: something, nothing playing, or a source the browser will not let us read. */
export type ClipAudioSource = 'available' | 'none' | 'blocked';

export interface ClipAudio {
    track: MediaStreamTrack;
    dispose(): void;
}

/** How far ahead of now the first external chunk is scheduled: enough to ride out message jitter. */
const EXTERNAL_LEAD_SEC = 0.02;
/** An external stream this far ahead of the clock came late in a burst (or its player was seeked): it starts over. */
const EXTERNAL_MAX_AHEAD_SEC = 0.25;
/** A context the browser lets run does so well within this; one it does not may never say so. */
const RESUME_TIMEOUT_MS = 1000;

const workletNode = (): AudioNode | null => globalThis.projectMWorkletNode_Global_Cpp ?? null;

export function clipAudioSource(): ClipAudioSource {
    if (findMutedMediaElement()) return 'blocked';
    const context = getAudioContext();
    if (context?.state === 'running' && workletNode()) return 'available';
    return externalPcmActive() ? 'available' : 'none';
}

/**
 * Opens the clip's audio track. Null when there is nothing to record, or this
 * browser cannot make one or will not let it run (no click yet).
 */
export async function openClipAudio({
    audioContextCtor = globalThis.AudioContext,
}: { audioContextCtor?: typeof AudioContext | undefined } = {}): Promise<ClipAudio | null> {
    if (clipAudioSource() !== 'available') return null;
    const shared = getAudioContext();
    const node = workletNode();
    let context: AudioContext;
    let owned = false;
    if (shared && shared.state === 'running') {
        context = shared;
    } else {
        // Only external players: the page never made an AudioContext of its own.
        if (typeof audioContextCtor !== 'function') return null;
        context = new audioContextCtor();
        owned = true;
        await Promise.race([
            context.resume().catch((error: unknown) => logger.warn('AudioContext.resume() failed:', error)),
            new Promise((resolve) => setTimeout(resolve, RESUME_TIMEOUT_MS)),
        ]);
        if (context.state !== 'running') {
            void context.close();
            return null;
        }
    }

    const destination = context.createMediaStreamDestination();
    const track = destination.stream.getAudioTracks()[0];
    if (!track) {
        if (owned) void context.close();
        return null;
    }
    if (node && node.context === context) node.connect(destination);
    const removeTap = addExternalPcmTap(createScheduler(context, destination));

    let disposed = false;
    return {
        track,
        dispose() {
            if (disposed) return;
            disposed = true;
            removeTap();
            if (node && node.context === context) {
                try {
                    node.disconnect(destination);
                } catch {
                    // The page's audio graph was closed meanwhile.
                }
            }
            track.stop();
            if (owned) void context.close();
        },
    };
}

/** Plays interleaved chunks into `destination`, each starting where the one before it ended. */
function createScheduler(context: AudioContext, destination: AudioNode) {
    let nextTime = 0;
    const scheduled = new Set<AudioBufferSourceNode>();
    return (samples: Float32Array, channels: number, sampleRate: number | undefined, frames: number): void => {
        if (frames <= 0) return;
        const rate = sampleRate && sampleRate >= 8000 && sampleRate <= 96000 ? sampleRate : context.sampleRate;
        const buffer = context.createBuffer(Math.min(2, channels), frames, rate);
        for (let channel = 0; channel < buffer.numberOfChannels; channel += 1) {
            const data = buffer.getChannelData(channel);
            for (let i = 0; i < frames; i += 1) data[i] = samples[i * channels + channel] ?? 0;
        }
        const now = context.currentTime;
        if (nextTime < now || nextTime > now + EXTERNAL_MAX_AHEAD_SEC) {
            // What is still to play would sound together with what comes now.
            for (const late of scheduled) late.stop();
            scheduled.clear();
            nextTime = now + EXTERNAL_LEAD_SEC;
        }
        const source = context.createBufferSource();
        scheduled.add(source);
        source.onended = () => scheduled.delete(source);
        source.buffer = buffer;
        source.connect(destination);
        source.start(nextTime);
        nextTime += buffer.duration;
    };
}
