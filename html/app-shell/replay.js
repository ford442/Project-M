// app-shell/replay.js
//
// Replay links (docs/HOST_LAYER.md "Replay links"): the query that Copy Link
// writes, and what a page opened with one does. Loaded on demand, by the first
// Copy Link or by a `?replay=` in the page's URL.
//
// A link carries the preset's URL, the seed it started with, the song and where
// in it, and the visual settings: the same scene. Frames are paced by each
// machine, so it is not the same pixels, and the page says so.

import {
    DEFAULT_PRESET_API_BASE,
    fetchPresetBytes,
    getConfiguredPresetApiBase,
    presetUrlTarget,
} from '../projectm-presets.js';
import { buildQuery } from '../projectm-params.js';
import { currentScene, linkableUrl, notePresetUrl, seedPresetLoad, unlinkableReason } from '../projectm-scene.js';
import { externalPcmActive } from '../projectm-external-pcm.js';
import { getCurrentSong, getSongPosition } from '../projectm-worklet-playback.js';
import { REMOTE_Q_COUNT } from '../projectm-commands.js';
import { createLogger } from '../projectm-log.js';

const logger = createLogger('app-shell/replay');

/**
 * @typedef {import('../projectm-params.js').ParamKey} ParamKey
 * @typedef {import('../projectm-params.js').ResolvedParams} ResolvedParams
 * @typedef {import('../projectm-context.js').ProjectMContext} ProjectMContext
 *
 * @typedef {object} ReplayState The part of the shell's state a link carries.
 * @property {boolean} flashLimit
 * @property {boolean} transparent
 * @property {Record<string, number>} qValues
 */

/**
 * The parameters that change the picture and have no state of their own on the
 * page: a link repeats the ones this page was opened with.
 *
 * @type {readonly ParamKey[]}
 */
const VISUAL_PARAMS = Object.freeze([
    'aa',
    'feedback',
    'lines',
    'lineScale',
    'meshQuality',
    'bpm',
    'switchOn',
    'switchBars',
    'transitionBeats',
]);

/**
 * `url` as a link writes it: relative when it is on the page's own site.
 *
 * @param {string} url
 * @param {string} pageUrl
 */
function shorten(url, pageUrl) {
    const target = new URL(url);
    return target.origin === new URL(pageUrl).origin ? target.pathname + target.search : target.href;
}

/** @param {string} url */
function fileNameOf(url) {
    const name = new URL(url).pathname.split('/').pop() ?? '';
    try {
        return decodeURIComponent(name);
    } catch {
        return name;
    }
}

/**
 * The page's preset API, when it is not the public one: a link has to name it to use it.
 *
 * @param {Window & typeof globalThis} windowRef
 */
export function customPresetApi(windowRef) {
    const base = getConfiguredPresetApiBase({ windowRef });
    return base === DEFAULT_PRESET_API_BASE ? undefined : base;
}

/**
 * @param {object} options
 * @param {ResolvedParams} options.params
 * @param {ReplayState} options.state
 * @param {Window & typeof globalThis} options.windowRef
 * @param {string | null} [options.mashup] The recipe of the mash-up on screen: it has no preset URL, the recipe is the link.
 * @returns {Promise<{ url: string, note: string }>} The link, and what the person should know about it.
 *   Rejects with a readable message when the preset cannot be linked.
 */
