// app-shell/clips-ui.js
//
// What Record Clip puts on the page: the length chooser, the question about a
// source whose sound cannot be recorded, the red dot with the time, and the
// finished clip with Download and Share. Loaded with the recorder, on demand
// (app-shell/clips.js).
//
// None of it is in the recording: the recorder reads the engine's canvas, not
// the page.

import { createDisposables } from '../projectm-disposables.js';
import { createLogger } from '../projectm-log.js';

const logger = createLogger('app-shell/clips-ui');

/** @type {ReadonlyArray<{ seconds: number, label: string }>} The choices of Record Clip; 0 is "until stopped". */
export const CLIP_LENGTHS = Object.freeze([
    { seconds: 15, label: '15 s' },
    { seconds: 30, label: '30 s' },
    { seconds: 60, label: '60 s' },
    { seconds: 0, label: 'Until stopped' },
]);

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
.pm-clip-row { display: flex; flex-wrap: wrap; gap: 8px; }
.pm-clip-row > * {
  flex: 1 1 auto; box-sizing: border-box; min-height: 40px; padding: 9px 14px; border: 1px solid #475569;
  border-radius: 8px; background: #1e293b; color: #f1f5f9; font: inherit; text-align: center; text-decoration: none;
  cursor: pointer;
}
.pm-clip-row > :hover { background: #334155; }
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

/**
 * @typedef {import('../projectm-recorder.js').Clip} Clip
 * @typedef {import('../projectm-recorder.js').ClipRecording} ClipRecording
 *
 * @typedef {object} ClipUi
 * @property {() => Promise<number | null>} chooseLength Seconds, 0 until stopped, null when closed.
 * @property {() => Promise<boolean>} askSilentClip
 * @property {(recording: Pick<ClipRecording, 'elapsedSeconds' | 'limitSeconds' | 'stop'>) => void} showRecording
 * @property {() => void} hideRecording
 * @property {(clip: Clip, fileName: string) => void} showResult
 * @property {(blob: Blob, fileName: string) => void} download
 * @property {(name: string, seconds: number, play: () => Promise<void>) => void} offerSong A linked song, behind the click browsers want before sound.
 * @property {(url: string) => void} showLink For a browser that does not let the page write to the clipboard.
 * @property {() => void} dispose
 */

/**
 * @param {{ documentRef: Document, windowRef: Window & typeof globalThis }} options
 * @returns {ClipUi}
 */
export function createClipUi({ documentRef, windowRef }) {
    const owned = createDisposables({ label: 'clips-ui' });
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
     * @param {string} url
     * @param {string} fileName
     */
    const saveLink = (url, fileName) => {
        const link = element('a', 'Download', 'pm-clip-primary');
        link.href = url;
        link.download = fileName;
        return link;
    };

    return {
        chooseLength: () =>
            new Promise((resolve) => {
                /** @type {number | null} */
                let picked = null;
                const buttons = CLIP_LENGTHS.map(({ seconds, label }, index) =>
                    button(
                        label,
                        () => {
                            picked = seconds;
                            close();
                        },
                        index === 0
                    )
                );
                const close = openCard('Record a clip', [row(...buttons)], () => resolve(picked));
                buttons[0].focus();
            }),

        askSilentClip: () =>
            new Promise((resolve) => {
                let silent = false;
                const record = button(
                    'Record without sound',
                    () => {
                        silent = true;
                        close();
                    },
                    true
                );
                const close = openCard(
                    'This source’s sound cannot be recorded',
                    [
                        element(
                            'p',
                            'What is playing comes from another site that does not let this page read its sound. The clip can only be recorded without it.'
                        ),
                        row(
                            record,
                            button('Cancel', () => close())
                        ),
                    ],
                    () => resolve(silent)
                );
                record.focus();
            }),

        showRecording(recording) {
            closeLive?.();
            const live = element('div', '', 'pm-clip-live');
            live.setAttribute('role', 'status');
            live.setAttribute('aria-label', 'Recording a clip');
            const time = element('span', '0:00');
            const dot = element('span', '', 'pm-clip-dot');
            dot.setAttribute('aria-hidden', 'true');
            live.append(
                dot,
                time,
                button('Stop', () => recording.stop())
            );
            const refresh = () => {
                time.textContent = `${formatClock(recording.elapsedSeconds())} / ${formatClock(recording.limitSeconds)}`;
            };
            refresh();
            const timer = setInterval(refresh, 250);
            documentRef.body.appendChild(live);
            closeLive = () => {
                closeLive = null;
                clearInterval(timer);
                live.remove();
            };
        },

        hideRecording: () => closeLive?.(),

        showResult(clip, fileName) {
            const url = windowRef.URL.createObjectURL(clip.blob);
            const video = element('video');
            video.src = url;
            video.controls = true;
            video.loop = true;
            video.playsInline = true;
            const actions = row(saveLink(url, fileName));
            const { navigator } = windowRef;
            const files = typeof File === 'function' ? [new File([clip.blob], fileName, { type: clip.mimeType })] : [];
            if (files.length > 0 && navigator?.canShare?.({ files })) {
                actions.append(
                    button('Share', () => {
                        navigator.share({ files }).catch((error) => {
                            // Closing the share sheet is not a failure.
                            if (error?.name !== 'AbortError') logger.warn('share failed:', error);
                        });
                    })
                );
            }
            actions.append(button('Close', () => close()));
            const about = [
                formatClock(clip.seconds),
                `${clip.width} × ${clip.height}`,
                clip.extension.toUpperCase(),
                formatBytes(clip.blob.size),
            ];
            if (!clip.hasAudio) about.push('no sound');
            const close = openCard('Your clip', [video, element('p', about.join(' · ')), actions], () => {
                video.pause?.();
                windowRef.URL.revokeObjectURL(url);
            });
        },

        offerSong(name, seconds, play) {
            const start = button(
                `Play from ${formatClock(seconds)}`,
                () => {
                    close();
                    void play();
                },
                true
            );
            const close = openCard('This link has a song', [
                element('p', name),
                row(
                    start,
                    button('Not now', () => close())
                ),
            ]);
            start.focus();
        },

        showLink(url) {
            const field = element('input', '', 'pm-clip-link');
            field.type = 'text';
            field.readOnly = true;
            field.value = url;
            field.setAttribute('aria-label', 'Link');
            const close = openCard('Copy this link', [field, row(button('Close', () => close(), true))]);
            field.focus();
            field.select();
        },

        download(blob, fileName) {
            const url = windowRef.URL.createObjectURL(blob);
            const link = saveLink(url, fileName);
            link.hidden = true;
            documentRef.body.appendChild(link);
            link.click();
            link.remove();
            // The browser has taken the Blob by then; revoking at once cancels the download in some.
            owned.setTimeout(() => windowRef.URL.revokeObjectURL(url), 30_000);
        },

        dispose: () => owned.dispose(),
    };
}
