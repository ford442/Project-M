/**
 * @file rhythm.h
 * @copyright 2003-2026 projectM Team
 * @brief Musical time: tempo, beat and bar phase, sections, and preset scheduling on them.
 * @since 4.2.0
 *
 * libprojectM tracks the tempo and the beat of the audio it is fed (see
 * docs/AUDIO_PIPELINE.md, "Rhythm analysis"). Presets read the results as the pm_* variables;
 * this header gives a host the same values and lets it switch presets on musical boundaries
 * instead of a timer. Fork extension.
 *
 * projectM -- Milkdrop-esque visualisation SDK
 * Copyright (C)2003-2024 projectM Team
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 * See 'LICENSE.txt' included within this release
 *
 */

#pragma once

#include "projectM-4/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Musical-time values of the most recently rendered frame.
 *
 * The event fields (beat, bar, section_changed) are set on one frame only; poll after every
 * projectm_opengl_render_frame() call to see all of them.
 *
 * @since 4.2.0
 */
typedef struct projectm_rhythm_info {
    /** Tempo in beats per minute, 0 while confidence is below the reporting threshold (0.35). */
    float bpm;
    /** 0..1 sawtooth, 0 = the (predicted) beat. Keeps running at the last tempo while not confident. */
    float beat_phase;
    /** 0..1 over a four-beat bar, 0 = downbeat. */
    float bar_phase;
    /** 0..1 tracker confidence. 1 while a tempo hint is set. */
    float confidence;
    /** Monotonic beat counter, incremented every time beat_phase wraps. */
    uint64_t beat_index;
    /** Section index, incremented on every detected section change. */
    int section;
    /** Non-zero only on the frame a section change was detected. */
    int section_changed;
    /** Non-zero only on the frame of a beat, while confident. */
    int beat;
    /** Non-zero only on the frame of a downbeat (first beat of a bar), while confident. */
    int bar;
    /** 1 on the beat frame, decaying exponentially over ~100 ms. 0 while not confident. */
    float beat_pulse;
    /** Normalized onset strength (0..1) of the frame, all frequency bands. */
    float onset;
} projectm_rhythm_info;

/**
 * @brief Fills @p out_info with the musical-time values of the most recently rendered frame.
 *
 * All zero before the first frame.
 *
 * @param instance The projectM instance handle.
 * @param out_info Receives the values. Must not be NULL.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_get_rhythm_info(projectm_handle instance, projectm_rhythm_info* out_info);

/**
 * @brief Musical-time and loudness values of the most recently rendered frame, versioned by size.
 *
 * The first member says how large the caller's struct is, so fields can be appended in later
 * releases without breaking a host built against an older header: set @c struct_size to
 * sizeof(projectm_rhythm_info_v2) and call projectm_get_rhythm_info_v2() with the same size.
 * New fields are only ever added at the end.
 *
 * The fields shared with projectm_rhythm_info have the same meaning and the same values.
 *
 * @since 4.2.0
 */
