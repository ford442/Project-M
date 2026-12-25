// WasmDualFbo.cpp
//
// Dual ping-pong FBO lifecycle and preset-crossfade transition controller.
// Owns the shared g_dualFbo / g_compositorShader instances and the transition
// timeline state. Exposes the dual_fbo_* and transition_* EMSCRIPTEN_KEEPALIVE
// C exports that JavaScript drives during a preset crossfade.
#include "WasmHost.hpp"
#include "WasmLog.hpp"

// =============================================================================
// DualPingPongFramebuffer, CompositingBlendShader and the between-pipelines
// reset, declared in WasmGraphics.hpp.
// =============================================================================

/**
 * @brief Picks the FBO colour format from the context's float support.
 *
 * Selection, from the extensions the context probed once at creation
 * (WasmContextCaps):
 *   RGBA16F – default whenever it is renderable: WebGL 2 plus either
 *             EXT_color_buffer_float or EXT_color_buffer_half_float. Always
 *             filterable in WebGL 2.
 *   RGBA32F – only when the host asks for it (fboPrecision "high") and
 *             EXT_color_buffer_float is present. Linear filtering needs
 *             OES_texture_float_linear; without it the textures are sampled
 *             GL_NEAREST (a linear filter would leave them incomplete, which
 *             samples as black).
 *   RGBA8   – last resort, or forced with fboPrecision "byte"; shaders must
 *             clamp output to [0,1]. Also where a float format ends up when a
 *             framebuffer with it turns out incomplete (CreateFBO()).
 *
 * Call once after the WebGL context has been created and before any FBO
 * allocation.
 *
 * @param caps What the context offers, probed (and enabled) once when it was
 *        created; this class enables no extensions itself.
 * @param precisionMode The preferred format, as an FboFloatFormat value
 *        (set_context_config()'s fboPrecision).
 */
void DualPingPongFramebuffer::DetectFormat(const WasmContextCaps& caps, int precisionMode)
{
    m_filter = RenderDevice::FilterMode::Linear;
    if (precisionMode == static_cast<int>(FboFloatFormat::RGBA8))
    {
        m_format = FboFloatFormat::RGBA8;
        WASM_LOG_WARN("DualFBO: Forced GL_RGBA8 (fboPrecision=byte); output is dithered/clamped.");
        return;
    }
    // In WebGL 2, EXT_color_buffer_float makes both RGBA16F and RGBA32F
    // renderable; EXT_color_buffer_half_float covers RGBA16F alone.
    const bool halfRenderable = caps.floatColorBuffer || caps.halfFloatColorBuffer;

    if (precisionMode == static_cast<int>(FboFloatFormat::RGBA32F) && caps.floatColorBuffer)
    {
        m_format = FboFloatFormat::RGBA32F;
        // RGBA32F is not filterable in core WebGL 2. A GL_LINEAR sampler on
        // it without this extension makes the texture incomplete, and an
        // incomplete texture samples as black. The compositor draws the
        // FBOs 1:1 onto the canvas, so GL_NEAREST loses nothing there.
        if (!caps.floatLinear)
        {
            m_filter = RenderDevice::FilterMode::Nearest;
            WASM_LOG_INFO("DualFBO: Using GL_RGBA32F float textures (high-precision opt-in), GL_NEAREST: OES_texture_float_linear unavailable.");
        }
        else
        {
            WASM_LOG_INFO("DualFBO: Using GL_RGBA32F float textures (high-precision opt-in).");
        }
    }
    else if (halfRenderable)
    {
        m_format = FboFloatFormat::RGBA16F;
        WASM_LOG_INFO("DualFBO: Using GL_RGBA16F half-float textures (default).");
    }
    else
    {
        m_format = FboFloatFormat::RGBA8;
        WASM_LOG_WARN("DualFBO: Float textures unavailable, falling back to GL_RGBA8 (degraded mode).");
        WASM_LOG_WARN("DualFBO: transitions crossfade at 8 bits (dithered/clamped in CompositingBlendShader).");
        WASM_LOG_WARN("DualFBO: Host page can query this via Module._dual_fbo_get_format() (2 == RGBA8).");
    }
}

/**
 * @brief Allocates the Preset A ping-pong FBO pair.
 *
 * Called on demand from dual_fbo_begin_transition(), never eagerly from
 * start_render() – see the lazy-allocation rationale in docs/PERFORMANCE.md.
 * Requires that the WebGL context is ready and DetectFormat() has been
 * invoked. Safe to call again after a Resize() – dimensions are updated but
 * no re-allocation occurs.
 *
 * @param width  Framebuffer width in pixels.
 * @param height Framebuffer height in pixels.
 * @return true on success, false if FBO creation failed.
 */
bool DualPingPongFramebuffer::AllocatePresetA(int width, int height)
{
    if (m_presetAAllocated)
    {
        Resize(width, height);
        return true;
    }

    m_width = width;
    m_height = height;

    if (!CreateFBOWithFallback(kARead, width, height) || !CreateFBOWithFallback(kAWrite, width, height))
    {
        ReleaseFBO(kARead);
        ReleaseFBO(kAWrite);
        WASM_LOG_ERROR("DualFBO: Failed to allocate Preset A FBOs.");
        return false;
    }

    m_presetAAllocated = true;
    WASM_LOG_INFO("DualFBO: Preset A FBOs allocated (%dx%d).", width, height);
    return true;
}

