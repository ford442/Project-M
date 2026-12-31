// app-shell/clips-ui.js
//
// What Record Clip puts on the page: the length chooser, the question about a
// source whose sound cannot be recorded, the red dot with the time, and the
// finished clip with Download and Share. Loaded with the recorder, on demand
// (app-shell/clips.js).
//
// None of it is in the recording: the recorder reads the engine's canvas, not
// the page.

import { createCards, formatBytes, formatClock } from './cards.js';
import { createLogger } from '../projectm-log.js';

const logger = createLogger('app-shell/clips-ui');

/** @type {ReadonlyArray<{ seconds: number, label: string }>} The choices of Record Clip; 0 is "until stopped". */
export const CLIP_LENGTHS = Object.freeze([
    { seconds: 15, label: '15 s' },
    { seconds: 30, label: '30 s' },
    { seconds: 60, label: '60 s' },
    { seconds: 0, label: 'Until stopped' },
]);

/**
 * @typedef {import('../projectm-recorder.js').Clip} Clip
 * @typedef {import('../projectm-recorder.js').ClipRecording} ClipRecording
 *
 * @typedef {object} ClipUi
 * @property {import('./cards.js').Cards} cards
 * @property {() => Promise<number | null>} chooseLength Seconds, 0 until stopped, null when closed.
 * @property {() => Promise<boolean>} askSilentClip
 * @property {(recording: Pick<ClipRecording, 'elapsedSeconds' | 'limitSeconds' | 'stop'>) => void} showRecording
 * @property {() => void} hideRecording
 * @property {(clip: Clip, fileName: string, title?: string) => void} showResult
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
    const cards = createCards(documentRef);
    const { element, button, openCard, row } = cards;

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
        cards,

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

        showRecording: (recording) =>
            cards.showLive(
                'Recording a clip',
                () => `${formatClock(recording.elapsedSeconds())} / ${formatClock(recording.limitSeconds)}`,
                'Stop',
                () => recording.stop()
            ),

        hideRecording: cards.hideLive,

        showResult(clip, fileName, title = 'Your clip') {
            const url = windowRef.URL.createObjectURL(clip.blob);
            const video = element('video');
            video.src = url;
            video.controls = true;
            video.loop = true;
            video.playsInline = true;
            const download = saveLink(url, fileName);
            const actions = row(download);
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
            const close = openCard(title, [video, element('p', about.join(' · ')), actions], () => {
                video.pause?.();
                windowRef.URL.revokeObjectURL(url);
            });
            download.focus();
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
            cards.setTimeout(() => windowRef.URL.revokeObjectURL(url), 30_000);
        },

        dispose: cards.dispose,
    };
}
