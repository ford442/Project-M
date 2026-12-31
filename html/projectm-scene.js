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

/**
 * @typedef {import('./generated/projectm-wasm-api.js').ProjectMModule} ProjectMModule
 * @typedef {{ vfsPath: string, url: string | null, seed: number | null }} Scene
 * @typedef {{ name?: string | undefined, url?: string, bytes?: Uint8Array }} PresetFile `bytes` for one picked on this device.
 * @typedef {PresetFile & { name: string, seed: number }} PresetSource
 */

/** @type {Map<string, PresetFile>} */
const sources = new Map();
/** The last seeded load; `loads` of its path are not on screen yet. @type {{ vfsPath: string, seed: number, loads: number } | null} */
let seeded = null;
/** With the file it was: another load may reuse the path. @type {{ vfsPath: string, seed: number | null, source: PresetFile | undefined } | null} */
let shown = null;

/**
 * @param {string} vfsPath
 * @param {string} url
 * @param {string} [name]
 */
export function notePresetUrl(vfsPath, url, name) {
    sources.set(vfsPath, { url: new URL(url, globalThis.location?.href ?? 'http://localhost/').href, name });
}

/** @param {string} vfsPath @param {string} name @param {Uint8Array} bytes */
export const notePresetFile = (vfsPath, name, bytes) => void sources.set(vfsPath, { name, bytes });

/**
 * What it takes to show a preset again: where its file can be read (its bytes, or a
 * URL) and the seed it started with. Null for one the page did not load itself.
 *
 * @param {string | null | undefined} vfsPath
 * @returns {PresetSource | null}
 */
export function presetSource(vfsPath) {
    if (!vfsPath) return null;
    const onScreen = shown?.vfsPath === vfsPath ? shown : null;
    const source = onScreen?.source ?? sources.get(vfsPath);
    if (!source) return null;
    const seed = onScreen?.seed ?? (seeded?.vfsPath === vfsPath ? seeded.seed : 0);
    return { ...source, name: source.name ?? vfsPath.split('/').pop() ?? vfsPath, seed };
}

/** Every preset this page has fetched or opened, by VFS path. */
export const knownPresets = () => [...sources.keys()];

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
    seeded = { vfsPath, seed, loads: seeded?.vfsPath === vfsPath ? seeded.loads + 1 : 1 };
    return seed;
}

/**
 * The seed for `transport.writePreset()`; none when the bundle cannot apply it.
 *
 * @param {Pick<import('@projectm/types/transport').RenderTransport, 'supports'>} transport
 * @param {string} vfsPath
 * @param {number} [seed]
 */
export const seedFor = (transport, vfsPath, seed) =>
    transport.supports('setNextPresetSeed') ? seedPresetLoad(vfsPath, seed) : undefined;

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
    // Loaded twice in a row, the same path is announced twice.
    if (match && --match.loads <= 0) seeded = null;
    shown = { vfsPath, seed: match?.seed ?? null, source: sources.get(vfsPath) };
}

/** The preset on screen, or null before the engine has switched to one. @returns {Scene | null} */
export function currentScene() {
    return shown && { vfsPath: shown.vfsPath, url: shown.source?.url ?? null, seed: shown.seed };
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
