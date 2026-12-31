// GENERATED from projectm-clip-audio.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { getAudioContext } from './projectm-audio-bootstrap.js';
import { findMutedMediaElement } from './projectm-audio-element-source.js';
import { addExternalPcmTap, externalPcmActive } from './projectm-external-pcm.js';
import { createLogger } from './projectm-log.js';
const logger = createLogger('clip-audio');
const EXTERNAL_LEAD_SEC = 0.02;
const EXTERNAL_MAX_AHEAD_SEC = 0.25;
const workletNode = () => globalThis.projectMWorkletNode_Global_Cpp ?? null;
export function clipAudioSource() {
    if (findMutedMediaElement()) return 'blocked';
    const context = getAudioContext();
    if (context?.state === 'running' && workletNode()) return 'available';
    return externalPcmActive() ? 'available' : 'none';
}
export function openClipAudio({ audioContextCtor = globalThis.AudioContext } = {}) {
    if (clipAudioSource() !== 'available') return null;
    const shared = getAudioContext();
    const node = workletNode();
    let context;
    let owned = false;
    if (shared && shared.state === 'running') {
        context = shared;
    } else {
        if (typeof audioContextCtor !== 'function') return null;
        context = new audioContextCtor();
        owned = true;
        context.resume().catch((error) => logger.warn('AudioContext.resume() failed:', error));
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
                } catch {}
            }
            track.stop();
            if (owned) void context.close();
        },
    };
}
function createScheduler(context, destination) {
    let nextTime = 0;
    return (samples, channels, sampleRate, frames) => {
        if (frames <= 0) return;
        const rate = sampleRate && sampleRate >= 8e3 && sampleRate <= 96e3 ? sampleRate : context.sampleRate;
        const buffer = context.createBuffer(Math.min(2, channels), frames, rate);
        for (let channel = 0; channel < buffer.numberOfChannels; channel += 1) {
            const data = buffer.getChannelData(channel);
            for (let i = 0; i < frames; i += 1) data[i] = samples[i * channels + channel] ?? 0;
        }
        const now = context.currentTime;
        if (nextTime < now || nextTime > now + EXTERNAL_MAX_AHEAD_SEC) nextTime = now + EXTERNAL_LEAD_SEC;
        const source = context.createBufferSource();
        source.buffer = buffer;
        source.connect(destination);
        source.start(nextTime);
        nextTime += buffer.duration;
    };
}
