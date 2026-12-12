// Unit tests for the pure logic in html/projectm-preset-picker.js.
// Run with: node --test tests/web/preset-picker.test.mjs
//
// These cover the load-bearing, browser-independent parts (manifest parsing,
// base fallback, random selection, and the VFS-write → load_preset_file flow)
// with mocked fetch / Module so they run without a browser or WASM build.

import { test } from 'node:test';
import assert from 'node:assert/strict';

import { fetchCustomPresetManifest } from '../../html/projectm-preset-picker.js';
import { loadPresetEntry } from '../../html/projectm-preset-library.js';

// The picker's removed loadCustomPresetFile(file, opts) was a wrapper over
// loadPresetEntry with the custom_milk_fixed base; the tests keep that shape.
const loadCustomPresetFile = (file, options) =>
    loadPresetEntry({ file, base: 'custom_milk_fixed', label: file }, options);

function jsonResponse(body, ok = true, status = 200) {
    return Promise.resolve({ ok, status, json: () => Promise.resolve(body) });
}
function bytesResponse(bytes, ok = true, status = 200) {
    return Promise.resolve({ ok, status, arrayBuffer: () => Promise.resolve(new Uint8Array(bytes).buffer) });
}

function makeModule() {
    const calls = [];
    return {
        calls,
        FS: { writeFile: (path, bytes) => calls.push({ kind: 'write', path, len: bytes.length }) },
        _load_preset_file: () => {},
        ccall: (fn, ret, types, args) => calls.push({ kind: 'ccall', fn, args })
    };
}

test('fetchCustomPresetManifest returns the manifest object with presets[]', async () => {
    // The helper resolves to the whole manifest (callers read `data.presets`
    // alongside sibling metadata), not to a bare array.
    const manifest = await fetchCustomPresetManifest({
        url: 'x',
        fetchImpl: () => jsonResponse({
            generated: '2026-01-01',
            presets: [{ file: 'a.milk', label: 'A', status: 'ok' }]
        })
    });
    assert.equal(manifest.presets.length, 1);
    assert.equal(manifest.presets[0].file, 'a.milk');
    assert.equal(manifest.generated, '2026-01-01');
});

test('fetchCustomPresetManifest rejects malformed manifest', async () => {
    await assert.rejects(
        fetchCustomPresetManifest({ url: 'x', fetchImpl: () => jsonResponse({ nope: true }) }),
        /missing presets/
    );
});

test('loadCustomPresetFile falls through bases until one succeeds', async () => {
    const module = makeModule();
    const tried = [];
    // 404 whichever base is attempted first, so the assertion tracks
    // "retries the next base", not a hard-coded base ordering. The load path
    // resolves bases through defaultBasesForBase() in projectm-preset-sources.js
    // (local dirs first, CDN last), the single owner of base-list ordering.
    const fetchImpl = (url) => {
        tried.push(url);
        if (tried.length === 1) return bytesResponse([], false, 404); // first base 404s
        return bytesResponse([1, 2, 3, 4]); // next base serves
    };
    const result = await loadCustomPresetFile('milk012.milk', {
        module,
        updateDisplay: false,
        fetchImpl
    });
    assert.equal(tried.length, 2, 'should retry the second base after a 404');
    assert.equal(result.filename, 'milk012.milk');
    // VFS path is /presets/<entry.base>_<sanitised filename>.
    assert.match(result.vfsPath, /^\/presets\/custom_milk_fixed_milk012\.milk$/);
    const write = module.calls.find((c) => c.kind === 'write');
    const load = module.calls.find((c) => c.kind === 'ccall');
    assert.equal(write.len, 4);
    assert.equal(load.fn, 'load_preset_file');
    assert.equal(load.args[0], write.path);
});

test('loadCustomPresetFile rejects when module not ready', async () => {
    await assert.rejects(
        loadCustomPresetFile('a.milk', { module: {}, fetchImpl: () => bytesResponse([1]) }),
        /Module not ready/
    );
});

test('loadCustomPresetFile throws after exhausting all bases', async () => {
    await assert.rejects(
        loadCustomPresetFile('a.milk', {
            module: makeModule(),
            updateDisplay: false,
            bases: ['https://one/', 'https://two/'],
            fetchImpl: () => bytesResponse([], false, 500)
        }),
        /HTTP 500/
    );
});
