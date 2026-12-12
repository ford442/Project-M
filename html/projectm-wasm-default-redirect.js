// Adds ?wasm=<default> to the page URL when it has none, so the version in use
// is visible and shareable.
//
// The default comes from pm/builds.json (`default`, written at deploy by
// scripts/generate_wasm_builds_manifest.mjs), so changing it needs no host
// page redeploy. DEFAULT_WASM_VERSION is the fallback when the manifest is
// missing, slow, or invalid. Keep it in sync with PROJECTM_WASM_DEFAULT_VERSION
// in projectm-wasm-version.js (checked by scripts/verify_wasm_version_sync.sh,
// which reads the `var` line below: keep its shape).
//
// A module script (`<script type="module">`): it runs after the page has been
// parsed and before the shell's first init attempt, which waits for it by
// reading the pending flag.

import { claimGlobal } from './projectm-globals.js';
import { resolveLocationParams, withQueryParam } from './projectm-params.js';

var DEFAULT_WASM_VERSION = '040';
const MANIFEST_TIMEOUT_MS = 1200;

/** The page-global flag the app shell reads before booting the engine. */
export const WASM_REDIRECT_PENDING_GLOBAL = '__projectMWasmRedirectPending';

/**
 * Redirects to the same page with `?wasm=<default>` when the URL has no
 * `?wasm=`. The page is about to navigate, so the pending flag is set until
 * the redirect is attempted (hosts check it before starting the engine, so it
 * is not started twice).
 *
 * @param {object} [options]
 * @param {Window & typeof globalThis} [options.windowRef]
 * @param {typeof fetch | null} [options.fetchFn] Null: no manifest, use the built-in default.
 * @param {number} [options.timeoutMs] How long to wait for pm/builds.json.
 * @returns {boolean} Whether a redirect was started.
 */
export function redirectToDefaultWasm({
    windowRef = window,
    fetchFn = globalThis.fetch,
    timeoutMs = MANIFEST_TIMEOUT_MS,
} = {}) {
    if (resolveLocationParams(windowRef).wasm) {
        return false;
    }
    const release = claimGlobal(windowRef, WASM_REDIRECT_PENDING_GLOBAL, true);
    let done = false;
    /** @param {string | null | undefined} version */
    const redirect = (version) => {
        if (done) {
            return;
        }
        done = true;
        try {
            const { pathname, search, hash } = windowRef.location;
            const query = withQueryParam(search, 'wasm', version || DEFAULT_WASM_VERSION);
            windowRef.location.replace(`${pathname}?${query}${hash}`);
        } catch {
            release(); // sandboxed docs, very old browsers: boot as usual
        }
    };

    if (typeof fetchFn !== 'function') {
        redirect(DEFAULT_WASM_VERSION);
        return true;
    }
    const timer = setTimeout(() => redirect(DEFAULT_WASM_VERSION), timeoutMs);
    fetchFn('./pm/builds.json', { cache: 'no-cache', credentials: 'omit' })
        .then((response) => {
            const type = response.headers.get('content-type') || '';
            return response.ok && /json/i.test(type) ? response.json() : null;
        })
        .then(
            (manifest) => {
                const version =
                    manifest &&
                    manifest.schema === 1 &&
                    manifest.builds &&
                    typeof manifest['default'] === 'string' &&
                    manifest.builds[manifest['default']]
                        ? manifest['default']
                        : DEFAULT_WASM_VERSION;
                clearTimeout(timer);
                redirect(version);
            },
            () => {
                clearTimeout(timer);
                redirect(DEFAULT_WASM_VERSION);
            }
        );
    return true;
}

// Only in a page: importing the module elsewhere (the tests) starts nothing.
if (typeof window !== 'undefined' && typeof document !== 'undefined') {
    redirectToDefaultWasm();
}