/**
 * @brief Lazily allocates the Preset B ping-pong FBO pair.
 *
 * Call when a transition is initiated. Does nothing if Preset B is already
 * allocated.
 *
 * @param width  Framebuffer width in pixels.
 * @param height Framebuffer height in pixels.
 * @return true on success, false if FBO creation failed.
 */
bool DualPingPongFramebuffer::AllocatePresetB(int width, int height)
{
    if (m_presetBAllocated)
    {
        return true;
    }

    if (!CreateFBOWithFallback(kBRead, width, height) || !CreateFBOWithFallback(kBWrite, width, height))
    {
        ReleaseFBO(kBRead);
        ReleaseFBO(kBWrite);
        WASM_LOG_ERROR("DualFBO: Failed to allocate Preset B FBOs.");
        return false;
    }

    m_presetBAllocated = true;
    WASM_LOG_INFO("DualFBO: Preset B FBOs allocated (%dx%d).", width, height);
    return true;
}

/**
 * @brief Releases the Preset B FBOs without affecting Preset A.
 *
 * Call when a transition is cancelled or after PromoteBtoA() has
 * transferred ownership.
 */
void DualPingPongFramebuffer::ReleasePresetB()
{
    if (!m_presetBAllocated)
    {
        return;
    }
    ReleaseFBO(kBRead);
    ReleaseFBO(kBWrite);
    m_presetBAllocated = false;
    WASM_LOG_INFO("DualFBO: Preset B FBOs released.");
}

/**
 * @brief Releases the Preset A FBOs without affecting Preset B.
 *
 * Preset A is pure crossfade scratch: steady-state playback renders straight
 * to the default framebuffer (see ShouldUseDualFboCompositor()), so between
 * transitions nothing samples these surfaces and they can be reclaimed.
 * Width()/Height() are deliberately preserved so a later
 * dual_fbo_begin_transition() can re-allocate at the right size.
 */
void DualPingPongFramebuffer::ReleasePresetA()
{
    if (!m_presetAAllocated)
    {
        return;
    }
    ReleaseFBO(kARead);
    ReleaseFBO(kAWrite);
    m_presetAAllocated = false;
    WASM_LOG_INFO("DualFBO: Preset A FBOs released.");
}

/**
 * @brief Releases all allocated FBOs. Called automatically by the destructor.
 */
void DualPingPongFramebuffer::ReleaseAll()
{
    ReleasePresetB();
    ReleasePresetA();
}

/**
 * @brief Promotes Preset B's FBOs into the Preset A slots after a transition completes.
 *
 * Old Preset A FBOs are deleted; Preset B's FBOs take their place.
 * After this call Preset B is no longer allocated and Preset A holds the
 * former Preset B resources.
 */
void DualPingPongFramebuffer::PromoteBtoA()
{
    if (!m_presetBAllocated)
    {
        return;
    }

    // Release old Preset A resources.
    if (m_presetAAllocated)
    {
        ReleaseFBO(kARead);
        ReleaseFBO(kAWrite);
    }

    // Move Preset B into Preset A slots (transfer ownership).
    m_fbos[kARead] = m_fbos[kBRead];
    m_fbos[kAWrite] = m_fbos[kBWrite];
    m_textures[kARead] = m_textures[kBRead];
    m_textures[kAWrite] = m_textures[kBWrite];

    // Clear Preset B slots (ownership transferred; do not delete).
    m_fbos[kBRead] = {};
    m_fbos[kBWrite] = {};
    m_textures[kBRead] = {};
    m_textures[kBWrite] = {};

    m_presetAAllocated = true;
    m_presetBAllocated = false;
    WASM_LOG_INFO("DualFBO: Preset B promoted to Preset A.");
}

/**
 * @brief Swaps the Read/Write FBOs for Preset A (ping-pong).
 *
 * Call once per frame while Preset A is rendering so that the previous
 * frame's output becomes the new frame's history texture.
 */
void DualPingPongFramebuffer::SwapPresetA()
{
    std::swap(m_fbos[kARead], m_fbos[kAWrite]);
    std::swap(m_textures[kARead], m_textures[kAWrite]);
}

/**
 * @brief Swaps the Read/Write FBOs for Preset B (ping-pong).
 *
 * Call once per frame during a transition.
 */
void DualPingPongFramebuffer::SwapPresetB()
{
    std::swap(m_fbos[kBRead], m_fbos[kBWrite]);
    std::swap(m_textures[kBRead], m_textures[kBWrite]);
}

/**
 * @brief Resizes all allocated FBOs to new dimensions.
 *
 * Recreates all textures at the new size; existing framebuffer contents
 * are lost. The FBO handles themselves are reused.
 *
 * @param width  New framebuffer width in pixels.
 * @param height New framebuffer height in pixels.
 */
