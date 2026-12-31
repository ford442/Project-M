// projectm-scene.js
//
// Where the picture came from: which URL the preset on screen was fetched from,
// and the random seed it started with. The Copy Link command needs both
// (docs/HOST_LAYER.md "Replay links").
//
// The loaders note the URL a VFS path was written from and draw a seed for each
// load. What is actually on screen is the engine's word, not theirs: it names
// every preset it switches to by path (presetSwitched()), its own playlist's
// switches included. Those carry no seed, so a link to one has none either.

import { loadPresetFile, setNextPresetSeed } from './generated/projectm-wasm-api.js';
import { PRESET_LIBRARY_ORIGINS } from './projectm-preset-sources.js';

/** @typedef {import('./generated/projectm-wasm-api.js').ProjectMModule} ProjectMModule */

/** @typedef {{ vfsPath: string, url: string | null, seed: number | null }} Scene */

/** @type {Map<string, { url: string | null, name: string | undefined }>} */
const sources = new Map();
/** @type {{ vfsPath: string, seed: number } | null} */
let seeded = null;
/** @type {{ vfsPath: string, seed: number | null } | null} */
let shown = null;

/**
 * @param {string} vfsPath
 * @param {string} url
 * @param {string} [name]
 */
export function notePresetUrl(vfsPath, url, name) {
    sources.set(vfsPath, { url: new URL(url, globalThis.location?.href ?? 'http://localhost/').href, name });
}

/**
 * A name for a preset that has no address: a mash-up (projectm-mashup-session.ts).
 *
 * @param {string} vfsPath
 * @param {string} name
 */
export function notePresetName(vfsPath, name) {
    sources.set(vfsPath, { url: null, name });
}

/** The name to show for a VFS path that does not say it (`weeks_pick_17….milk`), if its loader gave one. */
export const presetNameOf = (/** @type {string} */ vfsPath) => sources.get(vfsPath)?.name;

/**
 * A seed for the load of `vfsPath` that is about to happen.
 *
 * @param {string} vfsPath
 * @param {number} [seed] Defaults to a random one.
 * @returns {number}
 */
export function seedPresetLoad(vfsPath, seed = Math.floor(Math.random() * 2 ** 32)) {
    seeded = { vfsPath, seed };
    return seed;
}

/**
 * loadPresetFile() on a main-thread module, with a seed.
 *
 * @param {ProjectMModule} module
 * @param {string} vfsPath
 */
export function loadSeededPreset(module, vfsPath) {
    if (typeof module._set_next_preset_seed === 'function') setNextPresetSeed(module, seedPresetLoad(vfsPath));
    loadPresetFile(module, vfsPath);
}

/**
 * The engine switched to this preset.
 *
 * @param {string} vfsPath
 */
export function presetSwitched(vfsPath) {
    const match = seeded?.vfsPath === vfsPath ? seeded : null;
    if (match) seeded = null;
    shown = { vfsPath, seed: match?.seed ?? null };
}

/** The preset on screen, or null before the engine has switched to one. @returns {Scene | null} */
export function currentScene() {
    return shown && { ...shown, url: sources.get(shown.vfsPath)?.url ?? null };
}

/**
 * Whether a link may name `url`, on the page that writes it and on the one that
 * opens it: this site, the public preset library, or the `?presetApi=` the link
 * carries. A link somebody sends must not make the page fetch from anywhere else.
 *
 * @param {string} url
 * @param {string} pageUrl
 * @param {string | null} [presetApi]
 * @returns {string | null} The absolute URL, or null.
 */
export function linkableUrl(url, pageUrl, presetApi) {
    try {
        const target = new URL(url, pageUrl);
        const allowed = [pageUrl, ...PRESET_LIBRARY_ORIGINS, ...(presetApi ? [presetApi] : [])];
        const known = allowed.some((base) => new URL(base, pageUrl).origin === target.origin);
        return known && /^https?:$/.test(target.protocol) ? target.href : null;
    } catch {
        return null;
    }
}

/**
 * Why the preset on screen cannot go into a link, or null when it can.
 *
 * @param {string} pageUrl
 * @param {string | null} [presetApi]
 */
export function unlinkableReason(pageUrl, presetApi) {
    const scene = currentScene();
    if (!scene) return 'No preset has been loaded yet.';
    if (!scene.url) {
        return scene.vfsPath.includes('/local_')
            ? 'This preset is a file on your disk, so a link to it would not work for anyone else.'
            : 'This preset has no address on the web, so it cannot be linked.';
    }
    return linkableUrl(scene.url, pageUrl, presetApi) ? null : 'This preset comes from a site that links do not open.';
}

export function resetSceneForTests() {
    sources.clear();
    seeded = null;
    shown = null;
}
