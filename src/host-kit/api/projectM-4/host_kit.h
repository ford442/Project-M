/**
 * @file host_kit.h
 * @copyright 2003-2026 projectM Team
 * @brief projectm-host-kit: the plumbing every application that embeds projectM needs.
 * @since 4.2.0
 *
 * An OBS source, a CLAP plugin, a VJ output or a native player all have the same three
 * problems around the engine, and none of them is about drawing:
 *
 *  - **Audio in.** The host's audio arrives on its own thread, at its own rate, interleaved or
 *    planar, float or int16. projectm_host_audio_*() takes it from that thread without locks
 *    or allocation, resamples it to the engine's rate and hands it to the instance on the
 *    render thread.
 *  - **Frames out.** projectm_host_output_*() reads rendered frames back without stalling the
 *    render loop (the engine's frame_readback.h ring), converts them to RGBA, BGRA or NV12 and
 *    hands the newest one to a consumer thread (an encoder, a network sender, a virtual camera).
 *    A host that can use the texture directly (OBS, Spout, Syphon) renders into its own FBO
 *    with projectm_opengl_render_frame_fbo() and needs none of this.
 *  - **Musical time.** projectm_host_transport_*() takes the host's tempo and play head on the
 *    audio thread and applies it to the instance on the render thread
 *    (projectm_set_rhythm_transport()), extrapolated to the moment the frame is rendered.
 *
 * Every object here is independent of any instance and may be created and destroyed on any
 * thread. Each function says which thread may call it. Fork extension; see docs/HOST_KIT.md and
 * docs/adr/0003-host-integrations.md.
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

#include "projectM-4/projectM_host_kit_export.h"

#include <projectM-4/types.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Audio in ------------------------------------------------------------------------- */

/** The rate the engine's analysis is tuned for (FFT bands, onset hop). */
#define PROJECTM_HOST_ENGINE_SAMPLE_RATE 44100u

/** Sample formats projectm_host_audio_push_*() accepts. */
typedef enum projectm_host_sample_format
{
    PROJECTM_HOST_SAMPLE_FLOAT32 = 0, /**< 32-bit float, full scale +-1. */
    PROJECTM_HOST_SAMPLE_INT16 = 1    /**< Signed 16-bit integer. */
} projectm_host_sample_format;

typedef struct projectm_host_audio projectm_host_audio;

/**
 * @brief Creates an audio adapter.
 *
 * Channels beyond two are dropped: channel 0 is left, channel 1 right (the front pair in WAVE,
 * CLAP and OBS order). Mono is copied to both. The adapter buffers one second of resampled
 * audio between the producer and the consumer.
 *
 * @param input_rate The host's sample rate, 1000..768000 Hz.
 * @param channels Channels per frame in what will be pushed, 1..64.
 * @param output_rate The rate handed to the engine, 8000..192000 Hz; 0 means
 *                    PROJECTM_HOST_ENGINE_SAMPLE_RATE, which is what the engine expects.
 * @return The adapter, or NULL if an argument is out of range or memory ran out.
 */
PROJECTM_HOST_KIT_EXPORT projectm_host_audio* projectm_host_audio_create(uint32_t input_rate, uint32_t channels,
                                                                         uint32_t output_rate);

/** @brief Destroys an adapter. No push or feed may be running on another thread. NULL is ignored. */
PROJECTM_HOST_KIT_EXPORT void projectm_host_audio_destroy(projectm_host_audio* audio);

/**
 * @brief Adds interleaved frames. Producer thread only (one thread at a time); never blocks
 *        or allocates, so it is safe on a real-time audio thread.
 * @param samples @p frames * channels samples of @p format.
 * @return The number of input frames taken. Fewer than @p frames only when the consumer has
 *         fallen a second behind; the rest is dropped and counted in projectm_host_audio_overflows().
 */
PROJECTM_HOST_KIT_EXPORT uint32_t projectm_host_audio_push_interleaved(projectm_host_audio* audio, const void* samples,
                                                                       projectm_host_sample_format format, uint32_t frames);

/**
 * @brief Adds planar frames: @p planes holds one pointer per channel, each to @p frames samples.
 *        Same threading and return value as projectm_host_audio_push_interleaved().
 */
PROJECTM_HOST_KIT_EXPORT uint32_t projectm_host_audio_push_planar(projectm_host_audio* audio, const void* const* planes,
                                                                  projectm_host_sample_format format, uint32_t frames);

