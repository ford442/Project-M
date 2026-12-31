import type { ExternalPcmFeedFn, ProjectMModuleLike } from '@projectm/types/host';
import type { ExternalPcmChunk, ExternalPcmMessage } from '@projectm/types/external-pcm';
import type { RenderTransport } from '@projectm/types/transport';

import { DEFAULT_HOST } from './generated/projectm-wasm-api.js';
import { feedPcm } from './projectm-pcm-ring.js';
import { acceptExternalPcmChunk, pcmStats, resetIngressPolicy, resetIngressState } from './projectm-external-pcm-ingress.js';
import { logExternalPcmRms, normalizePcmPayload, preprocessExternalPcm, setExternalPcmGain } from './projectm-external-pcm-preprocess.js';

export { setExternalPcmGain } from './projectm-external-pcm-preprocess.js';

export type { ExternalPcmStats } from './projectm-external-pcm-ingress.js';
export {
    TAGGED_PRODUCER_HOLD_MS,
    acceptExternalPcmChunk,
    getExternalPcmStats,
} from './projectm-external-pcm-ingress.js';
import { resolveLocationParams } from './projectm-params.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('external-pcm');

interface Receiver {
    /** Replaces the default feed when set. */
    onFeed: ExternalPcmFeedFn | null;
    /** When it returns false, PCM is dropped. */
    feedGate: (() => boolean) | null;
    /** The engine this receiver feeds. */
    transport: RenderTransport | null;
    /** Null means the default allowlist. */
    allowedOrigins: string[] | null;
}

/**
 * Open receivers, oldest first. The LAST one is live: it decides the origin
 * allowlist, the gate and the feed for every message, and closing it hands
 * that role back to the one before it.
 *
 * This used to be a set of module-level variables, so a second
 * setupExternalAudioReceiver() silently replaced the first one's gate and feed,
 * and the first receiver's close() then cleared the second one's. Only the live
 * receiver feeds — not all of them — because a page-level receiver (core.html,
 * the panel hosts) and the ProjectMContext that started next to it target the
 * same engine, and feeding it from both would double every chunk.
 */
const receivers: Receiver[] = [];

function liveReceiver(): Receiver | null {
    return receivers[receivers.length - 1] ?? null;
}

/**
 * Transports registered as the page default, oldest first; the last is current.
 *
 * External PCM arrives on the main thread by postMessage regardless of where
 * rendering happens, so this is the seam where it learns which engine to hand
 * the samples to. With nothing registered (the default) it keeps the historical
 * behaviour of reaching for `globalThis.Module`.
 */
const transportClaims: { transport: RenderTransport }[] = [];

let renderTransport: RenderTransport | null = null;

/**
 * Registers a transport external PCM should feed by default, until the
 * returned function is called. Claims stack: the newest wins, and releasing one
 * only removes that claim, so a context being destroyed no longer unregisters
 * the transport a sibling context is using.
 *
 * `setExternalPcmTransport(null)` is the blunt legacy form: it drops every claim.
 *
 * @returns Releases this claim. Idempotent.
 */
