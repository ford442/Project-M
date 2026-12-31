// GENERATED from projectm-mashup-store.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { idbTransaction } from './projectm-idb.js';
const DB_NAME = 'projectm-mashups';
const DB_VERSION = 1;
const STORE = 'mashups';
function open() {
    return new Promise((resolve, reject) => {
        if (!globalThis.indexedDB) {
            reject(new Error('IndexedDB unavailable'));
            return;
        }
        const request = indexedDB.open(DB_NAME, DB_VERSION);
        request.onerror = () => reject(request.error ?? new Error('IndexedDB could not be opened'));
        request.onsuccess = () => resolve(request.result);
        request.onupgradeneeded = () => {
            const db = request.result;
            if (!db.objectStoreNames.contains(STORE)) db.createObjectStore(STORE, { keyPath: 'id' });
        };
    });
}
export async function saveMashup(saved) {
    await idbTransaction(
        await open(),
        STORE,
        'readwrite',
        (tx) => {
            tx.objectStore(STORE).put(saved);
        },
        { closeDb: true }
    );
}
export async function removeMashup(id) {
    await idbTransaction(
        await open(),
        STORE,
        'readwrite',
        (tx) => {
            tx.objectStore(STORE).delete(id);
        },
        { closeDb: true }
    );
}
export async function listMashups() {
    const db = await open();
    const all = await idbTransaction(
        db,
        STORE,
        'readonly',
        (tx) => {
            const records = [];
            const request = tx.objectStore(STORE).openCursor();
            request.onsuccess = () => {
                const cursor = request.result;
                if (!cursor) return;
                records.push(cursor.value);
                cursor.continue();
            };
            return () => records;
        },
        { closeDb: true }
    );
    return all.filter((saved) => typeof saved.text === 'string').sort((a, b) => b.savedAt - a.savedAt);
}
