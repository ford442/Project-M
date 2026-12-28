/**
 * @file feedback_precision.h
 * @copyright 2003-2026 projectM Team
 * @brief How many bits per channel presets keep their image in between frames.
 * @since 4.2.0
 *
 * A Milkdrop preset draws every frame on top of the last one. With 8 bits per channel each frame
 * rounds to 1/255, so a trail that fades by 2% a frame stops at a visible grey instead of black, and
 * slow gradients show bands. With 16-bit float they fade out. Shader output is limited to 0..1 with
 * both, so presets keep their look. Fork extension.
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

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Values for projectm_set_feedback_precision().
 * @since 4.2.0
 */
typedef enum
{
    PROJECTM_FEEDBACK_AUTO = 0,  /**< The library's default: 8 bits, or 16 if it was built with ENABLE_HDR_RENDERING. */
    PROJECTM_FEEDBACK_8BIT = 8,  /**< 8 bits per channel, as Milkdrop. */
    PROJECTM_FEEDBACK_16BIT = 16 /**< 16-bit float per channel. Twice the memory and bandwidth of the 8-bit images. */
} projectm_feedback_precision;

/**
 * @brief The feedback precision in use and its cost.
 *
 * Set struct_size to sizeof(projectm_feedback_stats) before the call: fields are only added at the end.
 * @since 4.2.0
 */
typedef struct {
    /** sizeof(projectm_feedback_stats) as the caller was compiled. */
    uint32_t struct_size;
    /** What projectm_set_feedback_precision() was last given: 0, 8 or 16. */
    uint32_t requested_bits;
    /** What the running preset uses: 8 or 16. 0 before the first preset. */
    uint32_t active_bits;
    /** Whether the graphics device can render to 16-bit float images. Without it, 16 means 8. */
    bool float_supported;
    /**
     * Memory in bytes of every image that follows the precision: the feedback pair, its copy, blur
     * levels, extra shader passes and [pm_ext] buffers. Both presets during a transition.
     */
    uint64_t image_bytes;
} projectm_feedback_stats;

/**
 * @brief Sets the precision presets loaded from now on use for their feedback loop.
 *
 * The running preset keeps its images: converting them would be visible. It changes with the next
 * preset switch. A device that cannot render to 16-bit float uses 8 bits, and so does a preset with
 * the comment line <tt>// feedback: 8bit</tt>.
 *
 * @param instance The projectM instance handle.
 * @param bits A projectm_feedback_precision value. An int32_t, so that any number may be passed.
 * @return false, and nothing changed, if @p bits is none of them.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_set_feedback_precision(projectm_handle instance, int32_t bits);

/**
 * @brief Returns the value set with projectm_set_feedback_precision(), 0 by default.
 * @param instance The projectM instance handle.
 * @return 0, 8 or 16.
 * @since 4.2.0
 */
PROJECTM_EXPORT int32_t projectm_get_feedback_precision(projectm_handle instance);

/**
 * @brief Fills @p stats with the precision in use and the memory it takes.
 *
 * Call it on the render thread with the graphics context current: the first call may ask the device
 * what it can render to.
 *
 * @param instance The projectM instance handle.
 * @param stats Receives the values. Its struct_size must be set.
 * @return false if an argument is NULL or struct_size is 0; @p stats is then unchanged.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_get_feedback_stats(projectm_handle instance, projectm_feedback_stats* stats);

#ifdef __cplusplus
} // extern "C"
#endif
