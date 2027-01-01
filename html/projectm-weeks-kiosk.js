// projectm-weeks-kiosk.js
//
// html/weeks-on-fire-kiosk.html: Weeks on Fire songs, one after another, each
// starting on a preset made for it, and no controls. docs/WEEKS_KIOSK.md has the
// URLs, how to link or embed the page, and what browsers require.
//
// It draws on the main thread: the texture files in weeks_textures/ can only be
// written into an engine on this thread (projectm-textures.js), and this page has
// no other work for the thread to do.

import { resolveContextAttributes, resolveRenderConfig } from './app-shell/config.js';
import { ensureAudioRunning, getAudioContext } from './projectm-audio-bootstrap.js';
import { ProjectMContext } from './projectm-context.js';
import { createDisposables } from './projectm-disposables.js';
import { setupInitErrorHandling } from './projectm-init-errors.js';
import { createLogger } from './projectm-log.js';
import { resolveLocationParams } from './projectm-params.js';
import { linkableUrl } from './projectm-scene.js';
import {
    isWorkletCatalogSong,
    resolveSongDirectory,
    scanSongFolder,
    songTitleFromUrl,
} from './projectm-song-loader.js';
import { loadPageTextures } from './projectm-textures.js';
import { applyWeeksOnFireDomConfig, createWeeksPresetLoader } from './projectm-weeks-on-fire.js';
import { ensureWorkletReady, getCurrentSong, loadWavBytesIntoWorklet } from './projectm-worklet-playback.js';

const logger = createLogger('weeks-kiosk');

/** @typedef {import('./projectm-song-loader.js').SongTrack} SongTrack */

/** Shown for a song whose folder does not name an artist. */
const DEFAULT_ARTIST = 'Weeks on Fire';
/**
 * The songs of the Weeks on Fire site, whose Songs page links here with `?song=<id>`. Its build writes
 * the index.json beside them. GitHub Pages lets any site read both, which this page's COEP header needs.
 */
const HUB_SONGS = 'https://ford442.github.io/weeks_on_fire/audio/';
/** How long the songs here wait for that list. */
const HUB_TIMEOUT_MS = 8000;
/** Presets queued behind the song's own; the engine moves through them on its timer. */
const PLAYLIST_SIZE = 8;

/**
 * Which presets of presets/weeks/wof/ go with which song: the "Pairings" table
 * of that folder's README, by song. A song matches when its title, reduced to
 * letters and digits, contains the key.
 *
 * @type {ReadonlyArray<readonly [key: string, presets: readonly string[]]>}
 */
export const SONG_PRESETS = Object.freeze([
    ['halloweensnakebattle', ['wof_laser_snake_battle', 'wof_laser_serpent', 'wof_lightning_twice']],
    ['monstermash', ['wof_laser_serpent', 'wof_laser_snake_battle']],
    ['heelsornoentry', ['wof_kick_line', 'wof_burning_cabaret', 'wof_cabaret_ballroom']],
    ['pearlsintheashtray', ['wof_burning_cabaret', 'wof_cabaret_ballroom']],
    ['lesondescourtes', ['wof_cabaret_ballroom', 'wof_daisy_bell']],
    ['callfortyseven', ['wof_hoa_morning_after']],
    ['isecondpeggybabcock', ['wof_hoa_item_three', 'wof_hoa_morning_after']],
    ['permitforthepurplelight', ['wof_hoa_item_three']],
    ['recyclingbinrebellion', ['wof_hoa_item_three']],
    ['neonexitsign', ['wof_house_of_mirrors']],
    ['theroofknowshowtowait', ['wof_fire_wheel']],
    ['whateverletsusbe', ['wof_fire_wheel', 'wof_two_chairs_one_mirror', 'wof_long_way_up']],
    ['laundromatsaints', ['wof_laundry_room']],
    ['rinsecycle', ['wof_laundry_room']],
    ['glamshampoo', ['wof_kick_line', 'wof_laundry_room']],
    ['staticbetweenstations', ['wof_studio_huddle', 'wof_night_highway']],
    ['slidebetweenstations', ['wof_studio_huddle']],
    ['desertrosehorizon', ['wof_long_way_up']],
    ['fromthewest', ['wof_long_way_up']],
    ['firstlight', ['wof_long_way_up', 'wof_daisy_bell']],
    ['saltflats', ['wof_long_way_up']],
    ['twoofthree', ['wof_long_way_up']],
    ['quartertoseventyfive', ['wof_night_highway']],
    ['passinglane', ['wof_night_highway']],
    ['neonnightfall', ['wof_neon_pachinko', 'wof_night_highway']],
    ['seoulatnight', ['wof_neon_pachinko']],
    ['snowonglass', ['wof_snow_on_glass']],
    ['saycheese', ['wof_night_basketball_court', 'wof_basketball_buzzer_beater', 'wof_kick_line']],
    ['handsup', ['wof_night_basketball_court', 'wof_basketball_buzzer_beater']],
    ['whichcamefirst', ['wof_basketball_buzzer_beater']],
    ['lacewaterfall', ['wof_lace_waterfall_live', 'wof_through_the_lace']],
    ['opengate', ['wof_lace_waterfall_live']],
    ['exi', ['wof_lace_waterfall_live']],
    ['mothhour', ['wof_lace_waterfall_live']],
    ['bigcity', ['wof_lace_waterfall_live']],
    ['throughthelace', ['wof_through_the_lace']],
    ['twilighttime', ['wof_through_the_lace']],
    ['twochairsonemirror', ['wof_two_chairs_one_mirror']],
    ['leavethewedge', ['wof_two_chairs_one_mirror', 'wof_corridor_closing']],
    ['hallwayhum', ['wof_corridor_closing', 'wof_lightning_twice']],
    ['ninepercentbattery', ['wof_corridor_closing']],
    ['lightningstrike', ['wof_lightning_twice']],
    ['daisybell', ['wof_daisy_bell']],
    // The files on projectm.1ink.us that the README's table does not name.
    ['weeksonfire', ['wof_fire_wheel', 'wof_burning_cabaret']],
    ['atmosphericsteel', ['wof_long_way_up', 'wof_snow_on_glass']],
]);