/** @brief Resampled stereo frames waiting for the consumer. Any thread. */
PROJECTM_HOST_KIT_EXPORT uint32_t projectm_host_audio_available(const projectm_host_audio* audio);

/**
 * @brief Moves everything waiting into @p instance with projectm_pcm_add_float(). Consumer
 *        thread only, normally the render thread just before rendering.
 * @return The number of stereo frames handed over.
 */
PROJECTM_HOST_KIT_EXPORT uint32_t projectm_host_audio_feed(projectm_host_audio* audio, projectm_handle instance);

/**
 * @brief Copies up to @p max_frames waiting stereo frames (interleaved L, R) into @p out and
 *        removes them, for a host that passes audio itself (projectm_render_offline_frame()).
 *        Consumer thread only.
 * @return The number of stereo frames copied.
 */
PROJECTM_HOST_KIT_EXPORT uint32_t projectm_host_audio_read(projectm_host_audio* audio, float* out, uint32_t max_frames);

/** @brief Input frames dropped because the buffer was full. Any thread. */
PROJECTM_HOST_KIT_EXPORT uint64_t projectm_host_audio_overflows(const projectm_host_audio* audio);

/* ---- Frames out ----------------------------------------------------------------------- */

/** Pixel formats projectm_host_output delivers. Every format is top row first. */
typedef enum projectm_host_pixel_format
{
    PROJECTM_HOST_PIXEL_RGBA8 = 0, /**< One plane, R G B A bytes. */
    PROJECTM_HOST_PIXEL_BGRA8 = 1, /**< One plane, B G R A bytes (Windows/DirectShow/NDI order). */
    PROJECTM_HOST_PIXEL_NV12 = 2   /**< Plane 0 Y, plane 1 interleaved Cb Cr at half resolution; BT.709, limited range. */
} projectm_host_pixel_format;

/**
 * @brief A converted frame. Versioned by size: set @c struct_size to sizeof(projectm_host_frame).
 */
typedef struct projectm_host_frame {
    /** Size of this struct in bytes. The library writes the number of bytes it filled. */
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    projectm_host_pixel_format format;
    /** Plane pointers; planes[1] is NULL for one-plane formats. Valid until the next take on this output. */
    const uint8_t* planes[2];
    /** Bytes per row of each plane (NV12: width rounded up to even for both planes). */
    uint32_t strides[2];
    /** The tag passed to projectm_host_output_submit(). */
    uint64_t tag;
    /** The engine's readback sequence number of this frame. */
    uint64_t sequence;
    /** Frames the engine's ring refused (render thread ahead of the GPU). */
    uint64_t dropped_by_ring;
    /** Converted frames never taken because a newer one replaced them (consumer behind). */
    uint64_t replaced;
} projectm_host_frame;

typedef struct projectm_host_output projectm_host_output;

/**
 * @brief Creates a frame output that delivers @p format. NULL if the format is unknown.
 */
PROJECTM_HOST_KIT_EXPORT projectm_host_output* projectm_host_output_create(projectm_host_pixel_format format);

/** @brief Destroys an output. No call on it may be running on another thread. NULL is ignored. */
PROJECTM_HOST_KIT_EXPORT void projectm_host_output_destroy(projectm_host_output* output);

/**
 * @brief Queues a rendered frame for readback: projectm_readback_submit() on @p instance.
 *        Render thread, with the instance's GL context current. Never waits for the GPU.
 * @return false if the engine's ring is full (the frame is dropped) or an argument is invalid.
 */
PROJECTM_HOST_KIT_EXPORT bool projectm_host_output_submit(projectm_host_output* output, projectm_handle instance,
                                                          uint32_t framebuffer, uint32_t width, uint32_t height,
                                                          uint64_t tag);

/**
 * @brief Collects every frame the GPU has finished, converts it and publishes the newest to
 *        the consumer. Render thread, with the instance's GL context current; call it once per
 *        frame. Never waits for the GPU unless @p wait is true (shutdown, offline export).
 * @return The number of frames converted.
 */
PROJECTM_HOST_KIT_EXPORT uint32_t projectm_host_output_pump(projectm_host_output* output, projectm_handle instance,
                                                            bool wait);

