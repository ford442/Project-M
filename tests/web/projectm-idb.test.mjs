// html/projectm-idb.js: one IndexedDB transaction as a promise, and the two
// caches that use it. The failure the helper exists for is the abort: a
// transaction that cannot commit (quota) fires `abort` and nothing else, and the
// promises the caches used to wait on never settled.

import assert from 'node:assert/strict';
import test from 'node:test';

import { idbTransaction } from '../../html/projectm-idb.js';
import {
    SHADER_STORE,
    PRESET_STORE,
    cachePreset,
    getCachedPreset,
    openPresetCacheDb,
    touchShaderCacheEntry,
} from '../../html/projectm-preset-cache.js';
import { getCachedTranspiledShaders, putCachedTranspiledShaders } from '../../html/projectm-shader-cache.js';
import {
    fakeStoreContents,
    installFakeIndexedDb,
    resetFakeIndexedDb,
    setFakeQuotaExceeded,
} from './helpers/fake-indexeddb.mjs';

const DB_NAME = 'projectm-preset-cache';

async function withFakeDb(fn) {
    resetFakeIndexedDb();
    const restore = installFakeIndexedDb();
    try {
        return await fn();
    } finally {
        restore();
        resetFakeIndexedDb();
    }
}

/** Fails the test instead of hanging when `promise` never settles. */
function settlesWithin(promise, ms = 500) {
    let timer;
    const timeout = new Promise((_, reject) => {
        timer = setTimeout(() => reject(new Error(`still pending after ${ms} ms: the promise never settled`)), ms);
    });
    return Promise.race([promise, timeout]).finally(() => clearTimeout(timer));
}

test('resolves from the transaction: a write queued inside a request has landed by then', () =>
    withFakeDb(async () => {
        const db = await openPresetCacheDb();
        const result = await idbTransaction(db, PRESET_STORE, 'readwrite', (tx) => {
            const store = tx.objectStore(PRESET_STORE);
            const req = store.get('missing');
            req.onsuccess = () => store.put({ id: 'queued-from-success', bytes: new Uint8Array([1]) });
            return () => req.result ?? 'miss';
        });
        assert.equal(result, 'miss');
        assert.ok(fakeStoreContents(DB_NAME, PRESET_STORE).has('queued-from-success'));
        assert.equal(db.closed, false, 'the database stays open unless asked');
    }));

test('closeDb closes the database once the transaction settles, on success and on failure', () =>
    withFakeDb(async () => {
        const ok = await openPresetCacheDb();
        await idbTransaction(ok, PRESET_STORE, 'readonly', () => {}, { closeDb: true });
        assert.equal(ok.closed, true);

        const failing = await openPresetCacheDb();
        await assert.rejects(
            idbTransaction(failing, PRESET_STORE, 'readonly', () => {
                throw new Error('work failed');
            }, { closeDb: true }),
            /work failed/
        );
        assert.equal(failing.closed, true);
    }));

test('an abort rejects instead of hanging, and rolls the writes back (quota)', () =>
    withFakeDb(async () => {
        const db = await openPresetCacheDb();
        setFakeQuotaExceeded(true);
        const pending = idbTransaction(db, PRESET_STORE, 'readwrite', (tx) => {
            tx.objectStore(PRESET_STORE).put({ id: 'a', bytes: new Uint8Array([1]) });
        }, { closeDb: true });
        await assert.rejects(settlesWithin(pending), (error) => error.name === 'QuotaExceededError');
        assert.equal(fakeStoreContents(DB_NAME, PRESET_STORE).size, 0, 'the aborted write is rolled back');
        assert.equal(db.closed, true);
    }));

test('an explicit abort() rejects with an AbortError', () =>
    withFakeDb(async () => {
        const db = await openPresetCacheDb();
        const pending = idbTransaction(db, PRESET_STORE, 'readwrite', (tx) => {
            tx.objectStore(PRESET_STORE).put({ id: 'a', bytes: new Uint8Array([1]) });
            tx.abort();
        });
        await assert.rejects(settlesWithin(pending), (error) => error.name === 'AbortError');
    }));

test('a scope error from work, and a database that cannot open a transaction, reject', () =>
    withFakeDb(async () => {
        const db = await openPresetCacheDb();
        await assert.rejects(
            settlesWithin(idbTransaction(db, PRESET_STORE, 'readonly', (tx) => void tx.objectStore('nope'))),
            /nope/
        );
        db.close();
        await assert.rejects(settlesWithin(idbTransaction(db, PRESET_STORE, 'readonly', () => {})), /closed database/);
    }));

test('a request that fails rejects once, with the transaction error', () =>
    withFakeDb(async () => {
        const db = await openPresetCacheDb();
        // The fake runs an op that throws as a failed request: error, then abort.
        const pending = idbTransaction(db, PRESET_STORE, 'readwrite', (tx) => {
            tx.objectStore(PRESET_STORE).put(null);
        });
        await assert.rejects(settlesWithin(pending), TypeError);
    }));

// ---- the caches reject on a quota abort rather than hanging ---------------------------------

test('cachePreset, putCachedTranspiledShaders and touchShaderCacheEntry reject on quota; reads still work', () =>
    withFakeDb(async () => {
        await cachePreset('base::kept.milk', new Uint8Array([1, 2]));
        await putCachedTranspiledShaders('kept', { warp: 'w', composite: 'c' });
        setFakeQuotaExceeded(true);

        await assert.rejects(settlesWithin(cachePreset('base::new.milk', new Uint8Array([3]))), /quota/i);
        await assert.rejects(
            settlesWithin(putCachedTranspiledShaders('new', { warp: 'w', composite: 'c' })),
            /quota/i
        );
        // A read touches the LRU stamp (a write), so on a full disk it fails too, not hangs.
        await assert.rejects(settlesWithin(getCachedPreset('base::kept.milk')), /quota/i);
        await assert.rejects(settlesWithin(getCachedTranspiledShaders('kept')), /quota/i);
        await assert.rejects(settlesWithin(touchShaderCacheEntry('kept')), /quota/i);

        assert.ok(fakeStoreContents(DB_NAME, PRESET_STORE).has('base::kept.milk'), 'earlier rows survive');
        assert.ok(!fakeStoreContents(DB_NAME, PRESET_STORE).has('base::new.milk'));
        assert.equal(fakeStoreContents(DB_NAME, SHADER_STORE).size, 1);

        setFakeQuotaExceeded(false);
        assert.equal((await getCachedPreset('base::kept.milk'))?.id, 'base::kept.milk', 'and the cache works again');
    }));
