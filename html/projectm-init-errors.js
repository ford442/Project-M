// projectm-init-errors.js
//
// Shows a user-visible overlay when projectM's WASM `init()` fails (WebGL/projectM
// setup), instead of leaving the user with a blank canvas and console-only errors.
//
// See docs/EMSCRIPTEN.md#init-error-codes for the meaning of the error codes below.

import { DEFAULT_HOST, init as wasmInit, initWithCanvases } from './generated/projectm-wasm-api.js';
import { createConfiguredHost } from './projectm-context-config.js';
import { subscribeWasmCallback } from './projectm-wasm-callbacks.js';
import { resolveLocationParams } from './projectm-params.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('init-errors');

/** @type {Record<number, { title: string; message: string; hints: string[] }>} */
const ERROR_INFO = {
    2: {
        title: 'WebGL 2 Unavailable',
        message: 'projectM needs WebGL 2 with floating-point texture support, which your browser or GPU could not provide.',
        hints: [
            'Enable WebGL2 in your browser (e.g. chrome://flags or about:config).',
            'Turn off "Reduce GPU usage" / battery-saver modes, which can disable WebGL2 on mobile.',
            'On iOS, update to a recent Safari version with WebGL2 support.',
        ],
    },
    3: {
        title: 'projectM Failed to Start',
        message: 'The visualization engine could not start, even though the graphics context was created.',
        hints: [
            'This can happen on devices with very little free memory (e.g. low-RAM Android phones).',
            'Close other tabs or apps to free up memory, then press Retry.',
            'If the problem persists, reload the page.',
        ],
    },
    4: {
        title: 'Cross-Origin Isolation Unavailable',
        message: 'This build uses shared memory (SharedArrayBuffer) for audio and worker threads, which requires the page to be served with Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy headers.',
        hints: [
            'If you are the site operator, see docs/DEPLOYMENT.md for required COOP/COEP headers.',
            'Reloading will not fix this — it depends on how the server sends this page.',
        ],
    },
    6: {
        title: 'Canvas Not Found',
        message: 'projectM could not find the canvas element it was told to render into.',
        hints: [
            'This is a page bug: check the canvas selector passed to projectM.',
        ],
    },
    7: {
        title: 'WebGL Context Unusable',
        message: 'A WebGL 2 context was created but could not be activated for rendering.',
        hints: [
            'Reload the page; if it persists, restart the browser to reset the GPU process.',
        ],
    },
    8: {
        title: 'Hardware Graphics Required',
        message: 'Only a software WebGL 2 renderer is available, and this page asked for hardware acceleration.',
        hints: [
            'Turn on hardware acceleration in your browser settings.',
            'Update your graphics drivers, or check whether the GPU is blocklisted (chrome://gpu).',
        ],
    },
    9: {
        title: 'Manual Present Unavailable',
        message: 'This page asked for explicit swap control, which this build of projectM does not support.',
        hints: [
            'This is a deployment problem: the page needs a bundle linked with PROJECTM_WASM_EXPLICIT_SWAP=1.',
        ],
    },
    10: {
        title: 'WebGPU Unavailable',
        message: 'This is the WebGPU build of projectM, and the canvas has no WebGPU device to draw with.',
        hints: [
            'Open the page with ?gpu=webgl to use the WebGL 2 build.',
            'Turn on hardware acceleration in your browser settings, or update the browser.',
        ],
    },
};

/**
 * `init()`'s return code while the WebGL context is lost (and not yet
 * restored). Not an error to show: the context-loss overlay is already up, and
 * the browser's "webglcontextrestored" retries init() (projectm-context-loss.js).
 */
export const INIT_CONTEXT_LOST = 5;

const GENERIC_ERROR_INFO = {
    title: 'Initialization Failed',
    message: 'projectM could not start for an unknown reason.',
    hints: [
        'Reload the page and try again.',
        'Check the browser console for details.',
    ],
};


const STYLE_ID = 'pm-init-error-style';
const OVERLAY_ID = 'pm-init-error';

