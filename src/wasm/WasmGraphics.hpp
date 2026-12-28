// WasmGraphics.hpp
//
// Dual ping-pong FBO architecture, RAII render-state guard, and the fullscreen
// compositing/crossfade shader used by the WASM preset-transition system.
//
// The render loop in WasmRenderLoop.cpp and the dual-FBO C exports in
// WasmDualFbo.cpp both operate on the active host's dualFbo / compositorShader
// instances (see WasmHost), so the types are declared here. Their bodies and
// full documentation are in WasmDualFbo.cpp: a TU of their own would change
// the snapshotted link line (tests/wasm-smoke/link-flags/).
//
// Everything here draws through libprojectM's render device (see
// docs/RENDER_DEVICE.md), not GL directly: the same seam the engine uses, so a
// second backend covers the host layer too.
#pragma once

#include "ProjectMWasmInternal.hpp"
#include "WasmCompositorShader.hpp"
#include "WasmLog.hpp"
#include "WasmWebGLContext.hpp"

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Point.hpp>
#include <Renderer/Sampler.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/UniformBlocks.hpp>
#include <Renderer/VertexBuffer.hpp>
#include <Renderer/VertexInput.hpp>

#include <array>
#include <memory>

namespace RenderDevice = libprojectM::Renderer::Device;

// =============================================================================
// Phase 2: Dual Ping-Pong FBO Architecture with Floating-Point Texture Support
// =============================================================================

/**
 * @brief Dual-FBO colour format — one numbering for both the precision a host
 *        asks for and the format it gets.
 *
 * set_context_config()'s `fboPrecision` argument takes these values as the
 * format to prefer (0 "half", 1 "high", 2 "byte"), and dual_fbo_get_format()
 * returns the one DetectFormat() picked, in the same numbering. The two used
 * to disagree (the getter returned 0 for RGBA32F and 1 for RGBA16F).
 *
 * Selection rules: DualPingPongFramebuffer::DetectFormat() (WasmDualFbo.cpp).
 *
 * What a float format buys here is limited: these textures receive frames
 * libprojectM already rendered with an 8-bit final image, so RGBA16F only
 * keeps the crossfade itself from adding a second 8-bit quantization. The
 * precision of the recursive feedback is set upstream of this stage, with
 * set_feedback_precision() (docs/EMSCRIPTEN.md "Feedback precision").
 */
enum class FboFloatFormat : int
{
    RGBA16F = 0, //!< GL_RGBA16F – default on capable GPUs (fboPrecision "half")
    RGBA32F = 1, //!< GL_RGBA32F – opt-in high precision (fboPrecision "high")
    RGBA8 = 2    //!< GL_RGBA8   – fallback; negative alpha corruption possible without clamping (fboPrecision "byte")
};

/**
 * @brief Dual ping-pong framebuffer manager for isolated preset transitions.
 *
 * Maintains four framebuffer objects so that two preset pipelines can render
 * concurrently without sharing any texture state:
 *
 *   Slot 0 (A_Read)  – Preset A feedback source (history texture)
 *   Slot 1 (A_Write) – Preset A render target   (current frame)
 *   Slot 2 (B_Read)  – Preset B feedback source [lazily allocated]
 *   Slot 3 (B_Write) – Preset B render target   [lazily allocated]
 *
 * Each frame the Read/Write roles within each preset are swapped (ping-pong),
 * giving each preset its own isolated feedback loop.
 *
 * Both preset pairs are transition-only scratch: steady-state playback renders
 * straight to the default framebuffer, so neither pair is allocated until
 * dual_fbo_begin_transition() asks for one, and both are reclaimed once the
 * crossfade finishes (Preset B immediately via PromoteBtoA(), Preset A after
 * the idle grace period enforced in render_frame()).
 */
class DualPingPongFramebuffer
{
public:
    static constexpr int kARead = 0;  //!< Preset A read  (history) slot
    static constexpr int kAWrite = 1; //!< Preset A write (current) slot
    static constexpr int kBRead = 2;  //!< Preset B read  (history) slot
    static constexpr int kBWrite = 3; //!< Preset B write (current) slot

    DualPingPongFramebuffer() = default;

    ~DualPingPongFramebuffer()
    {
        ReleaseAll();
    }

