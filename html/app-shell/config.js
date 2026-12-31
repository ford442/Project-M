// app-shell/config.js
//
// The shell's profiles and the URL / localStorage settings it resolves before
// building a ProjectMContext. Pure functions: no DOM, no engine. Re-exported
// from projectm-app-shell.js.

/**
 * @typedef {import('@projectm/types/context').ProjectMContextOptions} ProjectMContextOptions
 *
 * @typedef {object} ShellProfile
 * @property {string} name
 * @property {string} weeksTitle document.title in weeks-on-fire mode.
 * @property {boolean} requirePresetDir Whether the preset API's `dir` must be present.
 * @property {boolean} persistLock Remember the lock in localStorage.
 * @property {boolean} transparency The glass-layer toggle.
 * @property {boolean} presetPicker The named preset library (right-click Random Custom).
 * @property {boolean} autoSwitch Fetch a new preset on a timer (?presetDuration=).
 * @property {boolean} urlContextConfig ?aa / ?capture / ?fboPrecision / ?feedback / ?lines / ?lineScale / ?depth and the
 *   render-worker governor / mesh / rhythm settings.
 * @property {boolean} audioRouter One exclusive router for external PCM and the worklet.
 * @property {boolean} devTools Mesh quality, governor, FBO banner, perf HUD, preset dev,
 *   experimental bridge, audio test panel, local presets, test sender, launchers.
 * @property {boolean} bezel The B3HD frame + iris (projectm-bezel.js).
 * @property {boolean} wasmPicker The WASM build <select> and ?wasm= selection.
 * @property {boolean} keyboard Space / L / H / A / Escape.
 * @property {boolean} presetFailedToast Show a preset the engine could not switch to in the
 *   status toast (it keeps rendering the previous one, so it is a notice, not an error).
 * @property {string[]} chromeIds Faded with the panel.
 */

import { createLogger } from '../projectm-log.js';

const logger = createLogger('app-shell/config');

export const TRANSPARENCY_THRESHOLD = 0.01;
export const LOCK_STORAGE_KEY = 'projectm:presetLocked';
export const TRANSPARENCY_STORAGE_KEY = 'projectm:transparencyMode';

/** @type {Readonly<Record<string, ShellProfile>>} */
export const SHELL_PROFILES = Object.freeze({
    core: {
        name: 'core',
        weeksTitle: 'Project M — Weeks on Fire',
        requirePresetDir: true,
        persistLock: true,
        transparency: true,
        presetPicker: true,
        autoSwitch: true,
        urlContextConfig: true,
        audioRouter: true,
        devTools: true,
        bezel: false,
        wasmPicker: false,
        keyboard: false,
        presetFailedToast: true,
        chromeIds: ['capture-bar'],
    },
    panel2: {
        name: 'panel2',
        weeksTitle: 'B3HD • Project M — Weeks on Fire',
        requirePresetDir: false,
        persistLock: false,
        transparency: false,
        presetPicker: false,
        autoSwitch: false,
        urlContextConfig: false,
        audioRouter: false,
        devTools: false,
        bezel: true,
        wasmPicker: true,
        keyboard: true,
        presetFailedToast: false,
        chromeIds: [
            'logo-left',
            'logo-right',
            'preset-name',
            'audio-player-status',
            'wasm-bundle-picker',
            'capture-bar',
        ],
    },
});

/**
 * @param {Document} documentRef
 * @param {string} [requested]
 * @returns {ShellProfile}
 */
export function resolveShellProfile(documentRef, requested) {
    const name = requested ?? documentRef.body?.dataset?.pmShell ?? 'core';
    const profile = SHELL_PROFILES[name];
    if (!profile) {
        logger.warn(`unknown shell profile "${name}"; using core`);
        return SHELL_PROFILES.core;
    }
    return profile;
}

/**
 * @param {Storage | null} storage
 * @param {string} key
 * @returns {string | null}
 */
export function readStorage(storage, key) {
    try {
        return storage ? storage.getItem(key) : null;
    } catch {
        return null; // blocked (private mode, sandboxed iframe)
    }
}

/**
 * @param {Storage | null} storage
 * @param {string} key
 * @param {string} value
 */
export function writeStorage(storage, key, value) {
    try {
        storage?.setItem(key, value);
    } catch {
        // blocked
    }
}

