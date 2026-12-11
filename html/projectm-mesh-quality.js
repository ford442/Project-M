// projectm-mesh-quality.js
//
// Per-pixel mesh resolution ("quality") setting for the projectM WASM build.
// See docs/PERFORMANCE.md.
//
// The libprojectM default is 80x60 (high tier). The per-vertex evaluation
// loop is parallelized across CPU cores via OpenMP (PRJM_ENABLE_OPENMP). On
// devices with few logical cores, fall back to the 64x48 regular tier to
// avoid dropping frames on heavy per-pixel-code presets.
//
// The chosen quality is persisted in localStorage under 'meshQuality':
// 'high' (80x60), 'low' (64x48 regular tier), or unset/'auto' (derived from
// navigator.hardwareConcurrency). It can also be set for one page load via
// the `?meshQuality=high|low|auto` query parameter.

import { setMesh as wasmSetMesh } from './generated/projectm-wasm-api.js';
import { paramsFrom, resolveMeshQuality } from './projectm-params.js';

const MESH_SIZES = {
    low: [64, 48],
    high: [80, 60],
};

/**
 * @param {string} quality
 * @returns {'low' | 'high'}
 */
function resolveQuality(quality) {
    return resolveMeshQuality(quality, globalThis.navigator?.hardwareConcurrency);
}

/**
 * Applies a mesh quality setting via the typed WASM API.
 * @param {*} Module The Emscripten module instance.
 * @param {string} quality 'high', 'low', or 'auto'.
 * @returns {string} The resolved quality ('high' or 'low').
 */
export function setMeshQuality(Module, quality) {
    const resolved = resolveQuality(quality);
    const [width, height] = MESH_SIZES[resolved];
    wasmSetMesh(Module, width, height);
    return resolved;
}

/** The write is guarded (a sandboxed iframe throws on access); reading is projectm-params.ts's job. */
/**
 * @param {string} key
 * @param {string} value
 */
function writeStoredQuality(key, value) {
    try {
        globalThis.localStorage.setItem(key, value);
    } catch {
        // Persisting is best-effort.
    }
}

/**
 * Applies the mesh quality from `?meshQuality=`, localStorage, or
 * navigator.hardwareConcurrency (in that order of precedence) and returns the
 * control a host UI uses to change and persist it. Nothing is written to
 * `window`; pages that still call `window.pmSetMeshQuality(...)` opt in through
 * `exposeMeshQualityGlobals()` in projectm-legacy-globals.js.
 *
 * @param {*} Module The Emscripten module instance (must already be initialized).
 * @param {{ params?: import('./projectm-params.js').ParamsSource }} [options]
 *   The page's resolved parameters (projectm-params.ts); left out, the page's own.
 * @returns {{ quality: string, setQuality: (quality: string) => string, dispose: () => void }}
 *   The quality that was actually applied, and a setter that persists and
 *   applies a new one. `dispose()` has nothing to undo (the setting is the
 *   engine's), and is there so every setup*() can be torn down the same way.
 */
export function setupMeshQuality(Module, options = {}) {
    const resolved = setMeshQuality(Module, paramsFrom(options.params).meshQuality);

    return {
        quality: resolved,
        setQuality: (quality) => {
            writeStoredQuality('meshQuality', quality);
            return setMeshQuality(Module, quality);
        },
        dispose() {},
    };
}