void DualPingPongFramebuffer::Resize(int width, int height)
{
    if (width == m_width && height == m_height)
    {
        return;
    }

    m_width = width;
    m_height = height;

    if (m_presetAAllocated)
    {
        ResizeFBOTexture(kARead, width, height);
        ResizeFBOTexture(kAWrite, width, height);
    }
    if (m_presetBAllocated)
    {
        ResizeFBOTexture(kBRead, width, height);
        ResizeFBOTexture(kBWrite, width, height);
    }

    WASM_LOG_INFO("DualFBO: Resized to %dx%d.", width, height);
}

//! The texture description for the detected float format.
RenderDevice::TextureDesc DualPingPongFramebuffer::GetTextureDesc(int width, int height) const
{
    RenderDevice::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    switch (m_format)
    {
        case FboFloatFormat::RGBA32F:
            desc.format = RenderDevice::TextureFormat::RGBA32F;
            break;
        case FboFloatFormat::RGBA16F:
            desc.format = RenderDevice::TextureFormat::RGBA16F;
            break;
        case FboFloatFormat::RGBA8:
            desc.format = RenderDevice::TextureFormat::RGBA8;
            break;
        default:
            WASM_LOG_ERROR("DualFBO: Unknown FboFloatFormat; falling back to GL_RGBA8.");
            desc.format = RenderDevice::TextureFormat::RGBA8;
            break;
    }
    // The filter DetectFormat() chose, edge clamp.
    desc.sampling = RenderDevice::TextureSampling{m_filter, RenderDevice::WrapMode::ClampToEdge};
    return desc;
}

/**
 * @brief Creates a single FBO with a colour texture attachment at the given slot.
 *
 * @param index  Slot index (kARead, kAWrite, kBRead, or kBWrite).
 * @param width  Texture width in pixels.
 * @param height Texture height in pixels.
 * @return true on success; false if the framebuffer status check failed.
 */
bool DualPingPongFramebuffer::CreateFBO(int index, int width, int height)
{
    auto& device = RenderDevice::Current();

    m_textures[index] = device.CreateTexture(GetTextureDesc(width, height), nullptr);

    m_fbos[index] = device.CreateRenderTarget(RenderDevice::RenderTargetDesc::Color(m_textures[index], "dual FBO"));
    const auto status = device.ValidateRenderTarget(m_fbos[index]);

    if (!status.complete)
    {
        WASM_LOG_ERROR("DualFBO: Framebuffer slot %d incomplete (status=0x%x).",
                       index, status.code);
        device.DestroyTexture(m_textures[index]);
        device.DestroyRenderTarget(m_fbos[index]);
        m_textures[index] = {};
        m_fbos[index] = {};
        return false;
    }

    return true;
}

/**
 * @brief CreateFBO(), and if a float format turns out not to be renderable
 *        after all, CreateFBO() again in GL_RGBA8.
 *
 * DetectFormat() only knows which extensions the context reported; a driver
 * can still refuse the framebuffer (GL_FRAMEBUFFER_UNSUPPORTED). Rather than
 * lose the transition, the manager switches to RGBA8 for good: slots that
 * already hold float textures are re-specified in RGBA8 too, so the pairs
 * stay alike, and the compositor dithers from here on (it reads GetFormat()
 * every frame; so does get_context_snapshot()).
 */
bool DualPingPongFramebuffer::CreateFBOWithFallback(int index, int width, int height)
{
    if (CreateFBO(index, width, height))
    {
        return true;
    }
    if (m_format == FboFloatFormat::RGBA8)
    {
        return false;
    }
    WASM_LOG_WARN("DualFBO: %s framebuffer incomplete; falling back to GL_RGBA8 (dithered).",
                  m_format == FboFloatFormat::RGBA32F ? "GL_RGBA32F" : "GL_RGBA16F");
    m_format = FboFloatFormat::RGBA8;
    m_filter = RenderDevice::FilterMode::Linear;
    for (int slot = 0; slot < 4; ++slot)
    {
        ResizeFBOTexture(slot, m_width, m_height);
    }
    return CreateFBO(index, width, height);
}

/**
 * @brief Deletes the FBO and its texture at the given slot and resets handles to 0.
 */
void DualPingPongFramebuffer::ReleaseFBO(int index)
{
    auto& device = RenderDevice::Current();
    device.DestroyRenderTarget(m_fbos[index]);
    m_fbos[index] = {};
    device.DestroyTexture(m_textures[index]);
    m_textures[index] = {};
}

/**
 * @brief Reallocates the colour texture for a slot at new dimensions.
 *
 * The FBO handle itself is reused; only the texture storage is replaced
 * and re-attached.
 */
void DualPingPongFramebuffer::ResizeFBOTexture(int index, int width, int height)
{
    if (!m_textures[index].Valid())
    {
        return;
    }
    auto& device = RenderDevice::Current();
    device.UpdateTexture(m_textures[index], GetTextureDesc(width, height), nullptr);

    // The render target holds the same texture, now with new storage.
    device.UpdateRenderTarget(m_fbos[index], RenderDevice::RenderTargetDesc::Color(m_textures[index], "dual FBO"));
}

