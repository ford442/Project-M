// html/projectm-wasm-default-redirect.js: adds ?wasm=<default> to a page that
// has none, and holds the pending flag (through claimGlobal) the app shell
// reads before it boots the engine.

import assert from 'node:assert/strict';
import test from 'node:test';

import { WASM_REDIRECT_PENDING_GLOBAL, redirectToDefaultWasm } from '../../html/projectm-wasm-default-redirect.js';

function fakeWindow(search = '', hash = '') {
    const replaced = [];
    return {
        replaced,
        location: { pathname: '/projectm_panel2.1ink', search, hash, replace: (url) => replaced.push(url) },
    };
}

/** A fetch that answers with a builds manifest. */
const manifestFetch = (manifest, { ok = true, type = 'application/json' } = {}) =>
    async () => ({
        ok,
        headers: { get: () => type },
        json: async () => manifest,
    });

const settle = () => new Promise((resolve) => setTimeout(resolve, 5));

test('a page with ?wasm= is left alone', () => {
    const win = fakeWindow('?wasm=034');
    assert.equal(redirectToDefaultWasm({ windowRef: win, fetchFn: manifestFetch(null) }), false);
    assert.equal(win[WASM_REDIRECT_PENDING_GLOBAL], undefined);
    assert.deepEqual(win.replaced, []);
});

test('the manifest default is added to the query and the hash is kept', async () => {
    const win = fakeWindow('?aa=1', '#panel');
    const manifest = { schema: 1, default: '038', builds: { '038': {} } };
    assert.equal(redirectToDefaultWasm({ windowRef: win, fetchFn: manifestFetch(manifest) }), true);
    assert.equal(win[WASM_REDIRECT_PENDING_GLOBAL], true, 'the shell waits while a redirect is pending');
    await settle();
    assert.deepEqual(win.replaced, ['/projectm_panel2.1ink?aa=1&wasm=038#panel']);
});

test('a manifest that names an unknown default, or is not JSON, falls back to the built-in default', async () => {
    for (const fetchFn of [
        manifestFetch({ schema: 1, default: '999', builds: {} }),
        manifestFetch({ schema: 2 }),
        manifestFetch(null, { type: 'text/html' }),
        manifestFetch(null, { ok: false }),
        async () => {
            throw new Error('offline');
        },
    ]) {
        const win = fakeWindow('');
        redirectToDefaultWasm({ windowRef: win, fetchFn });
        await settle();
        assert.deepEqual(win.replaced, ['/projectm_panel2.1ink?wasm=040']);
    }
});

test('a manifest that never answers is cut off by the timeout, and only one redirect happens', async () => {
    const win = fakeWindow('');
    redirectToDefaultWasm({ windowRef: win, fetchFn: () => new Promise(() => {}), timeoutMs: 10 });
    await new Promise((resolve) => setTimeout(resolve, 40));
    assert.deepEqual(win.replaced, ['/projectm_panel2.1ink?wasm=040']);
});

test('without fetch the default is used at once; a redirect that throws clears the flag', () => {
    const noFetch = fakeWindow('');
    redirectToDefaultWasm({ windowRef: noFetch, fetchFn: null });
    assert.deepEqual(noFetch.replaced, ['/projectm_panel2.1ink?wasm=040']);

    const sandboxed = fakeWindow('');
    sandboxed.location.replace = () => {
        throw new Error('SecurityError');
    };
    redirectToDefaultWasm({ windowRef: sandboxed, fetchFn: null });
    assert.equal(sandboxed[WASM_REDIRECT_PENDING_GLOBAL], undefined, 'the shell boots as usual');
});
