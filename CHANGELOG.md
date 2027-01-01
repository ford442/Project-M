# Changelog

User-visible and integrator-visible changes to this fork (`ford442/Project-M`), newest first and
keyed by **WASM bundle version**. Add an entry under "Unreleased" with the change that causes it
(see `AGENTS.md`, "Changelog").

## Versions

Three unrelated version numbers live in this repo. Do not read one as another.

| Number | Versions | Lives in | Bumped when |
|---|---|---|---|
| **WASM bundle**, `040` | the deployed browser build `projectm-v.<ver>-thread.{js,wasm}` and the host JS shipped with it | `PROJECTM_WASM_VERSION` in `html/projectm-wasm-version.js` (plus the defaults in `scripts/prepare_deploy_bundle.sh` and `scripts/verify_deploy_urls.sh`, checked by `scripts/verify_wasm_version_sync.sh`) | by hand, when a new bundle is cut for deployment. The host default (`PROJECTM_WASM_DEFAULT_VERSION`, or `default` in `pm/builds.json`) may lag the newest bundle while it has known regressions |
| **libprojectM**, `4.2.0` | the C library and C API (`projectM-4`) | `project(... VERSION 4.2.0)` in the root `CMakeLists.txt` | in practice only when upstream's changes: 4.2.0 arrived with upstream's own commit `2f2441413` (2026-07-15). The fork's C API additions are not versioned separately |
| **`@projectm/web`**, `0.3.0` | the npm embed SDK in `packages/web/` | `version` in `packages/web/package.json` | by hand; publishing runs from a `web-v<version>` tag (`.github/workflows/publish_web_package.yml`), which refuses a tag that disagrees with `package.json` |

Which shipped with which, as far as the repo can tell (a bundle is listed with the SDK version that
was in `packages/web/package.json` when the bundle was registered):

| Bundle | Registered | libprojectM | `@projectm/web` |
|---|---|---|---|
| 035 | in the tree by 2026-07-18 | 4.2.0 | 0.1.0 |
| 036 | 2026-08-14 | 4.2.0 | 0.1.0 |
| 037 | 2026-09-12 | 4.2.0 | 0.1.0 |
| 038 | 2026-09-26 | 4.2.0 | 0.2.0 |
| 039 | 2026-10-08 | 4.2.0 | 0.2.0 |
| 040 | 2026-11-10 | 4.2.0 | 0.3.0 |
| (next) | not yet cut | 4.2.0 | 0.3.0 |

Caveats. The repo has no `web-v*` tags, and `@projectm/web` is not on npm (checked 2026-12-28). Its `v*` tags
are upstream's (newest `v4.1.0`); the fork cuts none. It does not record which commit a deployed bundle
was built from (the staged `.build-id` is not committed), so an entry below belongs to the first bundle
whose registration commit comes after it on `main`: "in the tree when that bundle was registered". 030 to
034 predate this file; see `git log -- html/projectm-wasm-version.js`.

## Unreleased (after 040; the next bundle is not cut)

Toolchain
- **Emscripten SDK 7.0.5** (was 6.0.6) in CI and for every bundle build; activate it before building (`docs/EMSCRIPTEN.md`
  "Emscripten SDK version"). All golden frames are byte-identical to the 6.0.6 build and the supported browsers are the same.
  The WebGL 2 `.wasm` is 3.6% larger and its glue 8% smaller; the WebGPU `.wasm` is 5.5% larger, which puts that bundle 31.5%
  above the WebGL 2 one (`docs/adr/0002-wgsl-shader-path.md` "Size").
- `pm_debug_throw(host, 2)` runs out of memory again: the newer compiler had removed the allocation it relied on.

Upstream sync, 2027-01-01 (`docs/UPSTREAM_SYNC.md`)
- **Blur is no longer shifted.** Each blur texture was moved up and left, blur3 by 13 pixels at 1280x720, so presets that feed
  the blur back into the image grew in one diagonal direction. Every preset that uses blur looks slightly different.
- **More presets show their own shaders** instead of a fallback or an error: textures declared without the `sampler_` prefix,
  samplers named through macros, random textures without a matching file, `any()`/`all()`/`saturate()` of a comparison, and
  `for` loops with several increments.
- **An equation that does not compile is skipped** with a warning. It used to fail the whole preset. Long equations that
  Milkdrop wrapped in the middle of a name, number or operator are read correctly.
- Preset numbers are read the same whatever locale the application sets (`0.95` was 0 under a German one).
- `idle://` alone loads the idle preset.
- One invalid audio sample (NaN or infinity) no longer stops beat detection for good.
- Playlist: on Windows a file name that cannot be converted is skipped instead of ending the scan, and adding a folder in
  front of played presets keeps the history right. The filter matches the file name after the last separator.
- PKM and PVR texture files are not read any more.

