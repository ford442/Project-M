// Host-side song routing for Start/Change Song (musicBtn).
//
// WASM glue (WasmJsBindings.cpp) always opens ./flac/ and posts a random catalog
// URL on BroadcastChannel('sng'). That popup is a drop-zone unless /flac/ is
// already listening, and the merged catalog can also launch the MOD player.
//
// This module owns the music button: it plays FLAC/MP3/WAV/OGG in-page via
// fetch + decodeAudioData → the shared worklet (no player popup). MOD files stay
// on the Audio Player button, not Start/Change Song. If in-page FLAC decode
// cannot feed the engine, we open ./flac-player/?projectm=1 (PCM bridge) rather
// than the legacy ./flac/ BroadcastChannel decoder, which the render worker
// never hears. ./flac/ remains only if that shell cannot be opened.
//
// Intercepting the glue's own 'sng' post used to mean replacing
// `globalThis.BroadcastChannel` for every script on the page. That patch now
// lives in projectm-legacy-globals.js (`patchBroadcastChannel`), opt-in and
// reversible; this module only provides the pieces it wraps with:
// `createSongChannel()` for code that can ask for a channel explicitly, and
// `wrapSongChannel()` for the patch.

import { ensureWorkletReady, loadWavBytesIntoWorklet } from './projectm-worklet-playback.js';
import {
    FLAC_PLAYER_BASE_URL,
    createAudioPlayerController,
    withProjectMAudioFlag,
} from './projectm-audio-player.js';

/**
 * Property the legacy global patch stamps on its replacement constructor,
 * pointing back at the real one. Kept as a string in both places because the
 * shim must not import this module (a soft-404 here must not take the shim
 * down); tests/web/projectm-legacy-globals.test.mjs pins the two together.
 */
const NATIVE_CHANNEL_TAG = 'projectMNativeBroadcastChannel';

/** @type {boolean} */
let bypassSngIntercept = false;

/** @type {Promise<string[]> | null} */
let catalogScanPromise = null;

/**
 * @param {string} elementId
 * @param {string} fallback
 * @param {Document | null} [documentRef]
 */
export function resolveSongDirectory(elementId, fallback, documentRef) {
    const doc = documentRef ?? (typeof document !== 'undefined' ? document : null);
    const el = doc?.getElementById(elementId);
    const raw = el?.textContent?.trim() || fallback;
    const withSlash = raw.endsWith('/') ? raw : `${raw}/`;
    try {
        return new URL(withSlash, globalThis.location?.href || 'https://localhost/').href;
    } catch {
        return withSlash;
    }
}

/**
 * Parse an Apache-style directory listing into absolute file URLs.
 * @param {string} html
 * @param {string} baseUrl
 */
export function parseSongDirectoryListing(html, baseUrl) {
    const urls = [];
    const anchorRe = /<a\s+[^>]*href=["']([^"']+)["'][^>]*>/gi;
    let match;
    while ((match = anchorRe.exec(html)) !== null) {
        const href = match[1];
        if (!href || href === '../' || href === '/' || href.startsWith('?')) {
            continue;
        }
        try {
            urls.push(new URL(href, baseUrl).href);
        } catch {
            // skip malformed href
        }
    }
    return urls;
}

/**
 * Track URLs from a folder's `index.json` (scripts/generate_songs_manifest.mjs),
 * or null when it is missing or not a songs manifest.
 * @param {unknown} json
 * @param {string} baseUrl
 * @returns {string[] | null}
 */
export function parseSongManifest(json, baseUrl) {
    const tracks = /** @type {any} */ (json)?.tracks;
    if (/** @type {any} */ (json)?.schema !== 1 || !Array.isArray(tracks)) {
        return null;
    }
    const urls = [];
    for (const track of tracks) {
        if (typeof track?.url !== 'string') continue;
        try {
            urls.push(new URL(track.url, baseUrl).href);
        } catch {
            // skip malformed url
        }
    }
    return urls;
}

/**
 * One song folder: its `index.json` when deployed, else the Apache listing
 * (older deploys, or a folder that still has auto-indexing).
 * @param {string} baseUrl
 * @param {typeof fetch} fetchImpl
 * @returns {Promise<string[] | null>}
 */
