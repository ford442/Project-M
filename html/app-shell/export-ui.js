// app-shell/export-ui.js
//
// Export Video (docs/HOST_LAYER.md "Exporting a video"): asks for a size, a song
// and a stretch of it, then shows how far the export is. Loaded on demand by
// app-shell/clips.js. The export itself is ProjectMContext.exportVideo().

import { CommandRefused } from '../projectm-commands.js';
import {
    EXPORT_SIZES,
    canStreamToDisk,
    decodeSong,
    exportFormats,
    exportUnsupportedReason,
    maxSecondsInMemory,
    readPreset,
} from '../projectm-export.js';
import { createLogger } from '../projectm-log.js';
import { clipFileName } from '../projectm-recorder.js';
import { currentScene, knownPresets, presetSource } from '../projectm-scene.js';
import { getCurrentSong } from '../projectm-worklet-playback.js';
import { formatClock } from './cards.js';

const logger = createLogger('app-shell/export-ui');

/** 0 is the rest of the song. */
const LENGTHS = Object.freeze([
    [15, '15 s'],
    [30, '30 s'],
    [60, '1 min'],
    [180, '3 min'],
    [0, 'Rest of the song'],
]);
const BARS = Object.freeze([1, 2, 4, 8, 16, 32]);
/** A timeline of more presets than this repeats. */
const MAX_PRESETS = 40;
const CODEC_NAMES = Object.freeze({
    avc: 'H.264',
    hevc: 'H.265',
    vp9: 'VP9',
    av1: 'AV1',
    vp8: 'VP8',
    aac: 'AAC',
    opus: 'Opus',
});

/**
 * @typedef {import('@projectm/types/export').ExportFormat} ExportFormat
 * @typedef {import('@projectm/types/export').ExportPreset} ExportPreset
 *
 * @typedef {object} ExportChoice
 * @property {import('../projectm-export.js').ExportSize} size
 * @property {ExportFormat} format
 * @property {string | File | null} song A URL, a file, or no sound.
 * @property {number} startAt Seconds.
 * @property {number} length Seconds; 0 is the rest of the song.
 * @property {number} switchBars 0 stays on the preset on screen.
 */

/** @param {ExportFormat} format */
const formatLabel = ({ container, videoCodec, audioCodec }) =>
    `${container === 'mp4' ? 'MP4' : 'WebM'} (${CODEC_NAMES[videoCodec]}${audioCodec ? `, ${CODEC_NAMES[audioCodec]}` : ', no sound'})`;

/**
 * `1:23`, `83` or `83.5` in seconds; null for anything else.
 *
 * @param {string} text
 */
export function parseClock(text) {
    const match = /^\s*(?:(\d+):)?(\d+(?:\.\d+)?)\s*$/.exec(text);
    return match ? Number(match[1] ?? 0) * 60 + Number(match[2]) : null;
}

/**
 * Asks what to export. Resolves null when closed. The last click is still a user
 * gesture when it resolves, which the save dialog needs.
 *
 * @param {import('./cards.js').Cards} cards
 * @param {{ songUrl: string | null, presetCount: number, onDisk: boolean }} known
 * @returns {Promise<ExportChoice | null>}
 */
