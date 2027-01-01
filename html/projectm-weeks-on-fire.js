// "Weeks on fire" demo mode: texture-heavy weeks_presets + weeks_textures + weeks_songs.
// Enable with ?mode=weeks_on_fire on projectm.1ink.us (or any host that wires this module).
//
// The preset side lives here (createWeeksPresetLoader / startWeeksOnFire): it
// lists the weeks_presets directory and its wof/ folder, fetches presets with
// fetch() and hands the bytes to the page's writePreset, which is
// `transport.writePreset` in either render topology. That used to be XMLHttpRequest inside the WASM glue
// (src/wasm/WasmJsBindings.cpp), which only worked with the engine on the main
// thread. Textures come from projectm-textures.js (`#textureDir`, which
// applyWeeksOnFireDomConfig points at weeks_textures/), songs from
// projectm-song-loader.js (`#songDir`).

import { claimGlobal } from './projectm-globals.js';
import { paramsFrom } from './projectm-params.js';
import { parseDirectoryListing } from './projectm-directory-listing.js';
import { notePresetUrl } from './projectm-scene.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('weeks-on-fire');

export const WEEKS_ON_FIRE_MODE = 'weeks_on_fire';

export const DEFAULT_WEEKS_PATHS = {
    presets: './weeks_presets/',
    textures: './weeks_textures/',
    songs: './weeks_songs/',
};

/**
 * The folder below the preset directory with the presets drawn for the series
 * (presets/weeks/wof/ in the repository). The rest of the directory is the
 * community corpus, more than ten times as many files, so the two are drawn
 * from separately: see createWeeksPresetLoader().
 */
export const WEEKS_THEMED_DIR = 'wof/';

/** Same-origin FLAC decode page used by BroadcastChannel('sng'/'file'). */
export function resolveFlacDecoderUrl(documentRef = document) {
    const el = documentRef.getElementById('flacDecoderUrl');
    const fromDom = el?.textContent?.trim();
    if (fromDom) {
        try {
            return new URL(fromDom, globalThis.location?.href || 'https://projectm.1ink.us/').href;
        } catch {
            return fromDom;
        }
    }
    const origin = globalThis.location?.origin;
    if (origin) {
        return `${origin}/flac/`;
    }
    return './flac/';
}

/**
 * Hidden same-origin iframe so BroadcastChannel('sng'/'file') stays in the host
 * agent cluster. Under COOP:same-origin, a separate tab/popup of `./flac/` that
 * does not itself send COOP is a different agent cluster — BroadcastChannel and
 * often window.opener both fail, so decoded WAV never reaches the visualizer.
 * Same-origin iframes share the host cluster and work with COEP:require-corp.
 * @param {Document} [documentRef]
 */
export function ensureWeeksFlacDecoderFrame(documentRef = document) {
    let frame = documentRef.getElementById('weeksFlacDecoderFrame');
    if (!frame) {
        frame = documentRef.createElement('iframe');
        frame.id = 'weeksFlacDecoderFrame';
        frame.title = 'FLAC decoder';
        frame.setAttribute(
            'style',
            'position:absolute;width:0;height:0;border:0;opacity:0;pointer-events:none'
        );
        documentRef.body.appendChild(frame);
    }
    const iframe = /** @type {HTMLIFrameElement} */ (frame);
    const target = resolveFlacDecoderUrl(documentRef);
    const current = iframe.getAttribute('src') || iframe.src || '';
    if (!current || !current.includes('/flac')) {
        iframe.src = target;
    }
    return iframe;
}

/**
 * Open the legacy `/flac/` decoder (BroadcastChannel sng/file).
 *
 * Default is a same-origin hidden **iframe** so `sng`/`file` channels reach the
 * visualizer under COOP/COEP. Pass `{ preferIframe: false }` to force a tab.
 *
 * @param {Document} [documentRef]
 * @param {{ preferIframe?: boolean }} [options]
 */
export function openWeeksFlacDecoder(documentRef = document, { preferIframe = true } = {}) {
    const url = resolveFlacDecoderUrl(documentRef);
    if (preferIframe !== false && documentRef?.body) {
        ensureWeeksFlacDecoderFrame(documentRef);
        return null;
    }
    if (typeof globalThis.open === 'function') {
        // Omit features so the browser opens a tab, not a constrained popup.
        return globalThis.open(url, 'flac-decoder');
    }
    if (documentRef?.body) {
        ensureWeeksFlacDecoderFrame(documentRef);
    }
    return null;
}

/** @type {(() => void) | null} */
let releaseFlacBridge = null;

