// projectm-idb.js
//
// One IndexedDB transaction as a promise. The preset and shader caches used to
// each hand-roll this, and the two copies disagreed: one resolved off a request's
// `onsuccess` (before a write queued from inside it had landed), the other off
// the transaction's `oncomplete`; and neither listened for `onabort`, which is
// what a transaction that fails at commit fires, a quota error included
// (`QuotaExceededError` arrives as an abort, with no `error` event at all). A
// promise waiting on such a transaction never settled.
//
// The rule here: the promise settles from the *transaction*, never from a
// request.
//
//   - `oncomplete` resolves, with whatever the `work` callback's returned
//     thunk reads then (the requests have all finished);
//   - `onerror` and `onabort` reject, with the transaction's error;
//   - a throw while opening the transaction or in `work` aborts it and rejects;
//   - the first of those wins; the database is closed once, when it settles, if
//     the caller asked for that.

/**
 * @template T
 * @param {IDBDatabase} db
 * @param {string | string[]} stores
 * @param {IDBTransactionMode} mode
 * @param {(tx: IDBTransaction) => (() => T) | void} work Queues the requests on
 *   `tx`. It may return a function that reads the result; that function runs
 *   once the transaction has completed (so it sees every request's outcome,
 *   including requests queued from another request's `onsuccess`).
 * @param {object} [options]
 * @param {boolean} [options.closeDb] Close `db` when the transaction settles.
 * @returns {Promise<T>}
 */
export function idbTransaction(db, stores, mode, work, { closeDb = false } = {}) {
    return new Promise((resolve, reject) => {
        let settled = false;
        /**
         * @param {(value: any) => void} finish
         * @param {unknown} value
         */
        const settle = (finish, value) => {
            if (settled) return;
            settled = true;
            if (closeDb) {
                try {
                    db.close();
                } catch {
                    // already closed
                }
            }
            finish(value);
        };

        /** @type {IDBTransaction} */
        let tx;
        try {
            tx = db.transaction(stores, mode);
        } catch (error) {
            settle(reject, error);
            return;
        }
        /** @type {(() => T) | void} */
        let read;
        tx.oncomplete = () => {
            /** @type {T | undefined} */
            let value;
            try {
                value = read ? read() : undefined;
            } catch (error) {
                settle(reject, error);
                return;
            }
            settle(resolve, value);
        };
        tx.onerror = () => settle(reject, tx.error ?? new Error('IndexedDB transaction failed'));
        tx.onabort = () => settle(reject, tx.error ?? new DOMException('IndexedDB transaction aborted', 'AbortError'));
        try {
            read = work(tx);
        } catch (error) {
            // Settle with the cause first: abort() fires `abort` synchronously,
            // and that handler would otherwise win with a generic AbortError.
            settle(reject, error);
            try {
                tx.abort();
            } catch {
                // already finished
            }
        }
    });
}