/**
 * @brief Compiles shaders, links program, and uploads the fullscreen quad geometry.
 *
 * Safe to call again (start_render() runs once per render start): the
 * previous program, vertex input, buffer and samplers are released first rather than leaked.
 *
 * @return true on success; false if compiling or linking failed (program stays uninitialised).
 */
bool CompositingBlendShader::Init()
{
    Release();

    // Sources and the alpha contract: WasmCompositorShader.hpp.
    auto program = std::make_unique<libprojectM::Renderer::Shader>();
    try
    {
        program->CompileProgram(kCompositorVertexShader, kCompositorFragmentShader,
                                RenderDevice::BindGroupLayoutDesc{}.AddTexture("uTexA", kTexAUnit).AddTexture("uTexB", kTexBUnit));
    }
    catch (const libprojectM::Renderer::ShaderException& ex)
    {
        WASM_LOG_ERROR("CompositingBlendShader: %s", ex.message().c_str());
        return false;
    }
    m_program = std::move(program);

    // Fullscreen triangle-strip quad in NDC (CCW winding):
    //   (-1,-1)  (1,-1)  (-1,1)  (1,1)
    m_vbo = std::make_unique<libprojectM::Renderer::VertexBuffer<libprojectM::Renderer::Point>>(
        libprojectM::Renderer::VertexBufferUsage::StaticDraw);
    m_vbo->Set({{-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}});
    m_vbo->Update();
    RenderDevice::VertexInputDesc input;
    input.vertexBuffers[kPositionLocation] = m_vbo->Handle();
    m_vertexInput = std::make_unique<libprojectM::Renderer::VertexInput>();
    m_vertexInput->Set(input);

    // The dual-FBO textures clamp; their filter depends on the format (DualFboManager::GetFilter()).
    m_linearSampler = std::make_unique<libprojectM::Renderer::Sampler>(RenderDevice::WrapMode::ClampToEdge, RenderDevice::FilterMode::Linear);
    m_nearestSampler = std::make_unique<libprojectM::Renderer::Sampler>(RenderDevice::WrapMode::ClampToEdge, RenderDevice::FilterMode::Nearest);

    m_initialized = true;
    WASM_LOG_INFO("CompositingBlendShader: initialized successfully.");
    return true;
}

/**
 * @brief Blends texA and texB into the default framebuffer (screen).
 *
 * @param texA   Preset A Read texture.
 * @param texB   Preset B Read texture; pass an invalid handle when no transition is active.
 * @param filter How both are sampled (DualFboManager::GetFilter()); they clamp.
 * @param blend  Mix factor: 0.0 = full A, 1.0 = full B.
 * @param width  Viewport width in pixels.
 * @param height Viewport height in pixels.
 * @param dither If true, applies an ordered dither + clamp to the output
 *               (use when the source textures are GL_RGBA8, see
 *               FboFloatFormat::RGBA8).
 */
void CompositingBlendShader::Draw(RenderDevice::TextureHandle texA, RenderDevice::TextureHandle texB, RenderDevice::FilterMode filter, float blend, int width, int height,
                                  bool dither, bool transparencyMode, float transparencyThreshold)
{
    if (!m_initialized || !m_program)
    {
        return;
    }

    auto& commands = RenderDevice::Commands();

    // Render to the default framebuffer (browser canvas). GL_DITHER follows the shader's dither:
    // only the RGBA8 fallback's output gains from it.
    RenderDevice::RenderPassDesc pass{{}, RenderDevice::Rect{0, 0, width, height}};
    pass.dither = dither;
    pass.label = "compositor";
#ifdef PROJECTM_WEBGPU
    pass.target = m_canvas;
#endif
    commands.BeginRenderPass(pass);

    // No blending, no depth test or writes: the quad replaces the canvas.
    RenderDevice::PipelineDesc pipeline;
    pipeline.shader = m_program->Handle();
    pipeline.topology = RenderDevice::PrimitiveType::TriangleStrip;
    pipeline.vertexLayout.AddBuffer(kPositionLocation, 2, sizeof(libprojectM::Renderer::Point));
    pipeline.depthStencil.depthWrite = false;
    RenderDevice::SetPipeline(pipeline);

    // Fall back to texA when texB is invalid (no-transition blit).
    const auto sampler = (filter == RenderDevice::FilterMode::Nearest ? m_nearestSampler : m_linearSampler)->Handle();
    RenderDevice::BindGroupDesc textures;
    textures.AddTexture({kTexAUnit, RenderDevice::TextureTarget::Texture2D, texA, sampler});
    textures.AddTexture({kTexBUnit, RenderDevice::TextureTarget::Texture2D, texB.Valid() ? texB : texA, sampler});
    commands.SetBindGroup(textures, {});

    m_uniforms.Write(libprojectM::Renderer::CompositorUniforms{blend, dither ? 1.0f : 0.0f,
                                                               transparencyMode ? 1 : 0,
                                                               transparencyThreshold});

    commands.SetVertexInput(m_vertexInput->Handle());
    commands.Draw(0, 4);
    commands.EndRenderPass();
}