typedef struct projectm_rhythm_info_v2 {
    /** Size of this struct in bytes. The library writes the number of bytes it filled. */
    uint32_t struct_size;

    /** Tempo in beats per minute, 0 while confidence is below the reporting threshold (0.35). */
    float bpm;
    /** 0..1 sawtooth, 0 = the (predicted) beat. Keeps running at the last tempo while not confident. */
    float beat_phase;
    /** 0..1 over a four-beat bar, 0 = downbeat. */
    float bar_phase;
    /** 0..1 tracker confidence. 1 while a tempo hint is set. */
    float confidence;
    /** Monotonic beat counter, incremented every time beat_phase wraps. */
    uint64_t beat_index;
    /** Section index, incremented on every detected section change. */
    int section;
    /** Non-zero only on the frame a section change was detected. */
    int section_changed;
    /** Non-zero only on the frame of a beat, while confident. */
    int beat;
    /** Non-zero only on the frame of a downbeat (first beat of a bar), while confident. */
    int bar;
    /** 1 on the beat frame, decaying exponentially over ~100 ms. 0 while not confident. */
    float beat_pulse;
    /** Normalized onset strength (0..1) of the frame, all frequency bands. */
    float onset;

    /** Normalized onset strength (0..1), low band (~40-200 Hz at 44.1 kHz). */
    float onset_low;
    /** Normalized onset strength (0..1), mid band (~200 Hz-2 kHz). */
    float onset_mid;
    /** Normalized onset strength (0..1), high band (~2-11 kHz). */
    float onset_high;
    /** Spectral centroid, 0..1 of the Nyquist frequency. */
    float centroid;
    /** Spectral flatness, 0 = tonal .. 1 = noise-like. */
    float flatness;
    /** RMS of the latest audio, 0..1 of full scale. */
    float rms;

    /** Bass loudness relative to its long-term average, as presets read it (bass). */
    float bass;
    /** Attenuated (smoothed) bass loudness (bass_att). */
    float bass_att;
    /** Mid loudness relative to its long-term average (mid). */
    float mid;
    /** Attenuated mid loudness (mid_att). */
    float mid_att;
    /** Treble loudness relative to its long-term average (treb). */
    float treb;
    /** Attenuated treble loudness (treb_att). */
    float treb_att;
} projectm_rhythm_info_v2;

/**
 * @brief Fills @p out_info with the values of the most recently rendered frame.
 *
 * Writes min(@p size, sizeof(projectm_rhythm_info_v2) of this library) bytes, so a host built
 * against an older, shorter struct gets only the fields it knows about, and a host built
 * against a newer, longer one gets the fields this library has, with @c struct_size saying how
 * many bytes were written. Bytes past that are left untouched.
 *
 * All values are zero before the first frame.
 *
 * @param instance The projectM instance handle.
 * @param out_info Receives the values. Must not be NULL.
 * @param size The size of the caller's struct, normally sizeof(projectm_rhythm_info_v2). Must
 *             be at least sizeof(uint32_t).
 * @return The number of bytes written, the same value as @c out_info->struct_size; 0 if nothing
 *         was written (a NULL or unknown argument, or @p size too small).
 * @since 4.2.0
 */
PROJECTM_EXPORT size_t projectm_get_rhythm_info_v2(projectm_handle instance, projectm_rhythm_info_v2* out_info,
                                                   size_t size);

/**
 * @brief Overrides tempo estimation with a known tempo.
 *
 * For a host that knows the tempo better than the audio analysis can: a MIDI clock, track
 * metadata, a tap-tempo button. The beat clock then runs at exactly this tempo, only its
 * phase is still locked to the audio, and the confidence reads 1.
 *
 * @param instance The projectM instance handle.
 * @param bpm Tempo in beats per minute, or 0 (any value <= 0) to clear the hint and go back
 *            to estimating it from the audio.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_rhythm_hint(projectm_handle instance, float bpm);

/**
 * @brief Returns the tempo hint set with projectm_set_rhythm_hint(), 0 if none.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT float projectm_get_rhythm_hint(projectm_handle instance);

/**
 * @brief A host's musical transport: a DAW's play head, a MIDI clock with song position.
 *
 * Versioned by size like projectm_rhythm_info_v2: set @c struct_size to
 * sizeof(projectm_rhythm_transport). Fields are only ever added at the end.
 *
 * @since 4.2.0
 */
typedef struct projectm_rhythm_transport {
    /** Size of this struct in bytes. */
    uint32_t struct_size;
    /** Tempo in beats per minute. Clamped to 1..1000; not finite reads as 120. */
    double bpm;
    /**
     * Song position in beats (quarter notes for a DAW) of the audio the next rendered frame
     * analyzes, e.g. CLAP's song_pos_beats. May be negative during a count-in: the clock then
     * holds at beat 0 until the position reaches it.
     */
    double beat_position;
    /** Song position in beats of a downbeat, normally the current bar's start (CLAP's bar_start). */
    double bar_start;
    /** Beats per bar, the time signature's numerator. 0 means 4; clamped to 1..32. */
    uint32_t beats_per_bar;
    /** Non-zero while the transport plays. While stopped the clock holds and reports no beats. */
    int playing;
} projectm_rhythm_transport;

