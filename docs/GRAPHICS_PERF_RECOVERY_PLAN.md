# Graphics FPS Recovery Plan (Ping-Pong FBO → 60 FPS)

Living tracker for recovering steady-state framerate after dual ping-pong / Dual-FBO
work slowed WASM playback below 60 FPS, and for advancing WebGL2 (and evaluating
WebGPU) without regressing Milkdrop feedback quality.

Canonical discussion: GitHub epic
[#174 — Graphics FPS Recovery](https://github.com/ford442/Project-M/issues/174).
This file is the in-repo companion so the plan travels with the code.

> **Status banner (checked 2026-12-28 against the tree and the GitHub issues).** The long
> "Status (2026-09-13)" paragraph below is the history of this log, not the current state.
>
> - **Done.** Epic #174 and sub-issues #175 to #179 are closed as completed (2026-07-31 to
>   2026-08-14), and their code is in the tree. The deterministic capture path, the golden-image
>   gate and the frame-budget record/compare plumbing are in
>   ([`GRAPHICS_BENCHMARK_HARNESS.md`](GRAPHICS_BENCHMARK_HARNESS.md)). #227 is closed
>   (2026-09-18) with GPU per-pixel Phase 1 landed, and Phase 1.5 (#261, closed 2026-09-25) is
>   implemented ([`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md)).
> - **Open.** There is still **no hardware frame-time baseline**: the only record committed under
>   `benchmark-results/` is `"softwareGl": true` (SwiftShader), so "60 FPS recovered" is
>   unproven and the Y-flip stop rule in [Hardware capture
>   contract](#hardware-capture-contract) has no recorded outcome. #247 ("first hardware FPS
>   baseline") is closed on GitHub, but no hardware record is in the tree.
>   `graphics_perf_bench.yml` is manual-dispatch only because no self-hosted `gpu` runner is
>   registered. #429 (phase 0) plans a benchmark page anyone can run instead.
> - **Since built, although the log below still says "defer" or "not started".** The WGSL emitter
>   (Phase 2), the WebGPU render device (Phase 3) and the `?gpu=webgpu` bundle are in the tree:
>   [ADR 0002](adr/0002-wgsl-shader-path.md), [`RENDER_DEVICE.md`](RENDER_DEVICE.md) "The WebGPU
>   backend". Per-pixel equations in WebGPU compute (ADR phase E, #429) are not. #170 is closed.
> - **About this file.** It is a long log (over 900 lines). Other files point into it by name
>   (`scripts/compare_benchmark_results.mjs`, `tests/wasm-smoke/lib/frame-budget.mjs`,
>   `GRAPHICS_BENCHMARK_HARNESS.md` link to the "Hardware capture contract" anchor), so it is not
>   moved. The contract section could later be split into its own document, with those
>   references updated in the same change.

**Status (2026-09-13):** Plan + five sub-issues filed. #175 (format policy + lazy
allocation + helper fixups), #176 (pre-warp flip removed, `glBlitFramebuffer` for final
output) and #177 (blur renders straight into its destination textures) have landed
in-tree — #177's code has been in the tree since before this update (commit
`2ba6a84`), the GitHub issue just hadn't been closed/linked to a PR; the code-truth
findings in this document already reflected the landed state. **#178 (Governor v2) has
now landed in-tree** — see [§178 implementation notes](#178-implementation-notes-governor-v2)
and `docs/PERFORMANCE.md`'s "Adaptive quality governor (WASM, v2)" section. **#179's spike has
now landed in-tree** — see [§179 implementation notes](#179-implementation-notes-webgl2-advances-and-webgpu-spike-report)
for the WebGL2 outcomes and the **defer** decision on WebGPU.
**#227's later-on design and WGSL spike are now in-tree as docs** — see
[`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md) and [§227](#227-gpu-per-pixel-eval--wgsl-path-later-on-not-this-sprint)
below. (The #224 leftover that gated Phase 1, `FULL_ES3=0`, has since landed — see §A5.)
**No sub-issue has before/after benchmark JSON yet** — that requires a GPU and a
browser, and every code-truth finding here (including #178's) was reached by reading/
writing the tree, not by measuring. **The machinery for changing that has now landed**:
see [`GRAPHICS_BENCHMARK_HARNESS.md`](GRAPHICS_BENCHMARK_HARNESS.md) for the
deterministic capture path (pinned RNG, virtual clock, frame-exact audio, pumped
frames), the golden-image gate that runs on software GL on every PR, and the
frame-budget record that accumulates per commit under `benchmark-results/`. **The golden set has now been captured** (2026-09-12): 13 presets at frames 60
and 300 under ANGLE/SwiftShader, in `tests/wasm-smoke/golden/images/`, verified
byte-identical across two runs and verified to fail on an injected one-pixel
Y-offset in `CopyTexture::TryBlit()`. Capturing it required four fixes to the
harness and the WASM host — see "What the first capture cost" in
[`GRAPHICS_BENCHMARK_HARNESS.md`](GRAPHICS_BENCHMARK_HARNESS.md); until those
landed the capture either failed outright or rendered a crossfade on silence.

What is still outstanding is *perf data*: the first gateable baseline has to come
off a runner with a real GPU. The record/compare plumbing is exercised end to end
(`benchmark-results/<sha>.json`, relative p95 comparison, software-GL records
reported but never gating), but no number in this document has been measured on
hardware yet, so the caveat above still stands for every figure here.
The "verify first" step is now done against the tree — see
[Verified against the tree](#verified-against-the-tree-2026-07-31) before picking up
any sub-issue. Two results change the plan: the largest listed suspect is **already
fixed in code** (so #175's headline item is a deploy check, not a code change), and the
**HUD cannot rank the GPU suspects against each other**, which the diagnosis cheat
sheet below assumes it can.

Related (do not duplicate): [#173](https://github.com/ford442/Project-M/issues/173)
(ASYNCIFY / heap / OpenMP gates), [#80](https://github.com/ford442/Project-M/issues/80)
measurement harness, [#81](https://github.com/ford442/Project-M/issues/81) OffscreenCanvas
worker (opt-in).

---

## Goals

- Get **steady-state WASM playback back to ~60 FPS** on desktop Chrome at typical
  demo resolutions (document with `?benchmark=1`).
- Keep soft-cut **Dual-FBO transitions** without paying their cost every frame.
- Cut **mandatory fullscreen GPU copies** in the core Milkdrop ping-pong path.
- Extend the quality governor beyond mesh-only so fill-bound devices can hold FPS.
- Decide, with evidence, how far to push **WebGL2** vs when (if ever) to invest in
  **WebGPU**.

---

## Why we lost FPS (two ping-pong layers)

### Layer A — Core Milkdrop feedback (every platform, every frame)

`MilkdropPreset` owns a 2-surface FBO (`m_framebuffer{2}`). Each frame:

1. Bind previous → motion vectors  
2. **Fullscreen Y-flip** via `CopyTexture` → `mainTexture` for warp  
3. Bind current → warp mesh + blur + waves/shapes  
4. **Another Y-flip** (and sometimes a third) around composite  
5. `std::swap` current/previous  

This feedback ping-pong is **required** for Milkdrop warp. The tax is the extra
fullscreen shader copies, not the existence of two color attachments.

Key files: `src/libprojectM/MilkdropPreset/MilkdropPreset.cpp`,
`Renderer/CopyTexture.cpp`, `Renderer/Framebuffer.cpp`.

### Layer B — WASM DualPingPongFramebuffer compositor (transitions)

`projectM_emscripten.cpp` maintains up to four FBOs (A_Read/A_Write, B_Read/B_Write)
with float preference **RGBA16F → RGBA32F → RGBA8** by default (RGBA32F opt-in via `?fboPrecision=high`), then a fullscreen
`CompositingBlendShader` blit to the canvas.

| Phase | Behavior | FPS impact |
|-------|----------|------------|
| Early Dual-FBO | Compositor ran **every frame** | Steady-state regression (main 60→N drop) |
| Current (`ShouldUseDualFboCompositor`) | Compositor only while `g_transitionActive` | Steady-state should recover if this build is deployed |
| Remaining cost | 2× render during crossfade, plus RGBA32F bandwidth when high-precision opt-in is used | Transition / VRAM / mobile |

**First verification step:** confirm the deployed bundle includes direct-to-canvas
steady-state. If an older bundle is live, shipping that fix alone is the largest win.

### Concurrent load increase

Default mesh rose to **80×60** (~4941 verts) vs older 48×36 / 32×24. Governor v1
only steps to 64×48. High `perPixelEvalMs` can dominate even after compositor fixes —
measure before blaming FBO alone (`?meshQuality=low` A/B).

---

## Diagnosis cheat sheet

Use `html/projectm-core.html?perfhud=1` and `?benchmark=1&frames=500&preset=...`
([`PERFORMANCE.md`](PERFORMANCE.md)).

| HUD signal | Likely cause | Issue |
|------------|--------------|-------|
| High GPU `Y-flip copies` (`gpuCopyMs`) | Remaining Y-flip passes | #176 |
| High GPU `Present` (`gpuPresentMs`), no transition | Old every-frame Dual blit (should be gone) | #175 |
| High GPU `Blur` (`gpuBlurMs`) | Blur passes (the `glCopyTexSubImage2D` copies are gone as of #177) | #177 |
| High CPU `perPixelEvalMs` | 80×60 mesh / OpenMP pool | #178 (+ existing mesh/OpenMP work) |
| High GPU `Present` only during soft-cut | Dual FBO float bandwidth / double render | #175 |
| Mobile-only `gpuMs` | Canvas MSAA + fill rate | #178 |

> Read stage costs off the HUD's **GPU** column (per-stage `TIME_ELAPSED` queries), not the
> CPU column: the CPU buckets are submit time. See
> [Measurement: what the HUD can and cannot tell you](#measurement-what-the-hud-can-and-cannot-tell-you).

---

## Verified against the tree (2026-07-31)

Every suspect below was checked by reading the current `main`. Nothing here was
measured — this environment has no Emscripten toolchain and no GPU, so these are
code-truth findings that tell you where to point the profiler, not benchmark results.

### 1. Every-frame compositor blit — **already fixed in code** (#175)

`ShouldUseDualFboCompositor()` (`WasmRenderLoop.cpp`) returns false unless a
transition is active, and `render_frame()` takes the direct-to-canvas path in that case
(same file). The steady-state extra FBO resolve + fullscreen
blit is gone from the source.

**So the open question is purely deployment.** If the live bundle predates this,
shipping a current build *is* the fix and no code work is needed. Check the deployed
`PROJECTM_WASM_BUNDLE` before spending a session on #175's headline item.

### 2. Preset A pair is now lazily allocated (#175 → #199 — landed)

`start_render()` records viewport size but defers Preset A/B texture allocation
until `dual_fbo_begin_transition()` is called. That removes idle steady-state VRAM
residency for Preset A in non-transition playback.

**#199 follow-up.** Cold-start laziness alone only bought the window before the first
preset switch: `PromoteBtoA()` left the pair resident for the rest of the session
afterwards, even though the compositor gate is false between transitions. The pair is
now reclaimed by `ReleaseDualFboIfIdle()` after a grace period
(`dual_fbo_set_idle_release_seconds()`, default 5 s), so steady-state residency is 0 B
at every point, not just before the first transition. Three wedge/leak paths were
closed alongside it: `transition_start()` no longer arms a blend the compositor cannot
run (which pinned `g_transitionActive` at true and both pairs resident forever),
`dual_fbo_begin_transition()` unwinds a lazily-allocated Preset A when Preset B fails,
and a timed-out host readiness poll hands its pairs back. Figures and the unmeasured
caveats are in
[PERFORMANCE.md](PERFORMANCE.md#dual-fbo-vram-residency-and-lazy-preset-a-allocation-issue-199).

The format policy also now defaults to RGBA16F (with RGBA32F opt-in), cutting both
transition-time bandwidth and float texture footprint on capable GPUs.

### 3. Y-flip chain — confirmed 2 passes, sometimes 3 (#176)

Per frame, in `MilkdropPreset::RenderFrame()`:

| Line | Pass |
|------|------|
| `MilkdropPreset.cpp:116` | flip previous frame → `m_flipTexture`, used as `mainTexture` for warp |
| `MilkdropPreset.cpp:166` | flip current frame → `m_flipTexture`, used as `mainTexture` for composite |
| `MilkdropPreset.cpp:178` | **third** flip, only when the preset has no composite shader (`!HasCompositeShader()`) |

So the "2–3 fullscreen passes" in the plan is accurate, and the third is
preset-dependent — old-school presets without a composite shader pay 50% more flip
cost than shader presets. Worth splitting the benchmark preset set accordingly, or the
A/B will be dominated by which presets happened to be sampled.

### 4. Blur chain — confirmed, 1 copy per pass — **fixed** (#177)

> **Landed.** `BlurTexture` now renders each pass straight into its destination texture;
> the per-pass `glCopyTexSubImage2D` is gone. The analysis below is kept as the record of
> what was wrong and how the hazards were handled. See
> [#177 implementation notes](#177-implementation-notes-blur-render-to-texture).

`BlurTexture::Update()` runs `passes = blurLevel * 2` iterations
(`BlurTexture.cpp:160`). Each iteration draws a fullscreen quad into the shared
`m_blurFramebuffer` and then copies the result out with `glCopyTexSubImage2D`
(`BlurTexture.cpp:262-267`). At `Blur3` that is **6 draws + 6 full-surface copies**;
the copies are pure overhead and the sub-issue's plan (attach the destination texture
directly) is the right fix.

Three hazards in the current `Framebuffer` API will bite whoever implements it:

- **`SetAttachment()` uses `std::map::insert`** (`Framebuffer.cpp`, in
  `SetAttachment`), which is a **no-op when the key already exists**. It still calls
  `glFramebufferTexture2D` with the new texture, so after the first re-attach the GL
  state and the tracked `m_attachments` map disagree, and
  `GetColorAttachmentTexture()` returns a stale texture. Re-attaching per pass needs
  `insert_or_assign` (fixing this is a prerequisite, not an optional cleanup).
- **`SetAttachment()` early-outs of the GL call** unless `m_width > 0 && m_height > 0`,
  so the blur FBO still needs a size set before any attachment is bound.
- **`Framebuffer::SetSize()` resizes every tracked attachment.** Once blur textures are
  attached, any later `SetSize()` on that FBO would reallocate them out from under
  `AllocateTextures()`. The current `SetSize()` call at `BlurTexture.cpp:367` must move
  or go away.

Note also that `glCopyTexSubImage2D` is one of the few calls here that can force
CPU-visible ordering — which is why `blurMs` (a CPU-side bucket) shows blur cost at all
while the other GPU stages read near zero. Removing the copies will *reduce* `blurMs`
far more than it reduces frame time. Do not read that drop as the full win.

#### #177 implementation notes (blur render-to-texture)

`BlurTexture` owns a dedicated FBO (`m_directFramebufferId`, raw GL rather than
`Renderer::Framebuffer`) and re-points `GL_COLOR_ATTACHMENT0` at
`m_blurTextures[pass]` before each pass. At `Blur3` that removes **6 full-surface
`glCopyTexSubImage2D` calls per frame** and the shared scratch attachment they copied
from (one source-resolution color texture that is no longer allocated in the default
path).

How the three `Framebuffer` hazards above were handled:

- `SetAttachment()` / the `Create*Attachment()` helpers now use `insert_or_assign`, so
  the tracked attachment map can no longer disagree with GL state after a re-attach.
  The fix is in `Framebuffer.cpp` for every caller, not just blur.
- The blur pass target is bound with raw `glFramebufferTexture2D`, sidestepping the
  `m_width`/`m_height` early-out entirely — each pass sizes its own viewport from the
  destination texture.
- The `m_blurFramebuffer.SetSize()` call moved out of `AllocateTextures()`. It now runs
  only when the copy fallback is actually in use, so `SetSize()` can never reallocate
  blur textures out from under `AllocateTextures()`.

**Follow-up: the raw FBO is a temporary workaround.** `Framebuffer::SetAttachment()` now
takes `AttachmentStorage::External`, and `SetSize()` skips slots marked that way, so a
`Renderer::Framebuffer` can hold caller-owned textures safely (contract pinned by
`tests/libprojectM/FramebufferTest.cpp`). What still blocks moving blur (and #229's
preset-authored render targets) onto `Renderer::Framebuffer` is the `m_width`/`m_height`
early-out in `SetAttachment()`: blur's per-pass targets have different sizes and the FBO
never gets one of its own.

Two behavioural details worth knowing:

- **Blur textures are now sized formats** (`GL_RGB8`, or `GL_RGBA16F` with
  [16-bit feedback](EMSCRIPTEN.md#feedback-precision)) instead of unsized `GL_RGB`, because unsized internal formats
  are not guaranteed to be color-renderable. Channel count and precision are unchanged.
- **A one-time completeness probe picks the path.** If a driver reports the blur texture
  as an incomplete color attachment, `BlurTexture` falls back to the old
  render-to-scratch + copy behaviour rather than losing the blur. The fallback also
  restores the scratch attachment allocation, so its cost profile is the pre-change one.
- **On `ENABLE_SRGB_FRAMEBUFFER` builds (an option since removed, #427) this was a small visual change.** The scratch
  attachment was `GL_SRGB8_ALPHA8` while the blur textures were linear, so blur results
  used to be sRGB-encoded and then byte-copied into a linear texture. Rendering directly
  into the linear blur textures drops that accidental encode, putting blur values in the
  same domain as the source. The option defaults to `OFF`, so default builds are
  unaffected.

**Ablation switch:** `?blurPath=copy` (WASM, `src/wasm/WasmRenderPathOverrides.cpp`) or `PROJECTM_BLUR_COPY_PATH=1` (native)
forces the legacy copy path, so before/after can be benchmarked **on a single build**.
This is the recommended way to produce #177's before/after `?benchmark=1` JSON —
and note the `blurMs` caveat above: that bucket will fall further than frame time does.

**Item 3 (optional, "coordinate with #178") — landed.** Governor v2's tiers now include
`blurResolutionScale` (1.0 → 0.6 → 0.4, more aggressive than the general internal render
scale) alongside the mesh/blur-level-cap tiers, flowing through
`ProjectM::SetBlurResolutionScale()` → `BlurTexture::SetResolutionScale()`, applied in
`AllocateTextures()` before the existing per-level progressive halving. See
`docs/PERFORMANCE.md`'s governor v2 tier table for the full breakdown. Purely internal to
the WASM module — no host wiring needed, unlike the render-scale tier.

### 5. Canvas MSAA — narrower than it looks (#178)

**Status (updated #128):** canvas MSAA now defaults **off** and is host-controlled.
`ProjectMWebGLAttributes()` (`WasmWebGLContext.cpp`) reads
`attrs.antialias` from the host's `WasmContextConfig`, passed to `create_host_with_config()` (default
`0`), not from a hard-coded `EM_TRUE` and no longer by scraping `?aa=` / `canvasAA` in
C++. Hosts opt in with `antialias: true` on `ProjectMContext` (`projectm-core.html`
parses `?aa=1` / `localStorage.canvasAA` and forwards it). The analysis below is why the
default is off.

What actually gets drawn into the canvas (FBO 0) is small: `ProjectM::RenderFrame()`
binds the target FBO (`ProjectM.cpp:220`) and then draws either the transition's
fullscreen quad (`ProjectM.cpp:238`) or a single fullscreen `CopyTexture` quad
(`ProjectM.cpp:242`), followed by user sprites (`ProjectM.cpp:251`). Everything else —
warp mesh, waveforms, shapes, borders, the composite grid — renders into the preset's
own FBOs, where MSAA does not apply.

A fullscreen quad has no interior edges, so **multisampling it produces no visible
difference**. The only real consumer is user sprites, which do draw geometry to the
canvas (`SpriteManager::Draw` → `MilkdropSprite::Draw`).

That reframes item 13: on a build with no sprites in use, `antialias: false` is close to
a free win (drops a multisampled color buffer and its per-frame resolve), not a
quality/perf tradeoff. It should be verified with sprites active before being made the
default, but it is a much stronger candidate than "mobile-only mitigation".

### 6. Mesh size

`MESH_SIZES` in `html/projectm-mesh-quality.js:19-22` is `low: [64, 48]`,
`high: [80, 60]`, resolved from `?meshQuality=`, localStorage, or
`navigator.hardwareConcurrency < 8`. `?meshQuality=low` only ever compares against the
`high` default, a 1.56× vertex-count ratio, not the 80×60 vs 32×24 (6.25×) implied by
the "raised from 48×36 / 32×24" framing in the context section — calibrate expectations
for that specific A/B accordingly. The **governor** (as of #178, see below) now steps
through a third, lower tier (48×36) that `projectm-mesh-quality.js` itself doesn't
expose as a `?meshQuality=` option.

---

## #178 implementation notes (governor v2)

Landed: three tiers (mesh × blur cap × internal render scale) stepped together instead
of mesh alone, plus a default-off canvas MSAA policy. Full description in
`docs/PERFORMANCE.md` ("Adaptive quality governor (WASM, v2)"); summary here for the
epic-level record:

- **Mesh** and **blur cap** are applied entirely inside the WASM module
  (`WasmPerfGovernor.cpp`'s `ApplyQualityTier()` calls `projectm_set_mesh_size()` and
  the new `projectm_set_max_blur_level()`). Blur capping flows through a new
  `Renderer::RenderContext::maxBlurLevel` field (same per-frame-context mechanism mesh
  size already used) into `BlurTexture::SetLevelCap()`/`EffectiveLevel()`, which clamp
  pass count and the descriptor/bind lists consumers see — a preset that requested more
  blur than the cap allows just doesn't get those higher levels updated or sampled that
  frame, no stale-texture risk. A third, independent axis — **blur-texture resolution
  scale** (1.0 → 0.6 → 0.4, more aggressive than the general render scale) — closes out
  #177 item 3 ("optionally downscale early blur levels more aggressively"); see
  [#177 implementation notes](#177-implementation-notes-blur-render-to-texture) above.
- **Internal render scale** reuses the fact that every WASM FBO already derives its size
  from the canvas backing-store resolution (`set_window_size()` → `ProjectM::m_windowWidth/Height`).
  Shrinking the backing store (`canvas.width`/`height`) while leaving the CSS box
  (`canvas.style.width`/`height`) fixed scales every FBO in the pipeline for free,
  including dual-FBO transition bandwidth, and the browser's native canvas-to-CSS-box
  scaling does the "present upscale" — no new offscreen FBO or blit shader was needed.
  This makes render-scale a **host-side** responsibility, unlike mesh/blur: two new
  push callbacks (`window.pmOnGovernorRenderScaleChange`/`...BlurCapChange`) plus pull
  getters (`get_governor_render_scale`/`get_governor_blur_cap`) are documented in
  `docs/WASM_JS_API.md`. `html/projectm-context.js` and `html/projectm-core.html` apply
  it, and so does the render worker, which owns its own `OffscreenCanvas` and
  installs the same `pmOnGovernorRenderScaleChange` hook on its worker global.
- **Canvas MSAA** default flipped to `false` (`WasmWebGLContext.cpp`), opt-in via
  `?aa=1`/`localStorage.canvasAA`, per this document's own §5 finding that a fullscreen
  quad has no interior edges for MSAA to smooth — only sprite geometry benefits.
- New public C API: `projectm_set_max_blur_level()`/`projectm_get_max_blur_level()` and
  `projectm_set_blur_resolution_scale()`/`projectm_get_blur_resolution_scale()` (both
  mirror `projectm_set_mesh_size()`).

**Not measured in this environment** (no browser/GPU, consistent with every other entry
in this document): whether render-scale stepping recovers FPS faster than mesh-only on
a fill-bound preset (the epic's own acceptance criterion for #178), whether the blur cap
produces a visible "frozen" higher blur level on `sampler_blur3`-heavy presets, and
whether `antialias:false` is visually acceptable with sprites active. All three need
`?benchmark=1`/`?perfhud=1` verification on real hardware before #178 can be considered
fully done per its acceptance criteria — code landing is necessary but not sufficient.

---

## #179 implementation notes (WebGL2 advances) and WebGPU spike report

This section is the decision record the epic asked for. Everything below was reached by
reading and writing the tree; **no measurement was possible in the authoring environment**
(no browser, no GPU, no Emscripten toolchain — same caveat as #175–#178), so each item
records either what landed or what must be measured before it can land.

### A. WebGL2 items

| # | Item | Outcome |
|---|------|---------|
| A1 | `glBlitFramebuffer` for resolves | ✅ **Landed** — see below |
| A2 | Attach textures directly / MRT | ✅ **Already done**, no further cheap win — see below |
| A3 | `WEBGL_get_program_binary` cache | ❌ **No-go**, not a deferral — see below |
| A4 | Default the render worker | ✅ **Done** — default ON, `?renderWorker=0` opts out; verified on headless Chromium, see below |
| A5 | `FULL_ES3=0`, Closure | ✅ `FULL_ES2=0` / `FULL_ES3=0` **landed**; Closure still ⏸ deferred — see below |
| A6 | JSPI / ASYNCIFY isolation | ➡ Owned by [#173](https://github.com/ford442/Project-M/issues/173), not touched here |

#### A1 — `glBlitFramebuffer` resolves (landed)

Before this issue, the only hardware blit in the tree was the final preset→target copy added
by #176 (`ProjectM.cpp:247`, fed by `MilkdropPreset::BindOutputForRead()`). Every other copy
still went through `Renderer::CopyTexture`, i.e. a fullscreen textured quad. After #176 folded
the default-warp flip into the warp shader, the surviving quads in the Milkdrop frame are:

| Site | When it runs |
|------|--------------|
| `MilkdropPreset.cpp:124` — pre-warp flip of the previous frame | Only when the preset has a **custom warp shader** |
| `MilkdropPreset.cpp:181` — flip before `FinalComposite` | Every frame |
| `MilkdropPreset.cpp:193` — third flip for old-school effects | Only when the preset has **no composite shader** |

All three are plain (optionally Y-flipped) resolves between same-size color attachments, which
is exactly what `glBlitFramebuffer` does in hardware — including the flip, which the blit
expresses by inverting the destination rectangle. `CopyTexture::TryBlit()` now takes that path:
it attaches the source texture to a lazily created read FBO, blits into the instance's own
framebuffer with `GL_NEAREST` (matching the existing `m_sampler`), and detaches again so the
source is not kept alive across frames.

It deliberately falls back to the quad whenever the blit would **not** be equivalent:

- blending is enabled (`glBlitFramebuffer` ignores blend state and the fragment shader);
- the viewport does not cover the destination (the quad is viewport-clipped, the blit is not);
- the read framebuffer is incomplete for the source texture (not every format a preset texture
  can carry is color-renderable, and only color-renderable formats can be blitted from);
- the caller wants near-black transparency keying, which is real fragment work — the
  `SetTransparencyMode()` overload that draws into the *currently bound* framebuffer is
  untouched;
- the caller passes an explicit `targetTexture`, because that path swaps the attachment's
  `shared_ptr` without re-issuing `glFramebufferTexture2D` and so is not a straightforward
  render-to-target (pre-existing behaviour; not changed here).

**Ablation switch:** `?copyPath=shader` (WASM, `src/wasm/WasmRenderPathOverrides.cpp`) or `PROJECTM_COPY_SHADER_PATH=1` (native)
restores the all-quad behaviour on the same build, mirroring `?blurPath=copy` from #177.

**Not measured.** The A/B that sizes this must use an old-school preset with a **custom warp
shader and no composite shader** — that is the only preset shape that pays all three quads.
A default-warp preset with a composite shader pays one, and will show close to nothing.

#### A2 — Direct texture attachment / MRT (already done)

The motion-vector UV map is already a second color attachment on the current framebuffer for
the warp draw (`MilkdropPreset.cpp:139` `SetAttachment(..., 1, m_motionVectorUVMap)`, removed
again right after), so the MRT opportunity named in the issue is spent. The blur chain stopped
round-tripping through a scratch attachment in #177. What remains is the feedback ping-pong
itself, which is required by Milkdrop semantics, not a copy that can be attached away. **No
further cheap win here** — the remaining copies were A1's, and they are now blits.

#### A3 — `WEBGL_get_program_binary` (no-go, close it)

This is not a deferral: **no shipping browser exposes program binaries to WebGL2.** The
extension exists as an ANGLE/native-GLES facility, not as a WebGL extension a page can request,
and Emscripten has no binding for it. The item as written in `PERFORMANCE.md` cannot be
implemented at any cost, and the line should be read as closed rather than pending.

What actually covers the warm-preset-switch case:

1. The browser's own internal program cache (Chrome/ANGLE persist compiled programs across
   loads keyed on source; nothing to do from our side).
2. The GLSL transpile cache we already ship — `Renderer::ShaderTranspileCache` plus the
   IndexedDB hooks installed in `WasmShaderCache.cpp` — which skips the HLSL parse and
   `M4::GLSLGenerator` run on repeat visits. That is the expensive half on preset switch;
   `glCompileShader`/`glLinkProgram` after it are the browser's to cache.

If warm preset switches are still slow after that, the next lever is reducing the *number* of
distinct programs (shader dedup across presets), not binary caching.

#### A4 — Default the OffscreenCanvas render worker (done)

The render worker is the default; `?renderWorker=0` opts out and is covered by
`tests/web/`. `ProjectMContext` picks the topology and falls back to the main thread on
its own when the browser or the page cannot host a worker, so callers no longer see the
difference — see `html/projectm-render-transport.js`.

Getting here was not a flag flip. The opt-in path had never actually run: the module
hung at boot because Emscripten created its pthread pool Workers from the render
worker's own URL instead of the glue's, `init()` could not resolve `#mcanvas` with no
document, and resize never reached the transferred canvas. All three are fixed — see
`PERFORMANCE.md` "OffscreenCanvas render worker" for the detail. Verified on headless
Chromium with SwiftShader via `scripts/test_audio_reactivity_wasm.mjs`, which runs both
topologies; Safari and Firefox are still unverified.

**Still open:** the perf claim itself. Correctness is verified; the isolation benefit —
that the embed holds frame rate while the host page is busy — needs a real GPU, a
synthetic main-thread hog on the host page, and `?benchmark=1` frame-p95 with and
without the worker on one machine. Also unverified: Safari (`transferControlToOffscreen`
and nested Workers for the OpenMP pool) and Firefox. Cross-reference: issue
[#81](https://github.com/ford442/Project-M/issues/81).

#### A5 — `FULL_ES3=0` (landed) and Closure (deferred)

`cmake/EmscriptenWasmFlags.cmake` now links with `FULL_ES2=0` and `FULL_ES3=0` alongside
`MIN_WEBGL_VERSION=2`/`MAX_WEBGL_VERSION=2` — no GL emulation layer. (This section used to say
the flag was still `1`; it is not.) `FULL_ES3=1` forced `FULL_ES2=1`, which only added
client-side vertex-array emulation and the `glMapBufferRange` / `glGetBufferSubData` shims;
libprojectM draws from bound VBOs/EBOs only and calls neither, and `glBlitFramebuffer` — the
Y-inverted `CopyTexture::TryBlit()` resolve (A1) that was the recorded blocker below — is a plain
passthrough either way. The flip was verified against the golden set (all 26 goldens
byte-identical) and the smoke test (dual-FBO soft cut, blur3, warp/no-composite A/B with
`?copyPath=shader`). Those run on software GL; no real-GPU JSON has been recorded under
`benchmark-results/` for it. `GL_POOL_TEMP_BUFFERS` / `GL_MAX_TEMP_BUFFER_SIZE` no longer reach the
glue at all with the fixed heap (see the comment in `EmscriptenWasmFlags.cmake`).

**History (#128 context-config PR):** that PR made WebGL context attributes and dual-FBO
precision host-driven (then `set_context_config()`, now an argument of
`create_host_with_config()` — see `docs/EMSCRIPTEN.md` "WebGL context attributes") but
deliberately kept `FULL_ES3=1` until the inverted-rect blit above had been rendered with the
emulation layer off. That is what the golden pass above did.

Closure is the same shape of bet (JS-side size, needs a smoke test with the full host stack
including the worker path) and should ride along with the same verification session.

### B. WebGPU spike — **DEFER** (not no-go, not now)

**Decision: defer.** WebGPU is a plausible eventual backend, but it is gated on a shader
problem this repo does not currently have any part of, and it would buy nothing that
#175–#179 have not already bought more cheaply. Revisit when the WebGL2 items above are
measured and exhausted, or when a WGSL-capable HLSL path becomes available for free.

#### B1 — Frame graph mapping (the easy half)

The Milkdrop frame maps onto WebGPU cleanly, and this is not where the difficulty is:

| Milkdrop stage | WebGPU shape |
|----------------|--------------|
| Feedback ping-pong (2 color targets, swapped) | Two textures, alternating render pass attachments — same as today |
| Motion-vector UV MRT | Second color attachment in one render pass |
| Warp mesh (80×60 grid, CPU-evaluated per-pixel code) | Vertex buffer written per frame; the per-pixel eval stays on the CPU |
| Blur chain (separable, downscaled tiers) | Render passes, or compute passes with workgroup-shared taps |
| Final composite / video echo | Render pass to the swapchain texture |
| Dual-preset blend (WASM compositor) | Render pass sampling two preset outputs |
| Y-flip resolves | `copyTextureToTexture` cannot flip; would fold into UVs, as #176 already did |

The one genuinely *new* capability is compute for the blur chain and possibly for per-pixel
mesh evaluation. That is the only outcome that would beat a fully-tuned WebGL2 path, and it
is also the largest piece of new work.

#### B2 — Blockers (the hard half)

1. **HLSL→WGSL does not exist in this tree, and cannot be added cheaply.** Preset warp and
   composite shaders are authored in Milkdrop's HLSL dialect and transpiled **at preset load,
   at runtime, in the WASM module** by the vendored `hlslparser`
   (`src/libprojectM/MilkdropPreset/ShaderTranspiler.cpp` → `M4::GLSLGenerator`). That
   generator emits GLSL only: its `Version` enum (`vendor/hlslparser/src/GLSLGenerator.h:29`)
   is `110/120/140/150/330/100_ES/300_ES` — there is no WGSL target and no SPIR-V target.
   A WebGPU backend therefore needs one of:
   - a new `WGSLGenerator` backend in the vendored `hlslparser` (largest correctness risk:
     every preset in the wild is a test case, and the parser is already the source of
     long-tail preset bugs), or
   - a runtime GLSL→SPIR-V→WGSL chain (glslang + tint/naga) shipped **inside the WASM
     bundle**, because translation happens per preset load, not at build time. That is
     megabytes of added payload on a bundle whose deferred-flag work is currently fighting
     over 10 KB, and it puts a second compiler on the preset-switch hot path that A3 above
     is trying to keep short.
2. **Every built-in shader is GLSL source.** 38 `*Glsl330.frag/.vert/.inc` files across
   `MilkdropPreset/Shaders/` and `Renderer/TransitionShaders/`, plus inline `#version 300 es`
   / `#version 330` strings in `CopyTexture.cpp`, `TransitionShaderManager.cpp`,
   `MilkdropSprite.cpp` and others. All would need WGSL twins, and the transition shaders are
   an actively growing set (see `docs/transition_shaders.md`) — a second backend means every
   new transition is written twice or the backends diverge.
3. **The renderer is GL-shaped end to end, not abstracted.** `Renderer::Framebuffer`,
   `Texture`, `Shader`, `Sampler`, `Mesh` are thin wrappers over GL objects and are used
   directly by preset code (`glBlitFramebuffer`, `glFramebufferTexture2D` and raw enums appear
   in preset-level files, including in A1 above). There is no device abstraction to implement
   a second backend behind; introducing one is the actual XL, independent of WGSL.
4. **Emscripten integration is a separate world.** The build is `USE_WEBGL2=1` +
   `MIN/MAX_WEBGL_VERSION=2` with glad-style GL entry points. WebGPU means emdawnwebgpu /
   `navigator.gpu` and a different (asynchronous) device/adapter acquisition path — which
   collides with the ASYNCIFY/JSPI work in [#173](https://github.com/ford442/Project-M/issues/173)
   and with the OffscreenCanvas worker path in A4, since a `GPUCanvasContext` has its own
   transfer rules. There is currently **no WebGPU reference anywhere in the source tree**.
5. **Float feedback formats.** The Dual-FBO chain probes RGBA16F→RGBA32F→RGBA8 at runtime
   (#175). WebGPU's `rgba32float` is not blendable and `rgba16float` filtering/blending
   depends on features being requested at device creation — so the format-probing logic is
   not a port, it is a rewrite with different fallbacks.

#### B3 — Why not prototype one pass now

The issue offers "prototype one pass **or** conclude no-go with rationale". A single-pass
prototype (say, the final composite) would need its own `GPUDevice`, swapchain and canvas
context alongside the live WebGL2 context. **A canvas can hold only one context type**, so
the prototype cannot composite the existing WebGL2 output — it would have to render to an
offscreen canvas and prove nothing about interop, or the whole chain moves at once. A prototype
that shares no state with the real renderer measures WebGPU's triangle throughput, not this
application's, so it would not inform the go/no-go it is meant to inform. The blockers in B2
are structural and already answer the question.

#### B4 — Conditions to revisit

Revisit WebGPU when **any two** of these hold:

- WebGL2 is measured and exhausted: A1/A4/A5 landed and benchmarked, and `gpuMs` is still the
  budget after governor v2 has stepped down. **A5 (`FULL_ES3=0`) landed on 2026-09-17**
  — 26/26 goldens byte-identical, the Y-inverted `glBlitFramebuffer` proven to be a
  direct passthrough, `GL_MAX_TEMP_BUFFER_SIZE` removed with it — so no GL call still
  needs the emulation layer. What is still missing is frame times: that session ran on
  SwiftShader and recorded none.
- A maintained HLSL→WGSL path exists that we can adopt rather than write. **That path is
  #227 Phase 2** (`WgslGenerator` in hlslparser, naga-cli in CI) — it does not exist in
  code yet; the decision to grow hlslparser rather than vendor naga/DXC is in
  [§B5](#b5--follow-up-spike-227-hlslparser-wgsl-vs-naga-vs-stay-glsl).
- The renderer gains a device abstraction for another reason (e.g. a native Vulkan/Metal
  backend upstream), making the second backend incremental instead of foundational.
- A concrete workload appears that compute/VS wins decisively. **Per-pixel mesh eval
  moving to the GPU is that workload**, and WebGL2 *can* express it (a generated warp
  vertex shader). That is **#227 Phase 1, which has now landed on GLES** — 186 of the
  241 presets with per-pixel code compile to GLSL, nine of them from the top of the
  worklist. It is the strongest argument that WebGL2 was not yet exhausted. See
  [`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md).

**Estimated invasiveness if pursued anyway:** XL. Device abstraction (L) + WGSL shader corpus
(L) + HLSL→WGSL runtime path (XL, highest risk) + Emscripten/canvas/worker integration (M),
with a long tail of per-preset visual regressions that only a large preset sweep would catch.

#### B5 — Follow-up spike (#227): hlslparser WGSL vs naga vs stay GLSL

[#227](https://github.com/ford442/Project-M/issues/227) asked for an explicit emitter
decision before anyone vendors a second compiler. Full design (Phase 1 eval→GLSL,
lowering table, fallback rules, HUD) lives in
[`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md). The emitter call, in one paragraph:

**Stay on GLSL 300 ES as the shipped target. Grow `WgslGenerator` next to
`GLSLGenerator` (walk the existing `HLSLTree`) when we need WGSL. Validate that
output with `naga-cli` in CI only. Do not vendor naga, Tint, DXC, or libniceshade
into the WASM runtime** unless hlslparser cannot emit WGSL and a size spike is
**&lt;500 KB**. **Do not merge WebGPU** until `presets/tests/` round-trips through
the new emitter. Phase 1 (eval IR → GLSL vertex displacement on **WebGL2**) did
not wait on any of that — it is the only change that deletes 4941 CPU `per_pixel_*`
evals, its #224 / A5 gate opened when `FULL_ES3=0` landed on 2026-09-17, and it is
now **in the tree**. Nothing about Phase 1 obliges Phase 2: GLSL 300 ES remains the
shipped target, and the emitter decision below stands unchanged.

| Option | Verdict |
|--------|---------|
| hlslparser `WgslGenerator` | **Phase 2.** Same Milkdrop `HLSLTree` the GLSL path already parsed. Gate behind `ENABLE_WGSL_EMIT` / `ENABLE_WEBGPU` so the WebGL2 bundle does not pay for it. |
| naga/Tint/glslang **in the runtime** | **Rejected.** Megabytes on a bundle that is fighting over 10 KB of JS glue; second compiler on the preset-switch path; not Milkdrop dialect unless we still parse with hlslparser and only ask naga to consume GLSL — which is the GLSL-via-Tint hack #179 B2.1 already refused. |
| naga-cli **in CI** | **Yes, Phase 2.** Pin a binary or `cargo install naga-cli` on the job that already runs `PresetCompatTest` / `glslangValidator`. Users never download it. |
| Stay GLSL forever | **The product, until Phase 2 is green.** Correct. Browsers do not ingest GLSL into WebGPU; "forever" means "do not start Phase 3 on a sidecar transpiler." |
| libniceshade / DXC-wasm | **Never by default** (upstream #761; DXC wasm ~15 MB vs ~2.6 MB `projectm-v.037-thread.wasm`). |

This does **not** lift the #179 deferral. It names the compiler work that *would*
lift B4's "WGSL-capable HLSL path" bullet, and it names Phase 1 as the WebGL2-only
workload B4 already called the realistic compute/VS candidate (per-pixel mesh).

---

## #227 GPU per-pixel eval — Phase 1 landed; WGSL path still later-on

The `FULL_ES3=0` gate opened on 2026-09-17 (see B4 above and the toolchain section of
[`PERFORMANCE.md`](PERFORMANCE.md)), and Phase 1 shipped behind it. Full design, the
lowering table checked line by line against `TreeFunctions.c`, and the refusal rules are
in [`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md). What is in the tree:

- `PerPixelGlslLowering` walks the `projectm-eval` tree (by `func` pointer; there is no
  opcode enum) after `CompilePerPixelCode` and emits a GLSL function that writes the same
  ten warp channels `CalculateMesh` used to write. `PerPixelMesh` injects it into
  `PresetWarpVertexShaderGlsl330.vert`, keys the program cache by a hash of the generated
  code, uploads the per-frame values as uniforms, and stops evaluating per vertex.
- Refusals keep the OpenMP CPU loop and record a reason: megabuf, `while`, `rand`,
  `invsqrt`, `reg00`..`reg99`, an l-value assignment that is not a plain variable, a
  `loop` bound that is not a small compile-time constant, a write to any variable that is
  not re-seeded per vertex (`q*`, but equally `time`/`bass`/…), and a local read before
  it is definitely assigned — the `thresh`/`dx_r` IIR carry state in `sun fan phoets*`.
- `projectm_perf_frame_timings::per_pixel_eval_path`, `perPixelEvalPath` on
  `pmOnPerfFrame` and in the `?benchmark=1` JSON, a `Per-pixel/warp [gpu|cpu]` HUD row,
  and `?perPixelEval=cpu` for the A/B.

Coverage across `presets/tests`, `presets/custom` and `presets/weeks`: **186 of the
241 presets with per-pixel code compile to GLSL**; 55 stay on the CPU, 14 of them for
`thresh` alone. Nine presets from the top of [`PRESET_WORKLIST.md`](PRESET_WORKLIST.md)
now run on the GPU path, against the five #227 asked for.

**What is verified, and what is not.** Correctness is: the generated GLSL is executed on
a real GL context and diffed against the CPU evaluator over the whole corpus, and each
preset is rendered through the whole engine on both paths and compared pixel-wise. Speed
is **not**: every run was on llvmpipe, so no frame time has been measured. Acceptance
criterion 1's second half — lower `per_pixel_eval_ms` under `?benchmark=1` on a real GPU
— is the same browser session A5 still owes, and is the next thing #227 needs.

Two results from that work are worth carrying into any future measurement of this
renderer:

- **Truncation flips whole units.** `int()`, `mod` and the bitwise operators turn a
  last-bit double-vs-float difference into a one-unit difference, so presets that step on
  `int()` or `equal()` of a continuous quantity differ at whichever vertices sit on a step.
- **The warp mesh is a feedback system, and most presets are chaotic in it.** On one
  step-function preset the CPU/GPU mean channel difference runs 0 at frame 1, 0.46 at
  frame 5 and 10.8 at frame 40. A long-sequence pixel comparison is therefore not a valid
  equivalence test here — for this change, for a driver update, or for two GPUs.

Phase 2/3 remain exactly the B5 table, unchanged and unstarted. Keep #227 open as the
epic.

---

## Measurement: what the HUD can and cannot tell you

Worth settling before anyone ranks suspects.

**`gpuMs` and the GPU stage column are real.** `EXT_disjoint_timer_query_webgl2` is wired
up in `src/wasm/WasmPerfGovernor.cpp`. `TIME_ELAPSED` queries cannot nest, so instead of one query
around `render_frame()` the frame is cut into consecutive segments, one query each, labelled with
the libprojectM GPU stage current while it ran (`projectm_perf_set_gpu_stage_callback()`; stage
scopes in `MilkdropPreset::RenderFrame()` / `ProjectM::RenderFrame()`, the Dual-FBO compositor
marked from the host). Results are polled non-blocking and disjoint frames discarded, as before.
`gpuWarpMs`, `gpuBlurMs`, `gpuShapesMs`, `gpuCopyMs` (the Y-flips), `gpuCompositeMs`,
`gpuPresentMs` and `gpuOtherMs` tile the frame and sum to `gpuMs`.

**The CPU buckets are still CPU time.** `PerfTimers.hpp` is a `steady_clock` scoped timer, so each
CPU bucket measures how long it took to *submit* that stage's GL calls. They remain the truth for
`perPixelEvalMs` (on the CPU path) and `audioMs`, which are genuinely CPU work; they say nothing
about fill rate.

Practical consequences:

- ✅ `totalMs` vs `gpuMs` answers **CPU-bound or GPU-bound**.
- ✅ The GPU column ranks the GPU stages against each other — the question the CPU column could
  not answer (`compositeMs` never rose with the Y-flip chain; `blurMs` was visible only because
  `glCopyTexSubImage2D` forced ordering).
- ✅ The HUD works in the default render-worker topology (`?perfhud=1`), not only with
  `?renderWorker=0`: the worker relays the engine's perf frames.
- ⚠️ Timer granularity and query overhead: a stage of a few microseconds is in the noise, and
  each boundary is a query, so the HUD-on frame is slightly more expensive than a HUD-off one.
  Compare like with like (HUD on in both runs).
- ⚠️ Safari and most mobile browsers do not expose the extension; there every GPU field is `n/a`
  and only the ablation route below is available.

The ablation switches stay as the second, independent route: `?copyPath=shader`,
`?blurPath=copy`, `?perPixelEval=cpu`, then diff `gpuMs` across otherwise identical
`?benchmark=1` runs.

### The remaining Y-flips: decided by measurement, not yet measured

| Site | When | Status |
|---|---|---|
| Pre-warp `m_flipTexture.Draw(..., true)` | custom warp shader only | still a fullscreen pass (default warp folds it into `u_flipMainTex`, #176) |
| Pre-composite flip | every frame | still a pass; `CopyTexture::TryBlit()` may hardware-blit it (`?copyPath=shader` forces the quad) |
| Third flip | no composite shader | still a pass |

All three are now timed as `gpuCopyMs`, and `tests/libprojectM/PerfGpuStageTest.cpp` pins how many
each preset shape pays (two without a composite shader, one with, two with a custom warp). The
rule: **if `gpuCopyMs` is in the noise next to `perPixelEvalMs`, stop** — record the
measurement and leave the passes in, so #227 does not treat them as a reason to rewrite the
renderer. Only if it is not:

- fold the pre-composite flip into `FinalComposite` sample UVs (the default-warp trick);
- keep a blit (not a shader quad) for the custom-warp `sampler_main` flip;
- third flip: UV in the old-school composite, or `TryBlit` with an inverted destination.

**Status:** no hardware run exists yet (every committed `benchmark-results/*.json` is
`softwareGl: true`), so neither outcome is recorded and the passes are unchanged. The measurement
is `formatGpuStageTable()`'s `copy / GPU` and `CPU per-pixel` columns on a hardware record from
`presets/benchmark_hardware.json` — see
[GRAPHICS_BENCHMARK_HARNESS.md "Hardware baseline"](GRAPHICS_BENCHMARK_HARNESS.md#hardware-baseline).
Record the verdict here, with the record's commit and runner, when it exists.

### Hardware capture contract

CI runners here are software GL, so the hardware record has to come from a session on a machine
with a real GPU. That session is done when it has produced all of the following, from one commit
and one machine:

1. **The frame-budget record, captured twice.** A headed Chrome (or
   `PROJECTM_CHROMIUM_EXECUTABLE=<chrome>`), with a bundle linked from that commit:

   ```bash
   PROJECTM_BENCH_MANIFEST=presets/benchmark_hardware.json \
     node scripts/benchmark_presets_wasm.mjs cmake-build/wasm-smoke/projectm-v.030-thread.js \
     --headed --out benchmark-results/preset-benchmark.json
   node scripts/record_frame_budget.mjs --input benchmark-results/preset-benchmark.json \
     --runner "<stable machine name>" --gpu "<GPU model>"
   ```

   Run both commands twice. Keep the first output as `benchmark-results/<sha>.json` and save the
   second under another name, for example `<sha>.repeat.json`. The repeat only measures noise and
   is not committed. The preset set is `presets/benchmark_hardware.json`: `000-empty`,
   `110-per_pixel`, `custom_milk_fixed/milk012`, `280-compshader-blur3`, and the `milk012 → milk015`
   crossfade.
2. **The record must be a baseline.** It has `"softwareGl": false`, and every preset carries
   `gpuStagesMs.copy` (`gpuCopyMs`) and `perPixelEvalMs` with samples. Otherwise
   `scripts/compare_benchmark_results.mjs` exits 2 when the record is used as `--base`
   (`hardwareBaselineProblems()` in `tests/wasm-smoke/lib/frame-budget.mjs`). A browser without
   `EXT_disjoint_timer_query_webgl2` (Safari, most mobile) cannot produce one. Check the record's
   `gpu` field names the real GPU, not SwiftShader or llvmpipe.
3. **The per-pixel A/B** for `docs/GPU_PERPIXEL_EVAL.md` acceptance, on the player page with the
   same canvas size, run once per path:

   ```text
   html/projectm-core.html?benchmark=1&perfhud=1&frames=600&preset=/presets/tests/110-per_pixel.milk
   html/projectm-core.html?benchmark=1&perfhud=1&frames=600&preset=/presets/tests/110-per_pixel.milk&perPixelEval=cpu
   ```

   Each run prints `[projectM benchmark] {...}` to the console and posts `pm-benchmark-result`.
   Keep both JSON blobs. The comparison is `perPixelEvalMs` and `gpuMs`, GPU path against CPU path.

**Stop rule.** For each preset, compare `gpuCopyMs` p50 in the record with the run-to-run
difference in `gpuMs` p50 between the record and its repeat. If `gpuCopyMs` is inside that noise
for every preset, **end the Y-flip campaign**. Write the verdict and both commits/runner here and
leave the three passes in. Do not fold more copies into UVs to recover time that the measurement
cannot see. Only if `gpuCopyMs` clearly exceeds the noise on some shape do the folds listed above
start, and then only for that shape.


---

## Tracked sub-issues

| Issue | Title | Priority | Focus |
|-------|-------|----------|-------|
| [#175](https://github.com/ford442/Project-M/issues/175) | Dual-FBO compositor lifecycle & float-format bandwidth | `P0` | Direct-to-canvas verify, RGBA16F default, lazy alloc, shrink 4→2 if safe |
| [#176](https://github.com/ford442/Project-M/issues/176) | Collapse MilkdropPreset Y-flip / `CopyTexture` passes | `P0` | UV/NDC flip, `glBlitFramebuffer` for non-flip copies |
| [#177](https://github.com/ford442/Project-M/issues/177) | Blur chain render-to-texture (kill `glCopyTexSubImage2D`) | `P1` | ✅ Code landed; benchmark JSON outstanding |
| [#178](https://github.com/ford442/Project-M/issues/178) | Governor v2 — FBO scale, blur tier, MSAA policy | `P1` | ✅ Code landed; benchmark JSON outstanding |
| [#179](https://github.com/ford442/Project-M/issues/179) | Advance WebGL2 + WebGPU feasibility spike | `P2` | ✅ Blit resolves landed + WebGPU deferred; A4/A5 need browser verify |
| [#227](https://github.com/ford442/Project-M/issues/227) | GPU per-pixel mesh + HLSL→WGSL path | `P2` | ✅ Phase 1 and 1.5 landed (the #224 `FULL_ES3=0` gate opened 2026-09-17); WGSL/WebGPU phases not started. Design: [`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md) |

Suggested order: **#175 → #176 → #177 → #178**, with **#179** spiked in parallel once
baselines exist (do not block FPS recovery on WebGPU). **#227 Phase 1** only after
A5/`FULL_ES3=0` has a recorded in-browser pass; Phase 3 (WebGPU) only after Phase 2's
WGSL corpus is green.

---

## Ways to regain framerate (summary)

### Already in tree / verify first

1. **Direct-to-canvas when not transitioning** — `ShouldUseDualFboCompositor()` in
   `WasmRenderLoop.cpp`. ✅ Confirmed present in source; **confirm deploy**.
2. **Mesh quality A/B** — `?meshQuality=low` (64×48) vs high (80×60); a 1.56× vertex
   ratio, not the 6.25× the context section's "from 32×24" framing suggests.
3. **Perf HUD ranking** — ⚠️ only valid for `perPixelEvalMs`/`audioMs` and the
   `totalMs`-vs-`gpuMs` CPU/GPU split; use ablation to rank GPU stages. See
   [Measurement](#measurement-what-the-hud-can-and-cannot-tell-you).

### Dual-FBO / WASM compositor (#175)

4. Prefer **RGBA16F** over RGBA32F for Dual FBOs (half bandwidth; keep RGBA32F opt-in). ✅ Landed in-tree.
5. **Lazy-allocate** Preset A/B pairs; free when idle if needed. ✅ Preset A/B now allocated on first transition request.
6. Consider **2 textures instead of 4** if ping-pong within a preset is unnecessary for the compositor.
7. Stop double-calling the same `pm` into A and B during transitions unless two true preset instances exist (or accept cost only for the blend window).
8. Fix helpers that still render to FBO 0 instead of `_fbo`.

### Core Milkdrop copies (#176, #177)

9. **Collapse Y-flips** into consumer shaders (warp/composite UV) instead of 2–3 fullscreen `CopyTexture` draws.
10. Use **`glBlitFramebuffer`** for format-matched resolves (WebGL2) — including flips, via an inverted destination rectangle. ✅ Landed in-tree (#179); `?copyPath=shader` restores the quad path for A/B.
11. Blur: **render into the destination texture attachment**; remove per-pass `glCopyTexSubImage2D`. ✅ Landed in-tree; `?blurPath=copy` restores the old path for A/B.

### Adaptive quality / present (#178)

12. Governor **v2**: step **internal FBO scale** (1.0 / 0.75 / 0.5) and **blur tier**, not only mesh. ✅ Landed in-tree (#178); benchmark JSON outstanding.
13. Canvas **`antialias: false`** by default; opt-in via `?aa=1`. ✅ Landed in-tree (#178) — default for all devices, not mobile-only, per this doc's own §5 finding that MSAA on a fullscreen-quad canvas target is largely invisible regardless of device class.
14. Keep post-load grace so ASYNCIFY compile spikes do not permanently downgrade quality. ✅ Unchanged from v1, still honored by v2's tier stepping.

### WebGL2 advances & WebGPU (#179)

15. Land deferred link flags after browser verify (`FULL_ES3=0`, Closure) — size/startup; coordinate with #173 for ASYNCIFY→JSPI. ⏸ Still deferred (#179 A5) — verify in the same browser session as item 10.
16. **`WEBGL_get_program_binary`** warm cache — ❌ no-go (#179 A3): no shipping browser exposes program binaries to WebGL2. The GLSL IDB transpile cache plus the browser's own program cache is the whole story.
17. Verify and consider defaulting **OffscreenCanvas render worker**. ✅ Done (#179 A4) — default ON with `?renderWorker=0` as the escape hatch, verified on headless Chromium.
18. **WebGPU spike** — ⏸ **defer** (#179 B): frame graph maps cleanly, but there is no WGSL target in the vendored `hlslparser` and preset shaders are transpiled at runtime, so a backend is XL with no win WebGL2 cannot deliver first. Revisit conditions in §179 B4. Emitter decision for that revisit: [§B5](#b5--follow-up-spike-227-hlslparser-wgsl-vs-naga-vs-stay-glsl) / [`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md) — hlslparser `WgslGenerator`, naga **CI-only**, no DXC/naga/Tint in the runtime.
19. **GPU per-pixel eval on WebGL2** (#227 Phase 1) — ⏸ **defer coding** until item 15 (`FULL_ES3=0`) is measured. Then: eval AST → GLSL vertex displacement, CPU fallback, HUD `perPixelEval=gpu|cpu`. This is the remaining `perPixelEvalMs` win and does **not** need WebGPU.

There was **no existing WebGPU roadmap** in this repo; [§179](#179-implementation-notes-webgl2-advances-and-webgpu-spike-report) is the original go/no-go and [§227](#227-gpu-per-pixel-eval--wgsl-path-later-on-not-this-sprint) is the later-on compiler + GPU-eval plan.

---

## Milestone sketch

### M1 — Stop the bleeding (`P0`)

- #175 Dual-FBO lifecycle/format  
- #176 Y-flip / copy collapse  

**Exit:** Steady-state median ≥60 FPS on desktop reference presets @ 1280×720, or documented GPU-bound remainder with HUD proof.

### M2 — Fill-rate & blur (`P1`)

- #177 Blur render-to-texture  
- #178 Governor v2 + MSAA policy  

**Exit:** Mid-tier device holds ≥45 FPS without stuck tier-0 mesh; transitions still soft-cut.

### M3 — Platform next (`P2`)

- #179 WebGL2 leftovers + WebGPU go/no-go — ✅ decision recorded; blit resolves merged, A4/A5 deferred with a named verification step
- #224 context-config contract — ✅ landed; `FULL_ES3=0` landed 2026-09-17 (A5 pixel evidence complete, frame times still unmeasured)
- #227 later-on design + WGSL emitter spike — ✅ docs; Phase 1 coding unblocked and landed

**Exit:** Plan section filled with decision; any cheap WebGL2 items merged or explicitly deferred.

### M4 — GPU eval on WebGL2, then WGSL (`P2`, after M3 A5)

- #227 Phase 1: `projectm-eval` → GLSL vertex displacement, HUD path bit — ✅ landed. 186 of 241 presets with per-pixel code compile to GLSL; 9 worklist-heavy presets on the GPU path; `per_pixel_eval_path` on the timings, the HUD and the benchmark JSON; `?perPixelEval=cpu` for the A/B
- #227 Phase 1 remainder: **frame times on a real GPU.** Everything above was verified on llvmpipe, so parity is proven and speed is not
- #227 Phase 2: `WgslGenerator` + naga-cli corpus (still no WebGPU in tree)
- #227 Phase 3: `ENABLE_WEBGPU` only after Phase 2 is green; +30% wasm size cap

**Exit:** `perPixelEval=gpu` on ≥5 worklist-heavy presets with golden-image parity — done — **and** lower `per_pixel_eval_ms` under `?benchmark=1` on a real device, which is outstanding; no WebGPU sources until the WGSL corpus job is green.

---

## Measurement protocol (required per issue)

0. **Before anything else:** confirm the deployed bundle already contains
   `ShouldUseDualFboCompositor()`. If it does not, deploy a current build and
   re-baseline — that alone may close the steady-state gap (see
   [Verified against the tree](#verified-against-the-tree-2026-07-31) §1).
1. Build/deploy WASM with known `PROJECTM_WASM_BUNDLE`.  
2. Cold load → `?benchmark=1&frames=500&preset=<path>` at fixed canvas size.  
3. Capture JSON (`totalMs`, `breakdownMs`, `gpuMs`).  
4. Repeat after change; paste both into the issue and a short table in
   [`PERFORMANCE.md`](PERFORMANCE.md).  
5. For transitions: also sample during an active soft-cut (Dual path on).  
6. Sample **both** a composite-shader preset and an old-school one without a composite
   shader — the latter pays a third fullscreen Y-flip (§3), so mixing them hides the
   effect of #176.  
7. Read `breakdownMs` with the caveats in
   [Measurement](#measurement-what-the-hud-can-and-cannot-tell-you); rank GPU stages by
   ablation, not by bucket size.

Native SDL comparison table in PERFORMANCE.md remains optional but useful for parity claims.

---

## Out of scope

- Preset content modernization (see [`PRESET_ROADMAP.md`](PRESET_ROADMAP.md) / epic #110).  
- Platform Product M5 host/TS/npm work (epic #163) except where Dual-FBO docs touch the host.  
- A float feedback loop by default (separate fidelity track, #427: [`EMSCRIPTEN.md` "Feedback precision"](EMSCRIPTEN.md#feedback-precision)).

---

## Definition of Done (per sub-issue)

- [ ] Code change merged with before/after benchmark JSON  
- [ ] No banding/regression on float-capable GPUs for feedback presets (or documented RGBA8 fallback banner)  
- [ ] Docs updated (`PERFORMANCE.md` and this file’s status line)  
- [ ] Epic #174 checklist item marked when all five close  

Update this file whenever a sub-issue changes state or the WebGPU / #227 decision lands.
The later-on compiler design lives in [`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md); keep
the two in sync.