async function scanSongFolder(baseUrl, fetchImpl) {
    try {
        const response = await fetchImpl(new URL('index.json', baseUrl).href);
        if (response.ok && /json/i.test(response.headers?.get?.('content-type') || '')) {
            const urls = parseSongManifest(await response.json(), baseUrl);
            if (urls) return urls;
        }
    } catch {
        // fall back to the listing
    }
    const response = await fetchImpl(baseUrl);
    if (!response.ok) {
        console.debug('[projectM song loader] song scan skipped', baseUrl, response.status);
        return null;
    }
    return parseSongDirectoryListing(await response.text(), baseUrl);
}

/**
 * Scan songs/, mp3_songs/, and mod_songs/ into a merged host-side catalog.
 * @param {Document | null} [documentRef]
 * @param {typeof fetch} [fetchImpl]
 */
export async function scanSongCatalog(documentRef, fetchImpl = fetch) {
    const doc = documentRef ?? (typeof document !== 'undefined' ? document : null);
    const directories = [
        resolveSongDirectory('songDir', 'songs/', doc),
        resolveSongDirectory('mp3SongDir', 'mp3_songs/', doc),
        resolveSongDirectory('modSongDir', 'mod_songs/', doc),
    ];

    const merged = [];
    for (const baseUrl of directories) {
        try {
            const urls = await scanSongFolder(baseUrl, fetchImpl);
            if (!urls) {
                continue;
            }
            merged.push(...urls);
            console.log(`[projectM song loader] scanned ${urls.length} tracks from ${baseUrl}`);
        } catch (error) {
            console.debug('[projectM song loader] song scan failed for', baseUrl, error);
        }
    }

    // eslint-disable-next-line no-restricted-syntax -- owned page slot (OWNED_GLOBALS in scripts/check_host_globals.sh)
    globalThis.__projectMSongCatalog = merged;
    return merged;
}

/**
 * @param {Document | null} [documentRef]
 * @returns {Promise<string[]>}
 */
export function ensureSongCatalog(documentRef) {
    const doc = documentRef ?? (typeof document !== 'undefined' ? document : null);
    if (!catalogScanPromise) {
        catalogScanPromise = scanSongCatalog(doc).catch((error) => {
            catalogScanPromise = null;
            throw error;
        });
    }
    return catalogScanPromise;
}

/**
 * Start/Change Song should play through the worklet, not open MOD/FLAC player UIs.
 * @param {string} url
 */
export function isWorkletCatalogSong(url) {
    const kind = classifySongUrl(url);
    return kind === 'browser' || kind === 'flac';
}

/**
 * Pick and route a random worklet-playable track (songs/ + mp3_songs/, not mods).
 * @returns {Promise<boolean>}
 */
export async function playRandomCatalogSong() {
    const catalog = await ensureSongCatalog();
    const playable = catalog.filter(isWorkletCatalogSong);
    if (!playable.length) {
        console.warn('[projectM song loader] no FLAC/MP3/WAV tracks in catalog');
        return false;
    }
    const url = playable[Math.floor(Math.random() * playable.length)];
    console.log('[projectM song loader] random track:', url);
    await routeSongUrl(url);
    return true;
}

/**
 * Capture-phase handler so merged catalog works before WASM glue runs snd().
 * @param {Document} [documentRef]
 * @returns {() => void} Takes the handler off again (a no-op when nothing was installed).
 */
export function installMusicButtonHandler(documentRef) {
    const doc = documentRef ?? (typeof document !== 'undefined' ? document : null);
    if (!doc) {
        return () => {};
    }
    const btn = doc.getElementById('musicBtn');
    if (!btn || btn.dataset.projectmSongLoaderWired === '1') {
        return () => {};
    }
    btn.dataset.projectmSongLoaderWired = '1';

    // Capture + sync stop so WASM glue cannot also open ./flac/ or the MOD player.
    /** @param {Event} event */
    const onClick = (event) => {
        event.stopImmediatePropagation();
        event.preventDefault();
        void playRandomCatalogSong().catch((error) => {
            console.error('[projectM song loader] random track failed:', error);
        });
    };
    btn.addEventListener('click', onClick, true);

    void ensureSongCatalog(doc);

    let removed = false;
    return () => {
        if (removed) return;
        removed = true;
        btn.removeEventListener('click', onClick, true);
        delete btn.dataset.projectmSongLoaderWired;
    };
}

