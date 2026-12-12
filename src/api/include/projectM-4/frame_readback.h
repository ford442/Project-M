/**
 * @file frame_readback.h
 * @copyright 2003-2026 projectM Team
 * @brief Reading rendered frames back to the CPU without stalling the render loop.
 * @since 4.2.0
 *
 * A host that sends every frame somewhere else (a video encoder, an NDI or PipeWire sender, a
 * plugin host's CPU video path) needs the pixels in memory. A plain glReadPixels() makes the
 * render thread wait until the GPU has finished the frame. These functions queue the copy
 * into a pixel-pack buffer behind a fence instead and hand the frame over a frame or two
 * later, once the GPU is done with it.
 *
 * Each instance has one ring of slots (3 by default). After rendering a frame, call
 * projectm_readback_submit() with the framebuffer it went to; then, every frame, call
 * projectm_readback_acquire() until it returns false. Frames come out in the order they were
 * submitted. If the host falls behind and every slot is still busy, submit refuses the frame
 * (it is counted as dropped) rather than waiting. The ring is freed with the instance.
 *
 * All calls need the instance's OpenGL context current, like rendering. Fork extension; see
 * docs/HOST_KIT.md and docs/adr/0003-host-integrations.md.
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

/** Copy rows top row first (image order). Without it rows come bottom row first, as GL reads them. */
#define PROJECTM_READBACK_TOP_ROW_FIRST 0x1u
/** Wait for the GPU if the oldest frame is not finished yet, instead of returning false. */
#define PROJECTM_READBACK_WAIT 0x2u

/**
 * @brief What projectm_readback_acquire() copied. Versioned by size: set @c struct_size to
 *        sizeof(projectm_readback_frame_info); fields are only ever added at the end.
 * @since 4.2.0
 */
typedef struct projectm_readback_frame_info {
    /** Size of this struct in bytes. The library writes the number of bytes it filled. */
    uint32_t struct_size;
    /** Width of the frame in pixels. */
    uint32_t width;
    /** Height of the frame in pixels. */
    uint32_t height;
    /** The value passed to projectm_readback_submit() for this frame. */
    uint64_t tag;
    /** 0 for the first frame this instance submitted, counting up with every accepted submit. */
    uint64_t sequence;
    /** Frames refused by projectm_readback_submit() so far because every slot was busy. */
    uint64_t dropped;
} projectm_readback_frame_info;

/**
 * @brief Sets the number of frames that can be in flight. Discards the frames in flight.
 * @param instance The projectM instance handle.
 * @param depth 1 to 8. 1 means every frame waits for the previous one to be acquired; 3 (the
 *              default) gives the GPU two frames to finish a copy before the host must take it.
 * @return false if @p depth is out of range (nothing changes then).
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_readback_set_depth(projectm_handle instance, uint32_t depth);

/**
 * @brief Returns the number of slots set with projectm_readback_set_depth().
 * @since 4.2.0
 */
PROJECTM_EXPORT uint32_t projectm_readback_get_depth(projectm_handle instance);

/**
 * @brief Queues a copy of a rendered frame into the next free slot. Never waits for the GPU.
 *
 * Reads RGBA8 pixels from the lower-left @p width x @p height of @p framebuffer: its color
 * attachment 0, or the back buffer for framebuffer 0. Call it after
 * projectm_opengl_render_frame_fbo() (or the host's own drawing) and before the buffer swap.
 *
 * @param instance The projectM instance handle.
 * @param framebuffer The OpenGL framebuffer object to read, 0 for the default framebuffer.
 * @param width Width in pixels, 1..16384.
 * @param height Height in pixels, 1..16384.
 * @param tag Any value; projectm_readback_acquire() returns it with the frame (a timestamp, a frame number).
 * @return true if the copy was queued; false if the size is invalid or every slot is busy (the
 *         frame is dropped and counted).
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_readback_submit(projectm_handle instance, uint32_t framebuffer,
                                              uint32_t width, uint32_t height, uint64_t tag);

/**
 * @brief Returns the number of frames submitted and not acquired yet.
 * @since 4.2.0
 */
PROJECTM_EXPORT uint32_t projectm_readback_pending(projectm_handle instance);

/**
 * @brief Returns the size in bytes (width * height * 4) of the next frame projectm_readback_acquire()
 *        will return, 0 if none is pending.
 * @since 4.2.0
 */
PROJECTM_EXPORT size_t projectm_readback_next_size(projectm_handle instance);

/**
 * @brief Copies the oldest submitted frame into @p destination once the GPU has finished it.
 *
 * @param instance The projectM instance handle.
 * @param destination Receives width * height * 4 bytes of RGBA8, rows tightly packed.
 * @param destination_size Size of @p destination in bytes.
 * @param flags PROJECTM_READBACK_TOP_ROW_FIRST, PROJECTM_READBACK_WAIT, or both.
 * @param info Receives the frame's size, tag and counters; may be NULL. Set its struct_size.
 * @return true if a frame was copied; false if none is pending, the oldest is not finished yet
 *         (without PROJECTM_READBACK_WAIT), or @p destination is NULL or too small (the frame
 *         stays pending then).
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_readback_acquire(projectm_handle instance, void* destination, size_t destination_size,
                                               uint32_t flags, projectm_readback_frame_info* info);

#ifdef __cplusplus
} // extern "C"
#endif