const STYLE_CSS = `
#${OVERLAY_ID} {
  position: fixed;
  inset: 0;
  z-index: 99999;
  display: none;
  align-items: center;
  justify-content: center;
  background: rgba(0, 0, 0, 0.72);
  font-family: "Lucida Console", "Courier New", monospace;
  color: #e2e8f0;
}
#${OVERLAY_ID}.visible {
  display: flex;
}
#${OVERLAY_ID} .pm-init-error-box {
  max-width: 480px;
  margin: 16px;
  padding: 24px 28px;
  background: linear-gradient(160deg, #1b2436, #0d1117);
  border: 1px solid #2a3f5f;
  border-radius: 12px;
  box-shadow: 0 20px 60px rgba(0, 0, 0, 0.6), 0 0 24px rgba(61, 213, 243, 0.15);
}
#${OVERLAY_ID} .pm-init-error-title {
  margin: 0 0 8px;
  font-size: 18px;
  color: #f87171;
}
#${OVERLAY_ID} .pm-init-error-message {
  margin: 0 0 12px;
  font-size: 14px;
  line-height: 1.5;
  color: #cbd5e1;
}
#${OVERLAY_ID} .pm-init-error-hints {
  margin: 0 0 16px;
  padding-left: 20px;
  font-size: 13px;
  line-height: 1.5;
  color: #94a3b8;
}
#${OVERLAY_ID} .pm-init-error-hints li {
  margin-bottom: 4px;
}
#${OVERLAY_ID} .pm-init-error-docs {
  margin: 0 0 16px;
  font-size: 13px;
}
#${OVERLAY_ID} .pm-init-error-docs a {
  color: #60a5fa;
  text-decoration: underline;
}
#${OVERLAY_ID} .pm-init-error-retry {
  padding: 10px 22px;
  background-color: #2a3f5f;
  color: white;
  border: 2px solid #555;
  border-radius: 8px;
  font-size: 14px;
  font-family: inherit;
  cursor: pointer;
  transition: all 0.3s ease;
}
#${OVERLAY_ID} .pm-init-error-retry:hover {
  background-color: #3a5f7f;
  box-shadow: 0 0 12px rgba(61, 213, 243, 0.3);
}
`;

/** @type {HTMLElement | null} */
let overlayEl = null;
/** @type {(() => void) | null} */
let retryCallback = null;

function injectStyles() {
    if (document.getElementById(STYLE_ID)) {
        return;
    }
    const style = document.createElement('style');
    style.id = STYLE_ID;
    style.textContent = STYLE_CSS;
    document.head.appendChild(style);
}

/** @returns {HTMLElement} */
function ensureOverlay() {
    if (overlayEl) {
        return overlayEl;
    }

    injectStyles();

    overlayEl = document.getElementById(OVERLAY_ID);
    if (overlayEl) {
        // Markup the page shipped (or a previous setup left visible): wire it too.
        attachOverlayRetry(overlayEl);
        return overlayEl;
    }

    overlayEl = document.createElement('div');
    overlayEl.id = OVERLAY_ID;
    overlayEl.innerHTML = `
        <div class="pm-init-error-box">
            <h2 class="pm-init-error-title"></h2>
            <p class="pm-init-error-message"></p>
            <ul class="pm-init-error-hints"></ul>
            <p class="pm-init-error-docs"><a href="https://github.com/ford442/Project-M/blob/main/docs/EMSCRIPTEN.md#init-error-codes" target="_blank" rel="noopener">Troubleshooting docs</a></p>
            <button type="button" class="pm-init-error-retry">Retry</button>
        </div>
    `;
    document.body.appendChild(overlayEl);
    attachOverlayRetry(overlayEl);

    return overlayEl;
}

/** @param {Element} overlay */
function attachOverlayRetry(overlay) {
    if (overlayRetryButton) return;
    overlayRetryButton = overlay.querySelector('.pm-init-error-retry');
    overlayRetryButton?.addEventListener('click', onOverlayRetry);
}

/** The overlay's one listener; reads the current handler, so it never goes stale. */
function onOverlayRetry() {
    if (retryCallback) {
        retryCallback();
    }
}

/** @type {Element | null} */
let overlayRetryButton = null;

/**
 * Takes the overlay down when nothing is showing in it. A visible overlay is an
 * error the user has not dismissed yet and stays; the next showInitError()
 * builds a fresh one either way.
 */
function removeOverlayIfHidden() {
    if (!overlayEl || overlayEl.classList.contains('visible') || typeof overlayEl.remove !== 'function') {
        return;
    }
    overlayRetryButton?.removeEventListener('click', onOverlayRetry);
    overlayRetryButton = null;
    overlayEl.remove();
    overlayEl = null;
}

/**
 * Shows the init-error overlay for the given error code (see docs/EMSCRIPTEN.md#init-error-codes).
 * @param {number} code The error code returned by `Module._init()`.
 * @param {string} [detail] Optional extra detail string from the C++ side.
 */
export function showInitError(code, detail) {
    const el = ensureOverlay();
    const info = ERROR_INFO[code] || GENERIC_ERROR_INFO;

    const titleEl = el.querySelector('.pm-init-error-title');
    if (titleEl) titleEl.textContent = info.title;
    const messageEl = el.querySelector('.pm-init-error-message');
    if (messageEl) {
        messageEl.textContent = detail ? `${info.message} (${detail})` : info.message;
    }

    const hintsEl = el.querySelector('.pm-init-error-hints');
    if (hintsEl) {
        hintsEl.innerHTML = '';
        info.hints.forEach((hint) => {
            const li = document.createElement('li');
            li.textContent = hint;
            hintsEl.appendChild(li);
        });
    }

    el.classList.add('visible');
    logger.error(`init() failed with code ${code}${detail ? ': ' + detail : ''}`);
}

/** Hides the init-error overlay, if visible. */
export function hideInitError() {
    if (overlayEl) {
        overlayEl.classList.remove('visible');
    }
}