/**
 * @brief Deletes the program, vertex input, buffer, samplers and uniform ring and returns to the uninitialised state.
 *
 * Must run while the context that created them is current: GL object ids
 * are global to the Emscripten GL layer, so deleting a stale id under
 * another context raises GL_INVALID_OPERATION there. Idempotent.
 */
void CompositingBlendShader::Release()
{
    m_program.reset();
    m_vertexInput.reset();
    m_vbo.reset();
    m_linearSampler.reset();
    m_nearestSampler.reset();
    m_uniforms = {};
    m_initialized = false;
}

/**
 * @brief Forcefully resets blend, texture, and FBO state between two
 *        preset pipeline phases.
 *
 * Call after finishing Preset A's draw and before starting Preset B's draw to
 * prevent Preset A's additive blend/texture state from contaminating Preset B.
 *
 * Resets:
 *   - Pipeline state to GL's defaults (blending off with One, Zero; depth writes on; no culling)
 *   - The texture units and samplers projectM's draws used, unbound (IGlInterop::ResetPipelineState())
 *   - FBO unbound (default framebuffer)
 */
void reset_render_state_between_pipelines()
{
    auto* gl = RenderDevice::Current().GlInterop();
    if (gl == nullptr)
    {
        return;
    }

    // Blending off (one, zero), depth writes on, nothing culled, and the texture units and
    // samplers the last draws bound left empty.
    gl->ResetPipelineState();

    // Unbind any FBO (render to default framebuffer).
    gl->BindRenderTarget(RenderDevice::TargetBinding::ReadDraw, {});
}

// =============================================================================
// Per-instance host state (#168 Phase B).
//
// The dual-FBO manager, compositing shader, and the transition/idle-release
// timeline were process-global (one blend in flight per Module). They are now
// members of each WasmHost (see WasmHost.hpp), so each engine crossfades
// independently. Every export below is handed its host by the barrier; the
// former global names are bound to that host's members as local references.
//
// Defaults that used to live on the global initialisers (transitionDuration =
// 3 s, dualFboIdleReleaseSec = 5 s, etc.) now live on the WasmHost member
// initialisers.
// =============================================================================
// Idle release policy for the Preset A pair lives on WasmHost
// (dualFboIdleReleaseSec, default 5 s). Preset A is crossfade scratch only:
// between transitions render_frame() takes the direct-to-canvas path and never
// samples it. Holding the pair resident for a whole session costs ~14 MB at
// 1280x720 RGBA16F (~31 MB at 1920x1080) of VRAM that nothing reads.
// render_frame() reclaims it once that many seconds have passed since the last
// transition ended.
//
//   > 0  release after that many idle seconds (default)
//   == 0 release on the first idle frame after a transition
//   <  0 never release; keep the pair resident once allocated

