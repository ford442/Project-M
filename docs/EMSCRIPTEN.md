# Using libprojectM in Emscripten

projectM supports OpenGL ES rendering, and can be compiled into WebAssembly for use in browsers. WebGL is similar to
OpenGL ES, but not identical, so a few additional considerations apply to get projectM running with Emscripten.

## Additional Build Settings

This fork's flags are not a list to copy from here. They are defined once, in
[`cmake/EmscriptenWasmFlags.cmake`](../cmake/EmscriptenWasmFlags.cmake); `scripts/wasm_link_common.inc.sh` (the
wrapper link) and `cmake/generated/ProjectMWasmBuildConfig.hpp` are generated from it
([Emscripten flag single source of truth](#emscripten-flag-single-source-of-truth)). The values in force, with what
each is for, are in the [flag matrix](#flag-matrix-cmake-lib-link-vs-bundle-link) and, for the heap, in
[Heap model](#heap-model). Do not carry settings over from older Emscripten notes: the heap is fixed
(`ALLOW_MEMORY_GROWTH=0`) and the GL emulation layers are off (`FULL_ES2=0`, `FULL_ES3=0`).

The WebGL context is not created through SDL: `src/wasm/WasmWebGLContext.cpp` calls
`emscripten_webgl_create_context()` directly. Its attributes are described under
[WebGL context attributes](#webgl-context-attributes).

## Dual-Pipeline Preset Transitions

The dual pipeline (two preset FBO sets cross-faded by `transition_*`) is always compiled into the
WASM host. It used to sit behind an `ENABLE_WASM_TRANSITIONS` CMake option; once ASYNCIFY went,
that option no longer changed a single compile or link setting, CI was building and testing
everything twice for it, and it has been removed.

### Required flags (all set automatically under `if(EMSCRIPTEN)` in CMakeLists.txt)

| Flag | Purpose |
|------|---------|
| `-s USE_WEBGL2=1` | Target WebGL 2.0 — required for MRTs and float texture support |
| `-s MIN_WEBGL_VERSION=2 -s MAX_WEBGL_VERSION=2` | Strictly target WebGL 2.0 and avoid fallback to WebGL 1.0 |
| `-s FULL_ES2=0 -s FULL_ES3=0` | Native WebGL 2 only; no GL emulation layer (libprojectM uses no client-side arrays or buffer mapping) |
| `-O3` | Wrapper link; the static libs take their level from `CMAKE_BUILD_TYPE` (Release by default) |
| `-s INITIAL_MEMORY=256mb -s ALLOW_MEMORY_GROWTH=0` | Fixed heap, sized from a measured high-water mark — see [Heap model](#heap-model) |
| `-pthread`, `PTHREAD_POOL_SIZE` | Presets are prepared (parsed, shaders transpiled) on a per-host pthread while the render loop keeps running — see [Preset loading](#preset-loading) |

There is no `-s ASYNCIFY`: nothing suspends the wasm stack. The build used ASYNCIFY for a single
`emscripten_sleep(0)` before each preset compile; that yield is gone now the compile's CPU half
runs on a prepare thread. `scripts/check_no_asyncify.sh` fails CI if the Asyncify runtime comes
back into the bundle.

## Preset loading

A preset load is split at the GL boundary (libprojectM: `projectM-4/preset_prepare.h`).
The CPU half runs on the host's prepare thread and the GL half on the render thread.
The current preset keeps rendering in between:

| Step | Thread | Where | Work |
|------|--------|-------|------|
| Request | main runtime | `RequestPresetPrepare()` (`WasmPresetPrepare.cpp`) | Reads the preset from MEMFS, then `projectm_preset_prepare_begin_file_contents()` snapshots the texture file list and asks the transpiled-GLSL cache which shaders it holds; the job is posted to the host's queue |
| Prepare | prepare thread | `PrepareThreadMain()` | `projectm_preset_prepare_run()`: parse, analyse and transpile the warp/composite HLSL speculatively. No FS calls: each one would be proxied to the main thread and wait for its current frame |
| Activate | main runtime | `ActivatePreparedPreset()`, top of `render_frame()` | `projectm_load_prepared_preset()`: create the preset's GL objects, compile, start the switch |
| Switch | main runtime | `render_frame()` / `projectm_poll_pending_preset()` | with `KHR_parallel_shader_compile`, the switch waits until the driver reports the links complete; without it, it happens at activation |

Every load goes this way. `load_preset_file()` / `load_preset_file_hard()` set the playlist
position; `set_next_preset_seed()` right before one of them fixes the random values that preset
starts with (applied at the Activate step, for that preset only). `switch_preset()` and the engine's preset timer call `play_next`. The playlist's
preset-load hook (`on_playlist_preset_load()`) turns each of these into a request.

- **Latest wins.** Each host has one pending slot and one completed slot. A newer request
  replaces a pending one, and a result is only activated if nothing newer has been posted.
- **Readiness.** `app_data.loading` means "a preparation is in flight". It gates
  `is_preset_ready()` and timer-driven switches, but no longer pauses the render loop.
  `load_preset_callback_done()` runs, and `is_preset_ready()` turns true, once the switch has
  happened.
- **No reentrancy.** When a job finishes, the prepare thread wakes the main runtime thread by
  proxying a call that only schedules a zero-delay timer. A main thread blocked on a futex (a
  contended mutex, or an OpenMP barrier mid-frame) runs proxied calls inside the wait
  (`_emscripten_yield`). Activating there would re-enter the engine mid-render.
  `render_frame()` also polls every frame.
- **Teardown.** The prepare thread is detached and never joined. Joining would block the main
  thread for as long as a transpile takes. `destroy_host()` marks the queue stopped, and a
  running job frees itself when it finishes. Destroying an engine (context loss, rebind)
  discards in-flight results.
- **Shader cache.** The IndexedDB transpiled-GLSL cache is unchanged: same key, same store hook.
  `begin` asks the cache on the main thread, so a shader type the cache already holds is not
  transpiled ahead. The render thread then compiles the cached GLSL, as before.

## WebGL context attributes

`WasmWebGLContext.cpp` creates the rendering context with Emscripten's html5 WebGL API only — there is
no parallel EGL config path. `ProjectMWebGLAttributes()` builds the attribute block from the host's
`WasmContextConfig`, which the **host passes from JS as an argument of host creation**:

```c
uintptr_t create_host_with_config(const char* primary, const char* secondary,
                                  int flags, int powerPreference, int fboPrecision);
```

The config is stored on that `WasmHost` before `emscripten_webgl_create_context`, so there is no
"configure, then create" window and no process-wide slot for a second engine to land in. Both
topologies use the same shape (`WasmContextConfig` in `packages/types/src/render-worker.ts`): the main
thread calls the export through `createConfiguredHost()` (`html/projectm-context-config.js`), the
OffscreenCanvas render worker receives `{ flags, powerPreference, fboPrecision }` in its `init`
message and passes the same three numbers. `resolveWasmContextConfig(options)` turns
`ProjectMContextOptions` into it; `CONTEXT_CONFIG_FLAGS` names the bits (both are re-exported from
`projectm-context.js`, i.e. `@projectm/web/context`). The C++ side does not scrape `window.location` /
`localStorage` — query-string parsing (`?aa=1`, `?capture=1`, `?fboPrecision=high`) lives in the host JS
layer (`projectm-core.html`).

### The context ABI table (context ABI v2)

Every context field is one line of `cmake/WasmContextManifest.json`: its C++ name, JS name, kind (a
`flags` bit, or an enum with its values in numbering order), default and snapshot slot.
`node scripts/generate_wasm_context.mjs` generates from it `src/wasm/generated/WasmContextFields.hpp`
(`struct WasmContextConfig`, `WasmContextConfigFlag`, the enum ranges and defaults, the snapshot
layout), `html/generated/projectm-context-fields.js` (`CONTEXT_CONFIG_FLAGS`, the enum names, the
layout) and `packages/types/src/context-fields.ts` (`WasmContextConfig`, the attribute name types).
`npm run check:wasm-dts` fails when a generated file is not the table's output. Adding a field is a
table line plus the regenerated files; append, never renumber.

An unknown `powerPreference` is `high-performance` and an unknown `fboPrecision` is `half` (RGBA16F):
the table's defaults, on both sides (`WasmContextConfigFromArgs()`, `resolveWasmContextConfig()`).

**Snapshot versions.** `get_context_snapshot()` keeps its version-1 bit layout (nine attribute bits at
16, powerPreference at 12, the dual-FBO format at 8), so a page built before v2 still decodes a new
bundle. A v2 bundle also sets bit 30 (`extended`), which says `get_context_snapshot_ext()` answers: a
second word with the version (2) at bits 28-31, every attribute flag at 0-15 and the backend id at
16-19. The worker sends it as `contextSnapshotExt` next to `contextSnapshot`. `decodeContextSnapshot()`
reads version 1 from a snapshot without the bit, version 2 from the word, and throws on any other
version instead of reading its fields with this layout (`html/context/render.js` logs that and
reports the snapshot as unavailable).

**Reserved flag, and the backend.** `xrCompatible` (flag bit 9, #288) is in the table, off, and not
enabled: `WasmContextConfigFromArgs()` logs and drops a request for it (the context is created without
it and reports it as not granted). `backend` (`webgl`/`webgpu`) is reported, not requested: it is no
argument of `create_host_with_config()`, because a bundle draws with one backend. The WebGL 2 bundle's
snapshots say `webgl`, those of the bundle `?gpu=webgpu` loads say `webgpu` (see
[The webgpu flavor](#the-webgpu-flavor)).

| Attribute | `flags` bit | `ProjectMContext` option | Default | Rationale |
|-----------|-------------|--------------------------|---------|-----------|
| `majorVersion` / `minorVersion` | — | — (fixed 2 / 0) | 2 / 0 | WebGL 2 only (`MIN/MAX_WEBGL_VERSION=2`) |
| `antialias` | `1 << 0` | `antialias` | `false` | Everything hitting the canvas (FBO 0) is a fullscreen quad + optional sprites; MSAA is invisible on a fullscreen quad — only sprite geometry benefits (`docs/GRAPHICS_PERF_RECOVERY_PLAN.md` §5, #178). `projectm-core.html` reads `?aa=1` / `localStorage.canvasAA`. |
| `preserveDrawingBuffer` | `1 << 1` | `preserveDrawingBuffer` | `false` | Screenshot/capture hosts set `true` (`?capture=1`) for a stable back-buffer |
| `depth` | `1 << 2` | `depth` | `false` | Milkdrop's depth use lives on preset FBOs (#246). Sprites that depth-test against the canvas opt in (`?depth=1`) |
| `stencil` | `1 << 3` | `stencil` | `false` | Same reasoning as `depth`; `?depth=1` restores both |
| `alpha` | `1 << 4` | `contextAlpha` | `false`; follows `transparent` | An opaque canvas unless the page wants transparency (#135): the browser composites an alpha-less canvas without blending. A page with a runtime transparency toggle asks for it up front (`contextAlpha: true`, as `projectm-core.html` does). The `alpha` option is a **separate** canvas-CSS compositing hint and never sets this bit. See [Canvas alpha](#canvas-alpha). |
| `premultipliedAlpha` | `1 << 5` | `premultipliedAlpha` | `true` | Browser compositing default; transparency-keying hosts with straight alpha turn it off |
| `failIfMajorPerformanceCaveat` | `1 << 6` | `failIfMajorPerformanceCaveat` | `false` | Off so software GL still starts (smoke, goldens). Production hosts opt in to refuse a software renderer: init code `8`. Whether a renderer counts as a caveat is the browser's call — headless Chromium 151 with `--use-angle=swiftshader` (CI) accepts SwiftShader even for a plain `getContext()` with the flag, so the refusal path is not exercised there. |
| `explicitSwapControl` | `1 << 7` | `explicitSwapControl`, or `presentMode: 'manual'` | `false` | Manual present; needs the explicit-swap link flavor (see [Build flavors](#build-flavors)), otherwise init code `9` |
| `desynchronized` | `1 << 8` | `desynchronized` | `false` | Low-latency present hint for live hosts (may tear). The pinned Emscripten's `EmscriptenWebGLContextAttributes` has the field, so it is passed straight through; no JS-side `getContext` exists beside the C++ path. |
| `hdrOutput` | `1 << 10` | `hdrOutput` | `false` | Not a WebGL attribute: the 16-bit float canvas of the webgpu bundle ([HDR output](#hdr-output)). The WebGL 2 bundle logs and drops it. |
| `enableExtensionsByDefault` | — | (fixed on) | `true` | Lets projectM probe float/half-float FBO formats |
| `proxyContextToMainThread` | — | (fixed) | `EMSCRIPTEN_WEBGL_CONTEXT_PROXY_DISALLOW` | The context is created on the thread that renders it (main thread, or the render worker). OpenMP helpers and preset prepare threads never issue GL; a GL call from the wrong thread is a bug, not something to paper over with proxying. (Only takes effect in a link with `OFFSCREEN_FRAMEBUFFER`, i.e. the explicit-swap flavor.) |
| `powerPreference` | (own arg) | `powerPreference` | `high-performance` | `0` default, `1` low-power, `2` high-performance |
| dual-FBO precision | (own arg) | `fboPrecision` | `half` (RGBA16F) | `0` RGBA16F, `1` RGBA32F, `2` RGBA8 (`FboFloatFormat`, as `dual_fbo_get_format()` reports); consumed by `DualPingPongFramebuffer::DetectFormat()` |

Attributes are baked into the WebGL context and cannot change afterward; each host keeps its own
(#246) — see [Multi-instance host state](#multi-instance-host-state). `create_host_with_config()`
returns `0` on failure; `get_last_init_error()` then gives the [init error code](#init-error-codes)
(`4` instance cap, `2` / `6` / `7` / `8` / `9` context stage). A live host's own last `init()`
outcome is `pm_get_init_error(host)`.

**Legacy exports.** `set_context_config(antialias, preserveDrawingBuffer, depth, stencil, alpha,
powerPreference, fboPrecision)` and `create_host()` stay exported for host pages written against
older bundles. There is no process-global slot behind them any more: `set_context_config()` sets the
active host's config if that host has no context yet; otherwise it parks the request **on that host**
for the next context created — a `create_host()` issued while it is active, or its own re-creation.
It can only express the original seven attributes (premultipliedAlpha on, everything newer off). No
in-tree caller uses either; `createConfiguredHost()` only falls back to them for a bundle without
`create_host_with_config()`, and refuses a config they cannot express rather than drop part of it.

### Canvas alpha

What reaches the canvas's alpha channel is part of the contract, because with `alpha: true` the browser
composites it over the page:

- **Transparency off** (the default): every pixel has alpha 1. On an opaque canvas (`contextAlpha` off,
  the default) that is the browser's doing; on a canvas with alpha the engine fills the channel with 1
  after each direct-path frame (`FillAlphaOfOpaqueFrame()` in `WasmRenderLoop.cpp`) and the dual-FBO
  compositor writes 1. A preset's alpha channel is what its blend modes left behind (video echo,
  the darken/brighten filters), not coverage, and used to show the page through.
- **Transparency on**: valid premultiplied output. A pixel whose brightest channel is under the threshold
  is cut out to `(0, 0, 0, 0)`, every other pixel is opaque. libprojectM's transparency pass
  (`CopyTexture`), the transition shader, the flash limiter's blend and the dual-FBO compositor
  (`WasmCompositorShader.hpp`) all keep `rgb <= a`; before, a cut-out pixel kept its colour over alpha 0,
  which a premultiplied canvas adds onto the page.
- Turning transparency on for a context whose canvas has no alpha channel draws the cut-out pixels black
  and `ProjectMContext.setTransparent()` logs it once.

`ColorOutputTest` (native, `tests/libprojectM/`) holds each shader to this; `context_attributes.mjs --check`
reads the canvas pixels back in a browser.

### One canvas, one context

A canvas keeps the first WebGL context it hands out: every later `getContext()` returns that one and
ignores the attributes it is given, and destroying Emscripten's handle does not undo it. So a host
re-created on the same element — `destroy_host()` then a create, a `ProjectMContext` started again with
a different `transparent` — used to come up with the **old** attributes while its config said otherwise.

Each context the engine creates is stamped, on the canvas object, with the request it was made for.
A create that lands on a canvas stamped with a different request (or, unstamped, holding a context whose
alpha / depth / stencil / premultipliedAlpha / preserveDrawingBuffer differ: page script got there first)
destroys what it got, swaps the element for a fresh copy (`cloneNode(false)`: same id, classes, inline
style and width/height attributes, same place in the document), and creates the context again on the copy.
The copy announces itself with a bubbling `projectm-canvas-replaced` event (`detail.previous` is the old
element); `ProjectMContext` follows it, so `context.canvas` is the element being drawn into. A page that
holds the element itself should listen for it too. Context-loss recovery re-creates the context with the
same request and keeps the element.

In the render worker the canvas arrived by transfer and only the page could give it a new one, so there the
engine logs the mismatch and carries on; the snapshot below reports what the context really has.

### Reading what was negotiated

The attributes above are what the host *asks for*. What it got is `get_context_snapshot()`, one packed int
(`WasmContextSnapshotBit` in `WasmWebGLContext.hpp`), surfaced as the read-only `ProjectMContext.contextSnapshot`
after `start()`:

```js
const context = await createProjectMContext({ canvas, fboPrecision: 'high' });
context.contextSnapshot;
// { floatColorBuffer: true, floatBlend: true, loseContext: true,
//   fboFormat: 1, fboFormatName: 'RGBA32F',
//   attributes: { antialias: false, preserveDrawingBuffer: false, depth: false, stencil: false,
//                 contextAlpha: false, premultipliedAlpha: true, failIfMajorPerformanceCaveat: false,
//                 explicitSwapControl: false, desynchronized: false, powerPreference: 'high-performance' },
//   mismatches: [] }
```

On a GPU without `EXT_color_buffer_float` the same `'high'` request ends up as `RGBA16F` (if
`EXT_color_buffer_half_float` exists) or `RGBA8`, and `fboFormat` says so.

| Field | Meaning |
|-------|---------|
| `floatColorBuffer` | `EXT_color_buffer_float` is present: `RGBA16F` / `RGBA32F` render targets work |
| `floatBlend` | `EXT_float_blend` is present: blending into `RGBA32F` targets works |
| `loseContext` | `WEBGL_lose_context` is present on the context, so a loss can be simulated ([Testing context loss](#testing-context-loss)) |
| `fboFormat` / `fboFormatName` | The dual-FBO format `DetectFormat()` picked, in the `fboPrecision` numbering (`0` RGBA16F, `1` RGBA32F, `2` RGBA8). Differs from the requested `fboPrecision` when the GPU cannot do it |
| `attributes` | The context's real attributes, read from `getContextAttributes()` after creation, under the option names (`contextAlpha` is WebGL's `alpha`). `explicitSwapControl` is the request (WebGL does not report it). `null` on a bundle that predates them |
| `mismatches` | "Requested vs effective": one `{ attribute, requested, effective }` per attribute the context does not have as the config asked, logged once by `ProjectMContext` with `console.warn`. A browser may decline `antialias` or `desynchronized`; anything else means the canvas could not be given a context of its own (the render worker, see above). Manual present expects `preserveDrawingBuffer`: Emscripten creates its offscreen back buffer's context with it |

It reports and requests nothing: there is no extra context attribute. The capabilities are probed once, when the
context is created, and are independent of the format chosen (a host that asked for `fboPrecision: 'byte'` still sees
`floatColorBuffer: true` on a float-capable GPU). The object is frozen. It is `null` before `start()` resolves, on a
bundle that predates the export, and after `destroy()`. A successful context-loss recovery builds a new context, so
it is read again then. In the render-worker topology it describes the worker's context; the worker sends the value in
its `ready` and `context-recovered` messages rather than answering a `ccall`, because the main thread waits for
neither (a `ccall` for an export the bundle lacks is never answered).

#### The capability set (`contextCaps`)

`ProjectMContext.contextCaps` is the same negotiation as one typed capability set (`ProjectMContextCaps` in
`@projectm/types/context`), for callers that need "what can this context do" rather than "did I get what I asked
for". The engine fills `WasmContextCaps` once, when the context is created (`ProjectMEnableRequiredWebGLExtensions()`
and `ReadContextLimits()` in `WasmWebGLContext.cpp`), and nothing probes again: `DetectFormat()` picks the dual-FBO
format from it, the perf HUD's GPU timer only asks for `EXT_disjoint_timer_query_webgl2` on a context whose caps
say it is offered, and the page fits the canvas backing store inside `maxRenderbufferSize` (`syncCanvasSize()`;
the CSS box keeps its size and the browser upscales, as for the governor's render scale).

```js
context.contextCaps;
// { extensions: ['EXT_color_buffer_float', 'EXT_color_buffer_half_float', 'OES_texture_float_linear',
//                'EXT_float_blend', 'KHR_parallel_shader_compile', 'WEBGL_lose_context'],
//   floatColorBuffer: true, halfFloatColorBuffer: true, floatLinear: true, floatBlend: true,
//   textureFilterAnisotropic: false, parallelShaderCompile: true, loseContext: true,
//   timerQuery: false, maxTextureSize: 8192, maxRenderbufferSize: 8192, maxSamples: 4,
//   fboFormat: 0, fboFormatName: 'RGBA16F', attributes: { ... } }
```

| Field | Source |
|-------|--------|
| `extensions`, the extension booleans | The allow-list the engine enabled (the snapshot bits) |
| `timerQuery` | `EXT_disjoint_timer_query_webgl2` is in `getSupportedExtensions()` (snapshot bit 14). Offered, not enabled: the HUD enables it when it starts timing |
| `maxTextureSize`, `maxRenderbufferSize`, `maxSamples` | `get_context_limit(which)` (`WasmContextLimit`: `0` `MAX_TEXTURE_SIZE`, `1` `MAX_RENDERBUFFER_SIZE`, `2` `MAX_SAMPLES`), read once at creation. Snapshot bit 15 says the bundle answers it |
| `fboFormat`, `attributes` | As in `contextSnapshot` |

A field the bundle cannot report is `null` (`timerQuery` and the limits on a bundle without bit 15). It is read and
replaced at the same moments as `contextSnapshot`. The worker sends the limits next to the snapshot in its `ready`
and `context-recovered` messages (`contextLimits`).

### Context profiles

A context profile is a named attribute set for what the context is for. Pass `contextProfile` to
`ProjectMContext` / `createProjectMContext()`, `?profile=` to the page shell, or `context-profile` to
`<project-m-visualizer>`:

| Profile | `powerPreference` | `desynchronized` | `fboPrecision` | `feedbackPrecision` | Governor ceiling |
|---------|-------------------|------------------|----------------|---------------------|------------------|
| `quality` | high-performance | off | `half` (RGBA16F) | 16 | 0: may reach full quality |
| `balanced` | high-performance | off | `half` | `auto` | 0 |
| `battery` | low-power | off | `byte` (RGBA8) | 8 | 1: never above "regular" (64x48 mesh, Blur2 cap, 0.75x render scale) |
| `low-latency` | high-performance | on | `half` | `auto` | 0 |

`quality` is a [float feedback loop](#feedback-precision) at the display's own resolution (the canvas always follows
`devicePixelRatio`). It used to be MSAA and `RGBA32F` transitions, which cost memory and showed nothing: a preset
reaches the canvas as one full-screen quad, and `RGBA16F` already holds more than a preset's frame. No profile sets
`antialias` now.

A profile only fills the options the host left undefined, so an explicit `antialias`, `powerPreference`,
`desynchronized`, `fboPrecision` or `feedbackPrecision` wins (`?profile=battery&aa=1` is battery with MSAA). No profile is the defaults,
which are `balanced`. An unknown name is ignored. The mapping is `CONTEXT_PROFILES` in
`html/projectm-context-config.js`; the attributes go through `create_host_with_config()` like any others, and the
governor ceiling through `set_quality_tier_ceiling(tier)`: the best tier the adaptive governor may step up to, applied
at once to a running governor above it, and kept by the host across a context loss. `get_quality_tier_ceiling()`
reads it back. `<project-m-visualizer>` keeps its `power-preference` default (`default`, an embed is a guest) unless
it has a profile.

### The SDL test UI's framebuffer

`projectM-Test-UI` (`src/sdl-test-ui/setup.cpp`, `initGL()`) requests the same default framebuffer as the canvas
above: double buffered, **no alpha channel requested** (the canvas is opaque by default), **no depth, no stencil,
no multisampling**. SDL's own defaults often add a depth buffer and the driver may add MSAA, so a preset bug chased
in the test UI would otherwise disagree with the browser. Like `?aa=1` / `?depth=1` on the canvas, both are opt-in,
by environment variable. A GLES build (`ENABLE_GLES`) asks for OpenGL ES **3.0**, the API WebGL 2 exposes, so a
shader or call that needs more fails in the test UI as it does in the browser:

| Variable | Requests |
|----------|----------|
| `PROJECTM_UI_AA=1` | 4x multisampled default framebuffer |
| `PROJECTM_UI_DEPTH=1` | 24-bit depth + 8-bit stencil |
| `PROJECTM_UI_GLES32=1` | OpenGL ES 3.2 instead of 3.0 (GLES builds only) |

A context that cannot be created or made current, or a GL loader that fails, ends the UI with the error rather
than rendering with null entry points.

On startup the UI logs what the driver actually gave (`SDL_GL_GetAttribute()` after the context exists), e.g.
`Framebuffer: double buffer 1, alpha 0, depth 0, stencil 0, multisample buffers 0 (samples 0)` (a display may
still hand out an alpha channel), and warns when it
differs from the request. SDL reports a missing depth or stencil buffer on a core-profile context as a failed query
(`OpenGL error: 00000502`) with the value left at 0; the UI reads that as size 0. A display with no matching visual
(for example MSAA on Xvfb) makes window creation fail with a message naming these variables.

### Manual present (`explicitSwapControl`)

With `explicitSwapControl` on, nothing reaches the canvas until it is committed: `render_frame()`
calls `emscripten_webgl_commit_frame()` exactly once, after the compositor (on both the direct and
the dual-FBO path). No commit, no present. That is the hook offline video capture (#256 / #262)
builds on; the encoder itself is not here. `get_committed_frame_count()` counts the commits, so a
deterministic run of N ticks can be checked for exactly N. `ProjectMContext` spells the option
`presentMode: 'manual'` (or `explicitSwapControl: true`).

The frame to encode comes from `captureFrame()` / `capture_frame_*()`, read inside `render_frame()`
before the commit, from a pixel-pack buffer behind a fence on a manual-present host. That path needs
no `preserveDrawingBuffer`. See [FLASH_LIMITER.md](FLASH_LIMITER.md#frame-capture), which also
covers the opt-in temporal flash limiter applied before present.

The pinned Emscripten (6.0.x) only honours `explicitSwapControl` with `OFFSCREENCANVAS_SUPPORT` or
`OFFSCREEN_FRAMEBUFFER`: without either, `emscripten_webgl_create_context` returns 0. Browsers removed
`OffscreenCanvas.commit()`, so on a real canvas the only working mechanism is `OFFSCREEN_FRAMEBUFFER`:
FBO 0 becomes an offscreen back buffer and the commit blits it onto the canvas.
`OFFSCREENCANVAS_SUPPORT` must stay off (it proxies GL from pthreads back to the main thread and would
undo the render worker). So manual present is the separate **explicit-swap link flavor**; the
production bundle refuses the attribute up front with init code `9` instead of reporting "no WebGL 2".
The back buffer is resized by `emscripten_set_canvas_element_size()`, which `set_window_size()` calls
on both topologies; a host that changes `canvas.width` without calling `set_window_size()` leaves it at
the old size.

`tests/wasm-smoke/context_attributes.mjs --module <bundle.js> --check` (its own CI step, not part of
the default smoke) creates hosts through `create_host_with_config()` in a real browser: it reads every
attribute back from the context (`Module.ctx.getContextAttributes()`) and holds the snapshot's
`attributes` to it; re-creates a host on its element with other attributes (fresh element, event, size and
CSS carried over), with the same attributes (element kept), and on an element page script already took a
context from (replaced); reads canvas pixels back for the [canvas alpha](#canvas-alpha) contract; checks that a
`failIfMajorPerformanceCaveat` host agrees with the browser's own answer to the same request (up when
the browser accepts it, init code `8` when it refuses), and that `explicitSwapControl` is refused with
init code `9` — or, with `--explicit-swap` against the explicit-swap flavor, comes up with FBO 0
redirected to Emscripten's offscreen back buffer.

### Build flavors

`scripts/build_wasm.sh --flavor release|webgpu|profile|debug` picks the bundle (`--debug` is `--flavor debug`). A
non-release flavor writes to `cmake-build/wasm-smoke-<flavor>/`, so it never replaces the release link. `release` and
`webgpu` are the two that deploy; the build-id of any other carries a tag (`+profile`, `+debug`), so
`scripts/build_wasm.sh --stage`, `scripts/prepare_deploy_bundle.sh` and `deploy.py` refuse to ship it. The flavors are `projectM_wasm` cache options, which
`scripts/build_wasm_smoke_wrapper.sh` sets from the environment variables of the same name and resets on every run;
the link options below can be combined with any flavor.

| Flavor / option | Adds | For |
|-----------------|------|-----|
| `release` (default) | nothing | The deployed bundle. `--emit-symbol-map` writes `<bundle>.js.symbols` beside it |
| `webgpu` | Libraries built with `ENABLE_WEBGPU=ON` and `ENABLE_WGSL_EMIT=ON`, in a build and an install directory of their own (`cmake-build-wasm-webgpu`, `install-wasm-webgpu`); `--use-port=emdawnwebgpu`; `WasmWebGpu.cpp` | The bundle `?gpu=webgpu` and `?gpu=auto` load; see [The webgpu flavor](#the-webgpu-flavor). Deployed next to the release one |
| `profile` (`PROJECTM_WASM_PROFILE=1`) | wrapper TUs `-g`; link `-g2 --profiling-funcs -gseparate-dwarf=<bundle>.debug.wasm -sSEPARATE_DWARF_URL=<bundle>.debug.wasm`. A full `--flavor profile` build also compiles the libraries with `-g` (`PROJECTM_WASM_DEBUG_INFO`) | DevTools profiles and stack traces with function names (the name section stays in the `.wasm`), and file:line through the split DWARF ([Symbolizing a production stack trace](#symbolizing-a-production-stack-trace)). Still `-O3` and `NDEBUG`, but the link warns `-Wlimited-postlink-optimizations`: wasm-opt keeps the DWARF valid, so it is not the release binary (2.87 MB `.wasm` against 1.96 MB, glue unminified). Never deployed |
| `debug` (`PROJECTM_WASM_DEBUG=1`) | `-sASSERTIONS=2 -sSAFE_HEAP=1 -sSTACK_OVERFLOW_CHECK=2` | Runtime checks: wild pointers, stack overflow on any thread, pthread-pool exhaustion warnings. CI runs the smoke, the host churn test (`tests/wasm-smoke/host_churn.mjs`) and the deepest-nesting presets (`scripts/deepest_presets.mjs`) on it |
| `PROJECTM_WASM_GL_DEBUG=1` | `-sGL_TRACK_ERRORS=1 -sGL_ASSERTIONS=1` | A bad context attribute or GL call is reported instead of showing as a black canvas. Production keeps `GL_TRACK_ERRORS=0` (`+gl-debug`) |
| `PROJECTM_WASM_EXPLICIT_SWAP=1` | `-sOFFSCREEN_FRAMEBUFFER=1`, `-DPROJECTM_WASM_OFFSCREEN_FRAMEBUFFER=1` | `explicitSwapControl` (manual present) (`+explicit-swap`) |
| `PROJECTM_WASM_MALLOC=dlmalloc` | `-sMALLOC=dlmalloc` instead of `mimalloc` | The allocator A/B ([docs/PERFORMANCE.md "Allocator"](PERFORMANCE.md#allocator-mimalloc-vs-dlmalloc)) (`+dlmalloc`) |

`PROJECTM_WASM_DEBUG_INFO` is a library switch like `PROJECTM_WASM_LTO`: `--flavor profile` sets it, every other full
build clears it, and switching rebuilds the libraries. Libraries compiled with `-g` do not link to the release binary
(emsdk 6.0.6: the `.wasm` and the symbol map differ), so any link against them is tagged `+debug-info` and cannot be
staged. A `--link-only --flavor profile` against release libraries (what CI does) has DWARF for the wrapper TUs only;
the name section still names every function.

The [flag matrix](#flag-matrix-cmake-lib-link-vs-bundle-link) has the settings every flavor shares, and
`tests/wasm-smoke/link-flags/<flavor>.txt` the exact compile and link lines of each one.

#### The webgpu flavor

The same host wrapper and engine, drawing with `WgpuDevice` ([`RENDER_DEVICE.md` "The WebGPU
backend"](RENDER_DEVICE.md#the-webgpu-backend)) instead of WebGL. It is a second bundle, not a second renderer in the
first one: it draws with WebGPU only, and the release bundle has nothing of it.

```bash
scripts/build_wasm.sh --flavor webgpu            # -> cmake-build/wasm-smoke-webgpu/
scripts/build_wasm.sh --flavor webgpu --stage    # ... staged as projectm-v.<ver>webgpu-thread.{js,wasm}
```

**The device comes from the page.** `requestAdapter()` and `requestDevice()` resolve on the event loop, and C++ cannot
wait for that without `ASYNCIFY` or JSPI. The bundle links neither, and an init split in two calls would have changed
the ABI for every host. So the page requests the device *before* it creates the host and stores it on the canvas:

```js
canvas[Symbol.for('projectm.webgpuDevice')] = device;   // null while there is none
const host = Module._create_host_with_config(...);      // one synchronous call, as on WebGL
```

`projectm_webgpu_context_create_for_canvas()` (`Device/Wgpu/WgpuCanvas.cpp`) finds the canvas by the host's selector and
imports that `GPUDevice`. Without one, or when the canvas has already given out a WebGL context, create fails with
init code `10`. `html/projectm-webgpu.ts` does the page's half for the main thread and `html/worker/webgpu.ts` for the
render worker, where the device has to be requested in the worker: a `GPUDevice` cannot be posted. `ProjectMContext`
calls them, so an embedder only sets `gpu`. A host that calls the exports itself has to do the same.

**A frame** is drawn into a target of the host and copied to the canvas at its end. That copy holds the one Y flip.

**A lost device never comes back**, unlike a WebGL context. The page hears `device.lost`, tears the engine down
(`pm_context_lost(host)`), requests a new device, stores it and calls `init()` again, which returns `5` until the new
device is there. The overlay, the replay of the last preset and the settings are those of
[WebGL Context Loss Recovery](#webgl-context-loss-recovery).

What differs from the WebGL 2 bundle:

- Per-pixel equations run on the CPU: the compute path is Phase E of [ADR 0002](adr/0002-wgsl-shader-path.md). The
  perf HUD says so, and `?perPixelEval=gpu` changes nothing.
- `capture_frame_*()` is always asynchronous: nothing in a browser can wait for a readback. Poll it, as after
  a manual present.
- There is no manual present. `explicitSwapControl` and `presentMode: 'manual'` keep the WebGL 2 bundle.
- The canvas has no MSAA, depth or stencil. A request for one is listed in `contextSnapshot.mismatches`;
  `contextSnapshot.backend` is `'webgpu'`.
- There are no GPU stage timings in the HUD (`timestamp-query` is not used yet).

Size, 2026-12-25: 2.68 MB of `.wasm` and 186 KB of glue against 2.00 MB and 203 KB, or 645 KB against 558 KB as
Brotli.

**Picking it.** `?gpu=webgl|webgpu|auto` (or the `gpu` option, or the stored setting) in
[the parameter registry](HOST_LAYER.md); the default is `webgl`. `auto` loads this bundle when `requestAdapter()`
gives out an adapter and `pm/builds.json` lists a WebGPU build of the version, and otherwise the WebGL 2 bundle, with an
info line in the log. `webgpu` makes the same choice and warns when it falls back. `onGpuFallback` gets the reason
either way.

**Tests.** `tests/wasm-smoke/webgpu.mjs` draws presets with both bundles in Chromium (SwiftShader's WebGPU adapter)
and compares the frames, then crossfades, destroys the device and leaves a canvas without one.
`tests/wasm-smoke/gpu_switch.mjs` goes through `ProjectMContext` on both topologies: `?gpu=webgpu`, `?gpu=auto` with and
without an adapter, and recovery from `device.destroy()`. Both run in `build_emscripten.yml`.

#### Settings every flavor shares

The production `-s` settings are otherwise unchanged: `MIN/MAX_WEBGL_VERSION=2`, `FULL_ES2=0`,
`FULL_ES3=0`, `GL_ENABLE_GET_PROC_ADDRESS=1`, `GL_TRACK_ERRORS=0`, `ALLOW_MEMORY_GROWTH=0`,
`INITIAL_MEMORY=256mb`, `MALLOC=mimalloc`, no `ASYNCIFY`, and **no `OFFSCREENCANVAS_SUPPORT`** — the
worker path registers the transferred canvas on `specialHTMLTargets['#mcanvas']` on purpose, and
turning that setting on would proxy GL back to the main thread.

The float extensions (`EXT_color_buffer_float`, `EXT_color_buffer_half_float`, `EXT_float_blend`,
`OES_texture_float_linear`) are enabled in one place, `ProjectMEnableRequiredWebGLExtensions()`, right after
the context is made current; what it found is the host's `WasmContextCaps`, which `DetectFormat()` and the
snapshot read instead of asking WebGL again. Browser presentation does **not** call `eglSwapBuffers()` — frames are
presented when the WebGL canvas is composited by the browser (or, with `explicitSwapControl`, when committed).

### Canvas color space

After the context is current, `ProjectMApplyCanvasColorSpace()` sets
`drawingBufferColorSpace` and `unpackColorSpace` to `"srgb"` when the browser
exposes those WebGL color-management properties. Milkdrop content is authored
in an sRGB / Rec.709-like cube; pinning the tag keeps that look stable on
Display-P3 panels (the compositor maps sRGB → the display) instead of
reinterpreting the same RGB numbers as P3.

This runs for both the main-thread canvas and the OffscreenCanvas render-worker
path (via Emscripten's `GLctx`). Float intermediates, i.e. the dual FBOs and the
[feedback loop](#feedback-precision), hold sRGB-encoded 0..1 like the 8-bit ones: they
are precision, not a wider gamut. A WebGL canvas is always 8-bit sRGB. Do **not** set
`drawingBufferColorSpace = "display-p3"` without a final sRGB→P3 convert in the
compositor: that would change how every preset looks. The canvas that does have that
convert is the WebGPU one below.

### HDR output

`hdrOutput: true` on `ProjectMContext`, or `?gpu=webgpu&hdr=1` on the page. Off by default, and only on the
[webgpu flavor](#the-webgpu-flavor). The canvas is then `rgba16float` with `colorSpace: 'display-p3'` and
`toneMapping: { mode: 'extended' }`, where 1.0 is the white of the page and larger values are shown brighter, as far
as the display goes.

**Only the finished picture goes above 1.0.** Presets, the feedback loop, transitions, sprites and the flash limiter
all work in 0..1 sRGB as before. The curve is in the copy to the canvas (`WgpuContext::Present()` with a
`Wgpu::HdrOutput`):

1. sRGB decode; from here on it is linear light.
2. Highlights: from linear 0.25 (sRGB 0.54) the colour is multiplied by a factor that rises smoothly up to 2 at
   white, one stop above the page's own. The factor is the same for all three channels, so hues stay. Everything
   darker is exactly what an SDR canvas shows.
3. BT.709 to Display P3 primaries.
4. The sRGB transfer function, continued above 1.0.

The host's canvas target is `RGBA16F` as well, so the curve does not widen 8-bit steps. For smooth gradients use it
with `?feedback=16`.

**With the flash limiter on, the peak is 1.0** (no highlights): the curve comes after the limiter and would widen the
changes of brightness it lets through. See [`FLASH_LIMITER.md`](FLASH_LIMITER.md).

**When there is no HDR.** The page asks `matchMedia('(dynamic-range: high)')` before it creates the engine (a render
worker has no `matchMedia`) and leaves the request out on an SDR display. The engine configures the canvas and reads
`getConfiguration()` back, because a browser ignores configuration members it does not know. If the canvas did not
become an HDR one, it is configured again in the browser's preferred 8-bit format. Neither is an error.
`contextSnapshot.attributes.hdrOutput` says whether the canvas is an HDR one, and `contextSnapshot.mismatches` lists a
request the browser refused. The display is asked once per context: a window moved to another screen keeps its canvas,
which the browser then tone maps for that screen.

`capture_frame_*()` reads the target before the curve, so a capture is the SDR picture.

Native hosts have the same curve in `projectm_webgpu_present_hdr()` (`render_webgpu.h`), for a 16-bit float surface in
extended sRGB or Display P3. `WgpuHdrPresentTest` checks it on Dawn.

## Configurable canvas selectors

Historically the WASM host hardcoded `#mcanvas` / `#scanvas`. Those remain the **defaults** for
backward compatibility. Hosts can override the CSS selectors used for WebGL context creation and
`set_window_size()`:

| API | Binding | Behavior |
|-----|---------|----------|
| `Module.primaryCanvasSelector` / `Module.secondaryCanvasSelector` | `createModule({...})` factory config | Read once at `init()` when selectors were not set via C API |
| `set_canvas_selectors(primary, secondary)` | `ccall` | Store selectors for subsequent `init` / resize |
| `init_with_canvases(primary, secondary)` | `ccall` | Set selectors then call `init()` |
| `rebind_canvases(primary, secondary)` | `ccall` | Tear down engine + GL, then `init()` on new selectors (**single-instance rebind**) |

`ProjectMContext` / `<project-m-visualizer>` assign unique canvas element ids (e.g.
`pm-main-canvas-…`) and call `init_with_canvases` — they do **not** require page-global
`#mcanvas` / `#scanvas`.

### Multi-instance story (memory)

Two engines in **one** Module are now supported (#168 Phase B). Per-instance host state
(`AppData`, the dual-FBO manager, transition timeline, quality governor, audio-source flag,
WebGL context + its attribute config, canvas selectors, PCM ring, and in-flight shader-cache
key) lives in a heap-allocated `WasmHost` — see
[Multi-instance host state](#multi-instance-host-state) below. The instance count is capped at
`max_host_count()` (**2** for v1: A/B, compare-two-presets).

| Approach | Supported? | Memory notes |
|----------|:----------:|--------------|
| One Module, one visualizer, configurable selectors | **yes** | One `INITIAL_MEMORY` reservation (**256mb**, fixed: `ALLOW_MEMORY_GROWTH=0`, see [Heap model](#heap-model)) |
| One Module, `rebind_canvases()` to switch surfaces | **yes** | Same Module; only one surface active |
| Two visualizers in one document sharing one Module (`create_host()`) | **yes** (cap 2) | One `INITIAL_MEMORY` reservation; two engines + two dual-FBO pairs on the same heap |
| Three+ engines in one Module | **no** | `create_host()` past `max_host_count()` returns 0 with a typed error rather than sharing GL state |
| Two Module instantiations in one document | **avoid** | ≈256 MiB+ each (`INITIAL_MEMORY`); can still OOM low-RAM mobile |
| Multi-embed via **cross-origin-isolated iframes** | **yes** | One Module per iframe; isolate COOP/COEP on the iframe origin |

For A/B in one Module, boot one Module with `bootProjectMSharedModule()` and give each
`ProjectMContext` (or `<project-m-visualizer>`) a `sharedModule` — see
`html/embed-multi-same-module.html`. The cross-origin-isolated **iframe** recipe
(one Module per iframe, see [DEPLOYMENT.md](DEPLOYMENT.md#cross-origin-isolation-coopcoep))
remains the escape hatch for full isolation or more than two engines.

### Multi-instance host state

Every former process-global host variable now lives in a heap `WasmHost`
(`src/wasm/WasmHost.hpp`). `src/wasm/WasmHost.cpp` owns a small registry (the ONE remaining
host-level global: the active-host pointer + a slot array capped at `kMaxHosts`) and exposes
the multi-instance C exports:

| Export | Purpose |
|--------|---------|
| `create_host(primary, secondary)` | Allocate + init an engine on the given canvases; returns an opaque handle (0 at the cap or on init failure) |
| `set_active_host(handle)` | Select which host the no-handle exports operate on and make its WebGL context current (0 = default host) |
| `get_active_host()` | Opaque handle of the active host (0 if none) |
| `destroy_host(handle)` | Tear down and free a host created with `create_host()` |
| `host_count()` / `max_host_count()` | Live instance count / compile-time cap |

Every engine export has a `pm_<name>(host, ...)` form that names its host (ABI v2, #352; see
[WASM_JS_API.md "ABI v2"](WASM_JS_API.md#abi-v2-every-export-names-its-host)), and that is what
`ProjectMContext`, the render worker and the PCM ring helpers call: nothing in the host layer
selects a host any more. The handle-less names are compat shims that forward to the `pm_` form
with the **active** host, for one bundle version; legacy no-handle callers keep working against
a lazily-created compat **default** host (slot 0), so a single-instance page needs no changes.
The shared Emscripten main loop renders each started host in turn, making each one current for
its frame, and does not change which host is active.

`set_active_host(0)` selects the first live host (the default host on single-instance pages).
`pm_<name>(0, ...)` is the implicit default host a legacy `init()` brought up, never "whichever
is active".

**Per-instance vs. still process-global.** Rendering, transitions, the idle-FBO release
(#199), the quality governor (#178), and — since #246 (Phase C) — the context config, the PCM
ring and the shader-cache key are per-host:

- **WebGL context config.** An argument of `create_host_with_config()`, stored on the new host
  before its context is created; nothing process-wide. A host's config is never rewritten once its
  context exists. The legacy `create_host()` inherits the previous host's config, or one a legacy
  `set_context_config()` parked on the previous host (see [WebGL context attributes](#webgl-context-attributes)).
- **PCM ring.** Each host owns its ring; `pm_pcm_ring_*` / `pm_get_pcm_ring_*` and the
  per-frame drain operate on the host they name, so draining host A never consumes host B's
  writes. JS picks a ring with `feedPcmThroughRing(module, buf, { hostHandle })` /
  `getPcmRingWriter(module, hostHandle)` (`html/projectm-pcm-ring.js`). A released ring the
  AudioWorklet may have mapped is **parked** (never reused or freed) until the processor answers
  its `pcmRingDetach` with `pcmRingDetached` (`pcm_ring_release_retired()`); other released
  rings, and acknowledged ones, go to a small reuse pool, so a main-thread producer that writes
  once more from a cached view bleeds into a ring of the same size instead of reallocated heap.
  `pcm_ring_parked_count()` reports the park; `tests/wasm-smoke/host_churn.html` re-inits a ring
  ten times through the handshake under SAFE_HEAP.
- **Transpiled-GLSL shader cache.** Load state is per host, and the key handed to libprojectM is
  namespaced with the host handle (`host<handle>|<key>`). `set_active_host()` re-arms
  libprojectM's single process-wide key for the newly active host, so concurrent loads cannot
  serve host A's GLSL to host B. The store hook strips the namespace, so the IndexedDB store
  still shares compiled GLSL across hosts by preset key.

Still shared, by design:

- **Web Audio worklet.** One `AudioContext` + one worklet node per page
  (`projectMAudioContext_Global_Cpp` / `projectMWorkletNode_Global_Cpp`), both created by the
  page (`ensureWorkletReady()`, `html/projectm-worklet-playback.js`); the engine creates neither
  (before #352 B its `init()` created the context in the in-page topology). The node is sent one
  `pcmRing` descriptor per host (tagged `hostHandle`, withdrawn with `pcmRingDetach`) and writes
  each quantum into every attached ring; without cross-origin isolation the `pcmData` fallback
  handler fans out over `Module.__pmPcmRings` instead. Every engine therefore hears the same
  worklet source; per-engine sources are the host's job (`feedPcmThroughRing(…, { hostHandle })`)
  until the in-page audio engine (#228) lands.
- **Emscripten main loop** (`g_mainLoopRegistered`): one loop services every started host.
- **The page-event queue** (`Module.pmEventQueue`, `src/wasm/WasmEvents.cpp`): every page
  callback is queued, tagged with its host, and delivered once no engine code is on the stack.
  See [WASM_JS_API.md, Events are delivered after the frame](WASM_JS_API.md#events-are-delivered-after-the-frame).

What used to be per process and is now per host: the init error (`pm_get_init_error()`), the
deterministic seed and clock, the render-path switches (each engine's `EngineContext`, no more
`setenv()`), and the perf HUD's frame timings. See
[WASM_JS_API.md, Engine state that left the Module](WASM_JS_API.md#engine-state-that-left-the-module-352-b).

`kMaxHosts` is `PROJECTM_WASM_MAX_HOSTS` (4) in `cmake/EmscriptenWasmFlags.cmake`, and the
pthread pool is derived from it (one preset prepare thread per host), so raising it costs one
pre-spawned Worker per host and nothing else. `scripts/check_wasm_host_globals.sh` (run by the C++
format gate) rejects object-like `#define` aliases of `WasmHost` state in `src/wasm/`, and any call
to `Host()` or `SetActiveHost()` outside the compat layer (`WasmHost.cpp`,
`WasmLegacyExports.cpp`). Given the Emscripten build dir (`build_emscripten.yml` does), it also
reads the wrapper's objects with `llvm-nm` and fails on any writable static (namespace-scope,
static member, or function-local) not listed, with its reason, in
`scripts/wasm_globals_allowlist.txt`.

## Building the bundle

One command builds what CI tests and what `deploy.py` uploads:

```bash
source /path/to/emsdk/emsdk_env.sh        # 7.0.5, see "Emscripten SDK version"
scripts/build_wasm.sh                     # libraries + link + checks -> cmake-build/wasm-smoke/
scripts/build_wasm.sh --stage             # ... and stage for deploy.py (repo root + pm/)
scripts/build_wasm.sh --flavor webgpu     # the WebGPU bundle -> cmake-build/wasm-smoke-webgpu/
scripts/build_wasm.sh --lto               # whole-program LTO (rebuilds the libraries)
scripts/build_wasm.sh --link-only --debug # runtime-checks flavor -> cmake-build/wasm-smoke-debug/
```

`build_emscripten.yml` and `scripts/colab_build.sh` run the same script. It runs, in order:
`scripts/build_wasm_install.sh` (incremental configure/build/install of the static libraries,
Release, so `NDEBUG`), `scripts/build_wasm_smoke_wrapper.sh` (builds the `projectM_wasm` target
in that build dir and copies it to `OUT_DIR`),
`scripts/check_wasm_bundle_features.sh` (below) and, with `--stage`,
`scripts/prepare_deploy_bundle.sh`. Defaults: `INSTALL_DIR=install`,
`CMAKE_BUILD_DIR=cmake-build-wasm`, `OUT_DIR=cmake-build/wasm-smoke`; `--help` lists the rest.

**Nothing changes the binary after the link.** At `-O3` the link already runs `wasm-opt -O3`; the
old `optimize.sh` ran it a second time on the *staged* bundle (saving 604 B, 0.04%) plus an
optional WasmEdge AOT pass browsers cannot use, after the hashes and the `.br`/`.gz` copies were
made, so the deployed bundle was one no gate had seen. It is now `scripts/optimize.sh`, benchmarks
only. `scripts/build_projectm.sh` (hardcoded `/root/emsdk`, host-built projectm-eval, install to
`/usr/local`) and `git.sh` are gone.

**The wrapper compiles like the library.** The `src/wasm/` TUs include internal libprojectM
headers, so they must see the same `config.h` and compile definitions (`PRJM_F_SIZE`,
`PROJECTM_STATIC_DEFINE`, `NDEBUG`, …) or the two halves disagree on a type's layout (an ODR
violation the linker does not report). The `projectM_wasm` target (`src/wasm/CMakeLists.txt`) gets
them from the libprojectM object libraries' `COMPILE_DEFINITIONS` and the global `-include
config.h`, in the same build dir, and resets everything else it would inherit (warning set,
visibility, PIC), so it compiles the way the hand-written `em++` link it replaced did: the bundle
is byte-identical (checked 2026-10-29 for the default, `+debug`, `+gl-debug` and `+explicit-swap`
flavors). Do not set a visibility preset on it: even `-fvisibility=default` changes the objects.
LTO follows the libraries' `PROJECTM_WASM_LTO` cache entry, and the script fails if
`PROJECTM_WASM_LTO` in the environment says otherwise. `scripts/check_cpp_tidy.sh` reads the
target's command lines from `compile_commands.json`.

**`<bundle>.build-id`.** Line 1 is the source fingerprint (`scripts/wasm_source_fingerprint.sh`)
plus the flavor tags. Then `key=value` facts: `wasm-sha256` and `js-sha256` of the linked
binary and glue, `lto-libs` / `lto-link`, `ndebug`, `gpu` (`webgl` or `webgpu`), `emcc`. Staging rewrites the glue's bundle name,
so the staged id carries the staged `js-sha256` and the link's as `link-js-sha256`. Two builds of the
same tree with the same SDK give the same hashes, in any build directory (checked 2026-10-23: a
fresh `cmake-build-wasm-repro` and an incremental `cmake-build-wasm-bw` both produced
`wasm-sha256=941a0ab7…`).

## Emscripten flag single source of truth

WASM compile/link flags, `EXPORTED_FUNCTIONS`, and the OpenMP/pthread pool cap are defined in
`cmake/EmscriptenWasmFlags.cmake`. That module drives:

- The `ENABLE_EMSCRIPTEN` block in `CMakeLists.txt` (static lib build)
- The generated `scripts/wasm_link_common.inc.sh` (final `projectM_emscripten.cpp` wrapper link)
- The generated `cmake/generated/ProjectMWasmBuildConfig.hpp` (`kWasmOpenMpThreads`,
  `kWasmPresetPrepareThreads`, `kWasmPthreadPoolSize`, `kWasmStackSize`, `kWasmPthreadStackSize`)
- The `projectM_wasm` target in `src/wasm/CMakeLists.txt` (the bundle link itself; see
  [Building the bundle](#building-the-bundle))

The thread counts are constants in the module, not cache options: the pool size is baked into both
the link (`PTHREAD_POOL_SIZE`) and the header's `static_assert`, and a smaller pool than OpenMP plus
the prepare threads need brings back the lazy-Worker hang (see "Main-thread freeze on 033/034"). A
`-DPROJECTM_WASM_PTHREAD_POOL_SIZE=…` that disagrees is a configure error, and the wrapper link
rejects a `PROJECTM_WASM_PTHREAD_POOL_SIZE` environment override.

**Stacks.** `STACK_SIZE=1MB` (main thread) and `DEFAULT_PTHREAD_STACK_SIZE=512KB` (every pthread,
the preset prepare thread included). Emscripten's defaults are 64 KB each. The prepare thread parses
equations (projectM-eval) and transpiles shaders (hlslparser), and both recurse once per nesting
level: `tests/libprojectM/data/PresetPrepare/prepare-deep-nesting.milk` (64 levels) overflows a
64 KB pthread stack on the `--debug` link, 32 levels fit, and 512 KB handles 256. Real presets nest
at most 5 deep (`node scripts/deepest_presets.mjs --verbose`). Six pthreads cost 3 MB of the
256 MB heap.

**`INVOKE_RUN=0`** is in the canonical wrapper list (every host calls `init*()` /
`create_host*()` itself). Evaluated and **not** adopted (2026-10-23, same tree, glue sizes):
`-sTEXTDECODER=2` saves 401 B raw / 158 B gzip, and `-sINCOMING_MODULE_JS_API=[…]` (the 14
properties any host in `html/`, `packages/web/` or the tests passes to `createModule`) saves
744 B / 265 B. The `.wasm` is unchanged either way. The first drops the decoder fallback for
no measurable gain; the second makes any `Module` property a host passes that is missing from the
list silently ignored. Neither is worth that.

**`-fno-strict-aliasing`, `-fno-math-errno`** are `PROJECTM_WASM_CODEGEN_COMPILE_FLAGS`, not SIMD
flags. An audit with GCC `-O3 -fstrict-aliasing -Wstrict-aliasing=2` over the native build
(2026-10-23) found nothing, and the SIMD code in `WaveformAligner` loads and stores through
`wasm_v128_load`/`wasm_v128_store`, which are `may_alias`. The flag stays as a safety net for the
vendored code; dropping it would need a golden-image run.

Regenerate derived artifacts after editing the CMake module:

```bash
scripts/sync_wasm_link_common.sh
```

CI runs `scripts/verify_wasm_link_common.sh` to ensure generated files are committed in sync.

JavaScript wrappers are generated into `html/generated/projectm-wasm-api.js`, with their declarations in `packages/types/src/wasm-api.d.ts` (`@projectm/types/wasm-api`), from `cmake/WasmApiManifest.cmake`. See [WASM_JS_API.md](WASM_JS_API.md).

## Wasm feature floor

An engine that lacks a feature used by any one instruction rejects the **whole** module at
`WebAssembly.compile` time, and the page reports it as a generic init failure, not as a missing code
path. So the bundle is built for exactly one feature set, the one every target browser compiles:

| Feature (flag) | Chrome | Firefox | Safari |
|---|---|---|---|
| Threads + shared memory (`-pthread`) | 74 | 79 | 14.1 (iOS 14.5) |
| Fixed-width SIMD (`-msimd128`) | 91 | 89 | 16.4 |
| Exception handling, legacy encoding (`-fwasm-exceptions`, emsdk 7.0.5) | 95 | 100 | 15.2 |
| Bulk memory, sign-ext, non-trapping float-to-int, mutable globals | older than all of the above | | |

Safari 16.4 is therefore the floor. What is deliberately **not** used:

- **Relaxed SIMD** (`-mrelaxed-simd`): Safari ships it only behind a JavaScriptCore flag, so the
  bundle used to fail to compile there at all. It was worth 34 compiler-contracted
  `f32x4`/`f64x2.relaxed_madd` instructions, none in the per-pixel mesh loop (preset per-frame
  bookkeeping, one-off noise-texture generation, `stb_image` decode). Dropping it moved a few
  `000-empty` pixels by up to 7/255 on one channel, under the golden gate's per-pixel threshold
  (all 26 goldens still pass). A second, relaxed bundle tier plus a probing loader would have
  doubled CI and the deploy for no measurable win. Revisit only with a benchmark that shows one.
- **Memory64**: not in Safari.
- **JSPI** (`-sJSPI`): nothing suspends the wasm stack since presets are prepared on a pthread
  (see [Preset loading](#preset-loading)), so there is nothing for it to replace. ASYNCIFY is gone,
  not waiting for JSPI.

`scripts/check_wasm_bundle_features.sh <bundle>.wasm` disassembles the linked bundle and fails on
relaxed-SIMD or Memory64 instructions; `build_emscripten.yml` runs it because Chromium, which runs
every browser gate, supports all of them and would never notice. It also covers prebuilt archives
the link pulls in (`omp/libomp.a`). `scripts/build_wasm.sh` runs it on every link, and it checks the
build as well: main and pthread stack sizes match `ProjectMWasmBuildConfig.hpp` (read from the
binary and glue, not from the flags), every TU was built with `NDEBUG` (no `__assert_fail` in the
symbol map, except on the `--debug` flavor whose `ASSERTIONS` libc legitimately has it), and the
`.build-id`'s `lto-libs` equals `lto-link`. Browser minimums above are from
[webassembly.org/features](https://webassembly.org/features/) as of 2026-09.

## Heap model

The heap is fixed: `INITIAL_MEMORY=256mb`, `ALLOW_MEMORY_GROWTH=0`. The measured high-water mark is
**19.25 MiB**, runtime and pthread stacks included. It was measured with
`tests/wasm-smoke/measure-heap.mjs` on a relink with `-sINITIAL_MEMORY=16mb`, so any allocation past
16 MiB shows up as growth, and it was the same at 1920x1080 and 3840x2160 for `000-empty`,
`110-per_pixel`, `261-compshader-noisevol_lq`, `270-compshader-solid-color`, and the heavy
`presets/custom/` presets `milk001_variant`, `milk011` and `fractal_tunnel_grok`, across a
dual-FBO transition. Framebuffers and textures live in GPU memory, not the heap. A forced 64 MB
`malloc` did show up (19.25 to 89.5 MiB), so the probe does see growth. 256 MB is about 13x the
high-water mark and the same initial reservation as before, so nothing that fit before can fail now.

The old `ALLOW_MEMORY_GROWTH=1` + `MAXIMUM_MEMORY=4gb` cost three things:

1. The browser reserved **4 GB** of address space for the shared memory up front, which low-memory
   mobile refuses (init error `3`).
2. With pthreads, every heap access from JS went through a `growMemViews()` check: 303 call sites in
   the glue, GL calls included (`emcc -Wpthreads-mem-growth`).
3. A maximum over 2 GB turned off WebGL2's garbage-free upload APIs (`tools/link.py`, for
   Firefox < 151), so every `glUniform*v` allocated a subarray view.

Together with dropping embind, the JS glue went from 208,899 to 187,681 bytes (-10%).
`-sGROWABLE_ARRAYBUFFERS` is not needed now that nothing grows.

To re-measure after a change that could allocate much more (bigger meshes, image textures, more
hosts), relink with `PROJECTM_WASM_EXTRA_LINK_FLAGS=-sINITIAL_MEMORY=16mb` and run
`measure-heap.mjs` with `PROJECTM_HEAP_WIDTH`/`PROJECTM_HEAP_HEIGHT`. Raise `INITIAL_MEMORY` if the
high-water mark gets within 4x of it; turn growth back on only if a real workload cannot be bounded.

## Symbolizing a production stack trace

`scripts/symbolize_wasm_trace.mjs` rewrites the wasm frames of a pasted browser stack trace (Chrome's
`wasm-function[N]:0x...`, Firefox's `name@...wasm:wasm-function[N]:0x...`, Safari's `wasm-function[N]@[wasm code]`):

```bash
node scripts/symbolize_wasm_trace.mjs --symbols projectm-v.040-thread.symbols < trace.txt
```

```bash
node scripts/symbolize_wasm_trace.mjs --dwarf cmake-build/wasm-smoke-profile/projectm-v.030-thread.debug.wasm trace.txt
```

| Source | From | Gives |
|--------|------|-------|
| `--symbols <file>` | The release link's `--emit-symbol-map`: `<bundle>.js.symbols`, staged by `prepare_deploy_bundle.sh` as `projectm-v.<version>-thread.symbols` (gitignored, not uploaded: keep it for every version you deploy) | Function names by index. The index includes imports, so the browser's number is used as printed |
| `--wasm <file>` | A `.wasm` that kept its name section (the profile flavor's) | Function names by index |
| `--dwarf <file>` | The profile flavor's `<bundle>.debug.wasm` | Function, file:line:column and inlined frames, through `llvm-symbolizer` (emsdk's; `--llvm-symbolizer` or `$LLVM_SYMBOLIZER` to point elsewhere). Needs the frame's byte offset, which Safari does not print |

A source only means something for the link that produced the trace: two links number functions differently, and the
symbolizer cannot tell (it exits 1 only when no frame resolves at all). The release `.wasm` has no names and no
DWARF, so a production trace takes that version's `.symbols`; for file and line, reproduce on a profile build. The
release link's wasm-opt inlines more than clang did, so a release frame names the function the code ended up in.

`tests/wasm-smoke/symbolize_trap.mjs` is the round trip CI runs on both flavors: the internal test hook
`debug_force_trap()` executes a wasm `unreachable` (an out-of-bounds load would be the natural trap, but sandboxed
Chromium can kill the renderer on one instead of throwing), and the trace must resolve through the symbol map, and
on the profile flavor through the name section and the DWARF to the `__builtin_trap()` line in
`src/wasm/projectM_emscripten.cpp`.

## Deploy staleness guard

`scripts/build_wasm_smoke_wrapper.sh` writes `projectm-v.030-thread.build-id` next to its outputs
(format in [Building the bundle](#building-the-bundle)). Line 1, the source fingerprint
(`scripts/wasm_source_fingerprint.sh`: working-tree contents of `src/`, `vendor/`, `cmake/`, the
build scripts, submodule commits and the extra-link-flags knob), answers "was this built from this
tree"; the binary hashes answer "is this the binary that was built".
`scripts/prepare_deploy_bundle.sh` rebuilds by default (through `scripts/build_wasm.sh`) and stages
the id as `<bundle>.build-id`. `deploy.py` refuses to upload:

- a canonical bundle whose fingerprint does not match the tree it runs from
  (`--allow-stale-wasm` overrides), and
- any staged copy (`<bundle>.wasm`, `.js`, `pm/` mirrors, their `.br`/`.gz`, legacy
  `.1ijs`/`.3ijs`) that does not decode to the build-id's `wasm-sha256` / `js-sha256`. Not
  overridable: that file is a binary nobody tested.

The WebGPU bundle (`<bundle>webgpu-thread`) goes through the same checks when it is staged, against its own
build-id.

`python3 deploy.py --check-bundle` runs both checks without the network; `build_emscripten.yml` runs
it after `scripts/build_wasm.sh --stage`. `PROJECTM_DEPLOY_REUSE_BUILD=1` lets
`prepare_deploy_bundle.sh` skip the rebuild, but only for outputs whose fingerprint matches.

## WASM host source layout

The Emscripten host wrapper was historically a single ~3100-line
`projectM_emscripten.cpp`. It is now split into focused translation units, all
living under `src/wasm/` and sharing `ProjectMWasmInternal.hpp` for the common
Emscripten/projectM/GL includes and the small amount of cross-TU state:

| File | Responsibility |
|------|----------------|
| `projectM_emscripten.cpp` | Engine lifecycle: init / rebind / destruct / context-loss, engine setters, `main()` |
| `WasmHost.hpp` / `WasmHost.cpp` | Per-instance `WasmHost` struct (all former host globals), the host registry + active-host pointer, and the `create_host` / `set_active_host` / `destroy_host` multi-instance exports (#168 Phase B) |
| `WasmRenderLoop.cpp` | Emscripten main loop (iterates started hosts), `start_render()`, the dual-FBO compositor decision, `render_frame()`, `set_window_size()` |
| `WasmShaderCache.cpp` | Transpiled-GLSL cache hooks (host-page store/lookup), `shader_cache_*` and `get_glsl_generator_version()` exports |
| `WasmRenderPathOverrides.cpp` | `?blurPath` / `?copyPath` / `?perPixelEval` ablation switches: `set_render_path_overrides()` from the host (the only route into the render worker), else the page URL, handed to each new engine from `init()` (`projectm_set_render_path_flags()`) |
| `WasmEvents.hpp` / `WasmEvents.cpp` | The page-event queue: every page callback is queued and delivered once no engine code is on the stack (`EngineCallScope`, opened by every barrier and the render loop's tick) |
| `WasmWebGLContext.cpp` | WebGL 2 context create/destroy, extension enablement, configurable canvas CSS selectors |
| `WasmWebGpu.hpp` / `WasmWebGpu.cpp` | The `webgpu` flavor's context: takes the device the page left on the canvas, sizes the canvas, shows the frame. Not compiled in any other flavor (see [The webgpu flavor](#the-webgpu-flavor)) |
| `WasmGraphics.hpp` | Declarations shared by the render loop and the dual-FBO exports: dual ping-pong FBO manager, `RenderStateGuard`, `reset_render_state_between_pipelines()`, compositing/crossfade shader |
| `WasmDualFbo.cpp` | The bodies of `WasmGraphics.hpp`'s classes, and the `dual_fbo_*` and `transition_*` exports (per-host FBO/compositor instances live on `WasmHost`) |
| `WasmPresent.cpp` | The end of a frame: flash-limiter switches (forwarding to libprojectM's C API), per-host frame readback (`capture_frame_*`, taken in `render_frame()` before a manual-present commit) and the commit counter. See [FLASH_LIMITER.md](FLASH_LIMITER.md) |
| `WasmLiveInput.cpp` | Live input: `texture_slot_*` (live textures, per-host staging buffers on the heap, uploaded once per `render_frame()`) and `eval_set` / `eval_clear` (host per-frame variables); both re-applied to a new engine. See [LIVE_INPUT.md](LIVE_INPUT.md) |
| `WasmDeterminism.cpp` | Virtual clock (`WasmNow()`, `DeterministicFrameTick()`), deterministic RNG switch, main-loop pause — `set_deterministic_*` / `set_render_loop_paused` exports. See [GRAPHICS_BENCHMARK_HARNESS.md](GRAPHICS_BENCHMARK_HARNESS.md) |
| `WasmAudioBridge.cpp` | Audio worklet + media-element EM_JS interop, PCM feed wrappers, `play_song()` / stream-source exports |
| `WasmPcmRing.cpp` | The single PCM ingest: the WASM-owned ring, its descriptor exports, and the per-frame drain |
| `WasmPerfGovernor.cpp` | Perf HUD instrumentation, adaptive quality governor, OpenMP introspection exports |
| `WasmRhythm.cpp` | Musical time: `get_rhythm_*` readouts, `set_rhythm_hint`, `set_preset_switch_policy`, `transition_set_duration_beats`, `set_hard_cut_on_beat`, and the `set_rhythm_events` → `pmOnRhythmEvent` beat/bar/section events (see [AUDIO_PIPELINE.md](AUDIO_PIPELINE.md#rhythm-analysis)) |
| `WasmPlaylistBridge.cpp` | Preset-switch callbacks, the playlist's preset-load hook, playlist path/preset add helpers, `load_preset_file()`, preset-readiness queries |
| `WasmPresetPrepare.hpp` / `WasmPresetPrepare.cpp` | Per-host preset prepare thread and its single-slot queue; activation of prepared presets from `render_frame()` (see [Preset loading](#preset-loading)) |
| `WasmJsBindings.cpp` | EM_JS glue only: the main-thread VFS/song bootstrap (`js_init_projectm_glue`) and the preset-name / init-error / preset-switch-failure notifications to the host page. No DOM and no network: fetching presets, textures and songs is the host page's job (see [Page-side asset loading](#page-side-asset-loading)); `tests/web/wasm-glue-dom.test.mjs` keeps it that way |

`ProjectMWasmBuildConfig.hpp` is generated (see above). `WasmGraphics.hpp`
declares the graphics classes two TUs share and keeps only one-line accessors
inline; their bodies live in `WasmDualFbo.cpp` rather than a `WasmGraphics.cpp`
of their own, because a new TU changes the object list in the snapshotted link
line (`tests/wasm-smoke/link-flags/`).

All non-header TUs are the sources of the `projectM_wasm` target
(`PROJECTM_WASM_WRAPPER_SOURCES` in `src/wasm/CMakeLists.txt`). Add new `.cpp`
files to that list.

### Where to add a WASM export

To add a new `EMSCRIPTEN_KEEPALIVE` C export:

1. **Add a manifest entry** to `PROJECTM_WASM_API_MANIFEST` in
   `cmake/WasmApiManifest.cmake` (format and scopes in its header and in
   [WASM_JS_API.md "ABI v2"](WASM_JS_API.md#abi-v2-every-export-names-its-host)). It is the only
   list of exports: `EXPORTED_FUNCTIONS`, the `extern "C"` exports themselves
   (`src/wasm/generated/WasmApiExports.cpp`: the `pm_<name>(host, ...)` barrier and the compat
   shim), the implementation's declaration (`src/wasm/generated/WasmApiImpl.hpp`) and the JS/TS
   wrappers are all generated from it.
2. **Implement it** as `WasmApi::<name>` in the TU that owns the concern (e.g. a new audio export
   goes in `WasmAudioBridge.cpp`, WebGL/canvas work in `WasmWebGLContext.cpp`), with the signature
   `WasmApiImpl.hpp` declares: a host-scoped export takes `WasmHost& H` first, the host its caller
   named, already bound (its WebGL context current). No `extern "C"`, no `EMSCRIPTEN_KEEPALIVE`,
   no try/catch: the generated barrier catches anything it throws into the host's last error. If
   it needs **per-instance** state, add a field to `struct WasmHost` (`WasmHost.hpp`) and reach it
   through `H` — never a new process-global, which would silently be shared across instances, and
   never `Host()`: `scripts/check_wasm_host_globals.sh` fails any call to it outside the compat
   layer, rejects object-like `#define` aliases for host state (#246), and fails any writable
   static not in `scripts/wasm_globals_allowlist.txt`. To tell the page something, raise an event
   through `PostEvent()` (`WasmEvents.hpp`), never by calling a page global from an `EM_JS`
   directly: the handler may destroy the host you are still using.
3. **Regenerate** derived artifacts with `scripts/sync_wasm_link_common.sh` and
   commit them (CI runs `scripts/verify_wasm_link_common.sh`).
4. Keep export **names** stable — hosts and `cmake/WasmApiManifest.cmake` depend
   on them.

If you add a new `.cpp` TU, also add it to `PROJECTM_WASM_WRAPPER_SOURCES` in
`src/wasm/CMakeLists.txt`.

### Export names

Name exports three characters or longer. At `-O2` and up the link minifies every wasm export to a one- or
two-letter name (`Nf`, `Qf`, `pl`, ...) and rewrites the glue's `wasmExports["<name>"]` lookups to match. An export
whose real name is itself one of those short names is rewritten twice, so the glue binds another export to its
function. The legacy song export was called `pl`: a build of this tree bound `__emscripten_tls_init`, which every
pthread runs when it starts, to `pl()` (the "JS Load Song: AudioContext missing" error in every log), and with three
more exports it was `pm_get_last_error_message`, or `malloc` in the dlmalloc link (so WebGL context creation failed
with init code 2). Which export it hits depends only on how many there are. The export is `play_song` now;
`playSong()` in `html/projectm-audio-source-router.js` still calls `pl` on a bundle that lacks it.
`scripts/check_wasm_bundle_features.sh`, which `scripts/build_wasm.sh` runs on every link, fails a glue that binds two
names to one wasm export.

### Flag matrix (CMake lib link vs. bundle link)

The table is the summary; the record is `tests/wasm-smoke/link-flags/<flavor>.txt`, one per flavor (`release`,
`profile`, `debug`, `gl-debug`, `explicit-swap`, `dlmalloc`, `lto`, `webgpu`): the exact wrapper-TU compile, library-TU compile
and bundle link lines, one argument per line, paths as `<src>`/`<build>`. `scripts/check_wasm_link_flags.sh
<emscripten-build-dir>` reconfigures the build dir once per flavor, reads the commands Ninja would run
(`ninja -t commands`, nothing is built), compares them with the snapshots and restores the dir's options;
`build_emscripten.yml` runs it after the build. A change to any flag (or to the TU list, or their order) fails it
until the snapshots are regenerated with `--update` and committed with the change, so it shows up in review. The
`EXPORTED_FUNCTIONS` list is a placeholder there: `cmake/WasmApiManifest.cmake` owns it and
`scripts/check_wasm_api_dts.mjs` checks it.

| Setting | CMake lib link | Bundle link (`projectM_wasm`) | Notes |
|---------|:--------------:|:------------------:|-------|
| `SHARED_MEMORY=1`, `-pthread` | yes | yes | Required for the pthread pool + SharedArrayBuffer. No `WASM_WORKERS`: every thread is a pthread |
| `PTHREAD_POOL_SIZE` | yes (`7`) | yes (`7`; an override is rejected at configure time) | OpenMP helpers (`kWasmOpenMpThreads - 1` = 3) + one prepare thread per host (`kWasmPresetPrepareThreads` = 4) |
| `STACK_SIZE=1MB`, `DEFAULT_PTHREAD_STACK_SIZE=512KB` | yes | yes | See [Emscripten flag single source of truth](#emscripten-flag-single-source-of-truth) |
| `INVOKE_RUN=0` | no | yes | Hosts call `init*()` / `create_host*()` themselves |
| `-fno-strict-aliasing -fno-math-errno` | compile | compile | `PROJECTM_WASM_CODEGEN_COMPILE_FLAGS` |
| `-include config.h`, libprojectM's compile definitions | compile | compile (the libraries' `COMPILE_DEFINITIONS`) | Same type layouts on both sides of the link |
| `MALLOC=mimalloc`, `INITIAL_MEMORY=256mb`, `ALLOW_MEMORY_GROWTH=0`, `ABORTING_MALLOC=0` | yes | yes (`PROJECTM_WASM_MALLOC=dlmalloc` for the A/B) | Fixed heap; see [Heap model](#heap-model). mimalloc's per-thread heaps: see [docs/PERFORMANCE.md "Allocator"](PERFORMANCE.md#allocator-mimalloc-vs-dlmalloc) |
| `USE_WEBGL2=1`, `MIN/MAX_WEBGL_VERSION=2`, `FULL_ES2=0`, `FULL_ES3=0` | yes | yes | Native WebGL 2, no GL emulation layer |
| `GL_TRACK_ERRORS=0` | yes | yes | No per-call GL error tracking. (`GL_POOL_TEMP_BUFFERS` is gone: with the heap under 2 GB the garbage-free WebGL2 upload APIs are on and it no longer reaches the glue) |
| `-msimd128`, no `-mrelaxed-simd` | compile + link | compile + link | The [feature floor](#wasm-feature-floor) |
| `-fwasm-exceptions` | compile + link | compile + link | C++ exception ABI, unconditional. The JS-trampoline fallback (`PROJECTM_WASM_EXCEPTIONS=js`) only existed because of ASYNCIFY and is rejected now |
| `-flto` (`PROJECTM_WASM_LTO`) | compile (`-DPROJECTM_WASM_LTO=ON`, `scripts/build_wasm.sh --lto`) | link (follows the libraries) | Opt-in whole-program LTO: the static libs become bitcode. One switch, the CMake cache entry, which the bundle target follows. The wrapper TUs stay native objects because Emscripten 6.0.6 drops `EM_JS` definitions compiled to bitcode |
| `EXPORTED_FUNCTIONS` (`PROJECTM_WASM_WRAPPER_EXPORTED_FUNCTIONS`) | no | yes | Single list in `EmscriptenWasmFlags.cmake`. The CMake link only produces the unit-test executables, which do not contain these symbols |
| `EXPORTED_RUNTIME_METHODS` | `ccall,cwrap,HEAPF32,HEAPU8` | `ccall,cwrap,HEAPF32,HEAPU8,FS,specialHTMLTargets` | The heap views are host API (the PCM ring, frame capture); the wrapper adds `FS` for VFS preset loading and `specialHTMLTargets` for the render worker's canvas |
| `ENVIRONMENT=web,worker`, `MODULARIZE=1`, `EXPORT_NAME=createModule` | no | yes | Browser bundle packaging |
| `--emit-symbol-map` | no | yes | Writes `<bundle>.js.symbols` for symbolizing production stack traces; see [Symbolizing a production stack trace](#symbolizing-a-production-stack-trace) |
| `-g` (`PROJECTM_WASM_DEBUG_INFO`) | compile, `--flavor profile` only | — | DWARF for the profile flavor's `.debug.wasm`; links against these libraries are tagged `+debug-info` |
| `-g` wrapper TUs; `-g2 --profiling-funcs -gseparate-dwarf -sSEPARATE_DWARF_URL` | — | profile flavor | See [Build flavors](#build-flavors) |
| `-sASSERTIONS=2 -sSAFE_HEAP=1 -sSTACK_OVERFLOW_CHECK=2` / `-sGL_TRACK_ERRORS=1 -sGL_ASSERTIONS=1` / `-sOFFSCREEN_FRAMEBUFFER=1` | — | debug / gl-debug / explicit-swap flavors | Never deployed |
| `--use-port=emdawnwebgpu`, `PROJECTM_WEBGPU`, `PROJECTM_WGSL_EMIT` | compile, `--flavor webgpu` only (`ENABLE_WEBGPU`, `ENABLE_WGSL_EMIT`) | webgpu flavor | See [The webgpu flavor](#the-webgpu-flavor) |
| `-Wall -Wextra -Wno-invalid-pp-token` (+ `-Werror` with `PROJECTM_WASM_WERROR=1`) | the libraries' own set (`-Wall -Wextra -Wpedantic -Wshadow ...`) | wrapper TUs | See AGENTS.md "Warnings ratchet" |
| OpenMP cap in `projectM_emscripten.cpp` | — | — | `omp_set_num_threads(min(kWasmOpenMpThreads, hardwareConcurrency - 1))`; see below |
| OpenMP blocktime in `projectM_emscripten.cpp` | — | — | `kmp_set_blocktime(0)` — see "OpenMP blocktime" below |

**OpenMP / pthread pool:** libomp's default `omp_get_max_threads()` on wasm follows
`navigator.hardwareConcurrency`, but only `PTHREAD_POOL_SIZE` Workers are pre-spawned.
`projectM_emscripten.cpp::ConfigureWasmOpenMPThreadCount()` calls `omp_set_num_threads()` with
`kWasmOpenMpThreads`, clamped at runtime to `navigator.hardwareConcurrency - 1` (at least 1), so
OpenMP never requests more threads than Workers exist (fixes 033/034 main-thread freeze) and a 2- or
4-core phone keeps a core for the page's AudioWorklet instead of oversubscribing it.
The pool also holds one preset prepare thread per host. The generated header `static_assert`s that
`PTHREAD_POOL_SIZE` covers both. Change the team size (`PROJECTM_WASM_OPENMP_THREADS`) or the
prepare-thread count (`PROJECTM_WASM_PRESET_PREPARE_THREADS`) in `EmscriptenWasmFlags.cmake`, then
regenerate with `scripts/sync_wasm_link_common.sh`.

**OpenMP blocktime (audio + framerate):** capping the thread count is only half of
what wasm needs from libomp. After each parallel region libomp leaves the helper
threads in a **spin** wait and only lets them sleep once `KMP_BLOCKTIME` has
elapsed — default **200 ms**. `PerPixelMesh::CalculateMesh` opens a region every
rendered frame (the default 80x60 / 64x48 meshes are 4941 / 3185 verts, both over
`OpenMp::kMinPerPixelMeshVerts`), so at 60 fps the next region arrives ~17 ms in
and the helpers never reach the sleep path: they hold their cores for the entire
session rather than only while projectM computes.

That starves the page's `AudioWorklet`, which must fill a 128-sample quantum
every ~2.7 ms at 48 kHz, and it slows the render loop that is competing for the
same cores — one cause behind both the degraded audio and the lower framerate
reported against bundle 036 versus 032. (032's `.wasm` links no libomp at all;
`strings` finds no `kmp_`/`GOMP_`/`libomp` in it, and both bundles ship the same
`pthreadPoolSize=4`.) `ConfigureWasmOpenMPThreadCount()` therefore also calls
`kmp_set_blocktime(0)`. The env-var route does not work here: libomp reads
`KMP_BLOCKTIME` through `getenv()` during its own init and a wasm module has no
environment to inherit one from.

**Gate the call on `KMP_VERSION_MAJOR`, not `__KAI_KMPC_CONVENTION`.** Both are
defined by libomp's `omp.h`, but that header `#undef`s `__KAI_KMPC_CONVENTION` at
the end — it is a calling-convention helper for the declarations, not a feature
flag. Gating on it made `#if defined(__KAI_KMPC_CONVENTION)` always false, so
`kmp_set_blocktime(0)` compiled to nothing and `get_omp_blocktime()` always
returned `-1`, in bundles that do link libomp. The fix was inert from the day it
landed until 037. `KMP_VERSION_MAJOR` is defined near the top of the same header,
is likewise absent from GCC's libgomp `omp.h`, and survives to end of translation
unit.

Verify it in any deployed bundle with the `get_omp_blocktime` export — `0` means
the fix is present, `200` means it is not, `-1` means the bundle has no libomp
(or, before 037, that the guard above had compiled the call away):

```js
Module._get_omp_blocktime()   // or getOmpBlocktime(Module) from the generated API
```

### Phases

The dual-pipeline transition feature was implemented in 5 phases, all merged:

1. **Phase 1** (merged) — Emscripten build flags (`USE_WEBGL2`, `ALLOW_MEMORY_GROWTH`, `-O3`; `ASYNCIFY` and
   `FULL_ES3` have been removed since)
2. **Phase 2** (merged) — Dual ping-pong FBO architecture with floating-point texture support
3. **Phase 3** (merged) — WebGL state isolation & playlist transition routing
4. **Phase 4** (merged) — Async shader transpilation pipeline & GLSL ES 3.0 correctness. Its `emscripten_sleep(0)`
   yield has been replaced by the prepare thread (see [Preset loading](#preset-loading))
5. **Phase 5** (merged) — Final compositing pass: dual-texture blend shader, run by `render_frame()` while a
   transition is active

## Phase 4 — Async Shader Transpilation & Transition Gating

Phase 4 ensures that HLSL→GLSL transpilation and preset loading never freeze the browser, and that the visual transition blend only begins once the incoming preset's shaders are confirmed compiled and linked.

### GLSL ES 3.00 compliance

When building for Emscripten/WASM, `USE_GLES=ON` is set automatically by CMake. This activates the GLES shader pipeline throughout the library:

- The hlslparser `GLSLGenerator` targets `Version_300_ES`, emitting `#version 300 es` and precision qualifiers for every transpiled fragment shader.
- Static shaders (blur, warp, composite vertex shaders) are prepended with the GLES version header by `MilkdropStaticShaders::AddVersionHeader`, which includes:
  ```glsl
  #version 300 es
  
  precision highp float;
  precision highp int;
  precision highp sampler2D;
  precision highp sampler3D;
  ```
- All generated fragment shaders use `out vec4` instead of `gl_FragColor`, `texture()` instead of `texture2D()`/`textureCube()`, and `in`/`out` instead of `varying`/`attribute`.

### Async preset loading

`load_preset_file()` now:

1. Resets the `g_presetBReady` gate to `false` at the start of every load.
2. Sets `app_data.loading = EM_TRUE`, meaning "a preparation is in flight". This no longer pauses the
   render loop; the current preset keeps drawing.
3. Queues the load on the host's prepare thread through the playlist and returns. The thread does the
   HLSL→GLSL transpile (see [Preset loading](#preset-loading)). This replaced an `emscripten_sleep(0)`
   yield that needed ASYNCIFY and still stopped the render loop for the whole compile.
4. `render_frame()` activates the prepared preset: GL objects, compile, then link. With
   `KHR_parallel_shader_compile`, the link runs on driver threads and the switch waits for it.
5. `load_preset_callback_done` fires once the engine has switched. It clears the loading flag and sets
   `g_presetBReady = true`.

### Transition gating

JavaScript **must** poll `dual_fbo_is_preset_b_ready()` and wait for it to return `true` before starting the compositing blend.
The HTML demos use `startTransitionWhenReady()` from `html/projectm-external-pcm.js`, which polls with
`requestAnimationFrame`, allocates Preset B with `dual_fbo_begin_transition()` if needed, confirms
`dual_fbo_is_preset_b_allocated()`, then calls `transition_start()`.

```js
import { startTransitionWhenReady } from './projectm-external-pcm.js';

Module.ccall('load_preset_file', null, ['string'], [vfsPath]);
startTransitionWhenReady({ module: Module });
```

The flag is reset to `false` on every `load_preset_file()` call, so polling loops correctly handle back-to-back preset switches.

## Init Error Codes

`init()` (exported via `EMSCRIPTEN_KEEPALIVE`, see `projectM_emscripten.cpp`) returns an integer
status code so host pages can detect failures that would otherwise leave the canvas blank with
only a `stderr` message in the console.

| Code | Stage | Meaning | Common causes |
|------|-------|---------|----------------|
| `0` | — | Success. | — |
| `2` | WebGL | `emscripten_webgl_create_context` failed: no WebGL 2 context. | WebGL 2 unsupported/disabled (older Safari, locked-down GPUs, hardware acceleration disabled). |
| `3` | projectM | `projectm_create()` returned `NULL` after the GL context was successfully created. | Out-of-memory (still possible on very low-RAM mobile even with `INITIAL_MEMORY=256mb`), or an internal projectM error. |
| `5` | WebGL context lost | The host's WebGL context is lost and the browser has not restored it yet (e.g. the context-loss overlay was tapped before `webglcontextrestored`). `init()` refuses rather than build an engine on the dead context. | Not an error: `checkInit()` shows nothing and the context-loss overlay stays up; the `webglcontextrestored` handler retries. |
| `4` | Cross-origin isolation / instance cap | *(JS-side, not returned by `init()`)* `window.crossOriginIsolated` is `false`; also what `get_last_init_error()` reports after `create_host*()` refused at `kMaxHosts`. | The page is not served with `Cross-Origin-Opener-Policy: same-origin` + `Cross-Origin-Embedder-Policy`. See `docs/DEPLOYMENT.md#cross-origin-isolation-coopcoep`. |
| `6` | WebGL | Primary canvas selector resolves to nothing (`specialHTMLTargets`, then the DOM). Was part of `2`. | Selector typo, canvas not in the document yet, worker canvas not registered. |
| `7` | WebGL | The context was created but `emscripten_webgl_make_context_current` failed. Was part of `2`. | GPU process trouble; context lost between create and activate. |
| `8` | WebGL | `failIfMajorPerformanceCaveat` refused the context, and a probe on a throwaway 1×1 `OffscreenCanvas` shows WebGL 2 *would* come up without it — i.e. only a software renderer (SwiftShader, llvmpipe) is available. | Hardware acceleration off, blocklisted GPU/driver, headless browser. Only possible when the host opted in. |
| `9` | WebGL | `explicitSwapControl` was requested from a bundle linked without `OFFSCREEN_FRAMEBUFFER`. | Page needs the explicit-swap link flavor ([Build flavors](#build-flavors)). |
| `10` | WebGPU | *(webgpu flavor only)* The page stored no `GPUDevice` on the canvas, or the canvas cannot give out a `webgpu` context. | A host that calls `create_host*()` itself without requesting a device first, or a canvas that already has a WebGL context ([The webgpu flavor](#the-webgpu-flavor)). |

### Main-thread freeze on 033/034 (OpenMP vs. pthread pool)

If the page becomes completely unresponsive a second or two after loading a threaded build
(`projectm-v.033-thread` / `034`), with `crossOriginIsolated === true` and no console error,
the likely cause is an **OpenMP thread-count mismatch**:

- Builds from `d862448f4` onward enable OpenMP on wasm (`PRJM_ENABLE_OPENMP`).
- libomp's default `omp_get_max_threads()` follows `navigator.hardwareConcurrency`
  (`_emscripten_num_logical_cores` in the glue).
- Only **four** pthread Workers are pre-spawned (`PTHREAD_POOL_SIZE=4`).
- `#pragma omp parallel` regions then wait for more threads than Workers exist → silent
  main-thread deadlock.

**Fix (035+):** `projectM_emscripten.cpp::init()` calls `omp_set_num_threads(kWasmPthreadPoolSize)` (from
`cmake/generated/ProjectMWasmBuildConfig.hpp`, sourced from `PROJECTM_WASM_PTHREAD_POOL_SIZE` in
`cmake/EmscriptenWasmFlags.cmake`) to match `PTHREAD_POOL_SIZE`. Rebuild with `scripts/build_wasm_install.sh` +
`scripts/prepare_deploy_bundle.sh` and redeploy. v0.32 did not exhibit this because OpenMP
was not active in that bundle.

### Reporting failures to the host page

Code `4` is a special case: it is detected and reported entirely in JavaScript via
`checkCrossOriginIsolation()` (`html/projectm-init-errors.js`), called *before* the WASM
module is loaded — `init()` itself never returns `4`. See
`docs/DEPLOYMENT.md#cross-origin-isolation-coopcoep`.

On any non-zero return, `init()` calls:

```c
EM_JS(void, js_notify_init_error, (double host, int code, const char* detail), { ... });
```

which invokes `window.pmReportInitError(host, code, detail)` if the host page has defined it.
`host` is the engine whose init failed (`create_host*()`'s handle, `0` for the default host,
`-1` for a `create_host*()` refused at `kMaxHosts` before any engine existed); bundles up to
039 called `(code, detail)`. Each host keeps its own last code (`pm_get_init_error(host)`, 0 after
a success). A `create_host*()` that returns 0 leaves no host to hold it, so its code is what
`get_last_init_error()` reports (otherwise the active host's): that is how a caller of
`create_host_with_config()` tells the failures apart; the render worker puts it in its `error`
message's `code`. The callback runs once the failed call has rolled the host back (page events
are [delivered after the engine is done](WASM_JS_API.md#events-are-delivered-after-the-frame)). On
success, `init()` calls `js_report_init_success()`, which invokes `window.pmHideInitError(host)` if
defined. (Listen through `subscribeWasmCallback()` in `html/projectm-wasm-callbacks.js` rather
than assigning the global yourself — see "Page globals" in `html/README.md`.)

`html/projectm-init-errors.js` provides a ready-made implementation of both hooks: it shows a
styled `#pm-init-error` overlay with a human-readable message, browser/GPU compatibility hints,
a link back to this document, and a "Retry" button that re-runs `init()`. Host pages call
`setupInitErrorHandling()` once during setup and `checkInit(Module)` after `Module._init()`:

```js
import { setupInitErrorHandling, checkInit } from './projectm-init-errors.js';

const initErrors = setupInitErrorHandling(() => attemptInit());

async function attemptInit() {
    // ... load the WASM module into `Module` ...
    if (!checkInit(Module)) {
        return; // overlay is shown; do not call _start_render()
    }
    Module._start_render(mcanvas.width, mcanvas.height);
}
```

Appending `?simulateInitFail=1` to the page URL forces the overlay to show (using code `2`) for
QA/testing without needing to actually break WebGL.

### Preset-load failures

Failures that happen *after* a successful `init()` (e.g. an individual preset fails to switch)
do not use the overlay. Instead, `on_preset_switch_failed` calls
`js_report_preset_switch_failed(host, preset_filename, message)`, which

- logs a `console.warn`;
- sets `globalThis.projectMPresetSwitchFailed` / `projectMPresetSwitchFailure` (for pages and
  smoke tests that poll rather than subscribe);
- calls `globalThis.pmOnPresetSwitchFailed(host, preset, message)` if the page defined it. That is
  an engine callback on the bus (`html/projectm-wasm-callbacks.js`), so a page listens with
  `subscribeWasmCallback('pmOnPresetSwitchFailed', ({ host, preset, message }) => ...)`.

The engine writes nothing to the page's DOM. `ProjectMContext` subscribes for its own engine and
reports each failure through `onError` and its `error` event with code `PRESET_SWITCH_FAILED`
(`-2`, exported from `html/projectm-context.js`); `<project-m-visualizer>` turns that into a
`pm-error` event, so a page can tell a preset that would not load (the engine keeps running the
previous one) from a failed boot. `projectm-core.html` shows it as a passing toast in its `#stat`
element. In the render-worker topology the report stays in the worker's console, as before.

### Page-side asset loading

Presets, textures and the weeks-on-fire playlist are fetched by the host page and written into the
engine's VFS; the glue used to download them itself with `XMLHttpRequest`, scraping `#milkPath`,
`#textureDir` and friends and writing `#stat`, which threw on a page without those elements.

| What | Where | Notes |
|------|-------|-------|
| Presets | `html/projectm-presets.js`, `transport.writePreset()` | Both topologies: the render worker's `writePreset` message writes into its VFS. |
| Textures, and the `.glb`/`.gltf` files of `[pm_ext]` mesh layers | `html/projectm-textures.js` (`loadPageTextures`) | Lists `#textureDir` (default `textures/`) and writes each of them to `/textures`. A mesh is looked up when its preset loads, so a preset loaded before the scan is done renders without it. Main-thread engines only; skipped on capture pages. |
| Weeks on fire | `html/projectm-weeks-on-fire.js` (`startWeeksOnFire`) | Seeds 5 presets from `#weeksPresetDir`, themed ones from its `wof/` folder and community ones in turn, then starts a random song through `projectm-song-loader.js`. |
| Songs | `html/projectm-song-loader.js` | Catalog from `index.json` or the directory listing; owns `#musicBtn`. |

A bundle built before this change still scans on its own and installs
`globalThis.loadRandomWeeksPreset`; the pages detect that (`bundleScansAssets()`) and do not load
the same files a second time.

## Audio Autoplay Policy

Browsers (most strictly Safari/iOS) start every `AudioContext` in the `suspended` state and only
allow `resume()` from inside a user-gesture handler (click, tap, or key press). Every Web Audio
producer is affected by this:

- **Worklet playback** and **media elements** (routed through the same worklet) both use the shared
  `globalThis.projectMAudioContext_Global_Cpp`, which the page creates: `ensureWorkletReady()`
  (`html/projectm-worklet-playback.js`) builds the context, loads the processor, creates the
  worklet node and attaches the engine's ingest (`_attach_worklet_ingest()`). Called from a
  gesture, it creates the context running; called outside one (an audio element bound at start),
  the context is born `suspended` and no audio reaches projectM until it is resumed from a user
  gesture. Bundles before #352 B created the context inside C++ `init()` on the in-page topology
  and loaded the processor there (`globalThis.projectMWorkletReady`); `ensureWorkletReady()` still
  waits for that attempt when a bundle makes one, so the two never both build a node.
- **External PCM** (`html/projectm-external-pcm.js`, used by MOD/FLAC players) never creates an
  `AudioContext` of its own and is unaffected by autoplay restrictions.

`html/projectm-audio-bootstrap.js` provides the fix:

```js
import { ensureAudioRunning, setupAudioUnlock } from './projectm-audio-bootstrap.js';

if (!checkInit(Module)) {
    return;
}
setupAudioUnlock();
```

`setupAudioUnlock()`, called once after `checkInit(Module)` succeeds:

- Is a no-op if `window.projectMAudioContext_Global_Cpp` does not exist (external-PCM-only mode)
  or is already `running`.
- Otherwise shows a "Tap to enable audio" overlay and registers `pointerdown`/`keydown` listeners
  on `document` that call `ensureAudioRunning()`, which resumes the shared `AudioContext` and
  hides the overlay once it reports `running`.

Host pages should also call `ensureAudioRunning()` from their own primary interaction handlers
(e.g. the `musicBtn` click handler) so that resuming audio does not depend solely on the overlay.

The `?debugSender` test panel (see `html/projectm-core.html`) creates its own independent
`AudioContext` for local PCM testing and is unaffected by `setupAudioUnlock()`.

## External Audio Sources (sensitivity parity)

See **[`docs/AUDIO_PIPELINE.md`](AUDIO_PIPELINE.md)** for the full ingress diagram, synthetic
test harness (`?audioTest=1`), automated `PCMAudioReactivity` tests, and WASM smoke runner.

projectM has several audio ingress paths and they don't all preprocess PCM identically, so an
external player (MOD/FLAC popup or iframe) can look *less* reactive than a local `#track` even when
audio is clearly audible. The beat-sensitivity setting itself is the same for every source —
`projectm_set_beat_sensitivity(pm, 1.50)` at init (`projectM_emscripten.cpp`) — but sensitivity acts
on detection *after* PCM is ingested, so differences in the PCM's amplitude and analysis window
before `projectm_pcm_add_float` change how reactive presets feel.

How the paths differ:

| Path | Source | What reaches the engine |
|------|--------|-------------------------|
| AudioWorklet | raw decoded worklet PCM | every 128-frame quantum, stereo, into the PCM ring |
| Media element | `MediaElementAudioSourceNode` → the same worklet | every 128-frame quantum, stereo, into the PCM ring |
| External PCM | player PCM via `postMessage` | the whole chunk, into the PCM ring |

All of them write the one ring described in `docs/AUDIO_PIPELINE.md`, which
`render_frame()` drains — so no path has an analysis window of its own to keep in
sync with the others.

`html/projectm-external-pcm.js` keeps one preprocessing step of its own in
`defaultFeedPCMToModule` / `preprocessExternalPcm`:

- **Input gain** — an optional multiplier (default `1.0`, no change) applied before the write. External
  players send raw analyser amplitude with no gain stage, so a quiet source can be boosted to match
  `#track` loudness on a reference preset *without* rebuilding the WASM module. Configure it with
  any of:
  - `localStorage.externalPcmGain = "1.8"` (read live per chunk; survives reloads), or
  - `setupExternalAudioReceiver({ gain: 1.8 })` / `setExternalPcmGain(1.8)` at runtime.
  `localStorage` wins when set, so a user override beats the page default.
- **Debug RMS** — `setupExternalAudioReceiver({ debugRms: true })` logs per-chunk `rms`/`peak`/`gain`
  via `console.debug`, so you can compare an external source's loudness against the internal one when
  tuning gain.

Channel handling: mono (`channels: 1`) is duplicated into both ring channels at the host boundary;
stereo (`channels: 2`) must be even-length interleaved L/R and is preserved end to end. Senders that
derive PCM from a single AnalyserNode should send `channels: 1`. For best fidelity a player should
forward **decoded output** rather than `getFloatTimeDomainData`, which is post-FFT-window
time-domain data rather than the exact rendered samples.

### Which HTML variant to use for external-player testing

`html/projectm-core.html` is the **canonical** page for FLAC/MOD external-player
testing — it wires `createAudioPlayerController` (with `flacPlayerUrl`/`modPlayerUrl`
`localStorage` overrides) together with `setupExternalAudioReceiver` from
`html/projectm-external-pcm.js`, plus the `?debugSender` tone harness used for the
manual reactivity check below.

Every page uses that one controller (`html/projectm-audio-player.js`). It picks how
to show each source from its URL and the page: the page's own
`flacPlayerSection`/`modPlayerSection` when it has one and the URL is same-origin, a
small docked iframe it creates when the page has no section, a tab for a
cross-origin URL (COEP blocks the iframe), and a sized popup for tab/system capture.
It owns all of them (switching source closes the window or hides the frame), keeps
them below the control panel (`--pm-z-player` < `--pm-z-panel`, so the audio button
stays clickable, #310), and in a same-origin player Escape closes it and focus goes
back to the host page once it loads.

- `projectm_panel.1ink`, `projectm_panel2.1ink`, `projectm_new.1ink` — FLAC +
  MOD sections wired out of the box.
- `projectm.1ink` — FLAC + MOD sections wired (MOD player section added
  alongside the existing FLAC section).

`docs/mockups/projectm_test.1ink` is a standalone UI mockup (no projectM
module load at all — every button is a `console.log` stub). It is not
deployed and is out of scope for external-player wiring.

### Manual reactivity check

To confirm an external source feels comparable to local playback on a bass-heavy preset
(e.g. `presets/custom/milk011.milk`):

1. Load the reference preset and play a local file via `#track`; note the visual response.
2. Open the FLAC player popup and play a similarly-loud track; compare reactivity.
3. Open the MOD player popup and play a bass-heavy module; compare again.
4. If an external source is visibly weaker, enable `debugRms` and compare RMS against the local
   source, then raise `localStorage.externalPcmGain` until they match (a value around the RMS ratio).
5. The built-in `startLocalProjectMTestSender()` tone harness (`?debugSender` panel in
   `html/projectm-core.html`) is the controlled baseline: a steady tone should drive `bass_att`
   similarly to an external player at matched gain.

## WebGL Context Loss Recovery

A lost WebGPU device takes the same path with other events: [The webgpu flavor](#the-webgpu-flavor).

Long-running sessions (hours of preset switching, mobile tab backgrounding, GPU driver resets)
can lose the WebGL context underlying `#mcanvas`. Without handling, this leaves a frozen or
black canvas with no on-screen indication — only a `webglcontextlost` event and silence in the
console.

`ProjectMContext` installs recovery itself, on both render topologies. Standalone hosts call
`setupContextLossRecovery(target, { canvas })` from `html/projectm-context-loss.js`, where `target`
is a `ProjectMContext` or a bare `RenderTransport`. The module never touches the Emscripten
`Module` (it is on the `scripts/check_core_host_public_api.sh` gate list): every engine call goes
through the transport, so the same recovery runs whether the engine is on this thread or in the
render worker.

```js
import { setupContextLossRecovery } from './projectm-context-loss.js';

const dispose = setupContextLossRecovery(context, { canvas });   // dispose() removes every listener
```

Where the events are heard depends on where the context lives:

| Topology | `webglcontextlost` / `webglcontextrestored` fire on | Who hears them |
|----------|------------------------------------------------------|----------------|
| `main` | the page's `<canvas>` | `projectm-context-loss.js`, which calls `preventDefault()` and `transport.callVoid('pmHandleContextLoss')` |
| `worker` | the transferred `OffscreenCanvas`, inside the render worker | the worker, which does the `preventDefault()` + `pm_handle_context_loss()` half itself and relays `context-lost` / `context-restored` (see `packages/types/src/render-worker.ts`); the page hears them through `transport.onContextEvent()` |

Either way the re-init is one call, `transport.recoverContext()`, and only a context that actually
lost its engine is rebuilt. On the worker it is a `recover-context` message; the worker answers
`context-recovered` with `init()`'s status.

Behavior:

- On loss: the "Graphics paused — tap to restore" overlay is shown (it needs a `document`; without
  one, recovery still runs silently) and projectM's instance, playlist, and dual-FBO bookkeeping
  are torn down by `pm_handle_context_loss()` (`EMSCRIPTEN_KEEPALIVE`, `projectM_emscripten.cpp`) —
  all GL calls during teardown are no-ops on a lost context, so this only resets state.
- On `webglcontextrestored` (or a tap on the overlay): `transport.recoverContext()` runs `init()`,
  which is the re-init export. Because `pm_handle_context_loss()` reset the module-level `pm`
  handle to `NULL`, `init()` takes its full re-initialization path (new EGL/WebGL context, new
  projectM and playlist instances re-scanning `/presets/` in the in-memory filesystem, which still
  contains every preset loaded so far). `start_render()` is then called again to apply the current
  viewport and restart the loop (FBO format probing happens in `init()`, and both dual-FBO pairs
  are allocated lazily on the next transition). Finally, the last-displayed preset is reloaded
  through the transport from `window.currentPresetPath` (set by `updatePresetDisplay()` in
  `html/projectm-presets.js` on every preset switch). Everything else survives a loss on its own:
  the transferred canvas and its `#mcanvas` registration, the host's context config, and the PCM ring
  (`pcm_ring_init()` is idempotent for an unchanged capacity, so the descriptor stays valid; the
  worker re-publishes it anyway so a host that dropped its writer can map it again).
- `pm_handle_context_loss()` tears down every host whose context reports lost — the host that
  owns the canvas, not whichever host is active — and leaves it active so the restore path's
  `init()` / `start_render()` rebuild that host. It keeps the lost context's handle so `init()`
  can see the loss: while the context is still lost `init()` returns `5` and builds nothing (an
  engine made on the dead context would hold GL names that vanish on restore). `checkInit()`
  stays quiet for `5` and the context-loss overlay stays up until `webglcontextrestored`.
- `init()` also re-applies what the page had set on the engine it replaces — mesh size (or the
  governor tier's), aspect correction, preset lock, transparency mode/threshold, target fps and
  the governor tier's blur limits — so a restore does not silently fall back to defaults. The same
  applies after `rebind_canvases()`.
- `init()`'s "already initialized" early return now also checks that the engine's context is live
  and current; an engine left on a lost context is torn down and rebuilt.
- If `init()` fails during recovery for any other reason, the engine reports it through
  `pmReportInitError` (which drives the `#pm-init-error` overlay and its "Retry" button on a page
  that called `setupInitErrorHandling()`; that callback fires in the worker's scope in the worker
  topology, so there the page only sees the console error recovery logs) and the "Graphics paused"
  overlay stays up.

### Testing context loss

In Chrome DevTools: **More tools → Rendering → "Force WebGL Context Loss"** (or use the
WebGL Inspector extension) while a preset is running on `#mcanvas`. The canvas should freeze and
the "Graphics paused — tap to restore" overlay should appear. Triggering "Restore WebGL Context"
(or tapping the overlay) should resume rendering with the same preset within a second or two.
Do this on the default (`renderTopology: 'auto'`, i.e. worker) page as well as with
`?renderWorker=0`.

Automated, against a built bundle (loses the real context with `WEBGL_lose_context` — on the canvas
for `main`, inside the render worker for `worker` — and checks the overlay, the engine teardown and
the rebuild). A second loss holds the `webglcontextlost` handler back 400 ms and starts a preset load
inside that window, so a preset finishes preparing while the context is lost but the engine is still
up: the gap a slow machine opens by itself, where activating the preset used to abort the runtime.
Uncaught page errors fail the check too, since an abort on the main topology reaches no `onError`:

```bash
node scripts/test_context_loss_playwright.mjs cmake-build/wasm-smoke/projectm-v.030-thread.js [worker|main ...]
```

It exits `2` (not `0`) if the browser detects the loss but refuses to restore a synthetic one, as
headless Chromium does on some builds: recovery itself was not exercised then. The wire protocol and
the recovery logic are covered without a browser by `tests/web/projectm-render-worker.test.mjs`,
`tests/web/projectm-render-worker-host.test.mjs`, `tests/web/projectm-render-transport.test.mjs` and
`tests/web/projectm-context-loss.test.mjs`.

## Main Render Loop (`renderLoop()` → `render_frame()`)

`start_render(width, height)` registers `renderLoop()` as the Emscripten main
loop via `emscripten_set_main_loop()`. `renderLoop()` itself does not call
`projectm_opengl_render_frame()` — it delegates every frame to `render_frame()`
(also `EMSCRIPTEN_KEEPALIVE`-exported, used by the benchmark harness and tests).

`render_frame()` picks one of two paths:

- **Direct-to-canvas path** (steady state — the common case): when no preset
  crossfade is active, `render_frame()` calls `projectm_opengl_render_frame(pm)`
  straight to FBO 0 (the browser canvas), wrapped in a `RenderStateGuard`. This is
  the same single-pass path used before the dual-FBO transition work landed.
- **Dual-FBO compositor path** (preset crossfades only): when
  `g_transitionActive` is true and both Preset A/B FBOs plus
  `g_compositorShader` are ready, it renders Preset A and Preset B into their
  ping-pong FBOs and then calls `g_compositorShader.Draw(...)`, which binds
  the default framebuffer (FBO 0, i.e. `#mcanvas`) and blits the cross-faded
  result to it.

  > **Important:** rendering Preset A/B into their Write FBOs **must** use
  > `projectm_opengl_render_frame_fbo(pm, fbo)` (not plain
  > `projectm_opengl_render_frame(pm)`). The plain variant always finishes its
  > internal composite blit on **FBO 0** regardless of which FBO is currently
  > bound (`ProjectM::RenderFrame()` defaults `targetFramebufferObject` to `0`
  > — see `ProjectM.cpp`), so calling it while `g_dualFbo.GetAWriteFBO()`/
  > `GetBWriteFBO()` is bound silently renders to the canvas instead of the
  > Write FBO, leaving the Write texture black and causing
  > `g_compositorShader.Draw(...)` to blit that black texture back over the
  > canvas — a 100%-black `#mcanvas` even though projectM itself rendered
  > correctly. `projectm_opengl_render_frame_fbo()` (available since projectM
  > 4.2.0, `render_opengl.h`) passes the target FBO through correctly.
- **Legacy single-pass fallback** (before `start_render()` has run, or if the
  compositor shader failed to initialise while a transition is active):
  `render_frame()` calls `projectm_opengl_render_frame(pm)` directly, which
  renders straight to FBO 0, wrapped in a `RenderStateGuard` for parity with the
  dual-FBO path's per-pass guards.

Either path leaves the finished frame in FBO 0 and increments
`g_renderedFrameCount` exactly once. Browser presentation is handled by the
WebGL canvas compositor; wasm does not call `eglSwapBuffers()`.

### Dual-FBO allocation lifetime

Because only the compositor path touches them, **neither ping-pong pair is
allocated at startup**. `start_render()` records the viewport size via
`DualPingPongFramebuffer::Resize()` and stops there; `dual_fbo_begin_transition()`
brings up whichever pairs are missing, which on a cold start is both of them.
After a crossfade finishes, `PromoteBtoA()` releases Preset B immediately and
`ReleaseDualFboIfIdle()` reclaims Preset A once it has been idle for
`dual_fbo_set_idle_release_seconds()` (default 5 s, `< 0` to keep it resident).
See [PERFORMANCE.md](PERFORMANCE.md#dual-fbo-vram-residency-and-lazy-preset-a-allocation-issue-199)
for the VRAM figures and the rationale for the grace period.

The consequence for host pages: **check both
`dual_fbo_is_preset_a_allocated()` and `dual_fbo_is_preset_b_allocated()` before
calling `transition_start()`.** `transition_start()` refuses to arm the blend
without both pairs, so a host that skips the check gets a silent hard cut
instead of a crossfade. `html/projectm-transitions.js` does this in its
readiness poll; `tests/web/projectm-transitions.test.mjs` covers the ordering.
A `false` return from `dual_fbo_begin_transition()` means "retry on a later
frame", not "give up" — and a host that gives up should call
`dual_fbo_cancel_transition()` so any pairs it allocated are handed back.

`renderLoop()` preserves:

- ~~The `app_data.loading == EM_TRUE` early-return~~ — removed: presets are
  prepared on a pthread and activated at the top of `render_frame()`, so the
  loop keeps rendering the current preset while the next one loads (see
  [Preset loading](#preset-loading)).
- The perf HUD GPU timer hooks (`js_perf_gpu_begin_frame()` /
  `js_perf_gpu_end_frame()`), which now bracket `render_frame()` instead of a
  bare `projectm_opengl_render_frame()` call, so GPU timings include the
  compositor blit.
- The post-load grace-frame and quality-governor bookkeeping.

Because `render_frame()` already contains the full Phase 5 transition-blend
logic (see "Dual-Pipeline Preset Transitions" above), routing `renderLoop()`
through it is what makes preset transitions and the dual-FBO output actually
reach the canvas — previously `renderLoop()` bypassed both.

## Local `.milk` preset authoring loop

For offline iteration and agent-driven authoring, `html/projectm-presets.js` now exports
`loadLocalPresetFile(file, { module, startTransitionWhenReady })`.

Behavior:

- Validates that the selected file ends in `.milk`
- Rejects files larger than 2MB
- Writes bytes into the Emscripten VFS at `/presets/local_<sanitized_name>.milk`
- Calls `Module.ccall('load_preset_file', null, ['string'], [vfsPath])`
- Starts the normal dual-pipeline transition gate via `startTransitionWhenReady`
- Reports success/failure through the page `#stat` element when available

In `html/projectm-core.html`, append `?localPresets=1` to show the dev-only local preset picker
and drag-drop zone. In `html/projectm_new.1ink`, the same query flag enables a local preset button.

## Headless Preset Screenshot Capture

`tests/wasm-smoke/capture.html` + `scripts/capture_custom_milk_screenshots.mjs` render a single
preset headlessly (via Playwright/Chromium) and produce a PNG of `#mcanvas`, used to catch
black-canvas/regressions in the render pipeline without a full browser.

`capture.html`:

- Sets `window.__projectMCaptureMode = true` before loading the WASM module. The engine no longer
  fetches anything during `init()` (the glue has no network code), so a capture page is free of
  non-deterministic network I/O by construction; the flag (and `?capture=1`/`?capture=true`) still
  makes `loadPageTextures()` skip the texture scan on host pages, and keeps bundles built before the
  glue cleanup from running their `scanTextures()` / `scanSongs()` / `scanCustomMilk()` XHR scans.
  The page still provides the stub DOM elements (`#musicBtn`, `#customMilkBtn`, `#milkPath`,
  `#textureDir`, `#songDir`, `#track`) those older bundles expect; the current glue ignores them.
- Loads the preset with `load_preset_file_hard()`: the host's soft cut lasts 17 s, so a smooth load
  would capture a blend with the idle preset.
- After that, polls `is_preset_ready()` / `preset_switch_failed()`
  (`EMSCRIPTEN_KEEPALIVE`, `WasmPlaylistBridge.cpp`) once per `requestAnimationFrame` instead of a
  fixed sleep, so the capture waits for shader compile/link to finish and for a few frames of the
  dual-FBO/compositor pipeline to render before the screenshot frame budget starts. A
  `readyTimeoutMs` query param (default 30s) bounds this wait.
- Exposes `window.__projectMPresetCapture` with: `presetPath`, `frames` (total frames advanced,
  including the ready-wait), `canvasMeanRgb` (`{ r, g, b, mean }` from `gl.readPixels` over the
  whole canvas — a `mean <= 20` indicates an effectively black frame), `consoleErrors` (captured
  `console.error`/`console.warn`/uncaught-error/unhandledrejection messages), and
  `presetSwitchFailed` (from `preset_switch_failed()` and the `js_report_preset_switch_failed`
  globals).

`scripts/capture_custom_milk_screenshots.mjs`:

- Fails a preset when the engine reports that its warp or composite shader did not load or compile.
  The engine draws without that shader, so the frame can look fine; `capture.html` cannot see these
  log lines, so the script reads the page console.
- Its static file server already serves `.wasm` as `application/wasm` (required for
  `WebAssembly.instantiateStreaming`) alongside the COOP/COEP headers from
  `docs/DEPLOYMENT.md#cross-origin-isolation-coopcoep`.
- Launches Chromium with `--use-gl=swiftshader --enable-unsafe-swiftshader` so headless WebGL2
  works without a real GPU. If your Chromium build doesn't bundle SwiftShader, install a software
  GL driver (e.g. Mesa llvmpipe via `libgl1-mesa-dri`/`mesa-vulkan-drivers`) instead.
- When run with a single `--preset`, also captures `presets/tests/000-empty.milk` as a baseline so
  the report and PNGs can be compared against a known-minimal preset:

  ```bash
  node scripts/capture_custom_milk_screenshots.mjs --preset presets/custom/milk012.milk
  ```

  `capture_report.json` includes `canvasMeanRgb`, `presetSwitchFailed`, and `consoleErrors` per
  preset; the script also prints warnings for a near-black mean (`<= 20`), a failed preset switch,
  or any captured console errors.

### Rebuilding the WASM smoke bundle

The capture script defaults to `cmake-build/wasm-smoke/projectm-v.030-thread.js`,
the output of `scripts/build_wasm.sh` (see [Building the bundle](#building-the-bundle)).
Nothing rebuilds it for you: a change to `src/wasm/` or the engine has **no effect on
screenshots until you rerun `scripts/build_wasm.sh`**.

#### Emscripten SDK version

**Use Emscripten SDK 7.0.5**, the version pinned by
`.github/workflows/build_emscripten.yml`, `graphics_perf_bench.yml` and
`nightly_preset_screenshots.yml`:

```bash
cd /path/to/emsdk
./emsdk install 7.0.5 && ./emsdk activate 7.0.5
source ./emsdk_env.sh   # required in every new shell before building
```

Checked on 7.0.5 against 6.0.6, the pin before it (2027-01-01, same tree, same machine, headless Chromium on SwiftShader):

- **Pixels: no change.** All 30 golden captures are the same file, byte for byte, from a 6.0.6 and a 7.0.5 bundle. No
  golden was regenerated.
- **Builds.** Release, webgpu, debug, profile, explicit-swap and `--lto` build without a source change for libc++ 23. The
  flag snapshots in `tests/wasm-smoke/link-flags/` are unchanged, and so is the 19.25 MiB heap high-water mark.
- **Browser floor: no change.** 7.0 raised Emscripten's default `MIN_CHROME_VERSION` to 93, `MIN_FIREFOX_VERSION` to 92 and
  `MIN_SAFARI_VERSION` to 15.4, all below what the bundle needs already (see [Wasm feature floor](#wasm-feature-floor)).
  Exceptions still use the legacy encoding.
- **Size** (`.wasm` / glue, uncompressed): release 2,224,970 / 204,419 B to 2,305,981 / 187,984 B (+3.6% / -8.0%); webgpu
  2,944,474 / 187,486 B to 3,107,337 / 172,144 B (+5.5% / -8.2%). Most of it is larger code from the newer compiler and
  libc++, above all in the WGSL generator, and mimalloc 3.7.
- **libomp.** CI builds it from source with the pinned SDK. `omp/omp.zip`, built with 6.0.3, still links, runs the OpenMP
  team and passes the goldens.
- **The compiler drops more unused allocations.** A container nobody reads can lose its `new` altogether. `pm_debug_throw(host, 2)`
  did, and threw nothing; it calls `::operator new` directly now.

Do not use 7.0.2, 7.0.3 or 7.0.4: the first two warn about a Binaryen version mismatch, and the third reports itself as
7.0.2 in `version.h` (Emscripten's own changelog recommends 7.0.5 instead).

##### Local toolchain

**7.0.5 is the SDK version the goldens are verified against.** On any other version, a golden mismatch or a changed
bundle size may be the toolchain or may be a real regression, and nothing here says which. Reproduce on 7.0.5 before
treating it as either. `scripts/build_wasm.sh` does not check the SDK version; it only needs `em++` on `PATH`, so a wrong
SDK builds without complaint. The bundle's `.build-id` records it (`emcc=`).

Run `em++ --version` after sourcing an `emsdk_env.sh` and compare it with 7.0.5 before you trust a build. The directory
name of a checkout is not its version: on the primary dev machine (checked 2026-11-13) `/root/emsdk-603` was 6.0.12 and
the default `/root/emsdk` was 3.1.61, so a bare `source /root/emsdk/emsdk_env.sh` did not reproduce CI. Install 7.0.5 next
to the others as above.

Emscripten does not emit a separate `projectm-v.030-thread.worker.js` (6.0.6 and 7.0.5);
pthread workers load the main glue script.

To rebuild after changing `src/wasm/` (or projectM itself), then capture:

```bash
scripts/build_wasm.sh            # -> cmake-build/wasm-smoke/projectm-v.030-thread.{js,wasm}
node scripts/capture_custom_milk_screenshots.mjs --preset presets/custom/milk012.milk
# another build: PROJECTM_WASM_JS=<path to its .js> (the sibling .wasm is found
# automatically; legacy .1ijs/.ijs glue is accepted too)
```

Verify the rebuilt module renders non-black output by capturing a known-good
preset (e.g. `milk012`) and confirming `canvasMeanRgb.mean` is above the
`--dark-threshold` in `capture_report.json` — or open
`tests/wasm-smoke/capture.html?capture=1&module=<rel-path-to-.js>&preset=<rel-path-to-.milk>`
directly in a COOP/COEP-isolated browser.

## Performance Profiling

`Module._set_perf_hud(1)` enables CPU/GPU frame-time instrumentation and an on-screen HUD; a
`?benchmark=1&frames=N&preset=...` query param runs a headless benchmark and reports JSON
mean/median/p95 stats. See [docs/PERFORMANCE.md](PERFORMANCE.md) for details.

## Dual-FBO precision policy (WASM)

`DualPingPongFramebuffer::DetectFormat()` (`src/wasm/WasmDualFbo.cpp`) picks the format:

- Default: `RGBA16F` whenever it is renderable — WebGL 2 plus `EXT_color_buffer_float` *or*
  `EXT_color_buffer_half_float` (`fboPrecision: 'half'`). It is always filterable in WebGL 2.
- High precision opt-in: `fboPrecision: 'high'` (host JS reads `?fboPrecision=high`) uses `RGBA32F`
  when `EXT_color_buffer_float` is present. `RGBA32F` is only linearly filterable with
  `OES_texture_float_linear`; without it the textures are sampled `GL_NEAREST`, because a
  `GL_LINEAR` sampler on an unfilterable format leaves the texture incomplete and it samples as
  black (common on mobile/iOS GPUs). The compositor draws the FBOs 1:1, so nothing is lost.
- Force byte: `fboPrecision: 'byte'` pins `RGBA8` (debug the degraded path on a float-capable GPU)
- Fallback: `RGBA8` (degraded-mode banner in `html/projectm-fbo-format.js`), also where a float format
  ends up when its framebuffer turns out incomplete at the first transition (`CreateFBOWithFallback()`
  re-creates every surface as `RGBA8`; the compositor dithers that output, and the snapshot's
  `fboFormat` follows)

What any of these formats can hold is bounded by what goes in: the dual FBOs receive each preset's
finished frame, rendered through the preset's own feedback loop, whose precision is a setting of its
own (next section). A float format here keeps the crossfade from rounding a second time; it does
not remove the feedback banding of recursive presets, which happens upstream.

Before #258 the chain fell back to `RGBA32F` whenever `EXT_color_buffer_half_float` was missing,
even though `EXT_color_buffer_float` already makes `RGBA16F` renderable — doubling VRAM and
bandwidth for nothing — and always used `GL_LINEAR`.

One numbering covers both directions (`FboFloatFormat`): `create_host_with_config()`'s `fboPrecision`
argument and `dual_fbo_get_format()`'s result are both **0 = RGBA16F, 1 = RGBA32F, 2 = RGBA8**.
(The getter used to return 0 for RGBA32F and 1 for RGBA16F.)

The precision is set through `ProjectMContext`'s `fboPrecision` option / `create_host_with_config()`; the C++ side no
longer reads `?fboPrecision=` from the URL (see "WebGL context attributes" above). In the render
worker topology it travels in the worker's `init` message.

`RGBA32F` is 16 bytes/px against 8 for `RGBA16F`, across four surfaces (A_Read/A_Write,
B_Read/B_Write) — so the default halves both transition VRAM and compositor bandwidth during a
crossfade. Half-float's 10-bit mantissa is still well beyond what an 8-bit display resolves, so the
crossfade itself adds no rounding on float-capable GPUs.

Because the saving is on the transition path only, measure it with the crossfade-gated benchmark
(`?benchmark=1&crossfade=1`, see [docs/PERFORMANCE.md](PERFORMANCE.md)) — a steady-state
`?benchmark=1` run never composites the Preset B surfaces and will show no difference.
`scripts/capture_fbo_precision_benchmark.mjs` drives both variants against one build and writes
the before/after JSON pair to `benchmark-results/`.

## Feedback precision

Milkdrop warps the previous frame into the next one, so every rounding error feeds back. With plain 8-bit rounding a trail
that fades by 2% a frame stops at 24/255, where 0.98 of a step rounds back to the same step, and a slow gradient breaks
into bands. Dither (below) lets it reach black at the price of noise in the last steps; 16-bit float render targets
(`RGBA16F`) need neither.

| | |
|---|---|
| Page | `?feedback=8`, `16` or `auto` ([parameter table](HOST_LAYER.md)) |
| `ProjectMContext` option | `feedbackPrecision: 8 \| 16 \| 'auto'`; [context profiles](#context-profiles) set it too |
| WASM export | `set_feedback_precision(bits)` (0 = auto), `get_feedback_precision()` (the setting), `get_feedback_bits()` (what the preset on screen has) |
| C API | `projectm_set_feedback_precision()`, `projectm_get_feedback_stats()` (`projectM-4/feedback_precision.h`) |
| `projectm-render` | `--feedback 8`, `16` or `auto` |
| Preset | `// feedback: 8bit` in the header keeps that preset at 8 bits ([PRESET_METADATA.md](PRESET_METADATA.md)) |

**`auto` is 8 bits**, and the default. That changes only once a record from a real GPU shows that 16 bits fits the frame budget
(#429). A build with `-DENABLE_HDR_RENDERING=ON` has `auto` = 16.

**It applies from the next preset.** The images are allocated when a preset loads and keep their format as long as it runs:
converting them half way would show. During a crossfade the two presets can differ.

**What it covers:** the preset's image pair, the flipped copy the warp shader reads, the passes of `warp_nPasses` /
`comp_nPasses`, the `[pm_ext]` feedback buffers, the raymarch pass and the blur textures (8-bit `RGB8` otherwise). The
finished frame and the canvas are not part of it.

**Memory** is 8 bytes a pixel instead of 4. At 1920x1080 an ordinary preset has three such images, 49.8 MB instead
of 24.9 MB, plus the blur textures. The perf HUD shows precision and memory next to each other (`16-bit 49.8MB`).

**Feedback stays in 0..1.** An 8-bit target limits what is written to it, and many presets rely on that: without it, 7 of
66 presets blow out to white. So the warp and composite shaders, built-in and transpiled, saturate their output,
which changes nothing on an 8-bit target. What presets draw *on top* of the image with additive blending (waves,
shapes, sprites) can still exceed 1.0 on a float target; `SaturateImage` limits the image afterwards with a
`min` blend.

**Presets that depend on rounding.** Some use the steps themselves: a value that stops at a step, or a difference of 1/255
that is amplified every frame. Of the 487 presets in `presets/custom/` and `presets/weeks/`, 8 change their mean
brightness by more than 20/255; they carry `// feedback: 8bit`. `scripts/check_feedback_precision.py <projectm-render>`
finds them.

**Dither.** On an 8-bit target the warp shaders add noise before the result is rounded, so that rounding does not get stuck:
the built-in one always has, a preset's own (its extra passes and feedback buffers included) since #427. That noise is
just under one step wide, so it never moves a value that already is a step: black stays black and a picture that is
copied unchanged stays the same. A trail that fades by 2% a frame used to stop at 24/255 and now reaches black. On a
float target there is no dither, and a preset with `// feedback: 8bit` keeps plain rounding.

**The quality governor** asks for 8 bits at its lowest tier and gives the setting back when it leaves it, both from
the next preset on.

**Without a renderable float format** (WebGL 2 without `EXT_color_buffer_float` and `EXT_color_buffer_half_float`) the engine
stays at 8 bits. That is not an error: `projectm_get_feedback_stats()` says `float_supported` 0 and `get_feedback_bits()`
returns 8.

## Lines

Waves, shape outlines, motion vectors and dots used to be the graphics API's lines and points: one device pixel wide on every
canvas, so on a 4K display a wave covered a third of what it covers at 720p. `Renderer/LineRenderer` now draws them as quads,
one per segment, whose fragment shader works out how much of each pixel the line covers.

| | |
|---|---|
| Page | `?lineScale=0.25` to `8`, `?lines=smooth` or `classic` ([parameter table](HOST_LAYER.md)) |
| `ProjectMContext` option | `lineScale: number`, `lines: 'smooth' \| 'classic'` |
| WASM export | `set_line_scale(scale)`, `set_line_mode(mode)` (0 = smooth, 1 = classic) and their getters |
| C API | `projectm_set_line_scale()`, `projectm_set_line_mode()` (`projectM-4/line_rendering.h`) |
| `projectm-render` | `--line-scale N`, `--lines smooth` or `classic` |

They apply from the next frame on.

**Width.** A line is `base × lineScale × max(1, height / 1080)` pixels wide, where `height` is that of the canvas in device
pixels. `base` is 0.90 for a thin line, 1.54 for a thick custom wave or outline and 2.17 for the preset's own thick wave: what
Milkdrop's one or four passes cover on average. (An API line is one pixel wide along its steeper axis, so it covers 1 across when
it is level and 0.71 at 45 degrees; averaged over all directions that is 0.90. A quad is as wide in every direction. See
`LineStyle::Overlaps()`.) So a line has the same share of the height at 1080p, 1440p and 4K. Up to 1080 lines nothing changes
size: a preset looks as it did, and a line that kept its share there would be narrower than a pixel, which only makes it fainter.
At 720p it therefore has 1.5 times the share it has at 1080p, as before. Dots are 1 or 2 pixels times the same scale, round,
with the area of the square they were.

The reference height is `RenderContext::LineReferenceHeight`. With 720 the share would also be the same at 720p, but then lines are
1.5 times as wide at 1080p, and presets that draw little else and feed it back get visibly brighter there (by 12/255 for
`presets/custom/milk017.milk`; with 1080 no preset of `presets/custom` changes by more than 2.1/255).

**Brightness.** A thick line used to be drawn four times, each pass blended over the last. One pass now has the alpha that leaves
as much of the background, or for additive waves the colour that adds as much light, as those passes did
(`LineStyle::EquivalentColor()`). Where two segments of a line meet, each pixel belongs to the closer one, so a translucent line
has no darker joints. On a canvas larger than 1080 lines a preset is brighter than with one-pixel lines, because its lines are wider.

**Cost.** One upload and one instanced draw for each wave, and one draw for all motion vectors.

**`classic`** is the old drawing, there to compare with for one release. It ignores `lineScale`.

## Initializing Emscripten's OpenGL Context

There is nothing to initialize by hand: `WasmWebGLCreateAndActivateContext()`
(`src/wasm/WasmWebGLContext.cpp`) creates the WebGL 2 context with `emscripten_webgl_create_context()` and enables
the extensions projectM needs. Float *textures* are core in WebGL 2; rendering to them needs `EXT_color_buffer_float`
(and `EXT_float_blend` to blend into `RGBA32F`). The WebGL 1 names (`OES_texture_float` and friends) do not exist on a
WebGL 2 context and are not used. What was negotiated is readable from JS afterwards:
[Reading what was negotiated](#reading-what-was-negotiated).