/**
 * Expose the FLAC decoder helpers on globalThis, where projectm-song-loader.js
 * looks for them. Claimed (projectm-globals.js): wiring again replaces this
 * module's own claim, and the returned function takes the names back off.
 *
 * @param {Document} [documentRef]
 * @returns {() => void}
 */
export function wireWeeksOnFireFlacBridge(documentRef = document) {
    releaseFlacBridge?.();
    const releases = [
        claimGlobal(globalThis, 'resolveFlacDecoderUrl', () => resolveFlacDecoderUrl(documentRef)),
        claimGlobal(globalThis, 'ensureWeeksFlacDecoderFrame', () => ensureWeeksFlacDecoderFrame(documentRef)),
        claimGlobal(globalThis, 'openWeeksFlacDecoder', (/** @type {{ preferIframe?: boolean } | undefined} */ options) =>
            openWeeksFlacDecoder(documentRef, options)),
    ];
    const release = () => {
        for (const undo of releases) undo();
        if (releaseFlacBridge === release) releaseFlacBridge = null;
    };
    releaseFlacBridge = release;
    return release;
}

/**
 * Wire same-origin FLAC decode helpers for every host.
 * Exposes `openWeeksFlacDecoder` (hidden iframe by default) for WASM glue and
 * the song loader so BroadcastChannel PCM/WAV stays in the COOP agent cluster.
 */
export function wireFlacDecoderBridge(documentRef = document) {
    let el = documentRef.getElementById('flacDecoderUrl');
    if (!el) {
        el = documentRef.createElement('div');
        el.id = 'flacDecoderUrl';
        el.hidden = true;
        documentRef.body?.appendChild(el);
    }
    el.textContent = resolveFlacDecoderUrl(documentRef);
    wireWeeksOnFireFlacBridge(documentRef);
}

/** @param {import('./projectm-params.js').ParamsSource} [search] The page's resolved parameters, a query string, or nothing for the page's own. */
export function isWeeksOnFireMode(search) {
    if (typeof globalThis !== 'undefined' && globalThis.__projectMWeeksOnFire === true) {
        return true;
    }
    try {
        return paramsFrom(search, null).mode === WEEKS_ON_FIRE_MODE;
    } catch {
        return false;
    }
}

/**
 * Point the page's hidden config elements (`#textureDir`, `#songDir`,
 * `#weeksPresetDir`) at the weeks_* folders. Call before the texture, song and
 * weeks-preset scans read them.
 * @param {Document} [documentRef]
 * @param {{ presets?: string, textures?: string, songs?: string, flacDecoder?: string }} [paths]
 */
export function applyWeeksOnFireDomConfig(documentRef = document, paths = DEFAULT_WEEKS_PATHS) {
    const doc = documentRef;
    const merged = { ...DEFAULT_WEEKS_PATHS, ...paths };

    /**
     * @param {string} id
     * @param {string} value
     */
    function setHidden(id, value) {
        const el = doc.getElementById(id);
        if (el) el.textContent = value;
    }

    setHidden('textureDir', merged.textures);
    setHidden('songDir', merged.songs);
    setHidden('weeksPresetDir', merged.presets);
    setHidden('presetDir', 'weeks_presets');

    const flacDecoder = merged.flacDecoder
        || (typeof globalThis.location !== 'undefined' && globalThis.location.origin
            ? `${globalThis.location.origin}/flac/`
            : './flac/');
    setHidden('flacDecoderUrl', flacDecoder);
    wireWeeksOnFireFlacBridge(doc);

    if (typeof globalThis !== 'undefined') {
        // eslint-disable-next-line no-restricted-syntax -- owned page slot (OWNED_GLOBALS in scripts/check_host_globals.sh), read by the engine glue at start
        globalThis.__projectMWeeksOnFire = true;
        // eslint-disable-next-line no-restricted-syntax -- owned page slot (OWNED_GLOBALS in scripts/check_host_globals.sh), read by the engine glue at start
        globalThis.__projectMWeeksPaths = merged;
    }
}

/**
 * Absolute .milk URLs of a directory index (see projectm-directory-listing.js).
 * @param {string} html
 * @param {string} baseUrl
 */
export function parseMilkDirectoryListing(html, baseUrl) {
    return parseDirectoryListing(html, baseUrl, { filter: (name) => name.toLowerCase().endsWith('.milk') });
}

/**
 * The weeks preset directory as an absolute URL: the text of `#weeksPresetDir`
 * (which applyWeeksOnFireDomConfig sets), else `weeks_presets/`.
 *
 * @param {Pick<Document, 'getElementById'> | null | undefined} [documentRef]
 * @param {string} [locationHref] What a relative directory resolves against.
 */
