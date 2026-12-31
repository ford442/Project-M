// app-shell/mashup-ui.js
//
// The mash-up panel: the parts of the preset on screen with their donors, a
// keep (lock) and a re-roll button for each, the whole-preset buttons, evolve
// mode, and the saved mash-ups. Loaded on demand (app-shell/mashup.js). It only
// draws what it is given and reports clicks; docs/MASHUP.md.

import { createDisposables } from '../projectm-disposables.js';
import { SLOT_LABELS } from '../projectm-mashup-recipe.js';

/**
 * @typedef {import('../projectm-mashup-session.js').MashupSnapshot} MashupSnapshot
 * @typedef {import('../projectm-mashup-session.js').SavedMashup} SavedMashup
 * @typedef {import('../projectm-mashup-recipe.js').Slot} Slot
 *
 * @typedef {object} MashupUiActions
 * @property {() => void} mashup
 * @property {() => void} mutate
 * @property {() => void} undo
 * @property {() => void} keep
 * @property {() => void} download
 * @property {(slot: Slot) => void} reroll
 * @property {(slot: Slot) => void} toggleLock
 * @property {(mode: number) => void} evolve
 * @property {(saved: SavedMashup) => void} show
 * @property {(saved: SavedMashup) => void} remove
 *
 * @typedef {object} MashupUi
 * @property {(snapshot: MashupSnapshot) => void} update
 * @property {(saved: SavedMashup[]) => void} setSaved
 * @property {() => void} open
 * @property {() => void} close
 * @property {() => boolean} isOpen
 * @property {() => void} dispose
 */

/** The evolve choices: the same numbers as the `evolveMashup` command. */
const EVOLVE_CHOICES = Object.freeze([
    { value: 0, label: 'Evolve: off' },
    { value: 4, label: 'Every 4 bars' },
    { value: 8, label: 'Every 8 bars' },
    { value: 16, label: 'Every 16 bars' },
    { value: -1, label: 'Each section' },
]);

const STYLE_ID = 'pm-mashup-style';
const STYLE = `
.pm-mashup {
  position: fixed; z-index: calc(var(--pm-z-panel, 3300) + 20); left: 2vh; bottom: 2vh; box-sizing: border-box;
  width: min(360px, calc(100vw - 4vh)); max-height: 78vh; overflow: auto; padding: 12px;
  border: 1px solid #475569; border-radius: 12px; background: rgba(15, 23, 42, 0.94); color: #e2e8f0;
  font: 13px/1.4 Inter, system-ui, sans-serif; box-shadow: 0 18px 50px rgba(0, 0, 0, 0.5);
}
.pm-mashup[hidden] { display: none !important; }
.pm-mashup-head { display: flex; align-items: center; justify-content: space-between; gap: 8px; margin-bottom: 8px; }
.pm-mashup h2 { margin: 0; font-size: 14px; font-weight: 600; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.pm-mashup button, .pm-mashup select {
  min-height: 30px; padding: 4px 10px; border: 1px solid #475569; border-radius: 8px; background: #1e293b;
  color: #f1f5f9; font: inherit; cursor: pointer;
}
.pm-mashup button:hover { background: #334155; }
.pm-mashup button:disabled { opacity: 0.45; cursor: default; }
.pm-mashup button:focus-visible, .pm-mashup select:focus-visible { outline: 2px solid #93c5fd; outline-offset: 2px; }
.pm-mashup button[aria-pressed="true"] { border-color: #fbbf24; color: #fbbf24; }
.pm-mashup ul { margin: 0 0 10px; padding: 0; list-style: none; }
.pm-mashup li { display: flex; align-items: center; gap: 6px; padding: 3px 0; }
.pm-mashup-slot { flex: 0 0 8.5em; color: #94a3b8; }
.pm-mashup-donor { flex: 1 1 auto; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.pm-mashup-row { display: flex; flex-wrap: wrap; gap: 6px; margin-bottom: 8px; }
.pm-mashup-row > * { flex: 1 1 auto; }
.pm-mashup h3 { margin: 6px 0 2px; font-size: 12px; font-weight: 600; color: #94a3b8; text-transform: uppercase; }
`;

/**
 * @param {object} options
 * @param {Document} options.documentRef
 * @param {MashupUiActions} options.actions
 * @returns {MashupUi}
 */