/** @param {string} title */
const slugOf = (title) =>
    title
        .normalize('NFD')
        .toLowerCase()
        .replace(/[^a-z0-9]/g, '');

/**
 * The preset files that go with a song; empty (any themed preset will do) when none is paired with it.
 *
 * @param {string} title
 * @returns {string[]}
 */
export function presetsForSong(title) {
    const slug = slugOf(title);
    const match = SONG_PRESETS.find(([key]) => (key.length > 4 ? slug.includes(key) : slug === key));
    return match ? match[1].map((name) => `${name}.milk`) : [];
}

/**
 * The songs of both sites. One that both have counts once, as the hub's, which has the id.
 *
 * @param {readonly SongTrack[]} local
 * @param {readonly SongTrack[]} hub
 * @returns {SongTrack[]}
 */
export function mergeSongs(local, hub) {
    const titles = new Set(hub.map((song) => slugOf(song.title)));
    return [...hub, ...local.filter((song) => !titles.has(slugOf(song.title)))];
}

/**
 * What `?song=` asks for: the id of a Weeks on Fire song (`daisy-bell`), or the address of a file
 * that links may name.
 *
 * @param {string | null} value
 * @param {string} pageUrl
 * @returns {{ id: string } | { url: string } | null}
 */
export function parseSongRequest(value, pageUrl) {
    if (!value) return null;
    if (/^[a-z0-9-]+$/.test(value)) return { id: value };
    const url = linkableUrl(value, pageUrl);
    return url ? { url } : null;
}

/**
 * Songs in random order, every one before any comes round again, and never the
 * same one twice in a row unless it is the only one.
 *
 * @param {readonly SongTrack[]} songs
 * @param {SongTrack | null} [first] Where to begin; it need not be one of `songs`.
 * @param {() => number} [random]
 * @returns {() => SongTrack | null}
 */
export function createSongQueue(songs, first = null, random = Math.random) {
    /** @type {SongTrack[]} */
    let queue = [];
    /** @type {SongTrack | null} */
    let last = null;
    return () => {
        if (first) {
            last = first;
            first = null;
            return last;
        }
        if (queue.length === 0) queue = [...songs];
        const fresh = queue.filter((song) => song.url !== last?.url);
        const pool = fresh.length > 0 ? fresh : queue;
        const next = pool[Math.floor(random() * pool.length)] ?? null;
        queue = queue.filter((song) => song !== next);
        last = next;
        return next;
    };
}

/**
 * @typedef {object} KioskOptions
 * @property {Window & typeof globalThis} [windowRef]
 * @property {Partial<import('@projectm/types/context').ProjectMContextOptions>} [contextOptions]
 *   Merged over what the page asks for; tests pass a `wasmScriptUrl`.
 * @property {number} [pollMs] How often to ask whether the song is over.
 * @property {number} [retryMs] The pause after a song that could not be played.
 * @property {number} [titleMs] How long a song's title stays up.
 *
 * @param {Document} documentRef
 * @param {KioskOptions} [options]
 */