export function resolveWeeksPresetBase(
    documentRef = typeof document !== 'undefined' ? document : null,
    locationHref = globalThis.location?.href,
) {
    const raw = documentRef?.getElementById('weeksPresetDir')?.textContent?.trim() || DEFAULT_WEEKS_PATHS.presets;
    const withSlash = raw.endsWith('/') ? raw : `${raw}/`;
    try {
        return new URL(withSlash, locationHref || 'https://localhost/').href;
    } catch {
        return withSlash;
    }
}

/**
 * @typedef {'load' | 'load-hard' | 'add'} WeeksWriteMode
 *   `load` soft-cuts to the preset, `load-hard` cuts to it at once, `add` only
 *   appends it to the playlist (the render transport's writePreset modes).
 */

/**
 * @typedef {object} WeeksPresetLoaderOptions
 * @property {(vfsPath: string, bytes: Uint8Array, mode: WeeksWriteMode) => void} writePreset
 *   Writes the bytes into the engine's VFS and loads or adds them; pass
 *   `(path, bytes, mode) => context.transport.writePreset(path, bytes, mode)`.
 * @property {(name: string) => void} [onPresetLoaded] Told the file name of each
 *   preset the engine was switched to (the page's preset name readout).
 * @property {string} [presetBase] Directory index URL. Defaults to `#weeksPresetDir`.
 * @property {typeof fetch} [fetchImpl]
 * @property {() => number} [random] In [0, 1); for tests.
 */

/**
 * @typedef {object} WeeksPresetLists
 * @property {string[]} themed The presets in WEEKS_THEMED_DIR; empty on a host without that folder.
 * @property {string[]} community The presets in the directory itself.
 */

/**
 * Fetches presets from the weeks_presets directory into the engine. About half
 * of what it picks comes from the themed folder below it (WEEKS_THEMED_DIR),
 * when the host has one.
 *
 * @param {WeeksPresetLoaderOptions} options
 */
