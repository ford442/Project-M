/**
 * @file render_webgpu.h
 * @copyright 2003-2025 projectM Team
 * @brief Rendering with WebGPU instead of OpenGL (fork extension, ENABLE_WEBGPU builds only).
 * @since 4.2.0
 *
 * A WebGPU context takes the place of the GL context: it owns the device's resources, and every
 * instance created with it draws through it. projectm_create() keeps creating GL instances.
 *
 * Render targets of a context have ids that work wherever the C API takes a framebuffer object:
 * projectm_opengl_render_frame_fbo(), projectm_render_offline_frame(), projectm_readback_submit().
 * Texture ids of projectm_opengl_burn_texture() and user sprites are the context's too. Images are
 * stored bottom row first, exactly as on GL, until projectm_webgpu_present() flips them.
 *
 * One thread uses a context at a time, as with a GL context.
 *
 * projectM -- Milkdrop-esque visualisation SDK
 * Copyright (C)2003-2025 projectM Team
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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What webgpu.h's WGPUInstance, WGPUDevice and WGPUTexture point to; pass those as they are. */
struct WGPUInstanceImpl;
struct WGPUDeviceImpl;
struct WGPUTextureImpl;

/**
 * @brief A WebGPU device and the resources projectM creates on it.
 */
typedef struct projectm_webgpu_context* projectm_webgpu_context_handle;

/**
 * @brief Creates a context on a device of the host, or on one of its own.
 *
 * @param instance The instance @a device came from. NULL with a NULL device: projectM requests an
 *                 adapter and a device itself. That waits for both, so it is not possible in a
 *                 browser, where a host has to pass a device.
 * @param device The device to use. The context keeps references to both objects.
 * @return The context, or NULL if there is no usable device (the reason is logged).
 * @since 4.2.0
 */
PROJECTM_EXPORT projectm_webgpu_context_handle projectm_webgpu_context_create(struct WGPUInstanceImpl* instance,
                                                                              struct WGPUDeviceImpl* device);

/**
 * @brief Releases a context. Instances created with it keep it alive until they are destroyed.
 * @param context The context, may be NULL.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_webgpu_context_destroy(projectm_webgpu_context_handle context);

/**
 * @brief Whether the context's device was lost. Nothing drawn afterwards arrives anywhere: create a
 *        new context and new instances, as after a lost GL context.
 * @param context The context.
 * @return true once the device is lost.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_context_is_lost(projectm_webgpu_context_handle context);

/**
 * @brief Tells the context that its device was lost.
 *
 * For hosts that passed a device: its device-lost callback was set when the host created it, so
 * the host has to pass the news on.
 *
 * @param context The context.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_webgpu_context_notify_lost(projectm_webgpu_context_handle context);

/**
 * @brief Creates a projectM instance that renders with WebGPU.
 * @param context The context to render with.
 * @return A projectM handle for the other functions of the API, or NULL if it failed.
 * @since 4.2.0
 */
PROJECTM_EXPORT projectm_handle projectm_create_webgpu(projectm_webgpu_context_handle context);

/**
 * @brief projectm_create_webgpu() with a deterministic seed, see projectm_create_seeded().
 * @param context The context to render with.
 * @param seed The instance's random seed.
 * @return A projectM handle for the other functions of the API, or NULL if it failed.
 * @since 4.2.0
 */
PROJECTM_EXPORT projectm_handle projectm_create_webgpu_seeded(projectm_webgpu_context_handle context, uint32_t seed);

/**
 * @brief Creates a render target with an RGBA8 image.
 * @param context The context.
 * @param width The width in pixels.
 * @param height The height in pixels.
 * @return An id to pass as a framebuffer object, or 0 if it failed.
 * @since 4.2.0
 */
PROJECTM_EXPORT uint32_t projectm_webgpu_target_create(projectm_webgpu_context_handle context, uint32_t width, uint32_t height);

/**
 * @brief projectm_webgpu_target_create() with 16 bits (half float) per channel, for a picture that
 *        projectm_webgpu_present_hdr() shows: its highlight curve makes the steps of 8 bits visible.
 * @param context The context.
 * @param width The width in pixels.
 * @param height The height in pixels.
 * @return An id to pass as a framebuffer object, or 0 if it failed.
 * @since 4.2.0
 */
PROJECTM_EXPORT uint32_t projectm_webgpu_target_create_float(projectm_webgpu_context_handle context, uint32_t width, uint32_t height);

