// app-shell/clips.js
//
// The commands that take something out of the page: Record Clip and Save Image.
// The page pays only for this file: the recorder (projectm-recorder.js) and the
// recording UI (clips-ui.js) are imported the first time one of them runs.
//
// Nothing is uploaded. A clip is a Blob in this tab until the person downloads
// it, or hands it to the system's share sheet.

import { CommandRefused } from '../projectm-commands.js';
import { createLogger } from '../projectm-log.js';

const logger = createLogger('app-shell/clips');

/**
 * @typedef {import('../projectm-commands.js').CommandHandler} CommandHandler
 * @typedef {import('../projectm-context.js').ProjectMContext} ProjectMContext
 *
 * @typedef {object} ClipDeps
 * @property {{ recording: boolean }} state
 * @property {() => ProjectMContext | null} getContext
 * @property {() => string | undefined} getPresetName For the file name.
 * @property {(message: string, tone?: 'error' | 'warn', ms?: number) => void} showStatus
 * @property {() => void} onChange `state.recording` changed outside a command (the clip reached its length).
 * @property {Document} documentRef
 * @property {Window & typeof globalThis} windowRef
 * @property {() => Promise<typeof import('../projectm-recorder.js')>} [loadRecorder] Tests replace these two.
 * @property {() => Promise<typeof import('./clips-ui.js')>} [loadUi]
 */

/**
 * @param {ClipDeps} deps
 * @returns {{ handlers: Record<string, CommandHandler>, dispose: () => void }}
 */
export function createClipHandlers(deps) {
    const { state, getContext, getPresetName, showStatus, onChange, documentRef, windowRef } = deps;
    const loadRecorder = deps.loadRecorder ?? (() => import('../projectm-recorder.js'));
    const loadUi = deps.loadUi ?? (() => import('./clips-ui.js'));

    /** @type {import('./clips-ui.js').ClipUi | null} */
    let ui = null;
    /** @type {import('../projectm-recorder.js').ClipRecording | null} */
    let recording = null;
    let starting = false;
    let disposed = false;

    const engine = () => {
        const context = getContext();
        if (!context || !context.ready) throw new CommandRefused('The visualizer is still starting.');
        return context;
    };

    const openUi = async () => {
        ui ??= (await loadUi()).createClipUi({ documentRef, windowRef });
        return ui;
    };

    /** @param {boolean} on */
    const setRecording = (on) => {
        state.recording = on;
        documentRef.querySelectorAll('[data-pm-action="recordClip"]').forEach((button) => {
            button.classList.toggle('engaged', on);
            button.setAttribute('aria-pressed', String(on));
        });
    };

    /** @param {unknown} error */
    const refusal = (error) => {
        if (error instanceof CommandRefused) return error;
        if (error instanceof Error && error.name === 'ClipError') return new CommandRefused(error.message);
        logger.warn('recording failed:', error);
        return new CommandRefused('The clip could not be recorded.');
    };

    /**
     * Asks what the command did not say, and starts. Resolves once the recorder
     * runs, or when the person changed their mind.
     *
     * @param {number | undefined} length Seconds; 0 until stopped; undefined asks.
     */
    async function start(length) {
        const context = engine();
        const [recorder, view, sound] = await Promise.all([
            loadRecorder(),
            openUi(),
            import('../projectm-clip-audio.js'),
        ]);
        if (!recorder.supportsClips()) throw new CommandRefused('This browser cannot record video.');
        const seconds = length ?? (await view.chooseLength());
        if (seconds === null || disposed) return;

        const source = sound.clipAudioSource();
        if (source === 'blocked') {
            const silent = await view.askSilentClip();
            if (!silent || disposed) return;
        }
        const clip = await recorder.startClip({
            canvas: context.canvas,
            seconds: seconds || undefined,
            audio: source === 'available',
            documentRef,
        });
        if (disposed) {
            clip.stop();
            return;
        }
        recording = clip;
        setRecording(true);
        view.showRecording(clip);
        if (source === 'none') showStatus('Nothing is playing, so this clip has no sound.', 'warn', 4000);

        const name = recorder.clipFileName;
        clip.finished
            .then((result) => {
                if (disposed) return;
                view.showResult(result, name(getPresetName(), result.extension));
            })
            .catch((error) => {
                if (!disposed) showStatus(refusal(error).message, 'error', 6000);
            })
            .finally(() => {
                recording = null;
                view.hideRecording();
                setRecording(false);
                if (!disposed) onChange();
            });
    }

    return {
        handlers: {
            async recordClip(arg) {
                if (recording) {
                    recording.stop();
                    return;
                }
                if (starting) return;
                starting = true;
                try {
                    await start(arg === undefined ? undefined : Number(arg));
                } catch (error) {
                    const refused = refusal(error);
                    showStatus(refused.message, 'error', 6000);
                    throw refused;
                } finally {
                    starting = false;
                }
            },

            async saveImage() {
                const context = engine();
                try {
                    const [frame, recorder, view] = await Promise.all([
                        context.captureFrame(),
                        loadRecorder(),
                        openUi(),
                    ]);
                    const blob = await recorder.frameToPng(frame, documentRef);
                    if (!disposed) view.download(blob, recorder.clipFileName(getPresetName(), 'png'));
                } catch (error) {
                    logger.warn('could not save the picture:', error);
                    showStatus('The picture could not be saved.', 'error', 6000);
                    throw new CommandRefused('The picture could not be saved.');
                }
            },
        },
        dispose() {
            if (disposed) return;
            disposed = true;
            recording?.stop();
            ui?.dispose();
        },
    };
}