function askExport({ element, button, openCard, row }, { songUrl, presetCount, onDisk }) {
    return new Promise((resolve) => {
        const form = element('div', '', 'pm-clip-form');
        /** @type {(control: HTMLElement, text: string) => HTMLElement} The label. */
        const field = (control, text) => {
            control.id = `pm-export-${form.children.length}`;
            const label = element('label', text);
            label.htmlFor = control.id;
            form.append(label, control);
            return label;
        };
        /** @type {(node: HTMLSelectElement, options: string[]) => void} */
        const fill = (node, options) => {
            node.replaceChildren(
                ...options.map((text, index) => {
                    const option = element('option', text);
                    option.value = String(index);
                    return option;
                })
            );
        };
        /** @type {(text: string, options: string[]) => HTMLSelectElement} */
        const select = (text, options) => {
            const node = element('select');
            fill(node, options);
            field(node, text);
            return node;
        };

        const size = select(
            'Size',
            EXPORT_SIZES.map(({ label }) => label)
        );
        const format = select('Format', ['Checking…']);

        /** @type {(string | File | null)[]} */
        const songs = [null];
        const songNames = ['No sound'];
        if (songUrl) {
            songs.unshift(songUrl);
            songNames.unshift(decodeURIComponent(new URL(songUrl).pathname.split('/').pop() || 'The song playing now'));
        }
        const song = select('Song', [...songNames, 'Choose a file…']);
        const picker = element('input');
        picker.type = 'file';
        picker.accept = 'audio/*';
        picker.hidden = true;
        let picked = '0';
        song.addEventListener('change', () => {
            if (Number(song.value) < songs.length) picked = song.value;
            else picker.click();
        });
        // Closing the file dialog keeps the song chosen before.
        picker.addEventListener('cancel', () => (song.value = picked));
        picker.addEventListener('change', () => {
            const file = picker.files?.[0];
            if (file) {
                songs.unshift(file);
                songNames.unshift(file.name);
                fill(song, [...songNames, 'Choose a file…']);
                picked = '0';
            }
            song.value = picked;
        });

        const start = element('input');
        start.type = 'text';
        start.value = '0:00';
        start.inputMode = 'numeric';
        field(start, 'Start at');
        const length = select(
            'Length',
            LENGTHS.map(([, label]) => String(label))
        );
        const timeline = select('Presets', [
            'The one on screen',
            ...(presetCount > 1 ? [`The ${presetCount} this page has loaded`] : []),
        ]);
        const bars = element('select');
        fill(
            bars,
            BARS.map((count) => `${count} bar${count === 1 ? '' : 's'}`)
        );
        bars.value = '2';
        const barsLabel = field(bars, 'Change every');
        const showBars = () => {
            bars.hidden = timeline.value === '0';
            barsLabel.hidden = bars.hidden;
        };
        timeline.addEventListener('change', showBars);
        showBars();

        const note = element('p');
        /** @type {ExportFormat[]} */
        let formats = [];
        /** @type {ExportChoice | null} */
        let choice = null;
        const go = button(
            'Export',
            () => {
                const startAt = parseClock(start.value);
                if (startAt === null) {
                    note.textContent = 'Write the start as minutes and seconds, like 1:30.';
                    start.focus();
                    return;
                }
                choice = {
                    size: EXPORT_SIZES[Number(size.value)],
                    format: formats[Number(format.value)],
                    song: songs[Number(song.value)] ?? null,
                    startAt,
                    length: Number(LENGTHS[Number(length.value)][0]),
                    switchBars: timeline.value === '0' ? 0 : BARS[Number(bars.value)],
                };
                close();
            },
            true
        );

        const refreshFormats = async () => {
            const wanted = EXPORT_SIZES[Number(size.value)];
            go.disabled = true;
            const found = await exportFormats(wanted).catch(() => []);
            if (wanted !== EXPORT_SIZES[Number(size.value)]) return;
            formats = found;
            go.disabled = formats.length === 0;
            fill(format, formats.length > 0 ? formats.map(formatLabel) : ['None at this size']);
            note.textContent = onDisk
                ? 'The video is made on this device and written straight to the file you choose.'
                : `The video is made on this device and kept in memory until you save it, ${formatClock(maxSecondsInMemory(wanted))} at most at this size.`;
        };
        size.addEventListener('change', () => void refreshFormats());
        void refreshFormats();

        const close = openCard(
            'Export a video',
            [
                form,
                picker,
                note,
                row(
                    go,
                    button('Cancel', () => close())
                ),
            ],
            () => resolve(choice)
        );
        size.focus();
    });
}

/**
 * @param {string | File} song
 * @param {AbortSignal} signal
 */
async function readSong(song, signal) {
    if (typeof song !== 'string') return song.arrayBuffer();
    const response = await fetch(song, { signal });
    if (!response.ok) throw new CommandRefused(`The song could not be read again (${response.status}).`);
    return response.arrayBuffer();
}

/**
 * The preset on screen, then, for a timeline, the others the page has loaded.
 *
 * @param {boolean} all
 * @param {AbortSignal} signal
 * @returns {Promise<ExportPreset[]>}
 */