// =============================================================================
// Phase 2 + Phase 3: Dual ping-pong FBO lifecycle C API (EMSCRIPTEN_KEEPALIVE exports)
//
// These functions are the public interface for JavaScript / the transition
// layer to drive the dual FBO system:
//
//   dual_fbo_begin_transition()  – lazily allocate Preset A/B FBOs (call once)
//   dual_fbo_end_transition()    – promote Preset B → Preset A (transition done)
//   dual_fbo_cancel_transition() – release Preset B FBOs without promoting
//   dual_fbo_swap_preset_a()     – ping-pong Preset A Read/Write each frame
//   dual_fbo_swap_preset_b()     – ping-pong Preset B Read/Write each frame
//   dual_fbo_get_a_read_fbo()    – FBO ID to bind as render target (Preset A)
//   dual_fbo_get_a_read_tex()    – texture ID to sample as history (Preset A)
//   dual_fbo_get_b_write_fbo()   – FBO ID to bind as render target (Preset B)
//   dual_fbo_get_b_read_tex()    – texture ID to sample as history (Preset B)
//   dual_fbo_is_preset_b_allocated() – query whether transition is active
//   dual_fbo_get_format()        – 0=RGBA16F, 1=RGBA32F, 2=RGBA8 (FboFloatFormat)
//
// Phase 3 isolated render helpers (save/restore full GL state):
//   dual_fbo_render_preset_a()   – render Preset A into A_Write FBO w/ state guard
//   dual_fbo_render_preset_b()   – force-reset GL, render Preset B into B_Write FBO
// =============================================================================
namespace WasmApi {

/**
 * @brief Lazily allocates both ping-pong FBO pairs to start a transition.
 *
 * Neither pair is allocated at startup, so on a cold start this call brings up
 * Preset A *and* Preset B. Dimensions come from the viewport recorded by
 * start_render() via DualPingPongFramebuffer::Resize(), which is why that call
 * must have run first — hence the w/h guard below.
 *
 * The host must treat a @c false return as "not ready yet" and retry on a later
 * frame rather than starting the blend: transition_start() without both pairs
 * live degrades the crossfade into a hard cut.
 *
 * Safe to call when a transition is already active (no-op in that case).
 *
 * @return true when both Preset A and Preset B pairs are allocated.
 */
bool dual_fbo_begin_transition(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    int w = g_dualFbo.Width();
    int h = g_dualFbo.Height();
    if (w <= 0 || h <= 0)
    {
        WASM_LOG_ERROR("DualFBO: Cannot begin transition – viewport size unknown (start_render() has not run).");
        return false;
    }

    // Remember whether this call is what brought Preset A up, so a Preset B
    // failure below can unwind it instead of leaving a resident pair that
    // nothing will ever sample.
    const bool allocatedAHere = !g_dualFbo.IsPresetAAllocated();
    if (allocatedAHere && !g_dualFbo.AllocatePresetA(w, h))
    {
        WASM_LOG_ERROR("DualFBO: Failed to lazily allocate Preset A FBOs.");
        return false;
    }

    if (!g_dualFbo.AllocatePresetB(w, h))
    {
        if (allocatedAHere)
        {
            g_dualFbo.ReleasePresetA();
        }
        return false;
    }
    return true;
}

/**
 * @brief Completes a transition by promoting Preset B's FBOs into Preset A.
 *
 * Old Preset A resources are freed; Preset B's resources become the new
 * Preset A. After this call Preset B is no longer allocated.
 */
void dual_fbo_end_transition(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    auto& g_transitionEndTime = H.transitionEndTime;
    g_dualFbo.PromoteBtoA();
    // Preset A is idle again from here; render_frame() reclaims it once the
    // grace period set by dual_fbo_set_idle_release_seconds() elapses.
    g_transitionEndTime = WasmNow(H);
}

/**
 * @brief Cancels an in-progress transition and releases Preset B FBOs.
 *
 * Also the abandon path for a transition that was allocated but never armed
 * (host gave up waiting for the incoming preset's shaders). Starts the Preset A
 * idle clock so the pair this transition brought up does not stay resident for
 * the rest of the session.
 */
void dual_fbo_cancel_transition(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    auto& g_transitionEndTime = H.transitionEndTime;
    g_dualFbo.ReleasePresetB();
    g_transitionEndTime = WasmNow(H);
}

/**
 * @brief Swaps Preset A's Read/Write FBOs (call once per rendered frame).
 *
 * After the swap the former Write texture becomes the Read (history) texture
 * for the next frame, implementing the ping-pong feedback loop.
 */
void dual_fbo_swap_preset_a(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    g_dualFbo.SwapPresetA();
}

/**
 * @brief Swaps Preset B's Read/Write FBOs (call once per rendered frame during a transition).
 */
void dual_fbo_swap_preset_b(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    g_dualFbo.SwapPresetB();
}

// ---- Accessor functions (return raw OpenGL / WebGL handles) ----------------

/** @brief Returns the Preset A Read FBO ID (bind as render target). */
uint32_t dual_fbo_get_a_read_fbo(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetAReadFBO().id;
}

/** @brief Returns the Preset A Write FBO ID. */
uint32_t dual_fbo_get_a_write_fbo(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetAWriteFBO().id;
}

/** @brief Returns the Preset A Read texture ID (sample as history/feedback). */
uint32_t dual_fbo_get_a_read_tex(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetAReadTex().id;
}

/** @brief Returns the Preset A Write texture ID. */
uint32_t dual_fbo_get_a_write_tex(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetAWriteTex().id;
}

/** @brief Returns the Preset B Read FBO ID (bind as render target). */
uint32_t dual_fbo_get_b_read_fbo(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetBReadFBO().id;
}

/** @brief Returns the Preset B Write FBO ID. */
uint32_t dual_fbo_get_b_write_fbo(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetBWriteFBO().id;
}

/** @brief Returns the Preset B Read texture ID (sample as history/feedback). */
uint32_t dual_fbo_get_b_read_tex(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetBReadTex().id;
}

/** @brief Returns the Preset B Write texture ID. */
uint32_t dual_fbo_get_b_write_tex(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.GetBWriteTex().id;
}

/**
 * @brief Returns true if the Preset B FBOs are currently allocated
 *        (i.e., a transition is in progress).
 */
bool dual_fbo_is_preset_b_allocated(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.IsPresetBAllocated();
}

/**
 * @brief Returns true if the Preset A FBOs are currently allocated.
 *
 * False at startup and again after the idle grace period following a
 * transition — the pair is crossfade scratch, not a steady-state render target.
 * The host must confirm this (alongside dual_fbo_is_preset_b_allocated()) before
 * calling transition_start(), or the blend silently degrades to a hard cut.
 */
bool dual_fbo_is_preset_a_allocated(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return g_dualFbo.IsPresetAAllocated();
}

/**
 * @brief Sets how long the Preset A pair may sit idle before being reclaimed.
 *
 * @param seconds  > 0 release after that many idle seconds; 0 release on the
 *                 first idle frame; < 0 keep the pair resident once allocated.
 */
void dual_fbo_set_idle_release_seconds(WasmHost& H, float seconds)
{
    auto& g_dualFboIdleReleaseSec = H.dualFboIdleReleaseSec;
    g_dualFboIdleReleaseSec = seconds;
    WASM_LOG_INFO("DualFBO: Preset A idle release set to %.2f s.",
                  static_cast<double>(seconds));
}

/**
 * @brief Returns the configured Preset A idle-release threshold in seconds.
 */
float dual_fbo_get_idle_release_seconds(WasmHost& H)
{
    auto& g_dualFboIdleReleaseSec = H.dualFboIdleReleaseSec;
    return g_dualFboIdleReleaseSec;
}

/**
 * @brief Phase 4: Returns true when the incoming preset's shaders have been
 *        compiled and linked successfully.
 *
 * JavaScript must poll this function and confirm it returns @c true before
 * calling @c dual_fbo_begin_transition() to start the visual blend.  This
 * ensures the transition compositing never samples an incompletely linked
 * shader program.
 *
 * The flag is set to @c false at the start of every @c load_preset_file() call
 * and to @c true once the projectm-playlist preset-switched callback fires
 * (which runs only after @c GL_LINK_STATUS == GL_TRUE has been confirmed
 * inside @c Shader::CompileProgram).
 *
 * @return @c true  – the new preset is fully compiled; safe to begin blending.
 * @return @c false – preset loading is still in progress; do NOT start blend.
 */
bool dual_fbo_is_preset_b_ready(WasmHost& H)
{
    auto& g_presetBReady = H.presetBReady;
    return g_presetBReady;
}

/**
 * @brief Returns the active FBO colour format as an integer.
 *
 * Values (FboFloatFormat — the same numbering set_context_config() takes for
 * its fboPrecision preference):
 *   0 = RGBA16F (GL_RGBA16F, 16-bit half-float)
 *   1 = RGBA32F (GL_RGBA32F, 32-bit float)
 *   2 = RGBA8   (GL_RGBA8, 8-bit normalized – shaders should clamp output)
 */
int dual_fbo_get_format(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    return static_cast<int>(g_dualFbo.GetFormat());
}

// ---- Phase 3: isolated render helpers --------------------------------------

/**
 * @brief Renders the current projectM frame for Preset A with full GL state
 *        save/restore isolation.
 *
 * Binds Preset A's Write FBO before rendering so that projectM's output is
 * captured into the dual FBO system. Saves all relevant GL state before the
 * render call and restores it afterward to prevent leakage into subsequent
 * pipeline phases or into the browser's WebGL layer.
 *
 * After this call, swap Preset A's ping-pong FBOs with dual_fbo_swap_preset_a().
 */
void dual_fbo_render_preset_a(WasmHost& H)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_dualFbo = H.dualFbo;
    if (!pm || !g_dualFbo.IsPresetAAllocated())
    {
        WASM_LOG_ERROR("dual_fbo_render_preset_a: not ready (pm=%p, presetAAllocated=%d)",
                       static_cast<void*>(pm), static_cast<int>(g_dualFbo.IsPresetAAllocated()));
        return;
    }
    RenderStateGuard guard(H.glBaseline ? &*H.glBaseline : nullptr);
    projectm_opengl_render_frame_fbo(pm, g_dualFbo.GetAWriteFBO().id);
}