export function createMashupUi({ documentRef, actions }) {
    const owned = createDisposables({ label: 'mashup-ui' });
    documentRef.getElementById(STYLE_ID)?.remove();
    const style = documentRef.createElement('style');
    style.id = STYLE_ID;
    style.textContent = STYLE;
    owned.append(documentRef.head, style);

    /**
     * @template {keyof HTMLElementTagNameMap} K
     * @param {K} tag
     * @param {string} [className]
     * @param {string} [text]
     * @returns {HTMLElementTagNameMap[K]}
     */
    const element = (tag, className = '', text = '') => {
        const made = documentRef.createElement(tag);
        if (className) made.className = className;
        if (text) made.textContent = text;
        return made;
    };

    /**
     * @param {string} label
     * @param {() => void} onClick
     * @param {string} [title]
     */
    const button = (label, onClick, title = '') => {
        const made = element('button', '', label);
        made.type = 'button';
        if (title) made.title = title;
        owned.listen(made, 'click', onClick);
        return made;
    };

    const panel = element('section', 'pm-mashup');
    panel.id = 'pm-mashup';
    panel.hidden = true;
    panel.setAttribute('aria-label', 'Mash-up');

    const head = element('div', 'pm-mashup-head');
    const title = element('h2', '', 'Mash-up');
    const closeButton = button('×', () => close(), 'Close');
    closeButton.setAttribute('aria-label', 'Close the mash-up panel');
    head.append(title, closeButton);

    const slots = element('ul');
    const main = element('div', 'pm-mashup-row');
    const mashButton = button('Mash-up', actions.mashup, 'A new mash-up (M)');
    const mutateButton = button('Mutate', actions.mutate, 'Change its numbers and colours (X)');
    const undoButton = button('Undo', actions.undo, 'Back to what was playing (Z)');
    main.append(mashButton, mutateButton, undoButton);

    const keepRow = element('div', 'pm-mashup-row');
    const keepButton = button('★ Keep', actions.keep, 'Save this mash-up (K)');
    const downloadButton = button('Download .milk', actions.download);
    const evolveSelect = element('select');
    evolveSelect.setAttribute('aria-label', 'Evolve: change one part on the beat');
    for (const choice of EVOLVE_CHOICES) {
        const option = element('option', '', choice.label);
        option.value = String(choice.value);
        evolveSelect.append(option);
    }
    owned.listen(evolveSelect, 'change', () => actions.evolve(Number(evolveSelect.value)));
    keepRow.append(keepButton, downloadButton, evolveSelect);

    const savedTitle = element('h3', '', 'Saved');
    const savedList = element('ul');
    savedTitle.hidden = true;

    panel.append(head, slots, main, keepRow, savedTitle, savedList);
    owned.append(documentRef.body, panel);

    function close() {
        panel.hidden = true;
    }

    // The rows are built once and their text changed in place, so a button
    // under the pointer is not replaced while the candidate is being checked.
    const rows = new Map();
    for (const [slot, label] of /** @type {[Slot, string][]} */ (Object.entries(SLOT_LABELS))) {
        const row = element('li');
        const donor = element('span', 'pm-mashup-donor', '—');
        const lock = button('Keep', () => actions.toggleLock(slot), `Keep the ${label.toLowerCase()}, change the rest`);
        const reroll = button('↻', () => actions.reroll(slot), `Another preset for: ${label.toLowerCase()}`);
        lock.setAttribute('aria-pressed', 'false');
        reroll.setAttribute('aria-label', `Re-roll ${label.toLowerCase()}`);
        row.append(element('span', 'pm-mashup-slot', label), donor, lock, reroll);
        slots.append(row);
        rows.set(slot, { donor, lock });
    }

    return {
        update(snapshot) {
            title.textContent = snapshot.busy ? 'Mash-up · checking…' : (snapshot.name ?? 'Mash-up');
            for (const { slot, file, locked } of snapshot.slots) {
                const row = rows.get(slot);
                if (!row) continue;
                row.donor.textContent = file ?? '—';
                row.donor.title = file ?? '';
                row.lock.setAttribute('aria-pressed', String(locked));
            }
            undoButton.disabled = !snapshot.canUndo;
            keepButton.disabled = snapshot.name === null;
            downloadButton.disabled = snapshot.name === null;
            evolveSelect.value = String(snapshot.evolve);
        },
        setSaved(saved) {
            savedTitle.hidden = saved.length === 0;
            savedList.replaceChildren();
            for (const entry of saved) {
                const row = element('li');
                const name = element('span', 'pm-mashup-donor', entry.name);
                name.title = entry.donors.map((donor) => `${SLOT_LABELS[donor.slot]}: ${donor.file}`).join('\n');
                // Not owned.listen(): the list is rebuilt, and a row takes its listeners with it.
                const play = element('button', '', 'Play');
                play.type = 'button';
                play.onclick = () => actions.show(entry);
                const remove = element('button', '', 'Delete');
                remove.type = 'button';
                remove.onclick = () => actions.remove(entry);
                row.append(name, play, remove);
                savedList.append(row);
            }
        },
        open() {
            panel.hidden = false;
        },
        close,
        isOpen: () => !panel.hidden,
        dispose: () => owned.dispose(),
    };
}