/**
 * @brief Locks the beat clock to a host transport instead of the audio.
 *
 * The next rendered frame takes its beat index, beat phase and bar phase from @p transport,
 * and the clock then runs at its tempo until the next call. Call it once per frame with the
 * host's current position and the beat grid is the host's: beats, bars, beat-locked preset
 * switching (projectm_set_preset_switch_policy()) and transitions in beats follow it. When the
 * user scrubs, loops or locates (the position goes back, or more than a beat ahead of where
 * the clock would be), the clock moves there without reporting a beat. Confidence reads 1 and
 * a tempo hint (projectm_set_rhythm_hint()) is ignored while a transport is set. The output
 * latency (projectm_set_rhythm_latency()) still delays what is reported. Onsets, levels and
 * sections are analyzed from the audio as before.
 *
 * @param instance The projectM instance handle.
 * @param transport The transport, or NULL to clear it and go back to the audio-locked clock
 *                  (or the tempo hint), continuing from where the transport left the clock.
 * @return true if the transport was set or cleared; false if @p transport is not NULL and its
 *         @c struct_size is smaller than the fields up to @c playing (nothing changes then).
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_set_rhythm_transport(projectm_handle instance, const projectm_rhythm_transport* transport);

/**
 * @brief Returns true while a transport set with projectm_set_rhythm_transport() drives the clock.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_has_rhythm_transport(projectm_handle instance);

/**
 * @brief When projectM asks for the next preset (projectm_preset_switch_requested_event).
 * @since 4.2.0
 */
typedef enum {
    /** After the preset duration (projectm_set_preset_duration()). The default. */
    PROJECTM_PRESET_SWITCH_TIMER = 0,
    /**
     * On the downbeat that completes the given number of bars, counted from the preset start.
     * Falls back to the timer while the tempo is not confidently known, and switches at the
     * latest after twice the preset duration.
     */
    PROJECTM_PRESET_SWITCH_BARS = 1,
    /**
     * On the first downbeat after a detected section change (a new part of the song), at most
     * once per the given number of bars. Falls back to the timer, aligned to a downbeat when
     * the tempo is known.
     */
    PROJECTM_PRESET_SWITCH_SECTION = 2
} projectm_preset_switch_policy;

/**
 * @brief Sets when projectM requests the next preset.
 *
 * Hard cuts (projectm_set_hard_cut_enabled()) are unaffected. A locked preset never switches.
 *
 * @param instance The projectM instance handle.
 * @param policy When to switch.
 * @param bars For PROJECTM_PRESET_SWITCH_BARS, the preset length in bars (typically 16 or
 *             32); for PROJECTM_PRESET_SWITCH_SECTION, the shortest preset in bars. 0 means 16.
 *             Ignored for PROJECTM_PRESET_SWITCH_TIMER.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_preset_switch_policy(projectm_handle instance, projectm_preset_switch_policy policy,
                                                       uint32_t bars);

/**
 * @brief Returns the preset switch policy.
 * @param instance The projectM instance handle.
 * @param out_bars If not NULL, receives the bar count.
 * @since 4.2.0
 */
PROJECTM_EXPORT projectm_preset_switch_policy projectm_get_preset_switch_policy(projectm_handle instance, uint32_t* out_bars);