/**
 * @brief Renders the current projectM frame for Preset B with full GL state
 *        save/restore isolation.
 *
 * Must be called after dual_fbo_render_preset_a() during a transition frame.
 * Before rendering, reset_render_state_between_pipelines() is called to eliminate
 * any additive blend or texture state left by Preset A's draw – this prevents
 * the "white screen" / additive bleed artefacts.
 *
 * After this call, swap Preset B's ping-pong FBOs with dual_fbo_swap_preset_b().
 */
void dual_fbo_render_preset_b(WasmHost& H)
{
    auto& pm = H.appData.projectm_engine;
    auto& g_dualFbo = H.dualFbo;
    if (!pm || !g_dualFbo.IsPresetBAllocated())
    {
        WASM_LOG_ERROR("dual_fbo_render_preset_b: not ready (pm=%p, presetBAllocated=%d)",
                       static_cast<void*>(pm), static_cast<int>(g_dualFbo.IsPresetBAllocated()));
        return;
    }
    // Force-reset GL state left by Preset A's draw before entering Preset B's pipeline.
    reset_render_state_between_pipelines();
    RenderStateGuard guard(H.glBaseline ? &*H.glBaseline : nullptr);
    projectm_opengl_render_frame_fbo(pm, g_dualFbo.GetBWriteFBO().id);
}

} // namespace WasmApi