/**
 * @brief Creates a render target from a texture of the host.
 *
 * projectM draws it bottom row first. To show an image in a surface, render into a target from
 * projectm_webgpu_target_create() and use projectm_webgpu_present() instead.
 *
 * @param context The context.
 * @param texture A 2D RGBA8, BGRA8 or RGBA16F texture of the context's device with the usages
 *                TextureBinding, RenderAttachment, CopySrc and CopyDst. The target keeps a reference.
 * @return An id to pass as a framebuffer object, or 0 if it failed.
 * @since 4.2.0
 */
PROJECTM_EXPORT uint32_t projectm_webgpu_target_import(projectm_webgpu_context_handle context, struct WGPUTextureImpl* texture);

/**
 * @brief Destroys a render target.
 * @param context The context.
 * @param target An id from projectm_webgpu_target_create() or projectm_webgpu_target_import().
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_webgpu_target_destroy(projectm_webgpu_context_handle context, uint32_t target);

/**
 * @brief Reads a target's pixels, waiting for the GPU. In a browser, where nothing can wait, use
 *        projectM-4/frame_readback.h.
 *
 * @param context The context.
 * @param target The target.
 * @param pixels Receives width * height * 4 bytes: RGBA, bottom row first, as glReadPixels() gives them.
 * @param size The size of @a pixels in bytes.
 * @return true if the pixels were read.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_target_read(projectm_webgpu_context_handle context, uint32_t target, uint8_t* pixels, size_t size);

/**
 * @brief Draws a target into a surface's current texture, right way up, and submits the frame.
 *
 * @param context The context.
 * @param target The target to show.
 * @param texture The surface texture (or any texture with the RenderAttachment usage), of any
 *                8-bit or 16-bit float RGBA or BGRA format. It should have the target's size.
 * @return true if the target was drawn.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_present(projectm_webgpu_context_handle context, uint32_t target, struct WGPUTextureImpl* texture);

/**
 * @brief projectm_webgpu_present() for a surface that shows more than SDR white.
 *
 * The surface texture is 16-bit float, in extended sRGB or Display P3 encoding: 1.0 is the white of
 * the desktop or page around it. Highlights are raised smoothly up to @p peak, keeping their hue;
 * everything up to a mid grey (sRGB 0.54) stays as projectm_webgpu_present() shows it.
 *
 * The curve comes after the flash limiter (projectm_set_flash_limit_enabled()), and a change of
 * brightness it lets through grows with @p peak. Pass 1 while the limiter is on.
 *
 * @param context The context.
 * @param target The target to show, best one of projectm_webgpu_target_create_float().
 * @param texture The surface texture, with the RenderAttachment usage.
 * @param display_p3 Whether the surface's colour space is Display P3 instead of sRGB.
 * @param premultiplied_alpha Whether the surface has a premultiplied alpha channel or is opaque.
 * @param peak What white becomes in linear light, at least 1. 2 is one stop above SDR white.
 * @return true if the target was drawn.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_present_hdr(projectm_webgpu_context_handle context, uint32_t target, struct WGPUTextureImpl* texture,
                                                 bool display_p3, bool premultiplied_alpha, float peak);

/**
 * @brief Whether the context can time the GPU: its device has WebGPU's "timestamp-query" feature.
 *
 * A context that creates its own device asks for the feature where the adapter has it. A host that
 * passes its device (or stores one on the canvas) has to request it itself.
 *
 * @param context The context.
 * @return true if projectm_webgpu_gpu_timing_begin_frame() measures anything.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_gpu_timing_available(projectm_webgpu_context_handle context);

/**
 * @brief Starts timing the render passes that follow, on every instance of the context.
 *
 * Call it before rendering a frame and projectm_webgpu_gpu_timing_end_frame() after presenting it.
 * Each pass counts for the GPU stage it was opened in (projectM-4/projectm_perf.h); stages are
 * only tracked while perf timers are enabled and a stage callback is set, and all passes count as
 * PROJECTM_PERF_GPU_STAGE_OTHER otherwise. Does nothing without the feature.
 *
 * @param context The context.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_webgpu_gpu_timing_begin_frame(projectm_webgpu_context_handle context);

/**
 * @brief Ends the frame projectm_webgpu_gpu_timing_begin_frame() started and reads its times back.
 *
 * Submits the commands recorded so far. The result arrives one or more frames later.
 *
 * @param context The context.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_webgpu_gpu_timing_end_frame(projectm_webgpu_context_handle context);

/**
 * @brief The GPU time of the last frame whose result arrived.
 *
 * Only render passes are timed (WebGPU writes timestamps nowhere else), so copies between passes
 * are not included. Browsers round timestamps, Chrome to 100 microseconds: average many frames.
 *
 * @param context The context.
 * @param total_ms Receives the sum of the stages in milliseconds, -1 before the first result. May be NULL.
 * @param stage_ms Receives the milliseconds per stage, indexed by projectm_perf_gpu_stage. May be NULL.
 * @param stage_count The number of elements of @p stage_ms; at most PROJECTM_PERF_GPU_STAGE_COUNT are written.
 * @return The number of the frame the times belong to, counted from 1 over the timed frames, or 0
 *         before the first result. A value that did not change is the same result again.
 * @since 4.2.0
 */
