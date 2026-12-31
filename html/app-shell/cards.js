// app-shell/cards.js
//
// The small dialogs and the progress pill of the commands that take something out
// of the page (clips-ui.js, export-ui.js): one card and one pill on screen at a
// time. Loaded on demand with them.

import { createDisposables } from '../projectm-disposables.js';

const STYLE_ID = 'pm-clips-style';
const STYLE = `
.pm-clip-card {
  position: fixed; z-index: calc(var(--pm-z-panel, 3300) + 110); left: 50%; bottom: 8vh; transform: translateX(-50%);
  box-sizing: border-box; width: min(420px, calc(100vw - 24px)); max-height: 84vh; overflow: auto; padding: 16px;
  border: 1px solid #475569; border-radius: 12px; background: rgba(15, 23, 42, 0.96); color: #e2e8f0;
  font: 14px/1.45 Inter, system-ui, sans-serif; box-shadow: 0 18px 50px rgba(0, 0, 0, 0.55);
}
.pm-clip-card h2 { margin: 0 0 10px; font-size: 15px; font-weight: 600; }
.pm-clip-card p { margin: 0 0 12px; color: #cbd5e1; }
.pm-clip-card video { display: block; width: 100%; max-height: 46vh; margin: 0 0 12px; border-radius: 8px; background: #000; }
.pm-clip-link {
  box-sizing: border-box; width: 100%; margin: 0 0 12px; padding: 9px 10px; border: 1px solid #475569; border-radius: 8px;
  background: #0f172a; color: #f1f5f9; font: 13px/1.3 ui-monospace, monospace;
}
.pm-clip-form { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 10px 12px; align-items: center; margin: 0 0 14px; }
.pm-clip-form > label { color: #cbd5e1; }
.pm-clip-form select, .pm-clip-form input {
  box-sizing: border-box; width: 100%; min-height: 40px; padding: 8px 10px; border: 1px solid #475569;
  border-radius: 8px; background: #1e293b; color: #f1f5f9; font: inherit;
}
.pm-clip-form :focus-visible { outline: 2px solid #93c5fd; outline-offset: 2px; }
.pm-clip-row { display: flex; flex-wrap: wrap; gap: 8px; }
.pm-clip-row > * {
  flex: 1 1 auto; box-sizing: border-box; min-height: 40px; padding: 9px 14px; border: 1px solid #475569;
  border-radius: 8px; background: #1e293b; color: #f1f5f9; font: inherit; text-align: center; text-decoration: none;
  cursor: pointer;
}
.pm-clip-row > :hover { background: #334155; }
.pm-clip-row > :disabled { opacity: 0.5; cursor: default; }
.pm-clip-row > .pm-clip-primary { border-color: #3b82f6; background: #2563eb; }
.pm-clip-row > .pm-clip-primary:hover { background: #1d4ed8; }
.pm-clip-row > :focus-visible, .pm-clip-live > button:focus-visible { outline: 2px solid #93c5fd; outline-offset: 2px; }
.pm-clip-live {
  position: fixed; z-index: calc(var(--pm-z-panel, 3300) + 100); top: 2vh; left: 50%; transform: translateX(-50%);
  display: flex; align-items: center; gap: 10px; padding: 6px 6px 6px 14px; border-radius: 999px;
  background: rgba(15, 23, 42, 0.9); color: #f8fafc; font: 600 14px/1 Inter, system-ui, sans-serif;
  font-variant-numeric: tabular-nums;
}
.pm-clip-dot { width: 11px; height: 11px; border-radius: 50%; background: #ef4444; }
.pm-clip-live > button {
  min-height: 32px; padding: 6px 14px; border: 0; border-radius: 999px; background: #b91c1c; color: #fff; font: inherit;
  cursor: pointer;
}
@media (prefers-reduced-motion: no-preference) {
  .pm-clip-dot { animation: pm-clip-blink 1.4s ease-in-out infinite; }
  @keyframes pm-clip-blink { 50% { opacity: 0.35; } }
}
`;