    //! Picks the FBO colour format from the context's float support (once, before allocating).
    void DetectFormat(const WasmContextCaps& caps, int precisionMode = 0);
    //! Allocates the Preset A pair (on demand, from dual_fbo_begin_transition()).
    bool AllocatePresetA(int width, int height);
    //! Allocates the Preset B pair when a transition starts.
    bool AllocatePresetB(int width, int height);
    //! Releases the Preset B pair, leaving Preset A.
    void ReleasePresetB();
    //! Releases the Preset A pair, leaving Preset B; keeps Width()/Height().
    void ReleasePresetA();
    //! Releases both pairs (the destructor calls it).
    void ReleaseAll();
    //! Moves Preset B into the Preset A slots once a transition completes.
    void PromoteBtoA();
    //! Swaps Preset A's read and write slots (once a frame).
    void SwapPresetA();
    //! Swaps Preset B's read and write slots (once a frame in a transition).
    void SwapPresetB();
    //! Re-specifies every allocated texture at a new size; contents are lost.
    void Resize(int width, int height);

    // -------------------------------------------------------------------------
    // Accessor functions – return device handles for use in render passes. On
    // the WebGL device a handle's id is the GL object name the C API takes.
    // -------------------------------------------------------------------------
    RenderDevice::RenderTargetHandle GetAReadFBO() const
    {
        return m_fbos[kARead];
    }
    RenderDevice::RenderTargetHandle GetAWriteFBO() const
    {
        return m_fbos[kAWrite];
    }
    RenderDevice::TextureHandle GetAReadTex() const
    {
        return m_textures[kARead];
    }
    RenderDevice::TextureHandle GetAWriteTex() const
    {
        return m_textures[kAWrite];
    }

    RenderDevice::RenderTargetHandle GetBReadFBO() const
    {
        return m_fbos[kBRead];
    }
    RenderDevice::RenderTargetHandle GetBWriteFBO() const
    {
        return m_fbos[kBWrite];
    }
    RenderDevice::TextureHandle GetBReadTex() const
    {
        return m_textures[kBRead];
    }
    RenderDevice::TextureHandle GetBWriteTex() const
    {
        return m_textures[kBWrite];
    }

    bool IsPresetAAllocated() const
    {
        return m_presetAAllocated;
    }
    bool IsPresetBAllocated() const
    {
        return m_presetBAllocated;
    }

    FboFloatFormat GetFormat() const
    {
        return m_format;
    }
    //! Linear, or Nearest when the format is not filterable here.
    RenderDevice::FilterMode GetFilter() const
    {
        return m_filter;
    }
    int Width() const
    {
        return m_width;
    }
    int Height() const
    {
        return m_height;
    }

private:
    RenderDevice::TextureDesc GetTextureDesc(int width, int height) const;
    bool CreateFBO(int index, int width, int height);
    bool CreateFBOWithFallback(int index, int width, int height);
    void ReleaseFBO(int index);
    void ResizeFBOTexture(int index, int width, int height);

    std::array<RenderDevice::RenderTargetHandle, 4> m_fbos{}; //!< FBOs:     [A_Read, A_Write, B_Read, B_Write]
    std::array<RenderDevice::TextureHandle, 4> m_textures{};  //!< Textures: [A_Read, A_Write, B_Read, B_Write]

    int m_width = 0;  //!< Current FBO texture width in pixels
    int m_height = 0; //!< Current FBO texture height in pixels

    bool m_presetAAllocated = false; //!< Whether Preset A FBOs are currently allocated
    bool m_presetBAllocated = false; //!< Whether Preset B FBOs are currently allocated

    FboFloatFormat m_format = FboFloatFormat::RGBA8;                      //!< Detected colour format for textures
    RenderDevice::FilterMode m_filter = RenderDevice::FilterMode::Linear; //!< Nearest for RGBA32F without OES_texture_float_linear
};

// =============================================================================
// Phase 3: RenderStateGuard – RAII WebGL state restore for preset isolation
// =============================================================================

/**
 * @brief RAII guard that puts the host's render state back after a preset render.
 *
 * The state covered is RenderDevice::StateSnapshot: blend enable and function,
 * depth write mask, viewport, scissor enable and box, the active texture unit,
 * the 2D texture on unit 0 and the bound framebuffer.
 *
 * Given the host's baseline (WasmHost::glBaseline — captured by start_render()
 * and kept current by set_window_size()), it restores that on destruction and
 * queries nothing: the state before a preset render is always the state the
 * host itself established, so reading it back every frame bought nothing but a
 * dozen synchronous glGet* calls. Without a baseline (a caller outside the
 * render loop, or before start_render()) it falls back to snapshotting the
 * current state on construction.
 *
 * Usage:
 * @code
 *     {
 *         RenderStateGuard guard(H.glBaseline ? &*H.glBaseline : nullptr);
 *         // … render preset A …
 *     } // state restored here
 * @endcode
 */
class RenderStateGuard
{
public:
    explicit RenderStateGuard(const RenderDevice::StateSnapshot* baseline = nullptr)
        : m_gl(RenderDevice::Current().GlInterop())
        , m_restore(baseline != nullptr ? *baseline : m_gl != nullptr ? m_gl->CaptureState()
                                                                      : RenderDevice::StateSnapshot{})
    {
    }

