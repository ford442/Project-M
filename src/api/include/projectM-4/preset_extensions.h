/**
 * @file preset_extensions.h
 * @copyright 2003-2026 projectM Team
 * @brief Quality limits and memory use of presets with a [pm_ext] section (Milkdrop+ extensions).
 * @since 4.2.0
 *
 * A [pm_ext] section adds render targets and passes to a preset (docs/MILK_PRESET_GUIDE.md). A host
 * that adapts quality to the frame time caps their cost here, as it caps blur in parameters.h.
 * Fork extension.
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
 * @brief What the [pm_ext] blocks of an instance's loaded presets use, both presets during a transition.
 *
 * Set struct_size to sizeof(projectm_extension_stats) before the call: fields are only added at the end.
 * @since 4.2.0
 */
typedef struct {
    /** sizeof(projectm_extension_stats) as the caller was compiled. */
    uint32_t struct_size;
    /** Feedback buffers allocated besides Milkdrop's own (feedback_count). */
    uint32_t feedback_buffers;
    /** Their memory in bytes: two full-size images each. */
    uint64_t feedback_bytes;
    /** What the raymarch pass renders at, 0 without one. The larger pass during a transition. */
    uint32_t raymarch_width;
    uint32_t raymarch_height;
    /** raymarch_steps: the loop bound its shader is compiled with, 0 without a pass. */
    uint32_t raymarch_steps;
    /** Particles the particle systems (particles_N_) simulate every frame. */
    uint32_t particles;
    /** Those of them whose equations run on the GPU. The CPU path is capped at 4096 per system. */
    uint32_t particles_on_gpu;
    /** Triangles the mesh layers (mesh_N_) draw every frame. */
    uint32_t mesh_triangles;
} projectm_extension_stats;

/**
 * @brief Fills @p stats with the resources [pm_ext] blocks use after the last rendered frame.
 * @param instance The projectM instance handle.
 * @param stats Receives the values. Its struct_size must be set.
 * @return false if an argument is NULL or struct_size is 0; @p stats is then unchanged.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_get_extension_stats(projectm_handle instance, projectm_extension_stats* stats);

/**
 * @brief Caps the feedback buffers of presets with feedback_count, Milkdrop's own included.
 *
 * Buffers above the cap are freed and their samplers (sampler_pm_fbN) read black. When the cap is
 * lifted they start from black again. Presets without feedback_count are not affected.
 *
 * @param instance The projectM instance handle.
 * @param count 1 (only Milkdrop's own buffer) to 4 (default: as many as the preset asks for). Clamped.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_max_feedback_buffers(projectm_handle instance, int32_t count);

/**
 * @brief Returns the cap set with projectm_set_max_feedback_buffers().
 * @param instance The projectM instance handle.
 * @return 1 to 4.
 * @since 4.2.0
 */
PROJECTM_EXPORT int32_t projectm_get_max_feedback_buffers(projectm_handle instance);

/**
 * @brief Sets the resolution of the raymarch pass relative to the window.
 *
 * The pass renders at this fraction of the window's width and height and is scaled up bilinearly, so
 * 0.5 costs a quarter of the shader work. Presets without a raymarch pass are not affected.
 *
 * @param instance The projectM instance handle.
 * @param scale 0.25 to 1 (default). Clamped.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_set_raymarch_resolution_scale(projectm_handle instance, float scale);

/**
 * @brief Returns the scale set with projectm_set_raymarch_resolution_scale().
 * @param instance The projectM instance handle.
 * @return 0.25 to 1.
 * @since 4.2.0
 */
PROJECTM_EXPORT float projectm_get_raymarch_resolution_scale(projectm_handle instance);

#ifdef __cplusplus
} // extern "C"
#endif