// =============================================================================
// Phase 5: Transition Controller C API
//
// Public C functions that JavaScript calls to drive the blend timeline.
//
//   transition_start()           – start the blend (requires dual_fbo_begin_transition()
//                                  to have been called first and at least one Preset B frame
//                                  to have been rendered to warm up the pipeline)
//   transition_cancel()          – abort an in-progress transition; resets to Preset A
//   transition_is_active()       – returns true while a blend is in progress
//   transition_get_blend()       – returns the current uBlend value in [0.0, 1.0]
//   transition_set_duration()    – set crossfade duration in seconds (0 = hard cut)
//   transition_get_duration()    – return the current crossfade duration
// =============================================================================
namespace WasmApi {

/**
 * @brief Starts the visual crossfade blend from Preset A to Preset B.
 *
 * Prerequisites before calling this function:
 *   1. dual_fbo_begin_transition() must have been called (Preset B FBOs allocated).
 *   2. dual_fbo_is_preset_b_ready() must return true (shaders compiled).
 *   3. At least one Preset B frame should have been rendered to warm up the pipeline.
 *
 * If transition duration is 0, an immediate hard cut is performed.
 */
void transition_start(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    auto& g_compositorShader = H.compositorShader;
    auto& g_transitionDuration = H.transitionDuration;
    auto& g_transitionActive = H.transitionActive;
    auto& g_transitionBlend = H.transitionBlend;
    auto& g_transitionStartTime = H.transitionStartTime;
    auto& g_transitionEndTime = H.transitionEndTime;
    auto& g_presetBReady = H.presetBReady;
    if (!g_dualFbo.IsPresetAAllocated() || !g_dualFbo.IsPresetBAllocated())
    {
        WASM_LOG_ERROR("transition_start: dual FBOs not allocated (A=%d, B=%d) – call dual_fbo_begin_transition() first.",
                       static_cast<int>(g_dualFbo.IsPresetAAllocated()),
                       static_cast<int>(g_dualFbo.IsPresetBAllocated()));
        return;
    }
    if (!g_compositorShader.IsInitialized())
    {
        // ShouldUseDualFboCompositor() would reject every frame, so arming the
        // blend here would wedge g_transitionActive at true forever: the blend
        // timer only advances inside the compositor branch of render_frame(),
        // so B would never be promoted and both pairs would stay resident for
        // the rest of the session. Fall back to an explicit hard cut instead.
        WASM_LOG_WARN("transition_start: compositor unavailable – hard-cutting to Preset B.");
        g_dualFbo.PromoteBtoA();
        g_transitionBlend = 0.0f;
        g_transitionActive = false;
        g_presetBReady = false;
        g_transitionEndTime = WasmNow(H);
        return;
    }
    g_transitionBlend = 0.0f;
    g_transitionStartTime = WasmNow(H); // milliseconds
    g_transitionActive = true;
    // transition_set_duration_beats() is resolved against the tempo now, once: a
    // tempo change mid-crossfade must not make the blend jump.
    H.activeTransitionDuration = ResolveTransitionDuration(H);
    WASM_LOG_INFO("Phase5: Transition started (duration=%.2f s, configured %.2f s).",
                  static_cast<double>(H.activeTransitionDuration), static_cast<double>(g_transitionDuration));
}

/**
 * @brief Cancels an in-progress transition and releases Preset B's FBOs.
 *
 * After this call Preset A continues rendering as normal and the blend
 * value is reset to 0.0.
 */
void transition_cancel(WasmHost& H)
{
    auto& g_dualFbo = H.dualFbo;
    auto& g_transitionActive = H.transitionActive;
    auto& g_transitionBlend = H.transitionBlend;
    auto& g_transitionEndTime = H.transitionEndTime;
    auto& g_presetBReady = H.presetBReady;
    if (!g_transitionActive)
    {
        return;
    }
    g_transitionActive = false;
    g_transitionBlend = 0.0f;
    g_presetBReady = false;
    g_dualFbo.ReleasePresetB();
    // Start the Preset A idle clock here too – a cancelled transition leaves the
    // A pair allocated with nothing left to sample it.
    g_transitionEndTime = WasmNow(H);
    WASM_LOG_INFO("Phase5: Transition cancelled.");
}

/**
 * @brief Returns true while a crossfade blend is in progress.
 */
bool transition_is_active(WasmHost& H)
{
    auto& g_transitionActive = H.transitionActive;
    return g_transitionActive;
}

/**
 * @brief Returns the current blend value in the range [0.0, 1.0].
 *
 * 0.0 = 100 % Preset A, 1.0 = 100 % Preset B.
 */
float transition_get_blend(WasmHost& H)
{
    auto& g_transitionBlend = H.transitionBlend;
    return g_transitionBlend;
}

/**
 * @brief Sets the crossfade duration in seconds.
 *
 * Pass 0.0 to enable hard cuts (instant preset switch with no blend).
 *
 * @param seconds Duration of the blend in seconds (≥ 0).
 */
void transition_set_duration(WasmHost& H, float seconds)
{
    auto& g_transitionDuration = H.transitionDuration;
    g_transitionDuration = seconds >= 0.0f ? seconds : 0.0f;
    WASM_LOG_INFO("Phase5: Transition duration set to %.2f s.",
                  static_cast<double>(g_transitionDuration));
}

/**
 * @brief Returns the current crossfade duration in seconds.
 */
float transition_get_duration(WasmHost& H)
{
    auto& g_transitionDuration = H.transitionDuration;
    return g_transitionDuration;
}

} // namespace WasmApi
