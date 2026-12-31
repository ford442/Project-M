// GENERATED from projectm-external-pcm.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { DEFAULT_HOST } from './generated/projectm-wasm-api.js';
import { feedPcm } from './projectm-pcm-ring.js';
import {
    acceptExternalPcmChunk,
    pcmStats,
    resetIngressPolicy,
    resetIngressState,
} from './projectm-external-pcm-ingress.js';
import {
    logExternalPcmRms,
    normalizePcmPayload,
    preprocessExternalPcm,
    setExternalPcmGain,
} from './projectm-external-pcm-preprocess.js';
export { setExternalPcmGain } from './projectm-external-pcm-preprocess.js';
export {
    TAGGED_PRODUCER_HOLD_MS,
    acceptExternalPcmChunk,
    getExternalPcmStats,
} from './projectm-external-pcm-ingress.js';
import { resolveLocationParams } from './projectm-params.js';
import { createLogger } from './projectm-log.js';
const logger = createLogger('external-pcm');
const receivers = [];
function liveReceiver() {
    return receivers[receivers.length - 1] ?? null;
}
const transportClaims = [];
let renderTransport = null;
export function setExternalPcmTransport(transport) {
    if (!transport) {
        transportClaims.length = 0;
        renderTransport = null;
        return () => {};
    }
    const claim = { transport };
    transportClaims.push(claim);
    renderTransport = transport;
    return () => {
        const index = transportClaims.indexOf(claim);
        if (index === -1) {
            return;
        }
        transportClaims.splice(index, 1);
        renderTransport = transportClaims[transportClaims.length - 1]?.transport ?? null;
    };
}
function currentTransport() {
    return liveReceiver()?.transport ?? renderTransport;
}
const AUDIO_CHANNEL_NAME = 'projectm-audio';
export const DEFAULT_EXTERNAL_PCM_ORIGINS = Object.freeze([
    'https://go.1ink.us',
    'https://test.1ink.us',
    'https://projectm.1ink.us',
    'https://flac.1ink.us',
    'https://mod.1ink.us',
]);
const LOCAL_STORAGE_ORIGIN_KEYS = ['externalPcmOrigins', 'externalPcmAllowedOrigins'];
const MAX_PENDING_EXTERNAL_PCM = 24;
const DEFAULT_PCM_TRANSFER_CAP = 2048;
let configuredAllowedOrigins = null;
let debugRmsEnabled = false;
let pcmDebugEnabled = readPcmDebugFlag();
function readPcmDebugFlag() {
    try {
        return resolveLocationParams().pcmDebug;
    } catch (_) {
        return false;
    }
}
let ingress = null;
let flushInterval = 0;
let pcmTransferPtr = 0;
let pcmTransferModule = null;
let pcmTransferCap = DEFAULT_PCM_TRANSFER_CAP;
const pendingExternalPCM = [];
function normalizedOriginList(origins) {
    if (origins == null) return null;
    if (origins instanceof Set) {
        return Array.from(origins)
            .map((origin) => String(origin).trim())
            .filter(Boolean);
    }
    if (Array.isArray(origins)) {
        return origins.map((origin) => String(origin).trim()).filter(Boolean);
    }
    return String(origins)
        .split(',')
        .map((origin) => origin.trim())
        .filter(Boolean);
}
function readAllowedOriginsFromStorage() {
    try {
        for (const key of LOCAL_STORAGE_ORIGIN_KEYS) {
            const raw = localStorage.getItem(key);
            if (!raw) continue;
            const values = raw.trim().startsWith('[') ? JSON.parse(raw) : raw.split(',');
            const origins = normalizedOriginList(values);
            if (origins && origins.length > 0) return origins;
        }
    } catch (_) {
        logger.debug('localStorage unavailable; using configured origin allowlist');
    }
    return null;
}
function allowedOriginSet() {
    const fromStorage = readAllowedOriginsFromStorage();
    let origins;
    const live = liveReceiver();
    if (fromStorage) {
        origins = fromStorage;
    } else if (live) {
        origins = live.allowedOrigins ?? [...DEFAULT_EXTERNAL_PCM_ORIGINS];
    } else if (configuredAllowedOrigins != null) {
        origins = configuredAllowedOrigins;
    } else {
        origins = [...DEFAULT_EXTERNAL_PCM_ORIGINS];
    }
    const set = new Set(origins.map((origin) => String(origin).trim()).filter(Boolean));
    try {
        if (typeof location !== 'undefined' && location.origin && location.origin !== 'null') {
            set.add(location.origin);
        }
    } catch (_) {}
    return set;
}
export function isTrustedExternalPcmOrigin(origin) {
    return allowedOriginSet().has(origin);
}
export function setConfiguredAllowedOrigins(origins) {
    configuredAllowedOrigins = origins == null ? null : (normalizedOriginList(origins) ?? []);
    const live = liveReceiver();
    if (live) {
        live.allowedOrigins = configuredAllowedOrigins;
    }
}
export function resetExternalPcmStateForTests() {
    receivers.length = 0;
    teardownIngress();
    configuredAllowedOrigins = null;
    setExternalPcmGain(1);
    debugRmsEnabled = false;
    pcmDebugEnabled = readPcmDebugFlag();
    transportClaims.length = 0;
    renderTransport = null;
    pendingExternalPCM.length = 0;
    pcmTaps.clear();
    lastFedAt = Number.NEGATIVE_INFINITY;
    resetIngressState();
}
const pcmTaps = /* @__PURE__ */ new Set();
let lastFedAt = Number.NEGATIVE_INFINITY;
export function addExternalPcmTap(tap) {
    pcmTaps.add(tap);
    return () => {
        pcmTaps.delete(tap);
    };
}
export function externalPcmActive(withinMs = 1e3) {
    return performance.now() - lastFedAt <= withinMs;
}
export function getExternalPcmReceiverCount() {
    return receivers.length;
}
function moduleCanAcceptExternalPCM(moduleInstance) {
    return !!(
        moduleInstance &&
        moduleInstance.HEAPF32 &&
        moduleInstance._projectm_pcm_add_float_wrapper &&
        moduleInstance._malloc
    );
}
function currentProjectMModule() {
    return globalThis.Module;
}
function ensurePcmTransferBuffer(moduleInstance) {
    if (pcmTransferModule && pcmTransferModule !== moduleInstance) {
        if (pcmTransferPtr && pcmTransferModule._free) {
            pcmTransferModule._free(pcmTransferPtr);
        }
        pcmTransferPtr = 0;
    }
    pcmTransferModule = moduleInstance;
    if (pcmTransferPtr) return pcmTransferPtr;
    if (!moduleCanAcceptExternalPCM(moduleInstance) || !moduleInstance._malloc) return 0;
    pcmTransferPtr = moduleInstance._malloc(pcmTransferCap * 4);
    return pcmTransferPtr;
}
function queueExternalPCM(buffer, channels, sampleRate) {
    if (pendingExternalPCM.length >= MAX_PENDING_EXTERNAL_PCM) {
        logger.warn('queue full, dropping oldest chunk');
        pendingExternalPCM.shift();
    }
    pendingExternalPCM.push({ buffer, channels, sampleRate });
}
export function defaultFeedPCMToModule(buffer, channels, sampleRate, samplesPerChannel) {
    const transport = currentTransport();
    if (transport && transport.topology === 'worker') {
        const { samples: samples2 } = preprocessExternalPcm(buffer, samplesPerChannel);
        transport.feedPcm(samples2, channels);
        return true;
    }
    const moduleInstance = transport?.module ?? currentProjectMModule();
    if (!moduleCanAcceptExternalPCM(moduleInstance)) return false;
    const host = transport?.host ?? DEFAULT_HOST;
    const { samples, samplesPerChannel: framesPerChannel } = preprocessExternalPcm(buffer, samplesPerChannel);
    const ptr = samples.length <= pcmTransferCap ? ensurePcmTransferBuffer(moduleInstance) : 0;
    const fed = feedPcm({ module: moduleInstance, host }, samples, {
        channels,
        scratch: ptr ? { ptr, capacity: pcmTransferCap } : null,
    });
    if (fed && pcmDebugEnabled) {
        logger.debug('fed chunk', {
            host,
            channels,
            samplesPerChannel: framesPerChannel,
            totalSamples: samples.length,
            sampleRate,
        });
    }
    return fed;
}
export function feedPCMToModule(buffer, channels = 2, sampleRate) {
    const payload = normalizePcmPayload(buffer, channels, sampleRate);
    if (!payload) {
        pcmStats.dropped.invalid += 1;
        return false;
    }
    const live = liveReceiver();
    if (live?.feedGate && !live.feedGate()) {
        pcmStats.dropped.gated += 1;
        return false;
    }
    if (debugRmsEnabled) logExternalPcmRms(payload.buffer);
    const customFeed = live?.onFeed ?? null;
    const feedResult = customFeed
        ? customFeed(payload.buffer, payload.channels, payload.sampleRate, payload.samplesPerChannel)
        : defaultFeedPCMToModule(payload.buffer, payload.channels, payload.sampleRate, payload.samplesPerChannel);
    const fed = customFeed ? feedResult !== false : feedResult;
    if (!fed) {
        pcmStats.dropped.queued += 1;
        queueExternalPCM(payload.buffer, payload.channels, payload.sampleRate);
        return false;
    }
    pcmStats.chunksFed += 1;
    pcmStats.framesFed += payload.samplesPerChannel;
    lastFedAt = performance.now();
    for (const tap of pcmTaps) {
        try {
            tap(payload.buffer, payload.channels, payload.sampleRate, payload.samplesPerChannel);
        } catch (error) {
            logger.warn('PCM tap failed:', error);
        }
    }
    return true;
}
export function asExternalPcmMessage(data) {
    return data !== null && typeof data === 'object' && data.type === 'pcm' ? data : null;
}
export function flushQueuedExternalPCM() {
    if (pendingExternalPCM.length === 0) return;
    while (pendingExternalPCM.length > 0) {
        const next = pendingExternalPCM.shift();
        if (!next) break;
        if (!feedPCMToModule(next.buffer, next.channels, next.sampleRate)) {
            break;
        }
    }
}
function teardownIngress() {
    if (flushInterval) {
        clearInterval(flushInterval);
        flushInterval = 0;
    }
    if (ingress) {
        const { window: target, onMessage, onBeforeUnload, channel } = ingress;
        if (target && onMessage) {
            target.removeEventListener('message', onMessage);
        }
        if (target && onBeforeUnload) {
            target.removeEventListener('beforeunload', onBeforeUnload);
        }
        if (channel) {
            channel.onmessage = null;
            channel.close();
        }
        ingress = null;
    }
    pendingExternalPCM.length = 0;
    resetIngressPolicy();
    if (pcmTransferPtr && pcmTransferModule && pcmTransferModule._free) {
        pcmTransferModule._free(pcmTransferPtr);
    }
    pcmTransferPtr = 0;
    pcmTransferModule = null;
}
function closeReceiver(receiver) {
    const index = receivers.indexOf(receiver);
    if (index === -1) {
        return;
    }
    receivers.splice(index, 1);
    if (receivers.length === 0) {
        teardownIngress();
    }
}
function installIngress() {
    const next = { window: null, onMessage: null, onBeforeUnload: null, channel: null };
    ingress = next;
    if (typeof window !== 'undefined') {
        next.window = window;
        next.onMessage = (event) => {
            const message = asExternalPcmMessage(event.data);
            if (!isTrustedExternalPcmOrigin(event.origin)) {
                if (message) pcmStats.dropped.origin += 1;
                logger.debug('ignored untrusted origin:', event.origin);
                return;
            }
            if (message && acceptExternalPcmChunk(message, 'postMessage')) {
                feedPCMToModule(message.buffer, message.channels, message.sampleRate);
            }
        };
        window.addEventListener('message', next.onMessage);
        next.onBeforeUnload = () => {
            receivers.length = 0;
            teardownIngress();
        };
        window.addEventListener('beforeunload', next.onBeforeUnload, { once: true });
    }
    try {
        const channel = new BroadcastChannel(AUDIO_CHANNEL_NAME);
        channel.onmessage = (event) => {
            const message = asExternalPcmMessage(event.data);
            if (message && acceptExternalPcmChunk(message, 'broadcast')) {
                feedPCMToModule(message.buffer, message.channels, message.sampleRate);
            }
        };
        next.channel = channel;
    } catch (error) {
        logger.debug('BroadcastChannel unavailable:', error);
    }
    flushInterval = setInterval(flushQueuedExternalPCM, 100);
}
export function setupExternalAudioReceiver({
    onFeed,
    feedGate: feedGateOption,
    transport,
    allowedOrigins,
    preallocSize,
    gain,
    debugRms,
    debugPcm,
} = {}) {
    const receiver = {
        onFeed: typeof onFeed === 'function' ? onFeed : null,
        feedGate: typeof feedGateOption === 'function' ? feedGateOption : null,
        transport: transport ?? null,
        // null/undefined → defaults; explicit [] disables all remote origins (same-origin still allowed).
        allowedOrigins: allowedOrigins === void 0 ? null : (normalizedOriginList(allowedOrigins) ?? []),
    };
    receivers.push(receiver);
    pcmTransferCap =
        preallocSize !== void 0 && Number.isFinite(preallocSize) && preallocSize > 0
            ? Math.floor(preallocSize)
            : DEFAULT_PCM_TRANSFER_CAP;
    if (gain !== void 0) setExternalPcmGain(gain);
    debugRmsEnabled = !!debugRms;
    if (debugPcm !== void 0) pcmDebugEnabled = !!debugPcm;
    if (!ingress) {
        installIngress();
    }
    const close = () => closeReceiver(receiver);
    return {
        feedPCMToModule,
        flushQueuedExternalPCM,
        close,
        dispose: close,
    };
}