/**
 * @brief Sets the soft cut (transition) duration in beats instead of seconds.
 *
 * Each transition resolves it against the tempo at the moment it starts. While the tempo is
 * not confidently known, the duration in seconds (projectm_set_soft_cut_duration()) is used.
 *
 * @param instance The projectM instance handle.
 * @param beats Transition length in beats, or 0 to always use seconds (the default).
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_soft_cut_duration_beats(projectm_handle instance, double beats);

/**
 * @brief Returns the soft cut duration in beats, 0 if transitions use seconds.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT double projectm_get_soft_cut_duration_beats(projectm_handle instance);

/**
 * @brief Lands beat-detection hard cuts on the beat.
 *
 * When enabled and the tempo is confidently known, a hard cut that the loudness trigger asks
 * for waits for the next beat (at most one beat). Without a confident tempo it cuts
 * immediately, as when disabled.
 *
 * @param instance The projectM instance handle.
 * @param enabled true to align hard cuts to beats. Default false.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_hard_cut_on_beat(projectm_handle instance, bool enabled);

/**
 * @brief Returns whether hard cuts are aligned to beats.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_get_hard_cut_on_beat(projectm_handle instance);

/**
 * @brief Compensates the host's audio output latency in the beat clock.
 *
 * The beat clock locks to the audio as it is fed to projectM. When the listener hears that
 * audio later (output latency of the audio device, buffering between the analysis tap and the
 * speakers), set that delay here: the beat and bar phases, the beat index, the beat and bar
 * events, and every switch scheduled on them, then run that much behind the analysis, so the
 * visual beat matches the audible one. Onsets, levels and sections are not delayed.
 *
 * In a browser, the delay is about AudioContext.outputLatency + AudioContext.baseLatency.
 *
 * @param instance The projectM instance handle.
 * @param milliseconds Latency in milliseconds, clamped to 0..1000. 0 (the default) turns it off.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_rhythm_latency(projectm_handle instance, double milliseconds);

/**
 * @brief Returns the output latency set with projectm_set_rhythm_latency(), in milliseconds.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT double projectm_get_rhythm_latency(projectm_handle instance);

/**
 * @brief Quantises musical preset switches to phrases.
 *
 * With a phrase length set, a switch of the BARS or SECTION policy only lands on a downbeat
 * that starts a phrase: every @p bars bars, counted from the first downbeat after the most
 * recent section change (or from the start, before any). A switch may land up to bars - 1
 * bars later than the policy alone would place it. Ignored by the TIMER policy.
 *
 * @param instance The projectM instance handle.
 * @param bars Phrase length in bars, typically 4, 8 or 16. 0 or 1 turns it off (the default).
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_preset_switch_phrase(projectm_handle instance, uint32_t bars);

/**
 * @brief Returns the phrase length set with projectm_set_preset_switch_phrase(), 0 if off.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT uint32_t projectm_get_preset_switch_phrase(projectm_handle instance);

/**
 * @brief Requests a hard cut ("drop" cut) on each detected section change.
 *
 * When enabled and the tempo is known, a section change requests the next preset with a hard
 * cut at once, and the cut lands on the following downbeat (see "Switches land on the
 * downbeat" below). Applies with every switch policy; hard cut timing limits
 * (projectm_set_hard_cut_duration()) still apply. A locked preset never switches.
 *
 * @param instance The projectM instance handle.
 * @param enabled true to cut on section changes. Default false.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_section_hard_cut(projectm_handle instance, bool enabled);

/**
 * @brief Returns whether section changes request hard cuts.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_get_section_hard_cut(projectm_handle instance);

/*
 * Switches land on the downbeat.
 *
 * With the BARS or SECTION policy and a known tempo, projectm_preset_switch_requested_event
 * fires about one bar before the downbeat the switch is due on (for a section change, as soon
 * as it is detected). The next preset the host loads is then held: it is initialized at once,
 * keeps the current preset rendering, and is switched to on the downbeat frame itself. If it
 * is not ready (its shaders still linking) by then, it waits for the next downbeat. The hold is
 * dropped as soon as the tempo is lost, and does not apply to a load more than three bars
 * after the request. projectm_preset_is_held_for_downbeat() reports it.
 */

/**
 * @brief Returns true while a loaded preset is ready (or linking) but held for the next downbeat.
 * @param instance The projectM instance handle.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_preset_is_held_for_downbeat(projectm_handle instance);

#ifdef __cplusplus
} // extern "C"
#endif