/**
 * @brief Takes the newest published frame, if there is one the consumer has not taken yet.
 *
 * One consumer thread; never blocks. The planes stay valid and unchanged until the next take
 * on this output (or its destruction), whatever the render thread publishes meanwhile.
 *
 * @param frame Receives the frame. Set its struct_size.
 * @return true if a new frame was taken; false if none was published since the last take.
 */
PROJECTM_HOST_KIT_EXPORT bool projectm_host_output_take(projectm_host_output* output, projectm_host_frame* frame);

/**
 * @brief Converts one RGBA8 image (top row first, tightly packed) into @p format. Any thread.
 *
 * The conversion projectm_host_output applies, for a host that reads pixels itself.
 * @param destination Plane 0, then (NV12) plane 1 directly after it.
 * @param destination_size At least projectm_host_converted_size(format, width, height).
 * @return false if an argument is invalid or @p destination_size is too small.
 */
PROJECTM_HOST_KIT_EXPORT bool projectm_host_convert_rgba(const uint8_t* rgba, uint32_t width, uint32_t height,
                                                         projectm_host_pixel_format format, uint8_t* destination,
                                                         size_t destination_size);

/** @brief Bytes a frame of @p format occupies (all planes, packed), 0 for an invalid argument. */
PROJECTM_HOST_KIT_EXPORT size_t projectm_host_converted_size(projectm_host_pixel_format format, uint32_t width,
                                                             uint32_t height);

/* ---- Musical time --------------------------------------------------------------------- */

typedef struct projectm_host_transport projectm_host_transport;

/** @brief Creates a transport bridge, initially with nothing published. NULL if memory ran out. */
PROJECTM_HOST_KIT_EXPORT projectm_host_transport* projectm_host_transport_create(void);

/** @brief Destroys a transport bridge. NULL is ignored. */
PROJECTM_HOST_KIT_EXPORT void projectm_host_transport_destroy(projectm_host_transport* transport);

/**
 * @brief Publishes the host's transport. Producer thread (the audio thread); lock-free and
 *        real-time safe. Call it once per audio block.
 *
 * @param bpm Tempo in beats per minute.
 * @param beat_position Song position in beats at @p timestamp (CLAP song_pos_beats as a double).
 * @param bar_start Song position in beats of the current bar's start.
 * @param beats_per_bar Time signature numerator; 0 means 4.
 * @param playing Whether the transport is running.
 * @param timestamp When @p beat_position was true, in the clock passed to
 *                  projectm_host_transport_apply(): projectm_host_clock_seconds() for a live
 *                  host, the render time for an offline one.
 */
PROJECTM_HOST_KIT_EXPORT void projectm_host_transport_publish(projectm_host_transport* transport, double bpm,
                                                              double beat_position, double bar_start,
                                                              uint32_t beats_per_bar, bool playing, double timestamp);

/**
 * @brief Publishes a tempo without a play head (a tap-tempo button, track metadata): the
 *        engine's clock free-runs at @p bpm and keeps locking its phase to the audio. 0 goes
 *        back to estimating the tempo. Producer thread; lock-free.
 */
PROJECTM_HOST_KIT_EXPORT void projectm_host_transport_publish_tempo(projectm_host_transport* transport, float bpm);

/**
 * @brief Clears what was published: the engine goes back to estimating tempo and beats from
 *        the audio. Producer thread; lock-free.
 */
PROJECTM_HOST_KIT_EXPORT void projectm_host_transport_publish_none(projectm_host_transport* transport);

/**
 * @brief Applies the latest publication to @p instance. Render thread, before rendering.
 *
 * A published play head is extrapolated from its timestamp to @p now at its tempo (while
 * playing, by at most one second) and set with projectm_set_rhythm_transport(); a tempo is set
 * with projectm_set_rhythm_hint() and clears the transport; "none" clears both (once, so a
 * hint the application set itself stays until something is published).
 *
 * @param now The current time in the publisher's clock.
 * @return true if something was applied, false if nothing was ever published.
 */
PROJECTM_HOST_KIT_EXPORT bool projectm_host_transport_apply(projectm_host_transport* transport, projectm_handle instance,
                                                            double now);

/** @brief A monotonic clock in seconds, for timestamps and projectm_host_transport_apply(). Any thread. */
PROJECTM_HOST_KIT_EXPORT double projectm_host_clock_seconds(void);

#ifdef __cplusplus
} // extern "C"
#endif
