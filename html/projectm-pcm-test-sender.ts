// projectm-pcm-test-sender.ts
//
// A stand-in for the external players while developing the PCM bridge: a tone
// (or the microphone) analysed on this page and posted to projectM exactly the
// way the FLAC/MOD players post it — an `ExternalPcmMessage`
// (`{ type: 'pcm', buffer, channels: 1 }`, packages/types/src/external-pcm.ts)
// to the opener and the parent, and on the legacy BroadcastChannel('projectm-audio')
// for hosts that only listen there.
//
// It moved here from projectm-core.html's inline script. The page shell
// (projectm-app-shell.js) publishes start/stop as
// `window.startLocalProjectMTestSender(useMic)` / `window.stopLocalProjectMTestSender()`
// for the console, and the UI shows the small debug panel on localhost or with
// ?debugSender.

import type { ExternalPcmMessage } from '@projectm/types/external-pcm';

import { createLogger } from './projectm-log.js';

const logger = createLogger('pcm-test-sender');

/** The channel legacy hosts listen on (same-origin only). */
const AUDIO_CHANNEL_NAME = 'projectm-audio';

export interface PcmTestSender {
    start(useMic?: boolean): Promise<void>;
    stop(): void;
    running(): boolean;
    /** Same as stop(). */
    dispose(): void;
}

/** The slice of `window` the sender uses; a real `Window` satisfies it. */
export type PcmTestSenderWindow = Pick<
    Window,
    'opener' | 'parent' | 'requestAnimationFrame' | 'cancelAnimationFrame' | 'navigator'
> & { AudioContext?: typeof AudioContext; webkitAudioContext?: typeof AudioContext };

export function createPcmTestSender({
    windowRef = window as unknown as PcmTestSenderWindow,
}: { windowRef?: PcmTestSenderWindow } = {}): PcmTestSender {
    let raf: number | null = null;
    let context: AudioContext | null = null;
    let channel: BroadcastChannel | null = null;
    let stream: MediaStream | null = null;
    let starting = false;

    function post(message: ExternalPcmMessage): void {
        try {
            const opener = windowRef.opener as Window | null;
            if (opener) opener.postMessage(message, '*');
            const parent = windowRef.parent as Window | null;
            if (parent && (parent as unknown) !== windowRef) parent.postMessage(message, '*');
        } catch {
            // A cross-origin opener that went away: the BroadcastChannel post still runs.
        }
        try {
            channel?.postMessage(message);
        } catch {
            // Closed between frames.
        }
    }

    function stop(): void {
        if (raf !== null) windowRef.cancelAnimationFrame(raf);
        raf = null;
        for (const track of stream?.getTracks() ?? []) track.stop();
        stream = null;
        try {
            channel?.close();
        } catch {
            // already closed
        }
        channel = null;
        if (context) {
            void context.close().catch(() => {});
        }
        context = null;
    }

    async function start(useMic = false): Promise<void> {
        if (raf !== null || starting) {
            logger.warn('already running');
            return;
        }
        starting = true;
        try {
            const Ctor = windowRef.AudioContext ?? windowRef.webkitAudioContext;
            if (!Ctor) {
                logger.warn('no AudioContext in this browser');
                return;
            }
            const audioContext = new Ctor();
            context = audioContext;
            const analyser = audioContext.createAnalyser();
            analyser.fftSize = 2048;
            analyser.smoothingTimeConstant = 0.2;

            let usingMic = false;
            if (useMic) {
                try {
                    const granted = await windowRef.navigator.mediaDevices.getUserMedia({ audio: true });
                    if (context !== audioContext) {
                        // stop() ran while the permission prompt was up.
                        for (const track of granted.getTracks()) track.stop();
                        return;
                    }
                    stream = granted;
                    audioContext.createMediaStreamSource(stream).connect(analyser);
                    usingMic = true;
                    logger.log('Using microphone input for projectM PCM');
                } catch (error) {
                    logger.error('Mic access denied, falling back to a generated tone', error);
                }
            }
            if (context !== audioContext) return; // stopped while the mic prompt was up
            if (!usingMic) {
                const osc = audioContext.createOscillator();
                osc.type = 'sawtooth';
                osc.frequency.value = 110;
                const gain = audioContext.createGain();
                gain.gain.value = 0.3;
                const filter = audioContext.createBiquadFilter();
                filter.type = 'lowpass';
                filter.frequency.value = 800;
                osc.connect(filter);
                filter.connect(gain);
                gain.connect(analyser);
                osc.start();
                logger.log('Using a generated tone (saw + filter) for projectM PCM');
            }

            channel = new BroadcastChannel(AUDIO_CHANNEL_NAME);
            const buf = new Float32Array(analyser.fftSize);
            const tick = (): void => {
                analyser.getFloatTimeDomainData(buf);
                // A copy: the analyser's view is live.
                post({ type: 'pcm', buffer: buf.slice(0), channels: 1 });
                raf = windowRef.requestAnimationFrame(tick);
            };
            raf = windowRef.requestAnimationFrame(tick);
            logger.log('Running. Call window.stopLocalProjectMTestSender() to stop.');
        } finally {
            starting = false;
        }
    }

    return {
        start,
        stop,
        running: () => raf !== null,
        dispose: stop,
    };
}