/** @type {ReadonlySet<string>} */
export const BROWSER_DECODE_EXTENSIONS = new Set([
    '.mp3',
    '.wav',
    '.ogg',
    '.oga',
    '.m4a',
    '.aac',
    '.webm',
]);

/** @type {ReadonlySet<string>} */
export const MOD_EXTENSIONS = new Set([
    '.mod',
    '.xm',
    '.s3m',
    '.it',
    '.mptm',
    '.mtm',
    '.669',
    '.amf',
]);

/** @type {ReadonlySet<string>} */
export const FLAC_EXTENSIONS = new Set(['.flac', '.fla']);

/**
 * @param {string} url
 * @returns {string} Lower-case extension including dot, or empty string.
 */
export function songExtension(url) {
    if (!url || typeof url !== 'string') {
        return '';
    }
    try {
        const path = new URL(url, globalThis.location?.href || 'https://localhost/').pathname.toLowerCase();
        const dot = path.lastIndexOf('.');
        return dot >= 0 ? path.slice(dot) : '';
    } catch {
        const fallback = url.split('?')[0].split('#')[0].toLowerCase();
        const dot = fallback.lastIndexOf('.');
        return dot >= 0 ? fallback.slice(dot) : '';
    }
}

/**
 * @param {string} url
 * @returns {'browser' | 'flac' | 'mod' | 'unknown'}
 */
export function classifySongUrl(url) {
    const ext = songExtension(url);
    if (BROWSER_DECODE_EXTENSIONS.has(ext)) {
        return 'browser';
    }
    if (FLAC_EXTENSIONS.has(ext)) {
        return 'flac';
    }
    if (MOD_EXTENSIONS.has(ext)) {
        return 'mod';
    }
    return 'unknown';
}

/**
 * Fetch a remote audio file and decode it with the shared AudioContext worklet path.
 * @param {string} url
 * @returns {Promise<boolean>}
 */
export async function loadBrowserDecodableSong(url) {
    const ready = await ensureWorkletReady();
    if (!ready) {
        console.error('[projectM song loader] worklet not ready for', url);
        return false;
    }

    const response = await fetch(url);
    if (!response.ok) {
        throw new Error(`fetch failed (${response.status}) for ${url}`);
    }

    const bytes = await response.arrayBuffer();
    if (!bytes.byteLength) {
        throw new Error(`empty response for ${url}`);
    }

    const ok = await loadWavBytesIntoWorklet(bytes, true, true);
    if (ok) {
        console.log('[projectM song loader] playing via worklet:', url);
    }
    return ok;
}

/**
 * The audio-player controller the song loader opens players through. The app
 * shell hands its own to installSongLoaderInterceptor(), so one controller owns
 * every window and frame the page opens and closes them all on dispose. Without
 * one (the loader used on its own) a private controller stands in, released when
 * the install is undone.
 *
 * @typedef {import('./projectm-audio-player.js').AudioPlayerController} AudioPlayerController
 */

/** @type {AudioPlayerController | null} */
let registeredPlayers = null;

/** @type {AudioPlayerController | null} */
let fallbackPlayers = null;

/** @returns {AudioPlayerController} */
function songPlayers() {
    if (registeredPlayers) {
        return registeredPlayers;
    }
    // No panel to update: the shell's controller is the one wired to the page's buttons.
    fallbackPlayers ??= createAudioPlayerController({ updateUi() {} });
    return fallbackPlayers;
}

/**
 * Open the libopenmpt MOD player (xm-player) for tracker modules, through the
 * audio-player controller: its URL is the controller's (`#modPlayerUrl`,
 * localStorage, MOD_PLAYER_BASE_URL) and the window is closed with it.
 * @param {string} [trackUrl] Optional module URL (?url= on the player shell).
 */
export function openModSong(trackUrl) {
    if (!songPlayers().openModPlayer(trackUrl)) {
        console.warn('[projectM song loader] MOD player did not open — allow popups for this site');
    }
}

/**
 * In-repo FLAC shell that installs projectm-pcm-bridge.js before its bundle.
 * Ignores a stored flacPlayerUrl: that override is how a cached
 * bundle.d896f*.js shell (no bridge) kept getting opened.
 * @param {string} [trackUrl]
 * @returns {string}
 */