export function setExternalPcmTransport(transport: RenderTransport | null): () => void {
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

/** The transport the next chunk goes to: the live receiver's own, else the page default. */
function currentTransport() {
    return liveReceiver()?.transport ?? renderTransport;
}

const AUDIO_CHANNEL_NAME = 'projectm-audio';
/**
 * First-party players / hosts that postMessage PCM into the visualizer.
 * Keep in sync with html/projectm-audio-player.js (go.1ink.us shells) and
 * panel embeds that still open flac.1ink.us / mod.1ink.us.
 * The page's own origin is always trusted at runtime (see allowedOriginSet).
 */
export const DEFAULT_EXTERNAL_PCM_ORIGINS = Object.freeze([
    'https://go.1ink.us',
    'https://test.1ink.us',
    'https://projectm.1ink.us',
    'https://flac.1ink.us',
    'https://mod.1ink.us',
]);
const LOCAL_STORAGE_ORIGIN_KEYS = [
    'externalPcmOrigins',
    'externalPcmAllowedOrigins'
];
const MAX_PENDING_EXTERNAL_PCM = 24;
const DEFAULT_PCM_TRANSFER_CAP = 2048;
let configuredAllowedOrigins: string[] | null = null;
let debugRmsEnabled = false;
/**
 * Per-chunk feed logging. Off unless the page asks (`?pcmDebug=1`, or
 * `debugPcm: true` on a receiver): it runs once per PCM chunk.
 */
let pcmDebugEnabled = readPcmDebugFlag();

function readPcmDebugFlag() {
    try {
        return resolveLocationParams().pcmDebug;
    } catch (_) {
        return false;
    }
}
/**
 * The page-wide ingress shared by every open receiver: one `message` listener,
 * one BroadcastChannel, one flush timer. Installed with the first receiver and
 * removed with the last.
 */
interface Ingress {
    window: Window | null;
    onMessage: ((event: MessageEvent) => void) | null;
    onBeforeUnload: (() => void) | null;
    channel: BroadcastChannel | null;
}
let ingress: Ingress | null = null;
let flushInterval: ReturnType<typeof setInterval> | 0 = 0;
let pcmTransferPtr = 0;
let pcmTransferModule: ProjectMModuleLike | null = null;
let pcmTransferCap = DEFAULT_PCM_TRANSFER_CAP;
const pendingExternalPCM: ExternalPcmChunk[] = [];

type OriginsInput = string[] | Set<string> | string | null | undefined;

/**
 * @returns Normalized list, or null when the caller omitted origins
 *   so the default allowlist should apply. An explicit empty list stays empty
 *   (embedder opt-out).
 */
function normalizedOriginList(origins: OriginsInput): string[] | null {
    if (origins == null) return null;
    if (origins instanceof Set) {
        return Array.from(origins).map((origin) => String(origin).trim()).filter(Boolean);
    }
    if (Array.isArray(origins)) {
        return origins.map((origin) => String(origin).trim()).filter(Boolean);
    }
    return String(origins).split(',').map((origin) => origin.trim()).filter(Boolean);
}

function readAllowedOriginsFromStorage(): string[] | null {
    try {
        for (const key of LOCAL_STORAGE_ORIGIN_KEYS) {
            const raw = localStorage.getItem(key);
            if (!raw) continue;
            const values: unknown = raw.trim().startsWith('[') ? JSON.parse(raw) : raw.split(',');
            const origins = normalizedOriginList(values as OriginsInput);
            if (origins && origins.length > 0) return origins;
        }
    } catch (_) {
        logger.debug('localStorage unavailable; using configured origin allowlist');
    }
    return null;
}

/**
 * Active allowlist for postMessage PCM. Prefer localStorage override, then the
 * value passed to setupExternalAudioReceiver / setConfiguredAllowedOrigins, then
 * {@link DEFAULT_EXTERNAL_PCM_ORIGINS}. Always includes the page's own origin so
 * same-origin iframes (e.g. /flac/ on projectm.1ink.us) are not dropped.
 */
function allowedOriginSet(): Set<string> {
    const fromStorage = readAllowedOriginsFromStorage();
    let origins: string[];
    const live = liveReceiver();
    if (fromStorage) {
        origins = fromStorage;
    } else if (live) {
        // An open receiver's own list decides; null means "defaults", exactly
        // as an omitted `allowedOrigins` always did.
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
    } catch (_) {
        // Non-browser / opaque origin environments.
    }
    return set;
}

export function isTrustedExternalPcmOrigin(origin: string): boolean {
    return allowedOriginSet().has(origin);
}

export function setConfiguredAllowedOrigins(origins: OriginsInput): void {
    configuredAllowedOrigins = origins == null ? null : (normalizedOriginList(origins) ?? []);
    // A host that tightens the policy at run time expects it to apply to the
    // receiver it already opened.
    const live = liveReceiver();
    if (live) {
        live.allowedOrigins = configuredAllowedOrigins;
    }
}

/** Test helper: reset module-level receiver state between unit tests. */
export function resetExternalPcmStateForTests(): void {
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

/** Hears every chunk that reached the engine: what a clip recording mixes in (projectm-clip-audio.ts). */
export type ExternalPcmTap = (
    buffer: Float32Array,
    channels: number,
    sampleRate: number | undefined,
    samplesPerChannel: number
) => void;

const pcmTaps = new Set<ExternalPcmTap>();
let lastFedAt = Number.NEGATIVE_INFINITY;

/** @returns Removes the tap. Idempotent. */
export function addExternalPcmTap(tap: ExternalPcmTap): () => void {
    pcmTaps.add(tap);
    return () => {
        pcmTaps.delete(tap);
    };
}

/** Whether an external player fed the engine in the last `withinMs` milliseconds. */
export function externalPcmActive(withinMs = 1000): boolean {
    return performance.now() - lastFedAt <= withinMs;
}

/** How many receivers are open. For tests and leak diagnostics. */
export function getExternalPcmReceiverCount(): number {
    return receivers.length;
}

function moduleCanAcceptExternalPCM(moduleInstance: ProjectMModuleLike | null | undefined): moduleInstance is ProjectMModuleLike {
    return !!(
        moduleInstance &&
        moduleInstance.HEAPF32 &&
        moduleInstance._projectm_pcm_add_float_wrapper &&
        moduleInstance._malloc
    );
}

function currentProjectMModule(): ProjectMModuleLike | undefined {
    return globalThis.Module;
}

function ensurePcmTransferBuffer(moduleInstance: ProjectMModuleLike): number {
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

function queueExternalPCM(buffer: Float32Array, channels: number, sampleRate: number | undefined): void {
    if (pendingExternalPCM.length >= MAX_PENDING_EXTERNAL_PCM) {
        logger.warn('queue full, dropping oldest chunk');
        pendingExternalPCM.shift();
    }
    pendingExternalPCM.push({ buffer, channels, sampleRate });
}

export function defaultFeedPCMToModule(
    buffer: Float32Array,
    channels: number,
    sampleRate: number | undefined,
    samplesPerChannel: number
): boolean {
    // With rendering in the worker there is no module on this thread to check
    // or marshal into: the transport owns the ingest and the samples cross
    // once, here. Gain still applies first, so the two topologies hear the
    // same signal.
    const transport = currentTransport();
    if (transport && transport.topology === 'worker') {
        const { samples } = preprocessExternalPcm(buffer, samplesPerChannel);
        transport.feedPcm(samples, channels);
        return true;
    }

    // On the main thread, feed the module the transport wraps rather than
    // whichever one `window.Module` currently names: with two contexts that
    // global belongs to the newer one. And feed the transport's *engine*: a
    // Module running several of them would otherwise route every chunk to
    // whichever host happened to be active.
    const moduleInstance = transport?.module ?? currentProjectMModule();
    if (!moduleCanAcceptExternalPCM(moduleInstance)) return false;
    const host = transport?.host ?? DEFAULT_HOST;

    const { samples, samplesPerChannel: framesPerChannel } = preprocessExternalPcm(
        buffer, samplesPerChannel
    );

    // The ring when the bundle has one; otherwise the marshaling fallback,
    // reusing this module's preallocated transfer block when the chunk fits.
    const ptr = samples.length <= pcmTransferCap ? ensurePcmTransferBuffer(moduleInstance) : 0;
    const fed = feedPcm({ module: moduleInstance, host }, samples, {
        channels,
        scratch: ptr ? { ptr, capacity: pcmTransferCap } : null,
    });
    // Per chunk, at audio rate: building this object unconditionally was the
    // cost even with the console closed. ?pcmDebug=1 or debugPcm: true turns it on.
    if (fed && pcmDebugEnabled) {
        logger.debug('fed chunk', {
            host,
            channels,
            samplesPerChannel: framesPerChannel,
            totalSamples: samples.length,
            sampleRate
        });
    }
    return fed;
}

export function feedPCMToModule(buffer: unknown, channels = 2, sampleRate?: number): boolean {
    const payload = normalizePcmPayload(buffer, channels, sampleRate);
    if (!payload) {
        pcmStats.dropped.invalid += 1;
        return false;
    }

    // With no receiver open this is the direct-call API (debug hooks, hosts
    // that push chunks themselves): no gate, default feed.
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

/**
 * The receiver's one reading of an incoming message: a `{ type: 'pcm' }` object
 * (an {@link ExternalPcmMessage} by declaration; its fields are still untrusted
 * and acceptExternalPcmChunk() validates them), or null for anything else.
 */
export function asExternalPcmMessage(data: unknown): ExternalPcmMessage | null {
    return data !== null && typeof data === 'object' && (data as { type?: unknown }).type === 'pcm'
        ? (data as ExternalPcmMessage)
        : null;
}

export function flushQueuedExternalPCM(): void {
    if (pendingExternalPCM.length === 0) return;

    while (pendingExternalPCM.length > 0) {
        const next = pendingExternalPCM.shift();
        if (!next) break;
        if (!feedPCMToModule(next.buffer, next.channels, next.sampleRate)) {
            break;
        }
    }
}

/** Removes the page-wide ingress once no receiver needs it. */
function teardownIngress(): void {
    if (flushInterval) {
        clearInterval(flushInterval);
        flushInterval = 0;
    }
    if (ingress) {
        const { window: target, onMessage, onBeforeUnload, channel } = ingress;
        if (target && onMessage) {
            target.removeEventListener('message', onMessage as EventListener);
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
    // Chunks queued for a receiver that is gone must not reach the next one.
    pendingExternalPCM.length = 0;
    resetIngressPolicy();
    if (pcmTransferPtr && pcmTransferModule && pcmTransferModule._free) {
        pcmTransferModule._free(pcmTransferPtr);
    }
    pcmTransferPtr = 0;
    pcmTransferModule = null;
}

function closeReceiver(receiver: Receiver): void {
    const index = receivers.indexOf(receiver);
    if (index === -1) {
        return;
    }
    receivers.splice(index, 1);
    if (receivers.length === 0) {
        teardownIngress();
    }
}

/** Opens the `message` listener, BroadcastChannel and flush timer shared by all receivers. */
function installIngress(): void {
    const next: Ingress = { window: null, onMessage: null, onBeforeUnload: null, channel: null };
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

/**
 * Opens an external-PCM receiver.
 *
 * Receivers stack: the newest is live, and `close()` on any of them removes just
 * that one. The page's `message` listener, BroadcastChannel and flush timer are
 * shared, opened with the first receiver and torn down with the last — so a
 * context that is destroyed leaves nothing behind, and one that is destroyed
 * while another is open leaves that other one running.
 */
export interface ExternalAudioReceiverOptions {
    onFeed?: ExternalPcmFeedFn | undefined;
    /**
     * When it returns false, PCM is dropped (not queued). Used by
     * {@link AudioSourceRouter} for exclusive-source policy.
     */
    feedGate?: (() => boolean) | undefined;
    /**
     * The engine this receiver feeds. Defaults to the page default registered
     * with {@link setExternalPcmTransport}.
     */
    transport?: RenderTransport | null | undefined;
    allowedOrigins?: string[] | Set<string> | string | undefined;
    preallocSize?: number | undefined;
    gain?: number | undefined;
    debugRms?: boolean | undefined;
    /** Log every fed chunk (also `?pcmDebug=1`). */
    debugPcm?: boolean | undefined;
}

export interface ExternalAudioReceiver {
    feedPCMToModule: typeof feedPCMToModule;
    flushQueuedExternalPCM: typeof flushQueuedExternalPCM;
    close: () => void;
    dispose: () => void;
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
}: ExternalAudioReceiverOptions = {}): ExternalAudioReceiver {
    const receiver: Receiver = {
        onFeed: typeof onFeed === 'function' ? onFeed : null,
        feedGate: typeof feedGateOption === 'function' ? feedGateOption : null,
        transport: transport ?? null,
        // null/undefined → defaults; explicit [] disables all remote origins (same-origin still allowed).
        allowedOrigins: allowedOrigins === undefined
            ? null
            : (normalizedOriginList(allowedOrigins) ?? []),
    };
    receivers.push(receiver);

    pcmTransferCap = preallocSize !== undefined && Number.isFinite(preallocSize) && preallocSize > 0
        ? Math.floor(preallocSize)
        : DEFAULT_PCM_TRANSFER_CAP;
    if (gain !== undefined) setExternalPcmGain(gain);
    debugRmsEnabled = !!debugRms;
    if (debugPcm !== undefined) pcmDebugEnabled = !!debugPcm;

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