PROJECTM_EXPORT uint64_t projectm_webgpu_gpu_timing_result(projectm_webgpu_context_handle context, double* total_ms, double* stage_ms,
                                                           size_t stage_count);

#ifdef __EMSCRIPTEN__

/**
 * @brief Creates a context that draws into an HTML canvas (browser builds only).
 *
 * The page requests the adapter and the device, because C++ cannot wait for them, and stores the
 * GPUDevice on the canvas before calling: canvas[Symbol.for('projectm.webgpuDevice')] = device.
 * When that device is lost, the page tells the host, which calls
 * projectm_webgpu_context_notify_lost(). Configure the canvas before the first present.
 *
 * @param selector The canvas: a CSS selector, or a name registered in Emscripten's
 *                 specialHTMLTargets (an OffscreenCanvas in a worker).
 * @return The context, or NULL if the canvas has no device or no 'webgpu' context (the reason is logged).
 * @since 4.2.0
 */
PROJECTM_EXPORT projectm_webgpu_context_handle projectm_webgpu_context_create_for_canvas(const char* selector);

/**
 * @brief Sets the size of the context's canvas and how the page shows through it.
 * @param context A context from projectm_webgpu_context_create_for_canvas().
 * @param width The width in pixels.
 * @param height The height in pixels.
 * @param premultiplied_alpha Whether the canvas has an alpha channel (premultiplied) or is opaque.
 * @since 4.2.0
 */
PROJECTM_EXPORT void projectm_webgpu_canvas_configure(projectm_webgpu_context_handle context, uint32_t width, uint32_t height,
                                                      bool premultiplied_alpha);

/**
 * @brief projectm_webgpu_present() into the context's canvas. The browser shows the frame when the
 *        caller returns to the event loop.
 * @param context A context from projectm_webgpu_context_create_for_canvas().
 * @param target The target to show.
 * @return true if the target was drawn.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_canvas_present(projectm_webgpu_context_handle context, uint32_t target);

/**
 * @brief projectm_webgpu_canvas_configure() for an HDR canvas: 16-bit float, Display P3, "extended"
 *        tone mapping.
 *
 * A browser without such canvases gets the 8-bit one of projectm_webgpu_canvas_configure(). Whether
 * the display shows more than SDR white is the page's to ask, with matchMedia('(dynamic-range: high)').
 *
 * @param context A context from projectm_webgpu_context_create_for_canvas().
 * @param width The width in pixels.
 * @param height The height in pixels.
 * @param premultiplied_alpha Whether the canvas has an alpha channel (premultiplied) or is opaque.
 * @return true if the canvas is an HDR canvas, false if it is an 8-bit one.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_canvas_configure_hdr(projectm_webgpu_context_handle context, uint32_t width, uint32_t height,
                                                          bool premultiplied_alpha);

/**
 * @brief projectm_webgpu_present_hdr() into the context's canvas. On an 8-bit canvas, @p peak is ignored.
 * @param context A context from projectm_webgpu_context_create_for_canvas().
 * @param target The target to show.
 * @param peak What white becomes in linear light, at least 1. 2 is one stop above SDR white.
 * @return true if the target was drawn.
 * @since 4.2.0
 */
PROJECTM_EXPORT bool projectm_webgpu_canvas_present_hdr(projectm_webgpu_context_handle context, uint32_t target, float peak);

#endif

#ifdef __cplusplus
} // extern "C"
#endif