/**
 * WebGL context attributes from the resolved page parameters, forwarded to the
 * WASM host as ProjectMContext options (#128, docs/EMSCRIPTEN.md "WebGL context
 * attributes"): `?aa=1` or localStorage.canvasAA opt into MSAA; `?capture=1`
 * (or window.__projectMCaptureMode) keeps a readable back-buffer;
 * `?fboPrecision=high|byte` picks the dual-FBO format; `?depth=1` restores a
 * canvas depth+stencil attachment (off by default, #246); `?feedback=8|16|auto`
 * sets the precision of the presets' feedback loop; `?hdr=1` asks for HDR output on WebGPU;
 * `?lines=smooth|classic` and `?lineScale=` say how lines and dots are drawn.
 *
 * `?profile=quality|balanced|battery|low-latency` picks a context profile
 * (CONTEXT_PROFILES in projectm-context-config.js). With one, `antialias`,
 * `fboPrecision` and `feedbackPrecision` are only passed when the URL (or canvasAA)
 * sets them, so the profile decides the rest; `?profile=battery&aa=1` is battery with MSAA.
 *
 * @param {import('../projectm-params.js').ResolvedParams} params
 * @param {Window | { __projectMCaptureMode?: boolean }} windowRef
 * @returns {Partial<ProjectMContextOptions>}
 */
export function resolveContextAttributes(params, windowRef) {
    const contextProfile = params.profile;
    const antialias = params.aa;
    const antialiasExplicit = params.explicit.includes('aa');
    const capture =
        /** @type {{ __projectMCaptureMode?: boolean }} */ (windowRef).__projectMCaptureMode === true || params.capture;
    const depth = params.depth;
    const fboPrecision = params.fboPrecision;
    /** @type {{ feedbackPrecision?: import('@projectm/types/context').ProjectMFeedbackPrecision }} */
    const feedback = params.feedback
        ? { feedbackPrecision: params.feedback === 'auto' ? 'auto' : params.feedback === '16' ? 16 : 8 }
        : {};
    const hdr = params.hdr ? { hdrOutput: true } : {};
    /** @type {Pick<Partial<ProjectMContextOptions>, 'lines' | 'lineScale'>} */
    const lines = {
        ...(params.lines ? { lines: params.lines === 'classic' ? 'classic' : 'smooth' } : {}),
        ...(params.explicit.includes('lineScale') ? { lineScale: params.lineScale } : {}),
    };
    if (contextProfile) {
        return {
            contextProfile,
            ...(antialiasExplicit ? { antialias } : {}),
            ...(fboPrecision ? { fboPrecision } : {}),
            ...feedback,
            ...hdr,
            ...lines,
            preserveDrawingBuffer: capture,
            depth,
            stencil: depth,
        };
    }
    return {
        antialias,
        preserveDrawingBuffer: capture,
        fboPrecision: fboPrecision ?? 'half',
        ...feedback,
        ...hdr,
        ...lines,
        depth,
        stencil: depth,
    };
}

/**
 * The render settings of the resolved page parameters: ?targetFps= / ?governor=
 * / ?meshQuality= (and their localStorage keys), plus the musical scheduling
 * ones (projectM-4/rhythm.h): ?switchOn=bars|section, ?switchBars=,
 * ?transitionBeats=, ?bpm=, ?switchPhrase=4|8|16, ?dropCut=1, and the beat
 * clock's latency compensation ?rhythmLatency=auto|<ms> (default auto) with
 * the "tap to align" nudge ?rhythmNudge=<ms> (or localStorage
 * rhythmLatencyNudge). The render worker has no `location`/localStorage of
 * its own, so ProjectMContext hands it these; on the main thread the same
 * object is what the governor and mesh-quality setups take, so the two
 * topologies cannot disagree.
 *
 * @param {import('../projectm-params.js').ResolvedParams} params
 */
export function resolveRenderConfig(params) {
    return {
        targetFps: params.targetFps,
        qualityGovernor: params.governor,
        meshQuality: params.meshQuality,
        presetSwitchPolicy: params.switchOn,
        presetSwitchBars: params.switchBars,
        transitionBeats: params.transitionBeats,
        rhythmHint: params.bpm,
        presetSwitchPhrase: params.switchPhrase,
        sectionHardCut: params.dropCut,
        rhythmLatency: params.rhythmLatency,
        rhythmLatencyNudge: params.rhythmNudge,
        rhythmDebug: params.rhythmDebug,
    };
}

/**
 * The engine timer only calls play_next() on the worker playlist, and a
 * playlist of one makes that a no-op, so the shell fetches a new preset on its
 * own timer. ?presetDuration= seconds (>= 5), default 40 (the engine's own
 * window is 27–57).
 *
 * @param {import('../projectm-params.js').ResolvedParams} params
 * @returns {number} milliseconds
 */
export function resolvePresetAutoSwitchMs(params) {
    return params.presetDuration * 1000;
}