    ~RenderStateGuard()
    {
        if (m_gl != nullptr)
        {
            m_gl->RestoreState(m_restore);
        }
    }

    // Non-copyable, non-movable.
    RenderStateGuard(const RenderStateGuard&) = delete;
    RenderStateGuard& operator=(const RenderStateGuard&) = delete;
    RenderStateGuard(RenderStateGuard&&) = delete;
    RenderStateGuard& operator=(RenderStateGuard&&) = delete;

private:
    RenderDevice::IGlInterop* m_gl; //!< The context's state; nullptr on a device that is not GL.
    RenderDevice::StateSnapshot m_restore;
};

/**
 * @brief Records a viewport + scissor change the host made itself in its baseline.
 */
inline void SetBaselineViewportAndScissor(RenderDevice::StateSnapshot& baseline, int width, int height)
{
    baseline.viewport = {0, 0, width, height};
    baseline.scissorBox = {0, 0, width, height};
}

//! Puts pipeline, texture and render-target state back to GL's defaults between
//! Preset A's and Preset B's draws, so A's blend/texture state cannot leak into B.
void reset_render_state_between_pipelines();

// =============================================================================
// Phase 5: Compositing Blend Shader
//
// A fullscreen quad shader that blends two preset FBO outputs (Preset A and
// Preset B) into the default framebuffer (browser canvas) using a smooth
// linear crossfade controlled by a [0.0, 1.0] blend factor.
//
// Usage:
//   g_compositorShader.Init();                                   // once, after GL context is ready
//   g_compositorShader.Draw(texA, texB, filter, blend, width, height);   // every frame
// =============================================================================

/**
 * @brief Fullscreen compositing shader that blends two preset FBO textures.
 *
 * Compiles a GLSL ES 3.00 vertex + fragment shader pair, manages a fullscreen
 * triangle-strip vertex buffer, and draws the result to FBO 0 (the browser canvas).
 *
 * blend == 0.0 → 100% Preset A (plain blit)
 * blend == 1.0 → 100% Preset B
 * 0 < blend < 1 → smooth crossfade
 */
class CompositingBlendShader
{
public:
    CompositingBlendShader() = default;
    CompositingBlendShader(const CompositingBlendShader&) = delete;
    CompositingBlendShader& operator=(const CompositingBlendShader&) = delete;

    // Owners call Release() while the GL context is still current (see
    // destruct() in projectM_emscripten.cpp); by then this is a no-op. It is
    // only a backstop for a host freed without going through destruct().
    ~CompositingBlendShader()
    {
        Release();
    }

    //! Compiles the program and uploads the fullscreen quad; safe to call again (releases first).
    bool Init();

#ifdef PROJECTM_WEBGPU
    //! What Draw() draws into on a device without a default framebuffer.
    void SetCanvas(RenderDevice::RenderTargetHandle canvas)
    {
        m_canvas = canvas;
    }
#endif

    //! Blends texA and texB (texB invalid: texA alone) into the default framebuffer.
    void Draw(RenderDevice::TextureHandle texA, RenderDevice::TextureHandle texB, RenderDevice::FilterMode filter, float blend, int width, int height,
              bool dither = false, bool transparencyMode = false, float transparencyThreshold = 0.01f);

    bool IsInitialized() const
    {
        return m_initialized;
    }

    //! Deletes the GPU objects; must run with the creating context current. Idempotent.
    void Release();

private:
    bool m_initialized = false;
#ifdef PROJECTM_WEBGPU
    RenderDevice::RenderTargetHandle m_canvas;
#endif
    std::unique_ptr<libprojectM::Renderer::Shader> m_program;
    static constexpr uint8_t kPositionLocation = 0; //!< aPosition's layout(location).
    static constexpr int kTexAUnit = 0;
    static constexpr int kTexBUnit = 1;
    std::unique_ptr<libprojectM::Renderer::VertexBuffer<libprojectM::Renderer::Point>> m_vbo;
    std::unique_ptr<libprojectM::Renderer::VertexInput> m_vertexInput; //!< Reads m_vbo: declared after it, released before it.
    std::unique_ptr<libprojectM::Renderer::Sampler> m_linearSampler;
    std::unique_ptr<libprojectM::Renderer::Sampler> m_nearestSampler;
    //! The _pm_compositor block's ring: its own, as it draws outside the engine on this host's context.
    libprojectM::Renderer::UniformBlockWriter m_uniforms;
};

// The dual-FBO manager and compositing shader are per-instance state: each
// engine owns its own pair as members of WasmHost (see WasmHost.hpp). TUs reach
// the active host's instances via `auto& g_dualFbo = H.dualFbo;` aliases, so the
// class definitions above stay shared here while the instances are no longer
// process-global.
