/**
 * @file line_rendering.h
 * @copyright 2003-2026 projectM Team
 * @brief How waves, shape outlines, motion vectors and dots are drawn.
 * @since 4.2.0
 *
 * Milkdrop drew them with the graphics API's lines and points, one pixel wide on every canvas: on a 4K
 * display a wave covered a third of what it covered at 720p. They are now drawn as anti-aliased quads
 * that keep their share of the canvas height above 1080 lines. Fork extension.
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
 * @brief Values for projectm_set_line_mode().
 * @since 4.2.0
 */
typedef enum
{
    PROJECTM_LINES_SMOOTH = 0, /**< Anti-aliased, as wide as the canvas asks for. The default. */
    PROJECTM_LINES_CLASSIC = 1 /**< The graphics API's own lines and points, one pixel wide on every canvas.
                                    Only here to compare with, and will be removed. */
} projectm_line_mode;

/**
 * @brief Sets how lines and dots are drawn from the next frame on.
 * @param instance The projectM instance handle.
 * @param mode A projectm_line_mode value. An int32_t, so that any number may be passed.
 * @return false, and nothing changed, if @p mode is none of them.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_set_line_mode(projectm_handle instance, int32_t mode);

/**
 * @brief Returns the value set with projectm_set_line_mode().
 * @param instance The projectM instance handle.
 * @return A projectm_line_mode value.
 * @since 4.2.0
 */
PROJECTM_EXPORT int32_t projectm_get_line_mode(projectm_handle instance);

/**
 * @brief Widens or thins every line and dot, from the next frame on.
 *
 * Up to 1080 lines they have the size Milkdrop gave them, about a pixel for a thin line. That is multiplied
 * by <tt>scale * max(1, height / 1080)</tt>, where height is the canvas height in pixels. Lines below one
 * pixel are fainter instead of narrower. Has no effect with PROJECTM_LINES_CLASSIC.
 *
 * @param instance The projectM instance handle.
 * @param scale The factor, 1.0 by default. Limited to 0.25..8; anything that is not a number is ignored.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_line_scale(projectm_handle instance, float scale);

/**
 * @brief Returns the factor in use, see projectm_set_line_scale().
 * @param instance The projectM instance handle.
 * @return The factor, 1.0 by default.
 * @since 4.2.0
 */
PROJECTM_EXPORT float projectm_get_line_scale(projectm_handle instance);

#ifdef __cplusplus
} // extern "C"
#endif