export async function buildReplayLink({ params, state, windowRef, mashup = null }) {
    const pageUrl = windowRef.location.href;
    const presetApi = customPresetApi(windowRef);

    /** @type {Partial<Record<ParamKey, boolean | number | string>>} */
    const values = {};
    if (mashup) {
        values.mashup = mashup;
    } else {
        const reason = unlinkableReason(pageUrl, presetApi);
        const scene = currentScene();
        if (reason || !scene?.url) throw new Error(reason ?? 'This preset cannot be linked.');
        values.replay = shorten(scene.url, pageUrl);
        if (scene.seed !== null) values.seed = scene.seed;
    }
    if (presetApi) values.presetApi = presetApi;
    for (const key of VISUAL_PARAMS) {
        const value = params[key];
        if (params.explicit.includes(key) && value !== null && !Array.isArray(value)) {
            values[key] = /** @type {boolean | number | string} */ (value);
        }
    }
    if (state.transparent) values.transparent = true;
    if (state.flashLimit) values.flashLimit = true;
    const sliders = Object.entries(state.qValues).map(
        ([name, value]) => `${name.slice(1)}:${Number(value.toFixed(4))}`
    );
    if (sliders.length > 0) values.qvars = sliders.join(',');

    let note = 'It opens the same scene; the motion will not match frame for frame.';
    const song = getCurrentSong();
    const position = song && !externalPcmActive() ? await getSongPosition() : null;
    const songUrl = song?.url ? linkableUrl(song.url, pageUrl, presetApi) : null;
    if (position !== null && songUrl) {
        values.song = shorten(songUrl, pageUrl);
        values.songAt = Math.round(position * 10) / 10;
    } else if (position !== null || externalPcmActive()) {
        note = `The song is not in it: it is not at an address this page can link. ${note}`;
    }

    const link = new URL(pageUrl);
    link.search = buildQuery(values);
    link.hash = '';
    return { url: link.href, note };
}

/**
 * Loads what a `?replay=` page asks for. Resolves false when the preset could not
 * be loaded, and the page starts as it would have without the link.
 *
 * @param {object} options
 * @param {ProjectMContext} options.context
 * @param {ResolvedParams} options.params
 * @param {ReplayState} options.state
 * @param {Window & typeof globalThis} options.windowRef
 * @param {(message: string, tone?: 'error' | 'warn' | 'info', ms?: number) => void} options.showStatus
 * @param {(name: string, seconds: number, play: () => Promise<void>) => void} options.offerSong
 * @param {() => boolean} options.isCurrent False once the context went away.
 * @returns {Promise<boolean>}
 */
export async function openReplay({ context, params, state, windowRef, showStatus, offerSong, isCurrent }) {
    const pageUrl = windowRef.location.href;
    const presetUrl = linkableUrl(params.replay ?? '', pageUrl, params.presetApi);
    if (!presetUrl) {
        showStatus('This link names a preset on a site that links do not open.', 'error', 6000);
        return false;
    }
    try {
        const { vfsPath } = presetUrlTarget(presetUrl);
        const bytes = await fetchPresetBytes(presetUrl, { isCurrent });
        notePresetUrl(vfsPath, presetUrl, fileNameOf(presetUrl));
        const seed = params.explicit.includes('seed') ? params.seed : undefined;
        if (!context.transport) return false;
        context.transport.writePreset(vfsPath, bytes, 'load-hard', seedPresetLoad(vfsPath, seed));
    } catch (error) {
        if (!isCurrent()) return false;
        logger.warn('could not open the linked preset:', error);
        showStatus('The preset in this link could not be loaded.', 'error', 6000);
        return false;
    }

    for (const pair of params.qvars?.split(',') ?? []) {
        const [index, value] = pair.split(':').map(Number);
        if (index > REMOTE_Q_COUNT) continue;
        try {
            if (await context.setEvalVar(`q${index}`, value)) state.qValues[`q${index}`] = value;
        } catch (error) {
            logger.warn(`q${index} is not available:`, error);
        }
    }

    const songUrl = params.song ? linkableUrl(params.song, pageUrl, params.presetApi) : null;
    if (songUrl && isCurrent()) {
        offerSong(fileNameOf(songUrl) || 'the song', params.songAt, async () => {
            const { loadBrowserDecodableSong } = await import('../projectm-song-loader.js');
            const playing = await loadBrowserDecodableSong(songUrl, { startAt: params.songAt }).catch((error) => {
                logger.warn('could not play the linked song:', error);
                return false;
            });
            if (!playing) showStatus('The song in this link could not be played.', 'error', 6000);
        });
    }
    return true;
}