async function readPresets(all, signal) {
    const shown = currentScene()?.vfsPath;
    const source = presetSource(shown);
    if (!source) throw new CommandRefused('This preset came with the visualizer and cannot be exported. Load another.');
    const first = await readPreset(source, signal);
    if (!all) return [first];
    const others = knownPresets()
        .filter((path) => path !== shown)
        .slice(0, MAX_PRESETS - 1)
        .map(presetSource)
        .filter((other) => other !== null);
    const read = await Promise.all(others.map((other) => readPreset(other, signal).catch(() => null)));
    signal.throwIfAborted();
    // Each its own seed, the same ones for the same first preset.
    return [
        first,
        ...read.filter((preset) => preset !== null).map((preset, i) => ({ ...preset, seed: first.seed + i + 1 })),
    ];
}

/**
 * @typedef {(options: { suggestedName: string, types: object[] }) => Promise<FileSystemFileHandle>} SavePicker
 */

/** Stops the export this page is running. @type {(() => void) | null} */
let cancelRunning = null;

export const cancelExport = () => cancelRunning?.();

/**
 * The whole command: ask, export, offer the result.
 *
 * @param {object} options
 * @param {import('../projectm-context.js').ProjectMContext} options.context
 * @param {import('./clips-ui.js').ClipUi} options.view
 * @param {string | undefined} options.presetName
 * @param {(message: string, tone?: 'error' | 'warn' | 'info', ms?: number) => void} options.showStatus
 * @param {Window & typeof globalThis} options.windowRef
 */
export async function openExport({ context, view, presetName, showStatus, windowRef }) {
    if (cancelRunning) throw new CommandRefused('A video is already being exported.');
    const unsupported = exportUnsupportedReason();
    if (unsupported) throw new CommandRefused(unsupported);
    const { cards } = view;
    const onDisk = canStreamToDisk(windowRef);
    const choice = await askExport(cards, {
        songUrl: getCurrentSong()?.url ?? null,
        presetCount: Math.min(MAX_PRESETS, knownPresets().length),
        onDisk,
    });
    if (!choice) return;

    const { size, format } = choice;
    const fileName = clipFileName(presetName, format.container);
    const stop = new AbortController();
    cancelRunning = () => stop.abort();
    try {
        /** @type {FileSystemFileHandle | null} */
        let file = null;
        if (onDisk) {
            // First of all: the browser wants it right after the click.
            const { showSaveFilePicker } = /** @type {{ showSaveFilePicker: SavePicker }} */ (
                /** @type {unknown} */ (windowRef)
            );
            file = await showSaveFilePicker.call(windowRef, {
                suggestedName: fileName,
                types: [{ accept: { [format.mimeType]: [`.${format.container}`] } }],
            });
        }

        let status = 'Preparing the video…';
        cards.showLive('Exporting a video', () => status, 'Cancel', cancelRunning);
        const [presets, song] = await Promise.all([
            readPresets(choice.switchBars > 0, stop.signal),
            choice.song ? readSong(choice.song, stop.signal).then(decodeSong) : null,
        ]);
        const left = song ? song.duration - choice.startAt : 0;
        if (song && left <= 0) throw new CommandRefused(`The song ends at ${formatClock(song.duration)}.`);
        if (!song && !choice.length) throw new CommandRefused('Choose a length: there is no song to end with.');

        const result = await context.exportVideo({
            presets,
            width: size.width,
            height: size.height,
            fps: size.fps,
            // A song that ends sooner ends the video.
            seconds: song ? Math.min(choice.length || left, left) : choice.length,
            audio: song,
            startAt: choice.startAt,
            switchBars: choice.switchBars,
            format,
            file,
            signal: stop.signal,
            onProgress: ({ frame, frames, secondsLeft }) => {
                const percent = Math.floor((frame / frames) * 100);
                status = `Exporting ${percent}%${secondsLeft === null ? '' : `, ${formatClock(secondsLeft)} left`}`;
            },
        });
        if (result.blob) view.showResult({ ...result, blob: result.blob }, fileName, 'Your video');
        else showStatus(`Saved ${file?.name}.`, 'info', 8000);
    } catch (error) {
        const { name = '', message = '' } = error instanceof Error ? error : {};
        // The person closed the save dialog or pressed Cancel.
        if (name === 'AbortError') return;
        if (error instanceof CommandRefused) throw error;
        logger.warn('export failed:', error);
        throw new CommandRefused(name === 'ExportError' ? message : 'The video could not be exported.');
    } finally {
        cancelRunning = null;
        cards.hideLive();
    }
}