Weeks on Fire kiosk
- **New page `weeks-on-fire-kiosk.html`**: Weeks on Fire songs one after another, full screen and without controls, to link or
  embed from the Weeks on Fire site. Each song starts on a preset made for it and shows its title for a few seconds.
  It plays the songs in `weeks_songs/` and those of the Weeks on Fire site, whose Songs page links to it (#437).
  `?song=` picks the first song, by its id there (`?song=daisy-bell`) or by address, and `?songTitle=0` hides the titles. Browsers want one tap before full screen, and mostly before
  sound; an `<iframe>` needs COOP/COEP on the page around it. Deploy with `--with-presets`. See `docs/WEEKS_KIOSK.md`.

Weeks on Fire (#435)
- **Six new presets** in `presets/weeks/wof/`, now 23, for motifs of the series that had none: `wof_through_the_lace`
  (a lace curtain with the sun behind it), `wof_two_chairs_one_mirror` (Rubella and Lillith face to face),
  `wof_corridor_closing` (the building corridor), `wof_lightning_twice` (lasers draw a bullseye, lightning hits it
  twice), `wof_daisy_bell` (the flower tandem in the daisy field) and `wof_kick_line` (cabaret under the follow spots).
  They follow the folder's rules; its README has the scenes and the songs they go with.
- **`?mode=weeks_on_fire` plays them.** The mode listed only the top level of `weeks_presets/`, so the presets made for the
  series never came up. It now lists `weeks_presets/wof/` too: every other preset of the opening playlist and about half
  of the Random picks are from there. A site without the folder works as before. The site has to be deployed with
  `deploy.py --with-presets` for the folder to be there.
- The preset audit in CI fails on an error in `presets/weeks/wof/`, which it did not read before.

Mash-ups (#431)
- **New presets from the parts of the ones we have.** **Mash-up** on the pages' capture bar (`M` where a page has shortcuts,
  and on the remote) mixes general settings, motion, waves and shapes, warp shader and composite shader from different
  presets; **Mutate**, per-part keep and re-roll, **Evolve** on bars or sections, undo, **Keep**, **Download .milk** and a
  `?mashup=` link. A candidate that renders black, white, flat or frozen is replaced, and the flash limiter is on while a
  generated preset is shown. See `docs/MASHUP.md`.
- **SDK:** `ProjectMContext.mashup()`; the render transport has `onEngineError()`, and the worker posts `engine-error`.
- **Deploy:** `deploy.py` ships `html/mashup_corpus.json`. Regenerate it (`scripts/generate_mashup_corpus.mjs`) after
  changing `presets/custom` or `presets/weeks`; mash-ups also need those presets on the site (`--with-presets`).

Recording and sharing (#430)
- **Record Clip and Save Image.** Two new commands, on the pages' new capture bar, the keyboard (`R`, `S`) and the remote.
  A clip is 15, 30 or 60 seconds or until stopped, with the page's sound, as MP4 where the browser can write it and WebM
  elsewhere; then preview, Download and, where the browser has it, Share. Nothing is uploaded. If a radio stream does not
  let the browser record its sound, the page says so and offers a silent clip. See `docs/HOST_LAYER.md` "Recording a clip".
- **Copy Link.** Copies an address that opens the same scene: preset, random seed, song and position, flash limiter,
  sliders and the visual URL parameters. The motion will not match frame for frame, and the page says so. On the capture bar,
  the keyboard (`C`) and the remote. The button is disabled, with the reason, for a preset that only exists on the person's
  disk. Links name, and pages opened with one read, only this site, the public preset library and the link's `presetApi`. New
  URL parameters `replay`, `seed`, `song`, `songAt`, `flashLimit` and `qvars`; new WASM export `set_next_preset_seed`; new
  worker message `preset-switched`. See `docs/HOST_LAYER.md` "Replay links".
- **Fix: the preset name on the page** follows the presets the engine switches to by itself. With the engine in the render
  worker, the default, nobody told the page, and it kept showing the previous name.
- **Fix: keyboard shortcuts** no longer fire while typing in a field or with Ctrl, Cmd or Alt held (Ctrl+L locked the preset).

Engine and C API
- **GPU times on WebGPU** (#429 Phase 0). With `?gpu=webgpu` the perf HUD's GPU column and its stage rows
  were empty. They are now filled from timestamp queries where the adapter has `timestamp-query`: each render pass counts
  for the stage it was opened in. New in `render_webgpu.h`: `projectm_webgpu_gpu_timing_available()`, `_begin_frame()`,
  `_end_frame()` and `_result()`. Copies between passes are not measured, and Chrome rounds timestamps to 100 microseconds
  (`docs/PERFORMANCE.md` "GPU timing"). The page requests the feature with the device; nothing is recorded while the HUD is off.
- **Lines and dots that scale with the canvas** (#428; `docs/EMSCRIPTEN.md` "Lines"). Waves, shape outlines, motion vectors
  and dots are anti-aliased quads instead of the graphics API's one-pixel lines. Above 1080 lines they keep their share of the
  canvas height: at 4K they are twice as wide as at 1080p. Up to 1080 lines they have, on average
  over all directions, the width and brightness they had. Horizontal and vertical lines are equally thick, and all devices
  draw the same. A thick wave is one upload and one draw instead of four. New header `line_rendering.h`:
  `projectm_set_line_scale()` and `projectm_set_line_mode()`; WASM exports `set_line_scale` and `set_line_mode` with getters;
  `?lineScale=`, `?lines=`, the `lineScale` and `lines` context options; `projectm-render --line-scale`, `--lines`.
  **This changes the pixels of every preset with a wave, an outline, dots or motion vectors.** `lines=classic` draws them as
  before and will be removed one release later.
- **Fix: six drawing bugs** (#428).
  - The passes of a thick custom wave were offset vertically by half a pixel of the canvas *width*, so on a wide canvas a
    thick horizontal line was as thin as a thin one.
  - `float3x3(m)` of a larger matrix gave zeros in GLSL, and matrices built from matrix elements were transposed. Both
    generators now read constructor arguments row by row, as HLSL does.
  - Preset shader variables without an initial value start at zero instead of whatever the driver left there. A flat list of
    scalars may fill an array of vectors, which two presets of `presets/weeks` do: their composite shaders did not compile
    and the default one was drawn instead.
  - Dots were one pixel wide on desktop GL and two everywhere else: `GL_PROGRAM_POINT_SIZE` was off.
  - RGB images whose rows are not a multiple of 4 bytes loaded skewed on GL (a host's texture callback can supply them).
  - Outlines and motion vectors were smoothed on desktop GL only.
- **16-bit float feedback, at run time** (#427; `docs/EMSCRIPTEN.md` "Feedback precision"). The images a preset feeds back
  into itself can be `RGBA16F` instead of 8 bits per channel: trails fade smoothly to black, and
  slow gradients do not band. New header `feedback_precision.h`: `projectm_set_feedback_precision()` (auto, 8 or 16; from
  the next preset on) and `projectm_get_feedback_stats()` (what the preset has, and its memory). WASM exports
  `set_feedback_precision`, `get_feedback_precision` and `get_feedback_bits`, `projectm-render --feedback 8|16|auto`.
  **The default is still 8 bits**. A device without a renderable float format
  stays at 8 bits. Feedback is limited to 0..1 in both formats, because presets rely on it. 8 of the 487 presets in
  `presets/custom` and `presets/weeks` depend on 8-bit rounding and say so with the new header line `// feedback: 8bit`
  (`docs/PRESET_METADATA.md`); `scripts/check_feedback_precision.py` finds them, and CI runs it.
- **Trails fade to black in 8 bits too** (#427). A preset's own warp shader now dithers what it writes back, as the built-in one
  always has, extra warp passes and feedback buffers included. A trail that lost 2% a frame used to stop at a grey of
  24/255. The noise is just under one step wide, so black and unchanged pictures stay exact. **This changes the pixels of
  presets with a custom warp shader** at the default precision; `// feedback: 8bit` keeps plain rounding. On OpenGL ES and
  WebGL 2 preset shaders now sample textures in `highp`: the `lowp` default gave half floats, too coarse for the dither and for
  16-bit feedback.
- **`ENABLE_HDR_RENDERING` works, and means less** (#427). It promised `RGBA16F` framebuffers and
  tone mapping but never allocated one. It is now the *default* of the setting above (auto = 16 bits). `ENABLE_HDR_P3`
  and `ENABLE_SRGB_FRAMEBUFFER` never worked either and are removed; CMake warns when a build still sets them.
- **HDR and wide-gamut output on WebGPU, opt-in** (#427; `docs/EMSCRIPTEN.md` "HDR output"). `render_webgpu.h` has
  `projectm_webgpu_present_hdr()` for a 16-bit float surface (extended sRGB or Display P3), with
  `projectm_webgpu_target_create_float()` to draw into. A curve raises the highlights of the finished picture above SDR
  white; everything darker, and what feeds back, stays as it is.
- **Fix: presets with feedback buffers raised a GL error on every frame on OpenGL ES and WebGL 2** (#426). A render target
  whose colour slot 1 is empty and slot 2 is not was given draw buffers in an order ES refuses (`GL_INVALID_OPERATION`).
  Fragment output n now writes colour slot n on both render devices, with nothing behind the output of an empty slot. No
  picture changes: nothing is drawn while a slot is empty.
- **Fix: the Kaleidoscope, PageCurl and RadialWipe transitions broke the WebGPU frame on Chromium 131** (#426). Its
  WGSL compiler rejects `smoothstep()` with constant edges `low >= high`, so the three shaders did not compile and the
  frames that used them were dropped (Chromium 159 accepts them). `scripts/generate_builtin_wgsl.py` now writes such a
  call as a function. WebGL 2 and native GL are unchanged.
- **Fix: a particle program that ends in `rand(`** (#426) made an invalid iterator range, which aborted Windows debug builds;
  many unclosed `rand(` took quadratic time. `docs/FUZZING.md` "Findings so far".
- **Milkdrop+ feedback buffers: `feedback_count=2` to `4`** (#417 phase 5; `docs/MILK_PRESET_GUIDE.md` "Feedback
  buffers"). The warp shader writes up to three more images, `ret1` to `ret3`, and every shader reads the previous
  frame's as `sampler_pm_fb1` to `sampler_pm_fb3`, with Milkdrop's filter and wrap prefixes and `texsize_pm_fbN`.
  `PM_FEEDBACK_COUNT` is defined for the preset's shaders, so they can guard the writes for players without the
  extension. Four images take every render target WebGL 2 guarantees, so motion vectors are off at 4. Each buffer is a
  full-size pair of textures; the browser's quality governor drops them at its lowest tier, and the perf HUD shows them.
  New C API header `preset_extensions.h`: `projectm_get_extension_stats()`, `projectm_set_max_feedback_buffers()`.
  GL and WebGPU. Presets without `feedback_count` render as before.
- **Milkdrop+ raymarch pass** (#417 phase 4; `docs/MILK_PRESET_GUIDE.md` "Raymarch pass"). `raymarch_shader_1..` is a
  full-screen HLSL shader with `RAYMARCH_STEPS` (`raymarch_steps`) as a constant loop bound and `ret_alpha` as its coverage,
  blended into the image before the warp (`raymarch_layer=warp`, it feeds back) or into the one the composite reads
  (`composite`). It draws into its own target and is scaled up bilinearly: `projectm_set_raymarch_resolution_scale()`,
  which the browser's quality governor sets to 1/2 and 1/4. A step-count and resolution budget is in
  `docs/PERFORMANCE.md`. A shader that does not compile only turns the pass off.
- **Milkdrop+ particles** (#417 phase 2; `docs/MILK_PRESET_GUIDE.md` "Particles"). Up to four `particles_N_` systems of
  up to 1,048,576 sprites, whose `init_` and `per_particle_` equations are compiled to GLSL and run over float
  textures. Point, ring and screen emitters, additive or alpha blending, a texture or a soft dot, drawn into the feedback
  image (`layer=feedback`) or over the composite (`overlay`). Equations that need the CPU (`megabuf`, registers,
  a value carried from particle to particle) are refused with a warning. Without float render targets, on
  the WebGPU device and in builds with a system projectM-Eval the evaluator runs them for at most 4096 particles.
  `rand()` there is a hash of the seed, the particle and its birth, so renders with a fixed seed repeat.
  `projectm_get_extension_stats()` and the perf HUD report `particles` and `particles_on_gpu`.
- **Milkdrop+ mesh layers** (#417 phase 3; `docs/MILK_PRESET_GUIDE.md` "Mesh layers"). Up to four `mesh_N_` blocks draw
  the triangles of a self-contained `.glb`/`.gltf` file into the feedback image, with a shared depth buffer. `per_frame`
  equations set rotation, position and scale; the material is the file's base colour, lit, or an HLSL shader with the
  mesh's `uv`, `normal` and `mesh_color`. Files come from the texture directories or the preset's own; the browser host fetches
  `.glb`/`.gltf` files with the textures. They are untrusted: parsed from memory with cgltf (`vendor/cgltf`, MIT), sizes
  capped, every range checked, no other file ever opened, and fuzzed by the new sixth target, `fuzz_gltf_mesh`.
  `projectm_get_extension_stats()` and the perf HUD report `mesh_triangles`. Every `[pm_ext]` block is now rendered.
- **Four Milkdrop+ showcase presets**, one per block (`docs/SIGNATURE_SERIES_MILKDROP_PLUS.md`):
  `cinematic_pedal_steel_ripples` (feedback buffers), `orbital_rave_gyroid` (raymarch pass), `shader_swarm_confetti`
  (particles) and `redwood_dreams_grove` (meshes). `deploy.py --with-presets` uploads a preset's `.glb` to `textures/`.
- **Depth attachments work on OpenGL ES and WebGL 2.** `TextureFormat::Depth24` was allocated with a pixel type ES
  refuses, so a target with a depth texture had none. Nothing used one there before the mesh layers.
- **A WebGPU render device, natively on Dawn** (part of #416, phase D of ADR 0002; `docs/RENDER_DEVICE.md` "The WebGPU
  backend"). `-DENABLE_WEBGPU=ON` (default off) builds it next to the GL one, and a host picks it per instance with the new
  `render_webgpu.h`: `projectm_webgpu_context_create()` on its own `WGPUDevice` or one projectM makes,
  `projectm_create_webgpu()`, render targets, and `projectm_webgpu_present()` into a surface texture. Framebuffer
  ids, `frame_readback.h`, the host kit and offline rendering work with it unchanged, and
  `projectm-render --device wgpu` renders with it. `scripts/fetch_dawn.sh` builds the pinned Dawn. Per-pixel equations run
  on the CPU there. Of the 95 presets of `presets/tests` and `presets/custom`, 67 render within 1/255 of GL ES in every
  pixel of the three compared frames and 94 with at most 1% of the pixels further off; `presets/weeks` drifts further, as
  it does between two GL runs that only filter differently (ADR 0002 section 7).
- **A WebGPU build of the bundle, and `?gpu=webgl|webgpu|auto` to pick it** (part of #416, phases D and F of ADR 0002;
  `docs/EMSCRIPTEN.md` "The webgpu flavor"). `scripts/build_wasm.sh --flavor webgpu` builds
  `projectm-v.<ver>webgpu-thread.{js,wasm}`, which draws with WebGPU only; with `--stage`, `pm/builds.json` lists it under the
  version's new `gpu` field and `deploy.py` uploads it. Pages choose with `?gpu=`, embedders with the `gpu`, `webgpuWasmScriptUrl` and
  `onGpuFallback` options of `ProjectMContext` or the `gpu` and `webgpu-wasm-script-url` attributes of
  `<project-m-visualizer>`; `contextSnapshot.backend` says what a context draws with. The default stays `webgl`. `auto`
  takes WebGPU where the browser gives out an adapter and the version has the build, and WebGL 2 otherwise. It works in the render worker and on the main
  thread, and a lost device is replaced and the preset replayed, as after a lost WebGL context. On WebGPU, per-pixel equations run on
  the CPU (the perf HUD says so), frame captures are always asynchronous and there is no manual present. Hosts that call the exports themselves store a `GPUDevice`
  on the canvas first; without one, init fails with the new code `10`. The WebGL 2 bundle does not change.
- **Milkdrop+ presets: the `[pm_ext]` section and audio textures** (#398 phases 0 and 1; `docs/MILK_PRESET_GUIDE.md`
  "The [pm_ext] section"). A preset can put projectM-only keys in a `[pm_ext]` section after its own keys, with
  `pm_ext_version=1`. The parser keeps that section's keys apart, so they never shadow a preset key, and checks them:
  an unknown key, block or newer version, or a value out of range, is a `[pm_ext]` warning in the log and never fails
  the load. Every other section header behaves as before. `audio_tex=1` gives the preset's shaders the audio as
  textures: `sampler_pm_fft` (512x2 R16F: this frame's log-frequency spectrum in dB, 0..1, and a smoothed copy),
  `sampler_pm_wave` (512x2: left and right channel) and `sampler_pm_history` (512x128: the last 128 spectra, newest
  first). They are computed and uploaded only while a loaded shader samples one, once per frame per instance. The
  particle (`particles_N_*`), glTF mesh (`mesh_N_*`), raymarch (`raymarch_*`) and feedback-buffer (`feedback_count`)
  blocks were only read, checked and clamped at that point; #417, above, renders them. Presets without `audio_tex=1` render bit-identically: all 2048 `scripts/render_hash_corpus.sh`
  renders are unchanged. `presets/tests/ext/` has a minimal preset for each texture and block, and
  `docs/schemas/pm_ext.schema.json` describes the keys for editors.
- **Host integrations: the host kit, frame readback and a host transport lock** (ADR 0003, `docs/HOST_KIT.md`).
  `frame_readback.h` reads rendered frames into a per-instance ring of pixel-pack buffers behind fences
  (`projectm_readback_submit/acquire()`, 3 slots by default, FIFO, a full ring drops instead of waiting).
  `projectm_set_rhythm_transport()` locks the beat clock to a host's tempo and play head, so beats, bars and
  beat-locked switching follow a DAW, and scrubbing or looping moves the clock without spurious beats. The new
  optional library `projectm-host-kit` (`-DENABLE_HOST_KIT=ON`, package `projectM4HostKit`) adds a lock-free
  audio adapter (any rate from 1 to 768 kHz, float/int16, interleaved/planar, an in-tree polyphase resampler at
  ≥ 91 dB SNR), RGBA/BGRA/NV12 frame output to a consumer thread, and a transport bridge from the audio thread.
  `integrations/host-kit-smoke` is built in CI against the installed packages. `GlDevice::PollFence()` now
  flushes the fence it polls, so a host that only polls can't wait on it forever (pixels unchanged).
- **Textured custom shapes sample the main texture with a sampler of their own: linear filtering, repeat
  addressing** (part of #396, phase D0). They had none: the first textured shape of a frame read with whatever sampler
  the pass before it left on texture unit 0 (the blur's linear/clamp after a blur, the warp's otherwise), the later
  ones with the main texture's own parameters (nearest, or linear once a soft transition had changed them), and the
  shape code's request for repeat addressing changed the main texture's parameters for everyone after it. Presets with
  textured shapes render differently: 635 of the 2048 `scripts/render_hash_corpus.sh` renders, every one of them a
  preset with a textured shape (or a transition from or to one). Shapes with an `image` texture keep the sampler its
  name selects. No WASM golden preset has a textured shape.
- **The render device no longer has GL's shape** (part of #396, phase D0; `docs/RENDER_DEVICE.md` "No GL shape").
  Programs are `ShaderModuleDesc`s (source per language plus a `BindGroupLayoutDesc` that sets sampler units and
  block slots at link), textures reach draws only through bind groups, buffers are created, written and read by
  handle, vertex buffers come from vertex inputs with the attribute layout in `PipelineDesc`, copies and blits take
  handles, scissor and dither are `RenderPassDesc` state, and `SetLineWidth()` is gone. Rendering is unchanged: all
  2048 `scripts/render_hash_corpus.sh` renders are identical. What a host can notice: every projectM pass turns the
  scissor test off (it no longer inherits the host's), a blit ignores the scissor, the end of a frame
  (`ResetPipelineState()`) also unbinds the textures and samplers projectM bound and its vertex array, and in the
  opt-in sRGB build `GL_FRAMEBUFFER_SRGB` follows the pass target (on for projectM's framebuffers, off for the
  host's). The WASM host no longer enables the scissor test in `start_render()`, and the compositor's pass dithers
  only with the RGBA8 fallback, as before.
- **The render device keeps no bound state** (phase D0.5, the prerequisite of `WgpuDevice`;
  `docs/RENDER_DEVICE.md` "No bound state"). Render targets are attachment sets (`CreateRenderTarget(RenderTargetDesc)`)
  named by the pass, and reads, copies and blits name their source attachment; values reach shaders only through
  std140 blocks, so the preset shaders' `texsize_*` inputs are now the `_pm_texsize` block (slot 3, written once per bind
  group) and `SetUniform()`/`UniformLocation()`/`SetProgram()` are gone; a draw's constant colour is an instance-step
  vertex buffer instead of `SetConstantVertexAttribute()`; `Clear()` takes its colour; and the state a host sharing the
  GL context needs (capture, restore, reset, its framebuffer binding, quality hints) is on `IGlInterop`
  (`IRenderDevice::GlInterop()`, nullptr on another backend). `scripts/check_gl_shape.sh` fails the removed names.
  Rendering is unchanged: all 2080 `scripts/render_hash_corpus.sh` renders and the WASM goldens are identical, and the
  C API and the WASM exports are the same. A host's cached transpiled GLSL with plain `texsize_*` uniforms is
  transpiled again on first use. Build side: the idle preset's textures are checked in as their TGA files and
  `IdleTextures.cpp` is generated from them at build time (`cmake/GenerateBinaryResources.cmake`, same bytes), and
  the WASM host's dual-FBO and compositor bodies moved from `WasmGraphics.hpp` into `WasmDualFbo.cpp`.
- **`projectm_get_rhythm_info_v2()`: a size-versioned rhythm getter.** `projectm_rhythm_info` has no size field, so
  adding the values the analyzer already computes would have broken the ABI. `projectm_rhythm_info_v2` starts with
  `uint32_t struct_size`; the getter writes `min(size, sizeof)` bytes and returns how many, so later releases can append
  fields. v2 adds the per-band onsets, spectral centroid, flatness, RMS and bass/mid/treb loudness (with their
  attenuated values). `projectm_get_rhythm_info()` is unchanged.
- **The playlist C API no longer lets exceptions escape.** `projectm_playlist_add_path()` on a missing or unreadable
  directory threw `filesystem_error` through `extern "C"` (non-recursive scans); it now returns the count added so far
  (0). Every `projectm_playlist_*` export runs in an exception barrier like the core API's and checks its handle
  against the live playlists, so a null or destroyed handle is an error return, not a crash.
- **Transitions stop allocating per frame.** A soft cut looked up its ten noise textures and built uniform-name strings
  on every frame (17 heap allocations); it now resolves them once. `TransitionAllocationTest` holds it there.
- Internal: the C API is split into one translation unit per public header (`CApi*.cpp`, `CApiGuard.hpp`), and
  `GlCommandList` moved out of `GlDevice.cpp`; both are pure moves. CI now compiles the SDL test UI.
- **Preset equations: a work budget per execution.** `loop()`, `while()`, `memset()` and `memcpy()` each had a
  bound, but a loop around a memset multiplied them (`loop(1048576, memset(0, 1, 8388608))` is 8.8e12 writes), so
  preset code could stall the render thread for hours (`fuzz_eval_compile` found six such inputs). An execution now
  spends at most 2^25 work units (four full megabuf clears): one per loop iteration, one per megabuf entry a
  `memset`/`memcpy` writes. Past it loops stop and mem operations copy what is left, then nothing. The counting is exact,
  so native and WebAssembly builds stop at the same point; ordinary presets are far below it. In the
  `vendor/projectm-eval` fork, branch `claude/vibrant-edison-3ycixk`, pin `82a3e8d`; `docs/FUZZING.md`.
- **HLSL macro expansion no longer throws on a bad argument placeholder.** The preprocessor read the text between a
  macro body's `#` marks with `std::stoi`, so a shader whose body had `#` followed by a non-number threw an uncaught
  `std::invalid_argument` (eight `fuzz_hlsl_transpile` crashes, one cause). A placeholder that does not name an
  argument now expands to nothing, as one past the last argument always did.
- **`RenderGraph::PassDesc` holds its `reads`/`writes` by value** (`RenderGraph::ResourceList`, up to 8 resources)
  instead of `std::initializer_list` members, which MSVC rejects as default member initializers (C2797, every
  Windows job) and which left `reads`/`writes` dangling after `PassDesc d; d.reads = {a};`. Call sites are unchanged.
- **Context ABI v2.** The WebGL context config is one table, `cmake/WasmContextManifest.json`,
  from which the C++ header, the JS encoder's `CONTEXT_CONFIG_FLAGS` and `@projectm/types`'
  `WasmContextConfig` are generated (`npm run check:wasm-dts` checks they agree). The snapshot is
  versioned: `get_context_snapshot()` keeps the version-1 layout and sets bit 30, and the new export
  `get_context_snapshot_ext()` returns the version-2 word (every attribute flag, a backend id); the
  worker reports it as `contextSnapshotExt`. `contextSnapshot` gains `version` and `backend`, and its
  `attributes` gain `xrCompatible`. An unknown snapshot version is rejected, not misread. Reserved,
  not enabled: `xrCompatible` (#288) is a logged no-op, `backend` is always `webgl` (#370). Defaults
  are unchanged; an unknown `powerPreference`/`fboPrecision` still falls back to high-performance/RGBA16F.
- **clang-tidy over MilkdropPreset.** `scripts/check_cpp_tidy_native.sh` runs the WASM gate's check
  list over `src/libprojectM/MilkdropPreset` with the native `compile_commands.json`
  (`build_linux.yml`). Its first run's findings are fixed: a custom wave's per-frame compile error
  printed the wave index as a character code instead of a number, and the rest are explicit casts,
  `default:` cases and catch bodies with no change in behaviour.
- **Preset equations: integer conversions are defined.** `%`, `|`, `&` (and `%=`, `|=`, `&=`),
  `loop()` counts and `megabuf`/`gmegabuf`/`memcpy`/`memset`/`freembuf` arguments now convert a
  value to an integer by saturating: truncate, out of range becomes the extreme of the integer type
  (64-bit for operators and loops, 32-bit for memory), NaN becomes 0. Before, an out-of-range value
  was undefined behavior: native x86 builds produced the smallest integer and the browser
  saturated, so `x % 1e308` or `1e30 | 0` differed between the two, and `-1e308 % -1` could crash a
  native build. Results change only for expressions that already overflowed; native builds now
  match the browser. The GPU per-pixel path does the same (`&`/`|` now use the evaluator's 64-bit
  range instead of 32-bit `int`). Also fixes a small leak when a preset calls a function with the
  wrong number of arguments or an unknown name. Both are in the `vendor/projectm-eval` fork, pin
  `8e330d1` (`docs/FUZZING.md` "Findings so far").
- **Equation lines no longer need a trailing `;`**: per-frame, per-pixel, wave, shape and sprite
  equation lines are joined the way Milkdrop reads them, with a `;` inserted where a newline ends a
  statement (not inside open brackets or before a continuing operator). Error line/column positions
  are unchanged; code that already uses semicolons and all shader code are byte-identical. Output
  changes only for presets that previously failed with `[PerFrameContext] Could not compile ...
  unexpected VAR` and now draw: in `presets/custom/`, `milk013`, `milk014`,
  `cinematic_pedal_steel_{horizon,rain,watershed}`, `orbital_rave_{aurora,neon,zephyr}`,
  `redwood_dreams_{canopy,firefly,fog}` and `shader_swarm_{candy,galaxy,reactive}`. See
  `docs/MILK_PRESET_GUIDE.md` "Code Assembly".
- **Render-device pipelines** (#354 B1): each draw sets an immutable `PipelineDesc` (program, blend, cull, depth,
  write masks, line smoothing, vertex layout, topology), cached by hash; `Draw()`/`DrawIndexed()` take no primitive,
  and GL calls for state already applied are skipped. `BlendMode` and the stateful blend/depth/mask/cull calls are
  gone. The waveform, custom-wave and transition paths no longer allocate every frame. Output is pixel-identical.
  After `projectm_opengl_render_frame()` and `projectm_opengl_burn_texture()` the host finds GL's default
  blend/depth/cull state and program 0 (before, the last blend function and program stayed bound).
- **Render-device B1.3 to B2** (#354 follow-up): the preset shaders' per-frame inputs (`rand_frame`, `_c0`..`_c17`,
  q1..q32, `rot_*`) are one std140 uniform block (`cbuffer _milkdrop_frame` in the shader header) written to a
  per-engine ring buffer instead of 52 uniform uploads per draw; the textures, samplers and that block are one
  immutable bind group per set of textures, so sampler and texsize uniforms are set once, not per draw; every draw
  is inside an explicit render pass (`PROJECTM_DEVICE_VALIDATION=1` reports pass violations); and the frame is a
  `Renderer::RenderGraph` whose warp and composite extra-pass targets share a pool. The copy paths (`?blurPath`,
  `?copyPath`) are graph variants. Fixes the blur copy path (`PROJECTM_BLUR_COPY_PATH=1`), which drew the first
  frame's shapes and waves into the default framebuffer. Output: 486 of 509 corpus presets bit-identical on llvmpipe,
  the other 23 differ in at most 0.5% of pixels from reading a uniform block instead of default-block uniforms;
  WASM goldens unchanged. Cached transpiled GLSL from older engines is re-transpiled. `projectm-render` seeds the
  process default (`projectm_set_deterministic_seed()`) so two runs match for every preset, and takes `--then` to
  render a transition. `docs/RENDER_DEVICE.md`.
- **WGSL shader path** (WebGPU backend, Phase C): `WGSLGenerator` in `vendor/hlslparser` prints WGSL from the same
  HLSL tree as the GLSL generator and keeps its Milkdrop semantics; `ShaderTranspiler::TranspileToWgsl()` returns the
  module with its reflection (bind groups, uniform block layouts, stage locations). New option `ENABLE_WGSL_EMIT`
  (on for native builds, off for Emscripten, so the WebGL 2 bundle does not change). Every GLSL-passing preset of
  `presets/tests`, `presets/custom` and `presets/weeks` transpiles (ctest `PresetCompat`, `PresetCompatWgsl`), all 863
  modules pass naga (`scripts/check_wgsl_corpus.sh`), and every `presets/tests` + `presets/custom` shader renders
  bit-identically on WebGPU (Tint) and WebGL 2 on SwiftShader (`tests/webgpu/wgsl_parity.mjs`); `wgsl_corpus.yml`
  runs all three. No WebGPU renderer yet. Found on the way: the GLSL generator prints float literals with six
  significant digits (`43758.5453` is `43758.5`), kept on both paths for that entry and fixed in the next one.
  `docs/adr/0002-wgsl-shader-path.md`.
- **Float literals in generated shaders keep the preset author's digits** (WebGPU backend, ADR 0002 follow-up 1): both
  shader printers wrote every float literal through an `ostream` at its default precision, six significant digits, so
  the `43758.5453` of a `frac(sin(x) * 43758.5453)` hash reached the shader as `43758.5`. The GLSL and WGSL generators
  now call one helper, `String_FormatFloatLiteral()` (`vendor/hlslparser/src/Engine.cpp`): the C locale, and the fewest
  significant digits, six to nine, that read back as the same float (nine always do). A literal that six digits already
  got right keeps its text byte for byte (`0.1`, `2.5`, `1e+20`), so only a rounded literal changes: `6.28319` is now
  `6.2831855`, `0.159155` `0.15915494`, `0.866025` `0.8660254`, `3.14159` `3.1415927`, `43758.5` `43758.547`
  (`43758.5453` itself is the float `43758.546875`, which is `43758.547`). Two related fixes: a literal that overflows a
  float (`1e40`) is now a transpile error in the GLSL generator, as it already was in the WGSL one, instead of
  `float(inf)` for the driver to reject (no preset of the corpora has one); and the WGSL generator no longer rounds an
  integer literal used as a float (`55667788` was `5.56678e+07`; GL printed the integer), so that shader of
  `presets/weeks` (`shifter - Y.A.K. ... phemeralphulgent`) now has the same literal as its GLSL. Output, from
  `scripts/render_hash_corpus.sh` on llvmpipe (512 presets, four render-path variants, 2048 renders, before and after
  on an idle machine): 27 presets have a rounded literal in a GLSL shader. 17 render different pixels, the same 17 on
  the default, `copypaths` and `cpu` paths:
    - presets/custom (8): `cinematic_pedal_steel_rain`, `custom_fractal_echo_gemini`, `fractal_tunnel_grok`,
      `milk014`, `milk018`, `orbital_rave_beatlock`, `redwood_dreams_firefly`, `shader_swarm_onsets`.
    - presets/weeks (9): `!!!---flexi - target practice-4-digi tech`, `!!!---flexi - target practice-4-digi tech2`,
      `@ HDFX with Flexi - AdamFX n Martin - Bubble Gum in our Mindz Ft Aramandio G`, `AdamFX 2 Geiss - Mash-Up
      Sphere Xibit Graffiti Warp me Tydye`, `An AdamFX Mashup 2 martin - Geiss - Psychotic Roulette
      (AdamFXMashed)3`, `Flexi, BDRV, rce, Aderrasi et al - Potion of Resurrection [omen]`, `[dylan] LED
      (spectratex)`, `bane bane`, `rediculator wax surroundings`.
  Two more (`orbital_rave_aurora`, `raron, martin + flexi - squatting`) differ only inside the longer transition
  renders, and eight change no pixel the harness renders. The other 485 presets render bit-identically, which includes
  every preset of `presets/tests` and `custom/milk011`: none of the 15 presets of the WASM golden set has a rounded
  literal, so those goldens are unchanged. WGSL: all 871 modules still pass naga, the Tint-vs-WebGL 2
  parity run is unchanged (`presets/tests` + `presets/custom` 70/70 modules bit-identical, including the three
  `43758.5453` presets, now with the exact constant on both sides), and `wgsl_known_failures.txt` does not grow. Cached
  transpiled GLSL from older engines is re-transpiled: the host's cache key is `shader::<bundle>::<generator>::<preset
  hash>` and the store is cleared when the bundle version changes (`ensureShaderCacheEngineVersion()`), so the next
  bundle never reads GLSL printed with six digits. `docs/adr/0002-wgsl-shader-path.md` section 3.
- **Built-in shader uniforms in blocks** (WebGPU backend, Phase C): every value a built-in program reads is now a
  member of a std140 uniform block written per draw to the engine's uniform ring, as WebGPU requires: the draw
  transform (`_pm_transform`), texture copies, motion vectors, the warp mesh (`_pm_warp`, including `u_flipMainTex`),
  the blur constants, the transition header's inputs (`_pm_transition`, same member names, so transition shaders are
  unchanged), the flash limiter, user sprites, the WASM compositor and the GPU per-pixel path's `u_pp_*`
  (`_pm_per_pixel`). Only samplers and the preset shaders' `texsize_*` remain plain uniforms on GL.
  `Renderer/UniformBlocks.hpp` lists the blocks, their slots and C++ mirrors; `UniformBlockLayoutTest` checks every
  block's driver layout against its struct. Output unchanged: all 2032 `scripts/render_hash_corpus.sh` renders are
  bit-identical on llvmpipe. `docs/RENDER_DEVICE.md` "The built-in shaders' blocks".
- **Shader passes in `.milk` presets** (#229): `warp_nPasses`/`comp_nPasses` (at most 3 shaders per stage) run
  `warp_passK_`/`comp_passK_` shaders before the stage's own, which read the previous pass as `sampler_lastpass`
  (`iLastPassTex`, `GetLastPass(uv)`) and know their number as `iPass`. A count over 3 or a declared pass without code
  fails the load (switch-failed callback), a pass that fails to compile puts the stage on its default shader, and
  presets without the key render exactly as before. `docs/MILK_SHADER_PASSES.md`.
- **Two transitions and a host wipe mask** (#229): `Shatter` (the old frame breaks into falling glass shards) and
  `StarWipe` (a star iris whose points bass pumps) join the random pool. The `Masked` blend mode reads a host's
  grayscale `/textures/pm_wipe_mask.png` (or a live texture `pm_wipe_mask`) as its reveal order, falling back to its
  noise. `docs/transition_shaders.md`; GIFs in `docs/images/transitions/`.
- This branch (`p0-main-green`): `projectm_perf_enter_gpu_stage()` takes an `int` (out-of-range values are
  refused instead of being an invalid enum value); the installed C++ interface target exports `cxx_std_20`
  when `ENABLE_CXX_INTERFACE=ON`. A preset whose preparation finishes after the WebGL context is lost but
  before the page has handled the loss is no longer activated on the lost context (that aborted the runtime
  with `std::terminate`); it stays queued until the context is back.

Presets
- **Signature Series batch 3** (`docs/SIGNATURE_SERIES_BATCH3.md`): `orbital_rave_pulsar`,
  `cinematic_pedal_steel_dusk`, `redwood_dreams_stream` and `shader_swarm_sugar`.
- **`custom_fractal_echo_copilot_gpt54` is back in the curated set** from quarantine, with a lower exposure.
- **The twelve batch 1 and 2 Signature presets are reworked.** From a clean start they showed black, one flat colour,
  a white-out or a faint blur: a custom warp shader is not faded by `fDecay`, and they had no light source of their
  own. Their warp and composite shaders now draw one and decay the feedback. They look different from before.
- **`milk016` and `milk001_variant` run their own code for the first time.** Their `warp_1`, `comp_1` (and, in
  `milk001_variant`, `per_frame_1`) were multi-line backtick blocks, which the preset parser does not read, so both
  drew with the fallback shader. Rewriting them showed that `milk001_variant`'s composite did not compile (GLSL
  `mod()`) and blew out to white; both are fixed.
- **Sixteen `presets/weeks` presets do less per-vertex work** (`docs/GPU_PERPIXEL_EVAL.md`). Weeks presets evaluated
  on the CPU drop from 12 to 5, and CPU slices from 7 to 4. In ten presets, `per_pixel_*` statements with the same
  value at every mesh vertex moved to `per_frame_*`, with identical per-vertex and per-frame output in projectm-eval.
  The audit's `heavy` tier drops from 44 to 41.
  The beat latches that moved to `per_frame_*` are not bit-exact: on beat frames, the first mesh rows no longer keep
  the previous beat's value. `presets/weeks` is copied from `ford442/weeks_on_fire`; re-syncing it
  would undo these edits unless they are made there too.
- **Four curated presets no longer wash out to white:** `fractal_tunnel_grok`, `custom_fractal_echo_gemini`, `milk002`
  and `milk013` have more feedback decay or less composite gain.
- **The screenshot capture shows the preset it names.** It loaded with the host's 17-second soft cut and
  captured after 120 frames, a blend that was mostly the idle preset, so a black preset passed. It now cuts hard
  (`tests/wasm-smoke/capture.html`), and the baseline report is re-captured.
- **The preset audit and the screenshot capture catch a preset whose shader never runs.** `audit_presets.mjs` reports
  `unread-block` (a multi-line backtick block) and `missing-shader-body` as errors, and
  `capture_custom_milk_screenshots.mjs` fails a preset whose warp or composite shader did not load or compile.
  Both used to pass: the engine drops the shader and draws without it.
- **Repaired for the nightly capture** (`presets/custom/`): `milk005` called the HLSL intrinsic `frac()` in shape
  code, which the equation language does not have (now `x-int(x)`), so it never loaded; `milk009`, `milk010`
  and `milk011` kept their shader code in a multi-line backtick block the preset parser does not read, so their
  composite shader was empty and they rendered the fallback, nearly black (now numbered `comp_N=` lines; they draw
  the moon, the starfield and the planet they describe); `shader_swarm_candy` and `shader_swarm_reactive` had a wave
  alpha of 0.001 and nothing to feed their feedback loops, so they were black (now an additive wave).
  `tests/wasm-smoke/known_capture_failures.txt` is empty.
  `shader_swarm_candy` still rendered black in the browser capture (mean RGB 2.3): all four of its warp samples
  read a few pixels around the frame centre, so the frame was a copy of whatever the centre held, and that was
  black unless the wave happened to cross it. The warp shader now adds its own coloured petal pattern, so it has a
  light source of its own. Measured with `projectm-render` (native, not the browser), frame 124 at 60/10/2 fps:
  mean RGB ~111-114 with the wave and ~41 with the wave off. The browser capture of this version is checked by
  the nightly, not by those numbers.
  The two `presets/custom/milk011` WASM goldens (frames 60 and 300) were captured while it rendered the black
  fallback; they are re-captured from the repaired preset (CI's own render, reviewed: an eye with an orange orb).
- **13 new Weeks on Fire presets** (#380; `presets/weeks/wof/`, now 17). Episode 1: `wof_house_of_mirrors`,
  `wof_fire_wheel`. Episode 2: `wof_laundry_room`, `wof_studio_huddle`. Episode 3: `wof_laser_snake_battle`. Episode 4:
  `wof_hoa_item_three`. Episode 5: `wof_long_way_up`, `wof_night_highway`. Cutaways: `wof_cabaret_ballroom`,
  `wof_snow_on_glass`, `wof_neon_pachinko`, `wof_basketball_buzzer_beater`, `wof_lace_waterfall_live`. They follow the
  folder's rules (shared q bridge on `pm_*` with a fallback, no blowout, a full picture on frame 1, GPU per-pixel
  path, audit tier medium). The folder README lists each scene and pairs all 17 with the show's tracks. Its
  `ctest -R 'WeeksOnFire|...'` command matched no test (ctest registers whole suites) and is now a gtest filter.
  `PerPixelGpuRenderTest.WeeksOnFirePresetsRender` renders every preset in the folder instead of a fixed list.
- **Weeks on Fire presets, production pass** (`presets/weeks/wof/`): `wof_laser_serpent`, `wof_burning_cabaret`,
  `wof_hoa_morning_after` and `wof_night_basketball_court` are rewritten. The first drafts added light in the
  warp shader every frame and washed out to flat yellow or white (mean 130-238 of 255 on the synthetic test
  track). Now each has layered warp and composite shaders (bloom from two blur levels, a filmic shoulder, its own
  colour grade, an aspect-correct vignette, grain), a documented q1-q12 bridge built on the `pm_*` musical-time
  variables with a `bass_att` fallback, per-pixel mesh motion that stays on the GPU path, and custom waves and
  shapes (serpents with glowing heads, embers and sequins, falling HOA memo sheets, laser fans and a ball that
  lands on the beat). The composite draws a backdrop from the first frame, so a soft cut into one never blends
  against black, and once running the picture holds a mean of about 15-75 (Laser Serpent darkest, HOA
  brightest). New ctests cover the folder, which the flat corpus scans
  never reached: `WeeksOnFire/PresetCompat*`, a `weeks/wof` corpus in `PresetCompatWgsl`, and
  `PerPixelGpuRenderTest.WeeksOnFirePresetsRender` (GPU path, lit first frame, no saturation, reacts to a
  tempo hint). `scripts/render_hash_corpus.sh` and `scripts/hazard_inventory.sh` include it by default.
  `presets/weeks/wof/README.md`.

Browser host and hosting
- **A benchmark page** (#429 Phase 0; `docs/GRAPHICS_BENCHMARK_HARNESS.md` "The benchmark page").
  `projectm-benchmark.html` measures the device it is opened on: five presets (light, per-pixel, shader, particles,
  raymarch) on WebGL 2 and WebGPU, with 8-bit and 16-bit feedback, at 1080p, 1440p and 4K. It reloads itself between
  engines and keeps its progress in `sessionStorage`. The result is a `projectm.frame-budget/1` record with p50/p95/p99
  frame intervals, dropped frames, CPU and GPU time and the class of GPU (not its name), to copy or download. **Nothing is
  uploaded.** `scripts/compare_frame_budget.mjs a.json [b.json]` compares two devices' records, and WebGPU against WebGL 2 in
  each. `benchmark-results/devices/` is where real-GPU records go; there are none yet.
- **"Optimise for this device"** on that page stores, in the browser's `localStorage`, the backend that kept its frame rate
  more often (`gpu`), a resolution cap (`maxDpr`) and the governor's starting tier (`meshQuality`). The visualizer page reads
  them on its next load; URL parameters still win.
- **`?maxDpr=`** (and the `maxDpr` storage key) caps the `devicePixelRatio` the page shell sizes its canvas with. Unset, nothing
  changes.
- **`?feedback=8|16|auto` and `?hdr=1`** (#427), the `feedbackPrecision` and `hdrOutput` options of `ProjectMContext`. The first
  sets the precision of the presets' feedback loop (default `auto` = 8 bits); the perf HUD shows it with its memory, and
  `?benchmark=1` reports `feedbackBits`. The quality governor goes back to 8 bits at its lowest tier, with the next preset.
  `?gpu=webgpu&hdr=1` asks for a 16-bit float Display P3 canvas whose highlights go above the page's white. It needs an HDR
  display and a browser that has such canvases, and is the usual 8-bit canvas otherwise;
  `contextSnapshot.attributes.hdrOutput` says which. While the flash limiter is on there are no such highlights.
- **The `quality` and `battery` context profiles changed** (#427). `quality` was MSAA and `RGBA32F` transitions, neither of which
  could be seen; it is now 16-bit float feedback at the display's own resolution, and its transitions take half the memory.
  `battery` is 8-bit feedback, explicitly. An option or URL parameter still wins over a profile.
- **The floating remote is deployed, paired to one visualizer, typed and tested** (follow-up to #408; `docs/HOST_LAYER.md`
  "Remote control protocol"). "Open Remote" opened a 404 on the deployed site: `html/projectm-remote.html` was not in
  `DEPLOY_HTML_GLOBS`. `tests/web/deploy-pages.test.mjs` now fails when a page a deployed module opens is not shipped.
  - **One remote, one visualizer.** The shell opens `projectm-remote.html?target=<instance id>` and every message carries
    that id, so a remote opened from tab A no longer flips presets in tabs B and C. The protocol (`HELLO`/`BYE`/`CMD` and
    `WELCOME`/`STATE`/`ACK`, a version, the target) is `packages/types/src/remote.ts`, with
    `projectm-remote-protocol.ts`, `projectm-remote-listener.ts` and `projectm-remote.ts` as TypeScript modules.
  - **An allowlist of commands, drawn from the visualizer.** The listener used to call `actions[payload.action]`, which made
    every shell action and inherited name (`toString`) remotely callable. It runs only `REMOTE_COMMANDS`, and the remote
    draws its buttons from what the visualizer offers.
  - **No silent failures.** Fullscreen, Change Song and Cycle Audio need a user gesture that a BroadcastChannel message
    cannot carry, so they used to fail while the remote showed the button as working. The visualizer now shows a one-click
    "Tap to go fullscreen / enable audio" button that runs the command, and the remote says it is waiting for the click
    and reports `done`, `rejected` or `failed`.
  - **State on change, no idle traffic.** The preset comes from `pm:preset-loaded` (no scraping `#preset-name`) and the
    lock from the shell. The visualizer posted `STATE` every 3 s forever, remote or not; it now posts nothing until a
    remote says `HELLO`, and then only when the state changes.
  - The remote files are Prettier-formatted (format-only commit in `.git-blame-ignore-revs`) and in the format gate's PATHS.
  - **One command registry** (`html/projectm-commands.ts`). The panel's `data-pm-action` buttons, the keyboard shortcuts
    (which `projectm-app-shell-ui.js` used to hard-code) and the remote all run through `registry.run(id, arg)`; each command
    is `{ id, label, group, needsGesture, remote, shortcut, arg }`. The remote draws its controls from the `WELCOME` reply,
    so a new command needs no edit to `projectm-remote.html`.
  - **New remote commands:** Next / Previous Preset and Find Preset (the preset picker's index; pages with the picker),
    Flash Limiter on/off, Switch on Bars, and sliders `q1`..`q8` through `projectm_eval_set` with a "Release q1–q8" button,
    which makes the remote a performance surface. A refused command says why on the remote ("No preset matches ...",
    "The preset is locked.").
- **Host layer hardening: one settings registry, owned windows, one parser, one logger.** (`@projectm/web`
  gets the same changes; see `packages/web/CHANGELOG.md`.)
  - **`html/projectm-params.ts` is the one table of URL parameters and persisted settings** (key, type, default,
    storage key, topologies, doc). `resolveParams()` runs once at boot and the frozen result is passed down; no
    other `html/` module reads `location.search` (ESLint `no-restricted-syntax` plus a source-scan test that also
    fails on an undeclared key). The parameter table in `docs/HOST_LAYER.md` is generated from it
    (`npm run build:params-docs`; `check:html-build` fails when it is stale). `?gpu=` (`webgl|webgpu|auto`) and
    `?xr=` are reserved and not implemented.
  - **`?targetFps=`, `?governor=` and `?meshQuality=` no longer resolve twice.** The app shell and the dev tools
    each re-read them, with `??` in one place and `||` in the other, and `meshQuality=auto` was mapped through
    `hardwareConcurrency` on one path and passed raw on the other. Both paths now take the resolved value, and a test
    per parameter checks the main-thread and render-worker topologies agree. Behaviour changes to know: an empty or
    unparsable value counts as absent and falls through to the stored setting, then the default; `meshQuality=auto`
    in the worker topology is `low` below 8 cores (it was below 4), as on the main thread and in the docs; every
    boolean accepts `1/true/0/false`; `?transparent=0` now overrides a stored transparency mode; `rhythmLatency`
    below 0 resolves to `auto`; `crossfadeSec` below 0.5 and `devPollMs` below 500 resolve to their defaults.
  - **The audio-player controller owns the song loader's windows.** `openModSong` bypassed the controller and
    hard-coded `https://test.1ink.us/xm-player/` instead of `MOD_PLAYER_BASE_URL`; `openBridgedFlacPlayer` used
    `openPlayerForPcmFeed`; neither was closed on dispose. Both go through the controller now (the MOD player opens
    as a tab like the FLAC player, not a sized popup). `openLegacyFlacDecoder` opened `BroadcastChannel('sng')`
    twice, closed neither, and posted from an uncancellable `setTimeout(…, 1500)`; it uses one channel, cancellable
    timers, and closes the channel after the second post or on dispose.
  - **`projectm-wasm-default-redirect.js` publishes `__projectMWasmRedirectPending` through `claimGlobal()`** (it
    wrote it through `var win = window`). ESLint and `check_host_globals.sh` now also reject aliasing `window`,
    `globalThis` or `self` to a variable. The redirect is an ES module with a test.
  - **One `idbTransaction()` for IndexedDB** (`html/projectm-idb.js`). The shader and preset caches resolved at
    different points and neither handled `onabort`; a quota abort left a promise pending. Both use the helper,
    which settles from the transaction only. The fake IndexedDB models `onabort`, rollback and quota errors.
    `projectm-perf.js` uses `Promise.allSettled` for the OpenMP queries (one failing query no longer drops the rest).
  - **One `parseDirectoryListing()`** (`html/projectm-directory-listing.js`) replaces three parsers. The weeks one
    had no `try/catch` around `decodeURIComponent`/`new URL` (one bad `%` lost the whole listing) and its
    `DOMParser` branch matched only `pre a`, so an Apache table-style index returned `[]` in the browser. Fixture
    tests: Apache table, nginx `<pre>`, malformed `%`.
  - **One preset fetch**: `fetchPresetBytes()`, `presetUrlTarget()` and `safePresetName()` (three copies) are
    shared by the main-thread and worker load paths. The deprecated `loadCustomPresetFile` and the test-only
    `ensureDefaultWasmQueryParam` are gone.
  - **One logger, one prefix scheme.** `createLogger('<module>')` (`html/projectm-log.js`) puts `[pm:<module>]` on
    every console line, replacing 22 ad-hoc prefixes. Filter the console on `pm:`. A test fails any new
    `console.*` or hand-written `[projectM…]` prefix in `html/`.
  - **The external-PCM protocol is TypeScript** against one declaration, `@projectm/types/external-pcm`
    (`ExternalPcmMessage`, `ExternalPcmWireMessage`, `ExternalPcmChunk`): `projectm-pcm-bridge.ts`,
    `projectm-external-pcm.ts` and `projectm-pcm-test-sender.ts` (which redeclared the type). A two-sided test
    (`tests/web/external-pcm-protocol.test.mjs`) fails when a message type is posted but not handled, or the
    reverse, and checks that what each sender posts the receiver accepts.
  - `docs/HOST_LAYER.md` lists every TypeScript module (it missed five) and a test keeps it complete.
- **Fix: an export bound to the wrong function.** The link minifies export names to one or two letters, and the
  song export was called `pl`, one of those names: the glue then bound a second export to `pl()`. In this tree's
  bundle that was `__emscripten_tls_init`, which every pthread runs at start (thread-local storage was never set up
  on the OpenMP and prepare threads, and each started "playing" a song: the `JS Load Song: AudioContext missing`
  error). The export is `play_song` now (`playSong()` in the audio router falls back to `pl` on older bundles), and
  `scripts/check_wasm_bundle_features.sh` fails any bundle whose glue binds two names to one export.
  `docs/EMSCRIPTEN.md` "Export names".
- **Context capabilities** (`ProjectMContext.contextCaps`, `ProjectMContextCaps`): what the engine negotiated with
  WebGL as one typed set, read once when the context is created: the enabled extensions, whether
  `EXT_disjoint_timer_query_webgl2` is offered, float render-target support, `MAX_TEXTURE_SIZE`,
  `MAX_RENDERBUFFER_SIZE`, `MAX_SAMPLES` and the real attributes. New export `get_context_limit(which)`;
  `get_context_snapshot()` gains bit 14 (timer offered) and bit 15 (limits available). The canvas backing store is
  now fitted inside `MAX_RENDERBUFFER_SIZE` (the browser used to clamp an oversized drawing buffer silently), and the
  perf HUD's GPU timer no longer asks a context without the extension for it. The worker sends the limits with its
  snapshot (`contextLimits`). `docs/EMSCRIPTEN.md` "The capability set".
- **Context profiles**: `contextProfile: 'quality' | 'balanced' | 'battery' | 'low-latency'` (`?profile=`,
  `<project-m-visualizer context-profile>`) sets powerPreference, MSAA, `desynchronized`, the transition FBO
  precision and a governor ceiling; explicit options still win. New exports `set_quality_tier_ceiling(tier)` /
  `get_quality_tier_ceiling()`. `docs/EMSCRIPTEN.md` "Context profiles".
- **TypeScript for the protocol core**: `projectm-context`, `projectm-render-transport`,
  `projectm-render-worker`, `projectm-render-worker-host` and `projectm-pcm-ring` are `.ts` under
  `strict`, `exactOptionalPropertyTypes` and `noUncheckedIndexedAccess` (`html/tsconfig.strict.json`), each
  emitted by esbuild to the committed ES2020 `.js` next to it (`npm run build:html`; CI fails a stale one with
  `npm run check:html-build`). Deployed file names, `import.meta.url` resolution and the classic render
  worker are unchanged. `ProjectMContext` is split by responsibility into `context/options.ts`,
  `context/session.ts`, `context/connect.ts` and `context/recovery.ts`. Its own private state is TypeScript
  `private` members (compile-time only) instead of `#` fields, which ES2020 output would have lowered to
  WeakMap helpers. The leaf modules stay JSDoc (`docs/HOST_LAYER.md` "TypeScript strategy").
- **Typed WASM bindings**: the manifest generator writes the API's declarations,
  `packages/types/src/wasm-api.d.ts` (re-exported by `html/generated/projectm-wasm-api.d.ts`, replacing the
  generated `projectm-wasm-api.ts`): host handles are a branded `HostHandle` (new manifest type `host`),
  `pm_get_last_error()` codes the const enum `ProjectMError` (new manifest list `PROJECTM_WASM_API_ERRORS`, also
  generated into `src/wasm/generated/WasmApiErrors.hpp` and exported by the `.js` as a frozen object, with
  `DEFAULT_HOST` and `asHostHandle()`), and `WasmApiCalls` gives every call its exact signature.
  `RenderTransport.call()` / `callVoid()` / `supports()` are checked against it in both topologies.
  `scripts/check_wasm_api_dts.mjs` (`npm run check:wasm-dts`, `web_lint_gate.yml`; `--glue` in
  `build_emscripten.yml`) checks the manifest, the C++ exports, the `.d.ts`, the `.js` and the linked bundle
  agree. `docs/WASM_JS_API.md`.
- **One types package**: `@projectm/types` (`packages/types`, a private workspace package) holds the host
  types html/ and `@projectm/web` share — the render-worker protocol, `RenderTransport`, the context options,
  the host globals, presets, the WASM API and (new) `<project-m-visualizer>`'s props and events
  (`@projectm/types/element`). The `html/projectm-*-types.ts` companions moved there. `@projectm/web`'s React
  wrapper types its props with it instead of its own typedef (handler details are typed now, not `any`), and
  the package build inlines it, so the published declarations stay self-contained.
- **Host lifecycle** (#353 Track 1): the page's AudioContext and worklet now have owners. Each live
  `ProjectMContext` (and the page shell) holds the audio graph, and the last one to go disconnects the
  worklet and closes the AudioContext it created. A new `audioContext` option injects one the
  embedder owns, which is never closed. A hidden or frozen page pauses the engine's render loop and
  resumes it on show or bfcache restore, and a Screen Wake Lock is held while audio plays
  (`wakeLock: false` opts out). Context-loss recovery replays a per-context record (preset, mesh
  quality, flash limit, preset lock, `eval_set` values, live-texture slots, sprites under their
  original ids) instead of reloading the page-global `currentPresetPath`. The two `localStorage`
  calls that threw with storage blocked are guarded.

Build, CI and docs
- **CI renders with float feedback** (#427): the `float-feedback` job of `build_linux.yml` runs the unit suite with
  `ENABLE_HDR_RENDERING=ON` and compares the brightness of every preset in both precisions.
- **One failed check no longer hides the ones after it** (#426). In the build workflows every
  check runs whenever the build it needs succeeded. An outdated flag snapshot had skipped 32 checks, among them every
  browser test, and the webgpu bundle's smoke test had never run in CI.
- `scripts/check_cpp_tidy.sh` lints the files its build dir compiles, and runs on the webgpu build dir as well (#426). It used to
  lint `WasmWebGpu.cpp` with a release build's flags, which cannot work; the skipped checks hid that.
- **The clang sanitizer job checks iterators** (#426): it builds with `-D_GLIBCXX_DEBUG`, so a bad iterator range fails on
  Linux too, not only in MSVC's debug build.
- The macOS framework variants build in one job per architecture, and `scripts/branch_protection.sh` also requires the fuzz,
  WGSL, WebGPU device and `pr_honesty` checks, but no arm64 macOS job: GitHub does not always find those a runner (#426).
- **`fuzz_eval_compile` under libFuzzer allows 96 bytes around a `loop()`, not 256.** A 235-byte mutation of one `loop()` at
  Milkdrop's own 1048576-iteration cap took 10 s under ASan + UBSan on a CI runner (0.7 s natively), the slow-unit and timeout
  threshold, so `fuzz_smoke` failed on bounded work. Documented as a non-bug in `docs/FUZZING.md`; corpus replay keeps 256.
- **Workflows drop the runner image's Microsoft apt source before `apt-get update`.** `packages.microsoft.com` answered 403
  intermittently ("repository ... is no longer signed", exit 100), which failed the OpenMP and hazard-inventory jobs on #411
  before any build ran and would take the nightlies down the same way. No workflow installs anything from it.
- **Every Intel macOS leg gets a 180-minute job limit.** Homebrew builds from source on `macos-15-intel` (no bottles):
  the package installs took 51 and 53 minutes on a slow runner and 75 minutes in total on a fast one, so both `FS Lib: boost`
  legs were cancelled at 45 minutes on `main`, and one at 120 on #411. Even the `FS Lib: stl` legs spend up to 38 minutes in
  `brew install`: the static/stl leg was cancelled at 45 minutes inside the unit tests on `main` (`9c2f00ef`). The arm64 legs
  (bottles) keep 45 minutes.
- **The web lint and host-layer gates pass again after the floating remote (#408).** Prettier on `projectm-app-shell.js`,
  strict typing of `projectm-remote.js`, `projectm-remote-listener.js` logging through `createLogger()` (not `console`)
  and returning `{ dispose }` like every other `setup*()`, an entry for it in `setup-dispose.test.mjs`, and a ledger line
  for the remote's page script. No behaviour change.
- **Installed `ProjectM.hpp` no longer includes `Renderer/FrameReadback.hpp`.** With `ENABLE_CXX_INTERFACE=ON` the header
  pulled in an uninstalled file, so every Linux `Test C++ Interface` leg failed on `main` after the frame-readback ring
  landed. `FrameInfo` is now `Renderer::FrameReadbackInfo` in a dependency-free, installed `FrameReadbackInfo.hpp`
  (`FrameReadback::FrameInfo` is an alias), and `ProjectM.hpp` forward-declares `FrameReadback`.
- **main builds again.** `FrameReadback` (#405) still called the buffer functions D0 (#406) removed (`BindBuffer()`,
  `UploadBoundBuffer()`, `ReadBoundBuffer()`), so after both merged no platform compiled and `check_gl_shape.sh` failed.
  It creates, resizes and reads its pixel-pack buffers by handle now; pixels and timing are unchanged.
- **`fuzz_preset_ext`**, a fifth fuzz target (`fuzz_smoke.yml`, `fuzz_nightly.yml`): the `[pm_ext]` section through
  `PresetExtensions::Read()`, aborting on any result outside the clamps `docs/FUZZING.md` lists. Seeds:
  `presets/tests/ext/` and `tests/fuzz/seeds/fuzz_preset_ext/`.
- **`scripts/check_gl_shape.sh`** (run by `cpp_format_gate.yml`): fails a call to a device function D0 removed
  (`BindTexture`, `SetActiveTextureUnit`, `BindBuffer`, `BindVertexArray`, `SetScissor`, `SetLineWidth`,
  `SetUniformInt`, ...) or a `Capability::` outside `Renderer/Device/Gl/` and `Renderer/Platform/`, so GL's binding
  model cannot come back into the code a WebGPU backend has to serve. ADR 0002 has a table of the WebGPU phases and
  their pull requests.
- **hlslparser: no `<cctype>` call on a negative `char`** (`vendor/hlslparser/src/CharClass.h`: `IsSpaceChar`,
  `IsDigitChar`). The tokenizer, parser and GLSL generator passed plain `char` to `isspace()`/`isdigit()`, which is
  undefined for bytes >= 0x80. The MSVC debug CRT asserts on it, and with no UI that blocks the job: every Windows leg
  sat in `FuzzRegression.fuzz_hlsl_transpile` (on `define-nul-byte-hang`, whose bytes include 0x95) until the 90
  minute timeout. Hidden until the Windows build compiled again. glibc tolerates the call, so Linux never showed it;
  the Windows legs are the check.
- **Main is green again** after PRs #374, #378, #389 and #392 merged red: Windows (`RenderGraph`, above),
  Linux (the engine-globals check: pass-name tables and parser constants are no longer writable statics), macOS
  (`FloatLiteralTest` read floats with `operator>>`, which sets failbit for subnormals in libc++; it uses
  `std::strtof` now), Emscripten (`UniformBlockLayoutTest` called `glGetActiveUniformName`, which GLES 3 lacks) and
  the WGSL corpus (`scripts/check_wgsl_corpus.sh` used a relative out dir after `cd`, so naga never saw a file and
  it reported "871 modules, 871 rejected"; it now fails when naga accepts none, so a broken harness cannot read as
  data. Honest run: 875 modules, 0 rejected). The parity step behind it had never run in CI, and
  CI's Chromium 131 found no WebGPU adapter without `--use-vulkan=swiftshader`; `tests/webgpu/wgsl_parity.mjs`
  passes it, and both 131 and 158 get an adapter. Parity: 74 modules, 0 diffs.
- **`fuzz_nightly.yml` opens (or comments on) a "Fuzz nightly: findings need triage" issue** when a target finds
  something, naming the targets and linking the artifacts, and closes it on the next green night.
- **`pr_honesty`** (`.github/workflows/pr_honesty.yml`) fails a PR whose body says "Not started" or "[WIP]", or whose
  diff is empty while the body has `Closes/Fixes/Resolves #N`; the PR template has a matching checkbox.
- **Build flavors**: `scripts/build_wasm.sh --flavor release|profile|debug`. `profile` keeps function names
  (`-g2 --profiling-funcs`) and splits DWARF into `projectm-v.030-thread.debug.wasm`; it is never deployable
  (`+profile`, and `+debug-info` for any link against `-g` libraries). `scripts/symbolize_wasm_trace.mjs` resolves a
  pasted Chrome/Firefox/Safari stack trace from the release `.symbols`, a name section or the DWARF; CI round-trips
  a forced trap (internal hook `debug_force_trap()`) on both flavors. `docs/EMSCRIPTEN.md` "Build flavors",
  "Symbolizing a production stack trace".
- **Flag snapshots**: `scripts/check_wasm_link_flags.sh` holds every flavor's compile and link lines to
  `tests/wasm-smoke/link-flags/`, in `build_emscripten.yml`; `docs/EMSCRIPTEN.md` "Flag matrix" corrected
  (pool size 7, runtime methods).
- **Allocator A/B** (`PROJECTM_WASM_MALLOC=dlmalloc`, `+dlmalloc`, never deployed): on software GL, frame p50/p95 are
  the same within run-to-run noise, preset switching leans slightly towards mimalloc, and dlmalloc's heap peak is
  6-8 MiB lower (12 MB fixed heap or less against 20 MB). mimalloc stays until a GPU-runner A/B confirms or
  overturns it (`docs/PERFORMANCE.md` "Allocator").
- This branch: workflows pinned to commit SHAs with Dependabot, least-privilege `permissions`, per-job timeouts;
  `push_release.yml` removed; `graphics_perf_bench.yml` manual only; the nightly capture fails on unlisted failures;
  README rewritten for the fork; stale docs regenerated or archived (`docs/archive/README.md`).
- **Fuzzing** (#351): four libFuzzer targets for the untrusted-input surface in `tests/fuzz/` (preset parser,
  HLSL transpiler, expression evaluator, shader passes), `-DENABLE_FUZZING=ON` (clang, ASan + UBSan);
  `fuzz_smoke.yml` (60 s per target on every push/PR, no `paths:` filter) and `fuzz_nightly.yml` (30 min per
  target, corpus cached, findings uploaded). Fixed crashers live in `tests/fuzz/regressions/` and every
  `BUILD_TESTING` build replays them under ctest (`FuzzRegression.*`). `docs/FUZZING.md`.
- **hlslparser fixes found by fuzzing** (#351), each reachable from a preset file in every build: a shader
  identifier longer than 255 characters overflowed the tokenizer's fixed buffer (memory corruption on
  preset load); an empty `()`/`{}` expression and a `#define` that failed to parse dereferenced null; and three inputs hung preset loading
  forever (`#if`/`#ifdef` before an unterminated comment, a NUL inside a `#define`, a self-referencing or
  cyclic macro). All six are now ordinary transpile errors. `docs/FUZZING.md` "Findings so far".

## 040 (registered 2026-11-10, host default)

Engine and C API
- **Live input** (#348): live textures by name (`projectm_texture_slot_*`) and host values for per-frame
  variables (`projectm_eval_set/clear`), in both browser topologies, `?liveTex=1`. `docs/LIVE_INPUT.md`.
- **Offline rendering** (#341): `projectm_render_offline_frame()` renders on a virtual clock, and the headless EGL
  tool `projectm-render` (`-DENABLE_RENDER_TOOL=ON`) drives it. Same seed, presets, audio and frame times give the
  same pixels. `docs/OFFLINE_RENDER.md`.
- **Per-engine state** (#333, #341): `EngineContext` owns random streams, perf timers, shader-cache hooks and the log
  callback; `projectm_set_seed()` seeds one engine; `rand()` in presets follows it. `vendor/projectm-eval` is now the
  fork `ford442/projectm-eval` (branch `context-rng`); old clones need `git submodule sync vendor/projectm-eval`
  (`docs/UPSTREAM_SYNC.md`).
- **Engine safety** (#326 to #332): every C API export is guarded and null-checked, saturating float-to-int casts,
  generation-tagged host handles with validated sprite wrappers (`@projectm/web` 0.3.0), RGBA8 fallback for
  incomplete framebuffers, a PCM lock, owned prepare jobs.
- **Render-device seam** (#308): all GL behind `Renderer/Device` (WebGPU groundwork, bit-identical output).
  `docs/RENDER_DEVICE.md`.
- User sprites from the embed SDK, an experimental `pm_depth` sampler, `projectm_reload_texture()` (#308, stacked #309).
- Beat-locked preset switching with latency compensation (#345).

Browser host and hosting
- **Builds load from a manifest** (#290): `pm/builds.json`, UTF-8 `.js` glue only (`.1ijs`/`.3ijs` redirect), per-folder
  song indexes, `.htaccess` headers. `docs/adr/0001-wasm-and-media-hosting.md`.
- Per-host WebGL context contract (`create_host_with_config()`, distinct init codes), per-engine events, and the
  present pass: opt-in temporal flash limiter, `captureFrame`, commit counter (#290).
- Opaque canvas by default; transparency is valid premultiplied output; `get_context_snapshot()` (#308, stacked on #307).
- Tab/system audio capture via `getDisplayMedia` (#283); API presets load through the render-worker transport.
- Canvas renders sharply on HiDPI screens (#320); the audio button no longer sits under the FLAC player (#319).
- Host layer: one owner per piece of state (#343). SDK build finds URL assets instead of listing them.

Build, CI and docs
- One WASM build entry, `scripts/build_wasm.sh` (#308); the bundle is the `projectM_wasm` CMake target (#347).
- Main CI repaired (#306, #321); hazard inventory over the preset corpora (#344); upstream sync of 2026-11-06 (#346);
  WebGL extension allow-list and WASM logging through `Logging` (#347).

## 039 (registered 2026-10-08)

- Musical time (#277): `RhythmAnalyzer`, the `pm_*` preset variables (tempo, beat phase, onsets, sections), the
  rhythm C API (`rhythm.h`) and beat-aligned preset scheduling. `docs/AUDIO_PIPELINE.md`.
- Per-stage GPU timers and a worker-mode perf HUD (#276); the hardware-baseline preset set.
- FLAC player: STREAMINFO-coded FLACs decode (#279); one real-time PCM producer into projectM (#280).
- API preset loading fixed in worker mode (#281).
- Upstream sync (#278): 22 upstream commits (projectm-eval 1.0.7, HLSL parser and untrusted-input fixes, GLM 1.0.3).

## 038 (2026-09-26)

- Presets prepare off the GL thread on a per-host pthread, ASYNCIFY is gone, and the HTML host is restartable (#264); new `preset_prepare.h`.
- GPU per-pixel evaluation: `per_pixel` equations compile into the warp vertex shader (#254), Phase 1.5 raises coverage
  from 186 to 227 presets (#266). `docs/GPU_PERPIXEL_EVAL.md`.
- Toolchain: emsdk 6.0.6 in CI, `FULL_ES3=0`, `-fwasm-exceptions`, fixed heap, and a deploy staleness guard (#252, #265).
- C++ hygiene gates: clang-tidy hard gate, ASan/UBSan job (#253).

## 037 (2026-09-12)

- The SAB PCM ring is the only audio ingest path (#241).
- libomp no longer spins between frames (the 032 to 036 audio and framerate regression, #223); the host moved to
  `src/wasm/` and `.1ink` pages were deprecated (#231); the wrapper was split into focused TUs.
- Deterministic frame capture, golden-image gate and frame-budget records (#242). The dual-FBO preset A pair is
  reclaimed when idle; blit-based texture resolves (#214, #217).
- Multi-engine hosts (`create_host` / `set_active_host`, two engines in one Module) and host-driven WebGL context config (`set_context_config`; JS, not URL scraping in C++, decides antialias, preserveDrawingBuffer, power preference and dual-FBO precision).

## 036 (2026-08-14)

- Governor v2: mesh, blur-cap and render-scale tiers, MSAA opt-in (#212); blur resolution follows the tiers (#213).
- Crossfade-gated benchmark mode for the dual-FBO format A/B (#215, #216).
- The host default (`PROJECTM_WASM_DEFAULT_VERSION`) was set to 032 on 2026-08-19 and stayed there until 039.

## 035 (in the tree by 2026-07-18; default `?wasm=` on projectm.1ink.us from 2026-08-10, #211)

- WASM version picker (`?wasm=<ver>`), `prod` deploy target, COOP/COEP fixes (2026-08-06).
- Deploy renames a bundle and rewrites the smoke-tag `locateFile` string in the glue (#209).
- FLAC playback waits for the AudioWorklet (#210); `glHint` deferred until after GLAD init.
- Earlier in the same window: `@projectm/web` 0.1.0 (2026-07-18), AudioSourceRouter, `?mode=weeks_on_fire`.