/** @param {number} seconds */
export function formatClock(seconds) {
    const whole = Math.max(0, Math.floor(seconds));
    return `${Math.floor(whole / 60)}:${String(whole % 60).padStart(2, '0')}`;
}

/** @param {number} bytes */
export function formatBytes(bytes) {
    return bytes >= 1e6 ? `${(bytes / 1e6).toFixed(1)} MB` : `${Math.max(1, Math.round(bytes / 1e3))} kB`;
}

/** @typedef {ReturnType<typeof createCards>} Cards */

/** @param {Document} documentRef */
export function createCards(documentRef) {
    const owned = createDisposables({ label: 'cards' });
    if (!documentRef.getElementById(STYLE_ID)) {
        const style = documentRef.createElement('style');
        style.id = STYLE_ID;
        style.textContent = STYLE;
        owned.append(documentRef.head, style);
    }

    /** Closes the card on screen; one at a time. @type {(() => void) | null} */
    let closeCard = null;
    /** @type {(() => void) | null} */
    let closeLive = null;
    owned.add(() => closeCard?.());
    owned.add(() => closeLive?.());

    /**
     * @template {keyof HTMLElementTagNameMap} K
     * @param {K} tag
     * @param {string} [text]
     * @param {string} [className]
     */
    const element = (tag, text = '', className = '') => {
        const node = documentRef.createElement(tag);
        if (text) node.textContent = text;
        if (className) node.className = className;
        return node;
    };

    /**
     * @param {string} text
     * @param {() => void} onClick
     * @param {boolean} [primary]
     */
    const button = (text, onClick, primary = false) => {
        const node = element('button', text, primary ? 'pm-clip-primary' : '');
        node.type = 'button';
        node.addEventListener('click', onClick);
        return node;
    };

    /**
     * Opens a card in place of the one on screen. Escape and `onClose` close it;
     * the page's own shortcuts do not see the keys typed in it.
     *
     * @param {string} title
     * @param {Node[]} children
     * @param {() => void} [onClose]
     */
    const openCard = (title, children, onClose) => {
        closeCard?.();
        const before = /** @type {HTMLElement | null} */ (documentRef.activeElement ?? null);
        const card = element('section', '', 'pm-clip-card');
        card.setAttribute('role', 'dialog');
        card.setAttribute('aria-label', title);
        card.append(element('h2', title), ...children);
        const close = () => {
            if (closeCard !== close) return;
            closeCard = null;
            card.remove();
            before?.focus?.();
            onClose?.();
        };
        card.addEventListener('keydown', (event) => {
            event.stopPropagation();
            if (event.key === 'Escape') close();
        });
        closeCard = close;
        documentRef.body.appendChild(card);
        return close;
    };

    /** @param {Node[]} nodes */
    const row = (...nodes) => {
        const node = element('div', '', 'pm-clip-row');
        node.append(...nodes);
        return node;
    };

    /**
     * Shows the pill with `read()`'s text, refreshed while it is up, and one button.
     *
     * @param {string} label For screen readers.
     * @param {() => string} read
     * @param {string} stopText
     * @param {() => void} onStop
     */
    const showLive = (label, read, stopText, onStop) => {
        closeLive?.();
        const live = element('div', '', 'pm-clip-live');
        live.setAttribute('role', 'status');
        live.setAttribute('aria-label', label);
        const text = element('span', read());
        const dot = element('span', '', 'pm-clip-dot');
        dot.setAttribute('aria-hidden', 'true');
        live.append(dot, text, button(stopText, onStop));
        const timer = setInterval(() => {
            text.textContent = read();
        }, 250);
        documentRef.body.appendChild(live);
        closeLive = () => {
            closeLive = null;
            clearInterval(timer);
            live.remove();
        };
    };

    return {
        element,
        button,
        openCard,
        row,
        showLive,
        hideLive: () => closeLive?.(),
        setTimeout: owned.setTimeout,
        dispose: () => owned.dispose(),
    };
}
