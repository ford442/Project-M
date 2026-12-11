// GENERATED from projectm-pcm-test-sender.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createLogger } from './projectm-log.js';
const logger = createLogger('pcm-test-sender');
const AUDIO_CHANNEL_NAME = 'projectm-audio';
export function createPcmTestSender({ windowRef = window } = {}) {
    let raf = null;
    let context = null;
    let channel = null;
    let stream = null;
    let starting = false;
    function post(message) {
        try {
            const opener = windowRef.opener;
            if (opener) opener.postMessage(message, '*');
            const parent = windowRef.parent;
            if (parent && parent !== windowRef) parent.postMessage(message, '*');
        } catch {}
        try {
            channel?.postMessage(message);
        } catch {}
    }
    function stop() {
        if (raf !== null) windowRef.cancelAnimationFrame(raf);
        raf = null;
        for (const track of stream?.getTracks() ?? []) track.stop();
        stream = null;
        try {
            channel?.close();
        } catch {}
        channel = null;
        if (context) {
            void context.close().catch(() => {});
        }
        context = null;
    }
    async function start(useMic = false) {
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
            if (context !== audioContext) return;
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
            const tick = () => {
                analyser.getFloatTimeDomainData(buf);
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