/**
 * Sets up the init-error overlay and subscribes it to the `pmReportInitError` /
 * `pmHideInitError` callbacks that `projectM_emscripten.cpp` looks up by name
 * (through the WASM callback bus, so this needs no legacy shim and several
 * listeners can coexist).
 *
 * @param {() => void} onRetry Called when the user clicks "Retry". Should re-run the full
 *   init + render setup.
 * @returns {{ simulate: boolean, dispose: () => void }} `simulate` is true if
 *   `?simulateInitFail=1` is present in the page URL; the overlay is shown immediately
 *   in that case for QA purposes. Callers should skip the real init attempt while
 *   `simulate` is true and clear it on retry. `dispose()` stops listening.
 */
export function setupInitErrorHandling(onRetry) {
    retryCallback = onRetry;
    const unsubscribers = [
        // The engine reports every non-zero init() code through this callback,
        // including 5 (the context is still lost). That one is not an error to
        // show: the context-loss overlay is up and "webglcontextrestored" retries.
        //
        // Page-wide: the overlay is the page's, so it shows any engine's failure.
        subscribeWasmCallback('pmReportInitError', ({ code, detail }) => {
            if (code !== INIT_CONTEXT_LOST) {
                showInitError(code, detail);
            }
        }),
        subscribeWasmCallback('pmHideInitError', () => hideInitError()),
    ];
    ensureOverlay();

    const state = {
        simulate: resolveLocationParams().simulateInitFail,
        dispose() {
            for (const unsubscribe of unsubscribers) {
                unsubscribe();
            }
            if (retryCallback === onRetry) {
                retryCallback = null;
            }
            removeOverlayIfHidden();
        },
    };

    if (state.simulate) {
        showInitError(2, 'Simulated failure via ?simulateInitFail=1');
    }

    return state;
}

/**
 * Checks `window.crossOriginIsolated` and shows the init-error overlay (code 4) if it is
 * false. This build is compiled with `-s SHARED_MEMORY=1 -pthread`
 * (see CMakeLists.txt and docs/DEPLOYMENT.md), which requires the page to be served with
 * `Cross-Origin-Opener-Policy: same-origin` and a `Cross-Origin-Embedder-Policy` header —
 * without them, `SharedArrayBuffer` is unavailable and the WASM module's pthread runtime
 * fails to initialize.
 *
 * Call this *before* loading/instantiating the WASM module, so the failure is reported
 * with a clear message instead of a cryptic exception from the module loader.
 *
 * @returns {boolean} true if cross-origin isolation is available (or the browser does not
 *   expose `crossOriginIsolated`, e.g. very old browsers) and module loading can proceed.
 */
export function checkCrossOriginIsolation() {
    if (typeof window.crossOriginIsolated !== 'undefined' && !window.crossOriginIsolated) {
        showInitError(4);
        return false;
    }
    return true;
}

/**
 * Calls `Module._init()` (or `init_with_canvases` when selectors are provided)
 * and shows/hides the init-error overlay based on its return code.
 *
 * With `contextConfig` (from `resolveWasmContextConfig()`), the engine is made
 * with `create_host_with_config()` instead, so the WebGL context attributes are
 * an argument of the create call rather than a separate step before it.
 *
 * @param {*} Module The Emscripten module instance.
 * @param {{
 *   primaryCanvasSelector?: string;
 *   secondaryCanvasSelector?: string;
 *   contextConfig?: import('@projectm/types/render-worker').WasmContextConfig;
 *   onCode?: (code: number) => void;
 *   onHost?: (host: import('./generated/projectm-wasm-api.js').HostHandle) => void;
 * }} [options] `onCode` receives the init code (0 on success, see
 *   docs/EMSCRIPTEN.md#init-error-codes; -1 when the bundle cannot say).
 *   `onHost` receives, on success, the handle of the engine that was made:
 *   create_host_with_config()'s with `contextConfig`, else 0 (the implicit
 *   default host a legacy init() brings up). Bind engine calls to it
 *   (bindModuleToHost()): on an ABI v2 bundle host 0 names only the implicit
 *   default host, which create_host_with_config() adopts and renames.
 * @returns {boolean} true if initialization succeeded (code 0) and rendering can proceed.
 */
export function checkInit(Module, {
    primaryCanvasSelector,
    secondaryCanvasSelector,
    contextConfig,
    onCode,
    onHost,
} = {}) {
    let code;
    /** @type {import('./generated/projectm-wasm-api.js').HostHandle} */
    let host = DEFAULT_HOST;
    if (contextConfig) {
        ({ code, handle: host } = createConfiguredHost(Module, {
            primary: primaryCanvasSelector || '#mcanvas',
            secondary: secondaryCanvasSelector || '#scanvas',
            config: contextConfig,
            create: 'init',
        }));
    } else {
        code = primaryCanvasSelector
            ? initWithCanvases(Module, primaryCanvasSelector, secondaryCanvasSelector || '#scanvas')
            : wasmInit(Module);
    }
    onCode?.(code);
    if (code === 0) {
        onHost?.(host);
    }
    if (code !== 0) {
        if (code !== INIT_CONTEXT_LOST && (!overlayEl || !overlayEl.classList.contains('visible'))) {
            showInitError(code);
        }
        return false;
    }
    hideInitError();
    return true;
}
