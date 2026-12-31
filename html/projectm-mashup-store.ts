// projectm-mashup-store.ts
//
// The mash-ups a person keeps, in IndexedDB. Favourites are file names
// (projectm-preset-favorites.js), and a generated preset has no file, so its
// text is stored with the name, the seed and the donors. docs/MASHUP.md.

import type { SavedMashup } from './projectm-mashup-session.js';
import { idbTransaction } from './projectm-idb.js';

const DB_NAME = 'projectm-mashups';
const DB_VERSION = 1;
const STORE = 'mashups';

function open(): Promise<IDBDatabase> {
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

/** Keeps a mash-up; one with the same id (the same recipe) is replaced. */
export async function saveMashup(saved: SavedMashup): Promise<void> {
    await idbTransaction<void>(
        await open(),
        STORE,
        'readwrite',
        (tx) => {
            tx.objectStore(STORE).put(saved);
        },
        { closeDb: true }
    );
}

export async function removeMashup(id: string): Promise<void> {
    await idbTransaction<void>(
        await open(),
        STORE,
        'readwrite',
        (tx) => {
            tx.objectStore(STORE).delete(id);
        },
        { closeDb: true }
    );
}

/** Every saved mash-up, newest first. */
export async function listMashups(): Promise<SavedMashup[]> {
    const db = await open();
    const all = await idbTransaction<SavedMashup[]>(
        db,
        STORE,
        'readonly',
        (tx) => {
            const records: SavedMashup[] = [];
            const request = tx.objectStore(STORE).openCursor();
            request.onsuccess = () => {
                const cursor = request.result;
                if (!cursor) return;
                records.push(cursor.value as SavedMashup);
                cursor.continue();
            };
            return () => records;
        },
        { closeDb: true }
    );
    return all.filter((saved) => typeof saved.text === 'string').sort((a, b) => b.savedAt - a.savedAt);
}