export function bootWeeksKiosk(documentRef, options = {}) {
    const windowRef =
        options.windowRef ?? /** @type {Window & typeof globalThis} */ (documentRef.defaultView ?? window);
    const { pollMs = 1000, retryMs = 10000, titleMs = 9000 } = options;
    const byId = (/** @type {string} */ id) => /** @type {HTMLElement} */ (documentRef.getElementById(id));
    const startButton = byId('start');
    const songLabel = byId('song');
    const params = resolveLocationParams(windowRef);
    const owned = createDisposables({ label: 'weeks-kiosk' });

    /** @type {ProjectMContext | null} */
    let context = null;
    /** @type {Promise<void> | null} */
    let running = null;

    // Not owned.setTimeout(): that keeps an undo step per call, and this page polls for days.
    // The loops below check `owned.disposed` when they wake.
    const sleep = (/** @type {number} */ ms) => new Promise((resolve) => setTimeout(resolve, ms));

    /** @param {'starting' | 'blocked' | 'playing'} state */
    function setState(state) {
        documentRef.body.dataset.state = state;
        startButton.hidden = state !== 'blocked';
    }

    // ---- an <iframe> on a page without COOP/COEP cannot run the engine ---------
    // Its own tab can, because this page sends the headers itself.
    if (windowRef.crossOriginIsolated === false && windowRef.parent !== windowRef) {
        const link = /** @type {HTMLAnchorElement} */ (byId('open'));
        link.href = windowRef.location.href;
        link.hidden = false;
        logger.warn('the embedding page is not cross-origin isolated; offering a link (docs/WEEKS_KIOSK.md)');
        return { ready: Promise.resolve(), context: () => context, dispose: () => owned.dispose() };
    }

    // ---- fullscreen and sound, both of which a browser may only allow on a gesture
    function enterFullscreen() {
        if (documentRef.fullscreenElement) return;
        // iPhones have no element fullscreen; the page fills the window there.
        documentRef.documentElement.requestFullscreen?.().catch((error) => logger.debug('fullscreen refused:', error));
    }
    const onClick = () => {
        void ensureAudioRunning();
        enterFullscreen();
    };
    const onKey = (/** @type {KeyboardEvent} */ event) => {
        if (event.ctrlKey || event.metaKey || event.altKey) return;
        void ensureAudioRunning();
        if (event.key !== 'f' && event.key !== 'F') return;
        if (documentRef.fullscreenElement) void documentRef.exitFullscreen().catch(() => {});
        else enterFullscreen();
    };
    owned.listen(documentRef, 'click', onClick);
    owned.listen(documentRef, 'keydown', /** @type {EventListener} */ (onKey));

    /** Resolves once the browser lets the page make sound, asking for a tap if it does not at first. */
    async function soundAllowed() {
        // Creates the AudioContext. Where autoplay is blocked this stays pending until a gesture resumes it.
        void ensureWorkletReady();
        // An allowed context starts suspended too and runs a moment later.
        for (let waited = 0; !owned.disposed && getAudioContext()?.state !== 'running'; waited += 100) {
            if (waited === 700) setState('blocked');
            await sleep(100);
        }
    }

    // ---- songs -------------------------------------------------------------------
    /** @type {() => void} */
    let hideTitle = () => {};
    /** @param {SongTrack} song */
    function showTitle(song) {
        const artist = song.artist ?? DEFAULT_ARTIST;
        documentRef.title = `${song.title} — ${artist}`;
        if (!params.songTitle) return;
        /** @type {Element} */ (songLabel.querySelector('strong')).textContent = song.title;
        /** @type {Element} */ (songLabel.querySelector('span')).textContent = artist;
        songLabel.classList.add('visible');
        hideTitle();
        const timer = setTimeout(() => songLabel.classList.remove('visible'), titleMs);
        hideTitle = () => clearTimeout(timer);
    }
    owned.add(() => hideTitle());

    /**
     * Resolves when the song that was just started is over. Timed on the audio
     * clock, which stands still whenever the sound does (a phone call, a sleeping laptop).
     */
    async function songEnded() {
        const audio = getAudioContext();
        const endsAt = (audio?.currentTime ?? 0) + (getCurrentSong()?.duration ?? 0);
        while (!owned.disposed && audio && audio.currentTime < endsAt) {
            await sleep(pollMs);
            if (audio.state !== 'running') {
                await soundAllowed();
                setState('playing');
            }
        }
    }

    async function listSongs() {
        /** Either site may be down without the other. @param {Promise<SongTrack[] | null>} scan */
        const orNone = (scan) =>
            scan.catch((error) => {
                logger.warn('could not list the songs:', error);
                return null;
            });
        const [local, hub] = await Promise.all([
            orNone(scanSongFolder(resolveSongDirectory('songDir', 'weeks_songs/', documentRef))),
            orNone(scanSongFolder(HUB_SONGS, (url) => fetch(url, { signal: AbortSignal.timeout(HUB_TIMEOUT_MS) }))),
        ]);
        return mergeSongs(local ?? [], hub ?? []).filter(({ url }) => isWorkletCatalogSong(url));
    }

    /** Plays songs for as long as the page is open. @param {ProjectMContext} engine */
    async function play(engine) {
        const alive = () => !owned.disposed && context === engine;
        const presets = createWeeksPresetLoader({
            writePreset: (path, bytes, mode) => engine.transport?.writePreset(path, bytes, mode),
        });
        /** @type {SongTrack[]} */
        let songs = [];
        let requested = parseSongRequest(params.song, windowRef.location.href);
        let next = createSongQueue(songs);
        let seeded = false;
        while (alive()) {
            if (songs.length === 0) {
                songs = await listSongs();
                /** @type {SongTrack | null} */
                let first = null;
                if (requested && 'id' in requested) {
                    const { id } = requested;
                    first = songs.find((song) => song.id === id) ?? null;
                    if (!first) logger.warn(`no song with the id "${id}"; starting with another`);
                } else if (requested) {
                    const { url } = requested;
                    first = songs.find((song) => song.url === url) ?? {
                        url,
                        title: songTitleFromUrl(url),
                        artist: null,
                    };
                }
                next = createSongQueue(songs, first);
                // An id means nothing until there is a list to find it in.
                if (first || songs.length > 0) requested = null;
            }
            const song = next();
            const bytes = song
                ? fetch(song.url).then((response) => {
                      if (!response.ok) throw new Error(`HTTP ${response.status}`);
                      return response.arrayBuffer();
                  })
                : Promise.reject(new Error('no songs to play'));
            bytes.catch(() => {}); // Reported where it is awaited, after the preset.

            // The picture does not wait for the sound: it is up before anyone taps.
            const matched = song ? await presets.loadThemed(presetsForSong(song.title)) : null;
            if (!seeded) {
                seeded = true;
                presets.seed(PLAYLIST_SIZE, { loadFirst: !matched }).catch((error) => {
                    seeded = false; // Try again with the next song.
                    logger.warn('could not seed the presets:', error);
                });
            }
            try {
                const data = await bytes;
                await soundAllowed();
                if (!alive()) return;
                if (!song || !(await loadWavBytesIntoWorklet(data, false, true, { url: song.url }))) {
                    throw new Error('the browser could not decode it');
                }
                setState('playing');
                showTitle(song);
                await songEnded();
            } catch (error) {
                logger.warn(`could not play ${song?.url ?? 'a song'}:`, error);
                await sleep(retryMs);
            }
        }
    }

    // ---- the engine ----------------------------------------------------------------
    applyWeeksOnFireDomConfig(documentRef);

    async function start() {
        setState('starting');
        const engine = new ProjectMContext({
            ...resolveContextAttributes(params, windowRef),
            ...resolveRenderConfig(params),
            canvas: /** @type {HTMLCanvasElement} */ (byId('mcanvas')),
            container: byId('stage'),
            renderTopology: 'main',
            audioSource: 'none',
            flashLimit: params.flashLimit,
            onError: (detail) => logger.warn('engine:', detail.message),
            ...options.contextOptions,
        });
        context = engine;
        try {
            await engine.start();
        } catch (error) {
            // The init-error overlay is up; its Retry button comes back here.
            logger.error('the engine did not start:', error);
            engine.destroy();
            if (context === engine) context = null;
            return;
        }
        if (owned.disposed) return;
        void loadPageTextures({ module: engine.module, documentRef, windowRef });
        void play(engine);
    }

    function init() {
        if (context || owned.disposed) return Promise.resolve();
        running ??= start().finally(() => {
            running = null;
        });
        return running;
    }

    owned.add(setupInitErrorHandling(() => void init()));
    owned.add(() => {
        context?.destroy();
        context = null;
    });

    return { ready: init(), context: () => context, dispose: () => owned.dispose() };
}