export function bridgedFlacPlayerUrl(trackUrl) {
    let base = FLAC_PLAYER_BASE_URL;
    try {
        base = new URL(FLAC_PLAYER_BASE_URL, globalThis.location?.href || 'https://projectm.1ink.us/').href;
    } catch {
        // keep the relative default
    }
    return withProjectMAudioFlag(base, { trackUrl }) || base;
}

/**
 * Open ./flac-player/?projectm=1&rev=…&url= so the shell posts PCM to this page.
 * Same-origin becomes an iframe (COOP-safe); cross-origin becomes a tab.
 * @param {string} url
 * @returns {Window | HTMLIFrameElement | null}
 */
export function openBridgedFlacPlayer(url) {
    const shell = bridgedFlacPlayerUrl(url);
    // The shell's own URL, not the stored override (see bridgedFlacPlayerUrl()).
    const opened = songPlayers().showAudioPlayer('flac', { url: shell });
    if (opened) {
        console.info('[projectM song loader] FLAC player shell opened for PCM bridge:', shell);
    } else {
        console.warn('[projectM song loader] FLAC player shell did not open:', shell);
    }
    return opened || null;
}

/**
 * FLAC fallback when in-page decode cannot feed the engine.
 *
 * Prefer the bridged ./flac-player/ shell. The old ./flac/ decoder plays locally
 * and posts BroadcastChannel('sng'/'file'), which the render worker never hears.
 * That path remains only if the shell cannot be opened.
 * @param {string} url
 */
export async function openLegacyFlacDecoder(url) {
    if (openBridgedFlacPlayer(url)) {
        return;
    }
    if (typeof globalThis.openWeeksFlacDecoder === 'function') {
        globalThis.openWeeksFlacDecoder();
    }
    const BroadcastChannelCtor = nativeBroadcastChannelCtor();
    if (!BroadcastChannelCtor) {
        return;
    }
    // One channel and two timers, all owned by the player controller: disposing
    // it cancels the pending posts and closes the channel, so a page torn down
    // mid-way does not post (or leak a channel) afterwards.
    const sng = new BroadcastChannelCtor('sng');
    /** @type {Set<ReturnType<typeof setTimeout>>} */
    const timers = new Set();
    let released = false;
    /** Ends the initial wait early, so a release does not strand this function. */
    /** @type {(value?: unknown) => void} */
    let wake = () => {};
    const release = () => {
        if (released) return;
        released = true;
        for (const timer of timers) clearTimeout(timer);
        timers.clear();
        sng.close();
        wake();
    };
    const unown = songPlayers().own(release);
    const postUrl = () => {
        if (released) return;
        bypassSngIntercept = true;
        try {
            sng.postMessage({ data: url });
        } finally {
            bypassSngIntercept = false;
        }
    };
    await new Promise((resolve) => {
        wake = resolve;
        timers.add(setTimeout(resolve, 800));
    });
    postUrl();
    if (!released) {
        timers.add(
            setTimeout(() => {
                postUrl();
                unown();
            }, 1500)
        );
    }
}

/**
 * Route a song URL from the WASM song picker.
 * @param {string} url
 * @returns {Promise<'flac' | 'handled' | 'unknown'>}
 */
export async function routeSongUrl(url) {
    const kind = classifySongUrl(url);
    switch (kind) {
    case 'browser':
        await loadBrowserDecodableSong(url);
        return 'handled';
    case 'mod':
        openModSong(url);
        return 'handled';
    case 'flac':
        try {
            const ok = await loadBrowserDecodableSong(url);
            if (ok) {
                return 'handled';
            }
            console.warn('[projectM song loader] in-page FLAC decode did not feed projectM, opening ./flac-player/ bridge');
        } catch (error) {
            console.warn('[projectM song loader] in-page FLAC decode failed, opening ./flac-player/ bridge:', error);
        }
        await openLegacyFlacDecoder(url);
        return 'handled';
    default:
        console.warn('[projectM song loader] unknown song format, trying browser decode:', url);
        try {
            await loadBrowserDecodableSong(url);
            return 'handled';
        } catch (error) {
            console.warn('[projectM song loader] browser decode failed:', error);
            return 'unknown';
        }
    }
}

