import { claimGlobal } from './projectm-globals.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('worklet-safety-net');

/**
 * Creates the shared BroadcastChannel('file') safety net for the page's worklet.
 * The callbacks keep playback and its lifecycle in the owning module.
 *
 * @param {object} playback
 * @param {() => Promise<boolean>} playback.ensureWorkletReady
 * @param {() => 'loading' | 'loaded' | 'error' | undefined} playback.getSongLoadState
 * @param {(path: string, loop?: boolean, startPlaying?: boolean) => Promise<boolean>} playback.loadSongIntoWorklet
 * @param {(bytes: ArrayBuffer | ArrayBufferView, loop?: boolean, startPlaying?: boolean) => Promise<boolean>} playback.loadWavBytesIntoWorklet
 * @returns {() => () => void}
 */
export function createWorkletSafetyNetInstaller({
    ensureWorkletReady,
    getSongLoadState,
    loadSongIntoWorklet,
    loadWavBytesIntoWorklet,
}) {
    /**
     * @typedef {object} SafetyNet
     * @property {BroadcastChannel | null} channel
     * @property {Set<ReturnType<typeof setTimeout>>} timers
     * @property {() => void} releaseLoadHook
     * @property {boolean} disposed
     * @property {string | null} latestToken
     */

    let safetyNetRefs = 0;
    /** @type {SafetyNet | null} */
    let safetyNet = null;

    /** @returns {SafetyNet} */
    function createSafetyNet() {
        /** @type {SafetyNet} */
        const net = {
            channel: null,
            timers: new Set(),
            releaseLoadHook: claimGlobal(
                globalThis,
                'projectMLoadSongIntoWorklet',
                /**
                 * @param {string} path
                 * @param {boolean} [loop]
                 * @param {boolean} [startPlaying]
                 */
                (path, loop, startPlaying) => loadSongIntoWorklet(path, loop !== false, startPlaying !== false)
            ),
            disposed: false,
            latestToken: null,
        };

        if (typeof BroadcastChannel === 'undefined') {
            return net;
        }

        const channel = new BroadcastChannel('file');
        net.channel = channel;
        channel.addEventListener('message', (ea) => {
            const token = `${Date.now()}_${Math.random().toString(36).slice(2, 8)}`;
            net.latestToken = token;
            const payload = ea?.data?.data;

            // Beat WASM's 250ms pl() timer so the worklet node exists first.
            ensureWorkletReady().catch((err) => {
                logger.error('worklet safety-net ensure failed:', err);
            });

            const timer = setTimeout(async () => {
                net.timers.delete(timer);
                if (net.disposed || net.latestToken !== token) {
                    return;
                }
                try {
                    const ready = await ensureWorkletReady();
                    if (!ready || net.disposed) {
                        return;
                    }
                    const state = getSongLoadState();
                    if (state === 'loaded' || state === 'loading') {
                        return;
                    }
                    const path = globalThis.projectMLastSongPath;
                    if (path) {
                        logger.warn('pl() did not load song; retrying via host VFS path:', path);
                        await loadSongIntoWorklet(path, true, true);
                        return;
                    }
                    if (payload) {
                        logger.warn('pl() did not load song; retrying from BroadcastChannel WAV bytes');
                        await loadWavBytesIntoWorklet(payload, true, true);
                    }
                } catch (err) {
                    logger.error('worklet safety-net retry failed:', err);
                }
            }, 400);
            net.timers.add(timer);
        });
        return net;
    }

    /**
     * Installs the shared listener and returns an idempotent release function.
     * The last release cancels pending retries and restores the host load hook.
     * @returns {() => void}
     */
    return function installWorkletPlaybackSafetyNet() {
        safetyNetRefs += 1;
        if (!safetyNet) {
            safetyNet = createSafetyNet();
        }

        let released = false;
        return () => {
            if (released) {
                return;
            }
            released = true;
            safetyNetRefs -= 1;
            if (safetyNetRefs > 0 || !safetyNet) {
                return;
            }
            const net = safetyNet;
            safetyNet = null;
            net.disposed = true;
            for (const timer of net.timers) {
                clearTimeout(timer);
            }
            net.timers.clear();
            net.releaseLoadHook();
            net.channel?.close();
        };
    };
}
