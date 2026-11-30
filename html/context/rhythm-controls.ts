// Rhythm and musical preset-switch controls shared by ProjectMContext.
// The transport handles both main-thread and worker engines.

import { getAudioContext } from '../projectm-audio-bootstrap.js';
import {
    callRhythm,
    clampRhythmLatencyMs,
    measureOutputLatencyMs,
    presetSwitchPolicyArgs,
    readRhythmInfo,
} from './presets.js';
import type { ProjectMPresetSwitchPolicy } from '@projectm/types/context';
import type { RenderTransport } from '@projectm/types/transport';

export class RhythmControls {
    /**
     * The one thing every engine call goes through. Null until start()
     * picks a topology; after that, `transport.topology` is the only place
     * the choice is visible, and callers never branch on it.
     */
    transport: RenderTransport | null = null;

    /**
     * Uses a known tempo instead of estimating it (a MIDI clock, track
     * metadata, a tap-tempo button). The beat phase still locks to the audio.
     *
     * @param bpm Beats per minute, or 0 to go back to estimating.
     */
    setRhythmHint(bpm: number) {
        callRhythm(this.transport, 'setRhythmHint', Number.isFinite(bpm) && bpm > 0 ? bpm : 0);
    }

    /**
     * When the playlist moves on.
     *
     * @param bars Bars per preset, or the shortest preset for `'section'`. Default 16.
     */
    setPresetSwitchPolicy(policy: ProjectMPresetSwitchPolicy, bars = 16) {
        callRhythm(this.transport, 'setPresetSwitchPolicy', ...presetSwitchPolicyArgs(policy, bars));
    }

    /**
     * Crossfade length in beats, resolved against the tempo when each crossfade
     * starts; while the tempo is unknown the duration in seconds applies.
     *
     * @param beats Beats, or 0 to use seconds only.
     */
    setTransitionDurationBeats(beats: number) {
        callRhythm(this.transport, 'transitionSetDurationBeats', Number.isFinite(beats) && beats > 0 ? beats : 0);
    }

    /** Makes beat-detection hard cuts wait for the next beat. */
    setHardCutOnBeat(enabled: boolean) {
        callRhythm(this.transport, 'setHardCutOnBeat', !!enabled);
    }

    /**
     * Delays the beat clock by the audio output latency, so beats, bars and the
     * preset switches scheduled on them land when the music is heard rather
     * than when it is analyzed.
     *
     * `'auto'` measures it from the shared AudioContext (outputLatency +
     * baseLatency) and adds `nudgeMs`, the user's "tap to align" correction.
     * A number sets it directly. Returns the latency applied, in ms.
     *
     * @param latency Milliseconds (0..1000), or `'auto'`.
     * @param nudgeMs Added to the measured latency in auto mode.
     */
    setRhythmLatency(latency: number | 'auto', nudgeMs = 0) {
        const ms =
            latency === 'auto'
                ? clampRhythmLatencyMs(measureOutputLatencyMs(getAudioContext()) + (Number(nudgeMs) || 0))
                : clampRhythmLatencyMs(Number(latency));
        callRhythm(this.transport, 'setRhythmLatencyMs', ms);
        return ms;
    }

    /**
     * Quantises bar and section switches to phrases: a switch only lands on a
     * downbeat that starts a phrase of `bars` bars, counted from the latest
     * detected section change.
     *
     * @param bars Typically 4, 8 or 16; 0 turns it off.
     */
    setPresetSwitchPhrase(bars: number) {
        callRhythm(this.transport, 'setPresetSwitchPhrase', Number.isFinite(bars) && bars > 1 ? Math.round(bars) : 0);
    }

    /** Hard cut ("drop" cut) on the first downbeat after each detected section change. */
    setSectionHardCut(enabled: boolean) {
        callRhythm(this.transport, 'setSectionHardCut', !!enabled);
    }

    /**
     * Tempo and phase of the most recent frame, or null before start() or on a
     * bundle without rhythm analysis. One round trip per field in the worker
     * topology, so poll it for a display, not per frame.
     */
    getRhythmInfo() {
        return readRhythmInfo(this.transport);
    }
}