/**
 * The real BroadcastChannel constructor, looking through the legacy global patch
 * (projectm-legacy-globals.js) when it is installed. Resolved on every use, so a
 * test or a page that swaps the global later is honoured.
 *
 * @returns {typeof BroadcastChannel | null}
 */
function nativeBroadcastChannelCtor() {
    const current = /** @type {any} */ (globalThis).BroadcastChannel;
    if (typeof current !== 'function') {
        return null;
    }
    return /** @type {typeof BroadcastChannel} */ (current[NATIVE_CHANNEL_TAG] ?? current);
}

/**
 * Route 'sng' posts on `channel` through the host song loader, leaving every
 * other channel name untouched. Mutates and returns the channel it is given.
 *
 * Host routes FLAC/MP3 through the worklet (or openLegacyFlacDecoder). It never
 * forwards to the legacy ./flac/ 'sng' listener unless routing fails completely;
 * openLegacyFlacDecoder posts with bypassSngIntercept.
 *
 * @param {string} name The channel name the channel was created with.
 * @param {BroadcastChannel} channel
 * @returns {BroadcastChannel}
 */
export function wrapSongChannel(name, channel) {
    if (name !== 'sng') {
        return channel;
    }

    const originalPostMessage = channel.postMessage.bind(channel);
    channel.postMessage = (data) => {
        const url = data?.data;
        if (bypassSngIntercept) {
            originalPostMessage(data);
            return;
        }
        if (typeof url !== 'string' || !url) {
            originalPostMessage(data);
            return;
        }

        void routeSongUrl(url).catch((error) => {
            console.error('[projectM song loader] route failed, forwarding to ./flac/:', error);
            originalPostMessage(data);
        });
    };
    return channel;
}

/**
 * Open a BroadcastChannel whose 'sng' posts are routed through the song loader.
 * The explicit alternative to patching the global constructor: callers that
 * create their own channel ask for it here.
 *
 * @param {string} name
 * @param {typeof BroadcastChannel | null} [ChannelCtor] Defaults to the real constructor.
 * @returns {BroadcastChannel}
 */
export function createSongChannel(name, ChannelCtor = nativeBroadcastChannelCtor()) {
    if (!ChannelCtor) {
        throw new Error('BroadcastChannel is not available');
    }
    return wrapSongChannel(name, new ChannelCtor(name));
}

/**
 * Wire the Start/Change Song button to the host song loader. Idempotent.
 *
 * This no longer replaces `globalThis.BroadcastChannel`. The WASM glue posts its
 * song URL on `new BroadcastChannel('sng')` itself, so a page that relies on the
 * host intercepting that post also calls
 * `patchBroadcastChannel(wrapSongChannel)` from projectm-legacy-globals.js — an
 * explicit, reversible opt-in.
 *
 * @param {object} [options]
 * @param {AudioPlayerController} [options.audioPlayer] The controller that owns the
 *   MOD/FLAC windows this loader opens (the app shell's).
 * @returns {() => void} Undoes the install (a no-op when it was already installed).
 */
export function installSongLoaderInterceptor({ audioPlayer } = {}) {
    if (globalThis.__projectMSongLoaderInstalled) {
        return () => {};
    }
    // eslint-disable-next-line no-restricted-syntax -- owned page slot (OWNED_GLOBALS in scripts/check_host_globals.sh)
    globalThis.__projectMSongLoaderInstalled = true;

    if (!nativeBroadcastChannelCtor()) {
        console.warn('[projectM song loader] BroadcastChannel unavailable');
    }

    registeredPlayers = audioPlayer ?? null;
    const removeHandler = installMusicButtonHandler();
    let disposed = false;
    // Undoing the install clears the page-once guard too, so a shell that is
    // disposed and booted again installs the handler again.
    return () => {
        if (disposed) return;
        disposed = true;
        removeHandler();
        if ((audioPlayer ?? null) === registeredPlayers) registeredPlayers = null;
        fallbackPlayers?.dispose();
        fallbackPlayers = null;
        // eslint-disable-next-line no-restricted-syntax -- owned page slot (OWNED_GLOBALS in scripts/check_host_globals.sh)
        globalThis.__projectMSongLoaderInstalled = false;
    };
}