export function createWeeksPresetLoader({
    writePreset,
    onPresetLoaded,
    presetBase,
    fetchImpl = fetch,
    random = Math.random,
}) {
    /** @type {WeeksPresetLists | null} */
    let lists = null;
    /** @type {Promise<WeeksPresetLists> | null} */
    let scanning = null;
    let pickInFlight = false;

    /** @param {string} url */
    const fileName = (url) => decodeURIComponentSafe(url.split('/').pop() ?? url);

    /** @param {string} url */
    async function fetchBytes(url) {
        const response = await fetchImpl(url);
        if (!response.ok) {
            throw new Error(`HTTP ${response.status}`);
        }
        return new Uint8Array(await response.arrayBuffer());
    }

    /**
     * The themed presets, or none: a host without the folder still has the
     * community presets. Only files inside the folder count, because a host may
     * answer a missing directory with a redirect to an error page that is a 200.
     * @param {string} base The preset directory.
     * @returns {Promise<string[]>}
     */
    async function listThemed(base) {
        const dir = `${base}${WEEKS_THEMED_DIR}`;
        try {
            const listing = await fetchImpl(dir);
            if (!listing.ok) {
                return [];
            }
            return parseMilkDirectoryListing(await listing.text(), listing.url || dir)
                .filter((url) => url.startsWith(dir));
        } catch (error) {
            logger.warn('could not list the themed weeks presets:', error);
            return [];
        }
    }

    /**
     * Both preset lists. Scanned once; a failed scan is tried again on the next call.
     * @returns {Promise<WeeksPresetLists>}
     */
    function scan() {
        if (lists) {
            return Promise.resolve(lists);
        }
        if (!scanning) {
            const base = presetBase ?? resolveWeeksPresetBase();
            scanning = (async () => {
                const [listing, themed] = await Promise.all([fetchImpl(base), listThemed(base)]);
                if (!listing.ok) {
                    throw new Error(`Failed to list weeks presets (${listing.status})`);
                }
                const community = parseMilkDirectoryListing(await listing.text(), listing.url || base);
                logger.log(`scanned ${community.length} presets and ${themed.length} themed ones from ${base}`);
                lists = { themed, community };
                return lists;
            })().finally(() => {
                scanning = null;
            });
        }
        return scanning;
    }

    /**
     * Take a random URL out of `from`.
     * @param {string[]} from
     */
    const draw = (from) => from.splice(Math.floor(random() * from.length), 1)[0];

    return {
        scan,

        /**
         * Load one random weeks preset with a hard cut: a themed one every other
         * time on average. A pick that is still downloading swallows further
         * requests. Resolves the file name loaded, or null when nothing was loaded.
         * @returns {Promise<string | null>}
         */
        async loadRandom() {
            if (pickInFlight) {
                logger.log('preset pick already in flight; ignoring duplicate request.');
                return null;
            }
            pickInFlight = true;
            try {
                const { themed, community } = await scan();
                const useThemed = themed.length > 0 && (community.length === 0 || random() < 0.5);
                const pool = (useThemed ? themed : community).slice();
                if (pool.length === 0) {
                    logger.log('no weeks presets available.');
                    return null;
                }
                const url = draw(pool);
                const name = fileName(url);
                const bytes = await fetchBytes(url);
                const vfsPath = `/presets/weeks_pick_${Date.now()}.milk`;
                notePresetUrl(vfsPath, url, fileName(url));
                writePreset(vfsPath, bytes, 'load-hard');
                onPresetLoaded?.(name);
                return name;
            } catch (error) {
                logger.warn('failed to load a weeks preset:', error);
                return null;
            } finally {
                pickInFlight = false;
            }
        },

        /**
         * Switch to one of `names`, a random one of those the themed folder has,
         * with a soft cut. Resolves its file name, or null when the host has none of them
         * or it could not be fetched.
         * @param {readonly string[]} names File names in WEEKS_THEMED_DIR; none means any of its presets.
         * @returns {Promise<string | null>}
         */
        async loadThemed(names) {
            try {
                const { themed } = await scan();
                const pool = themed.filter((url) => names.length === 0 || names.includes(fileName(url)));
                if (pool.length === 0) {
                    return null;
                }
                const url = draw(pool);
                const name = fileName(url);
                const bytes = await fetchBytes(url);
                const vfsPath = `/presets/${name}`;
                notePresetUrl(vfsPath, url, name);
                writePreset(vfsPath, bytes, 'load');
                onPresetLoaded?.(name);
                return name;
            } catch (error) {
                logger.warn('failed to load a themed weeks preset:', error);
                return null;
            }
        },

        /**
         * Seed the playlist with `count` random presets, downloaded in parallel:
         * themed and community ones in turn, themed first.
         * Whichever arrives first is loaded; the rest are added behind it.
         * Resolves the file names that made it in.
         * @param {number} [count]
         * @param {{ loadFirst?: boolean }} [options] `loadFirst: false` only adds them,
         *   for a page that has already put a preset on screen.
         * @returns {Promise<string[]>}
         */
        async seed(count = 5, { loadFirst = true } = {}) {
            const found = await scan();
            const themed = found.themed.slice();
            const community = found.community.slice();
            /** @type {string[]} */
            const picks = [];
            for (let n = Math.min(count, themed.length + community.length); n > 0; n -= 1) {
                const useThemed = themed.length > 0 && (community.length === 0 || picks.length % 2 === 0);
                picks.push(draw(useThemed ? themed : community));
            }
            /** @type {string[]} */
            const seeded = [];
            await Promise.all(picks.map(async (url, slot) => {
                try {
                    const bytes = await fetchBytes(url);
                    const first = loadFirst && seeded.length === 0;
                    const vfsPath = `/presets/weeks_${slot}.milk`;
                    notePresetUrl(vfsPath, url, fileName(url));
                    writePreset(vfsPath, bytes, first ? 'load' : 'add');
                    seeded.push(fileName(url));
                    if (first) {
                        onPresetLoaded?.(fileName(url));
                    }
                } catch (error) {
                    logger.warn(`failed to download weeks preset ${url}:`, error);
                }
            }));
            logger.log(`seeded ${seeded.length} presets into the playlist.`);
            return seeded;
        },
    };
}

/** @param {string} value */
function decodeURIComponentSafe(value) {
    try {
        return decodeURIComponent(value);
    } catch {
        return value;
    }
}

/**
 * Start weeks-on-fire's preset playlist and, once it is seeded, a random song.
 *
 * @param {WeeksPresetLoaderOptions & {
 *   count?: number,
 *   playSong?: () => (void | Promise<unknown>),
 *   songDelayMs?: number,
 * }} options
 * @returns {{ loader: ReturnType<typeof createWeeksPresetLoader>, ready: Promise<string[]> }}
 *   `ready` resolves the seeded file names and never rejects.
 */
export function startWeeksOnFire({ count = 5, playSong, songDelayMs = 2500, ...loaderOptions }) {
    const loader = createWeeksPresetLoader(loaderOptions);
    const ready = loader.seed(count).then((seeded) => {
        if (playSong) {
            setTimeout(() => {
                Promise.resolve()
                    .then(playSong)
                    .catch((error) => logger.warn('could not start a song:', error));
            }, songDelayMs);
        }
        return seeded;
    }).catch((error) => {
        logger.warn('could not seed the weeks presets:', error);
        return /** @type {string[]} */ ([]);
    });
    return { loader, ready };
}
