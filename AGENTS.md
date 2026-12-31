# projectM Agent Guide

This document provides essential context for AI coding agents working on the projectM codebase. projectM is an open-source C++20 library that reimplements the Winamp Milkdrop music visualizer as a modern, cross-platform, reusable library.

**License:** GNU Lesser General Public License 2.1 (LGPL-2.1-only)
**Version:** 4.2.0 (as of `CMakeLists.txt`)
**Repository:** https://github.com/projectM-visualizer/projectm

---

## Project Overview

projectM reads audio PCM data, analyzes it (FFT, beat detection), and renders mesmerizing visuals using OpenGL. The core deliverable is **libprojectM** — a shared or static library with a stable C API. This repo contains the library, a playlist management library, the optional host kit for applications that embed projectM (`src/host-kit/`), an SDL2-based developer test UI, and the test suite. Host integrations (OBS, CLAP, players) live under `integrations/` as standalone CMake projects built against the *installed* packages, never by the root build; other end-user frontends (Steam, Qt, ...) live in separate repositories. See [`docs/adr/0003-host-integrations.md`](docs/adr/0003-host-integrations.md).

Supported platforms: Windows, Linux, macOS (including iOS/tvOS), BSD, Android, and WebGL/WASM via Emscripten. Supported architectures: i686, x86_64, armv7, aarch64, WASM.

---

## Repository Structure

```
├── cmake/                  # CMake modules and helper scripts
├── docs/                   # Sphinx/Doxygen documentation sources
├── presets/                # Preset data: tests/ (parser fixtures, CMake-installed; tests/ext/ = [pm_ext]), custom/ (curated
│                           # corpus), weeks/ (community corpus), quarantine/, drafts/. Deployed as
│                           # custom_milk_fixed/ and weeks_presets/ (deploy.py DEPLOY_PRESET_DIRS)
├── scripts/                # Build and upload helper shell scripts
├── src/
│   ├── api/                # C API headers (projectM-4/*.h) + export header generation
│   ├── libprojectM/        # Core visualization library
│   │   ├── Audio/          # PCM, FFT, loudness, beat detection, waveform alignment
│   │   ├── MilkdropPreset/ # Preset parsing, Milkdrop equation/shader evaluation, waveforms
│   │   ├── Renderer/       # Rendering, textures, shader cache, transitions
│   │   │   ├── Device/     # The render-device seam (IRenderDevice/ICommandList); Device/Gl/ is the
│   │   │   │               # only GL backend code, Device/Wgpu/ (ENABLE_WEBGPU) the only WebGPU
│   │   │   │               # one, with the built-in shaders' generated WGSL (docs/RENDER_DEVICE.md)
│   │   │   └── Platform/   # GL context/loader glue
│   │   ├── UserSprites/    # User sprite rendering
│   │   ├── ProjectM.hpp    # Main C++ class
│   │   ├── ProjectMCWrapper.cpp  # C API implementation: core, memory, callbacks, render_opengl, debug, logging, touch
│   │   └── CApi*.cpp, CApiGuard.hpp # The rest of the C API, one TU per public header, sharing the exception barrier
│   ├── playlist/           # Playlist management library (C API + C++ implementation)
│   ├── host-kit/           # projectm-host-kit (ENABLE_HOST_KIT): audio adapter + resampler, CPU frame output,
│   │                       # transport bridge; no GL of its own (docs/HOST_KIT.md)
│   ├── sdl-test-ui/        # SDL2-based developer test application
│   └── tools/projectm-render/ # Headless EGL offline renderer (docs/OFFLINE_RENDER.md)
├── tests/
│   ├── libprojectM/        # Unit tests for core library (Google Test)
│   ├── playlist/           # Unit tests for playlist library (Google Test)
│   ├── host-kit/           # projectM-host-kit-test: links the installed-style libraries, GPU tests via HeadlessGlContext
│   ├── fuzz/               # libFuzzer targets + regression corpus for the preset-input surface (docs/FUZZING.md)
│   ├── webgpu/             # wgsl_parity.mjs: WGSL on WebGPU vs GLSL ES on WebGL 2, in Chromium (docs/adr/0002-wgsl-shader-path.md)
│   └── cxx-interface/      # Integration test for installed C++ headers
├── integrations/           # Host integrations, each a standalone CMake project against the installed packages
│                           # (host-kit-smoke = the template CI builds; ADR 0003 for OBS/CLAP/players)
├── vendor/                 # Bundled third-party code
│   ├── glad/               # OpenGL function loader
│   ├── glm/                # OpenGL Mathematics (optional system override)
│   ├── hlslparser/         # HLSL parser for shaders; GLSLGenerator and (ENABLE_WGSL_EMIT) WGSLGenerator
│   ├── cgltf/              # glTF parser (MIT) for the [pm_ext] mesh layers; only GltfMesh.cpp uses it
│   ├── dr_libs/            # FLAC/WAV/MP3 decoders, used only by projectm-render
│   ├── projectm-eval/      # Milkdrop expression evaluator (Git submodule: the fork ford442/projectm-eval, branch context-rng)
│   └── stb_image/          # Image loading
├── src/wasm/                # Emscripten host wrapper (all TUs, see docs/EMSCRIPTEN.md)
│   ├── projectM_emscripten.cpp # WASM host wrapper: engine lifecycle + main()
│   ├── WasmHost.hpp/.cpp       # Per-instance WasmHost struct + host registry + create/set/destroy_host
│   ├── WasmApiBarrier.hpp      # The barrier every export runs in (ABI v2: pm_<name>(host, ...), last error)
│   ├── WasmLegacyExports.cpp   # Compat-only exports on the active host (init_with_canvases, set_context_config, ...)
│   ├── generated/              # WasmApiExports.cpp + WasmApiImpl.hpp, generated from cmake/WasmApiManifest.cmake
│   ├── ProjectMWasmInternal.hpp # Shared WASM host includes + cross-TU state
│   ├── WasmRenderLoop.cpp      # Main loop, start_render/render_frame/set_window_size
│   ├── WasmShaderCache.cpp     # Transpiled-GLSL cache hooks + shader_cache_* exports
│   ├── WasmRenderPathOverrides.cpp # ?blurPath / ?copyPath / ?perPixelEval switches
│   ├── WasmGraphics.hpp        # Dual-FBO manager, GL state guard, compositing shader
│   ├── WasmWebGLContext.cpp    # WebGL context create/destroy + canvas selectors
│   ├── WasmWebGpu.hpp/.cpp     # The webgpu flavor's context, on the GPUDevice the page left on the canvas
│   ├── WasmDualFbo.cpp         # dual_fbo_* / transition_* exports + WasmGraphics.hpp bodies
│   ├── WasmAudioBridge.cpp     # Audio worklet + stream analyser + PCM feed
│   ├── WasmPerfGovernor.cpp    # Perf HUD + adaptive quality governor + OpenMP info
│   ├── WasmRhythm.cpp          # Tempo/beat readouts, musical preset scheduling, beat events
│   ├── WasmPlaylistBridge.cpp  # Preset callbacks + playlist path helpers
│   ├── WasmPresetPrepare.cpp   # Per-host preset prepare thread (no ASYNCIFY)
│   ├── WasmPresent.cpp         # Flash-limiter switches, per-host frame capture, commit counter
│   ├── WasmLiveInput.cpp       # Live textures (per-host staging buffers) + eval_set host variables
│   ├── WasmEvents.hpp/.cpp     # Page-event queue: callbacks delivered after the frame/export, never inside it
│   └── WasmJsBindings.cpp      # EM_JS glue: VFS/song bootstrap + host-page notifications (no DOM, no network)
├── CMakeLists.txt          # Root build configuration
├── vcpkg.json              # vcpkg dependency manifest
├── features.cmake          # Compiler flags, filesystem support, config.h generation
└── config.h.cmake.in       # Template for generated build-config header
```

The WASM host wrapper is split into focused translation units sharing
`ProjectMWasmInternal.hpp`. For where to add a new `EMSCRIPTEN_KEEPALIVE`
export, see [`docs/EMSCRIPTEN.md`](docs/EMSCRIPTEN.md#where-to-add-a-wasm-export).

---

## Binary artifacts: what lives in git

Keep the repo root source-focused. Policy for binary/build artifacts:

- **Never commit built WASM bundles** (`projectm-v.*-thread.{js,wasm,1ijs,3ijs,worker.js}`,
  `pm/projectm-v.*-thread.*`, `pm/builds.json*`). These are build+deploy output — produced by
  `scripts/build_wasm.sh --stage` and uploaded via `deploy.py`, never checked in.
  Only UTF-8 `.js` glue is deployed now; hosts find each build through the
  `pm/builds.json` manifest (see [`docs/adr/0001-wasm-and-media-hosting.md`](docs/adr/0001-wasm-and-media-hosting.md)
  for the manifest, `.htaccess` headers, song indexes, and the header checks).
  `.gitignore` matches any version (`projectm-v.*-thread.*`), not just one. The
  canonical current version is `PROJECTM_WASM_BUNDLE` in `html/projectm-wasm-version.js`
  (also the default in `scripts/verify_deploy_urls.sh` and
  `scripts/prepare_deploy_bundle.sh`'s `PROJECTM_WASM_VERSION`) — update all three
  together when bumping the bundle version. (`scripts/build_wasm_smoke_wrapper.sh`
  and the CI smoke-test workflows intentionally hardcode an internal-only tag,
  unrelated to the deployed version — `prepare_deploy_bundle.sh` renames its output
  **and rewrites** embedded `projectm-v.030-thread.wasm` strings in the glue JS;
  renaming files alone leaves `locateFile` fetching a missing `./pm/…030…wasm`.)
- **CMake install-prefix directories** (`install/`, `install-wasm/`, `cmake-build*/`,
  `build/`) are regenerated by the build; never commit them. All are gitignored.
- **The one deliberately-committed prebuilt binary** is `omp/omp.zip` (prebuilt
  `libomp.a` + `omp.h` for the Emscripten OpenMP build, zipped to dodge the `*.a`
  gitignore rule — see `omp/README.md` and `cmake/EmscriptenOpenMP.cmake`). Do not
  duplicate it at the repo root; `omp/` is the only tracked copy.
- **Generated text that is committed on purpose**: the WASM API files
  `scripts/sync_wasm_link_common.sh` writes (checked by
  `scripts/verify_wasm_link_common.sh` and `npm run check:wasm-dts`), and the
  `.js` emitted from each of html/'s TypeScript modules (`npm run build:html`,
  checked by `npm run check:html-build`), and `html/vendor/mediabunny.js`, the video muxer bundled
  from the pinned `mediabunny` devDependency by the same command (`scripts/build_mediabunny.mjs`).
  Never hand-edit any of them; regenerate.
- Everything else under version control should be source, docs, small text/config
  fixtures, or `.gitkeep` placeholders (e.g. `benchmark-results/.gitkeep`).

---

## Technology Stack

| Layer | Technology |
|-------|------------|
| Language | C++20, strict (`-std=c++20`, `CMAKE_CXX_EXTENSIONS OFF`), the same standard the `src/wasm/` wrapper TUs use. `cmake/FilesystemSupport.cmake` only raises the standard to 17 for `std::filesystem` when it is lower. Defaulted `operator==`, `std::span` and designated initializers are available |
| Build System | CMake >= 3.21 |
| Graphics | OpenGL Core 3.3 or OpenGL ES 3.2 |
| Math | GLM (bundled or system) |
| Expression Eval | projectM-eval (bundled submodule or system) |
| Test UI | SDL2 (optional) |
| Testing | Google Test (optional) |
| Documentation | Doxygen + Sphinx + Breathe + Exhale (optional) |
| Dependency Mgr | vcpkg (recommended, especially on Windows) |

---

## Build System & Commands

### Prerequisites

- CMake 3.21 or higher
- A working C++20 toolchain
- OpenGL (desktop) or GLES3 (embedded/Android/Emscripten) development libraries
- Git (to clone and update submodules)

Optional:
- `ninja-build` (recommended over Make)
- `libsdl2-dev` (for the test UI)
- `libgtest-dev`, `libgmock-dev` (for tests). On Linux `tests/libprojectM` also needs
  `libsdl2-dev`: the GPU tests open a real GL context through `HeadlessGlContext` (an SDL
  hidden window), and CMake requires SDL2 when `BUILD_TESTING=ON`. On other platforms
  those tests compile and skip.
- `libglm-dev` (if `ENABLE_SYSTEM_GLM=ON`)

### Quick Build (Linux)

```bash
# Initialize the expression-evaluator submodule
git submodule init
git submodule update

mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local ..
cmake --build . --parallel
sudo cmake --build . --target install
```

### Important CMake Options

| Option | Default | Description |
|--------|---------|-------------|
| `BUILD_SHARED_LIBS` | `ON` | Build as shared libraries. Set `OFF` for static. |
| `BUILD_TESTING` | `OFF` | Build the unit test suite. |
| `ENABLE_PLAYLIST` | `ON` | Build the playlist management library. |
| `ENABLE_SDL_UI` | `OFF` | Build the SDL2 developer test UI (`projectM-Test-UI`). |
| `ENABLE_GLES` | `OFF` | Use OpenGL ES 3 instead of OpenGL Core. Forced `ON` on Android/Emscripten. Sets the `USE_GLES` define (`config.h`, glad) from this one value. |
| `ENABLE_EMSCRIPTEN` | auto | Set automatically when using Emscripten toolchain. |
| `ENABLE_CXX_INTERFACE` | `OFF` | **Experimental/unsupported.** Export C++ symbols for `ProjectM` and `PCM` classes. |
| `ENABLE_SYSTEM_GLM` | `OFF` | Use system-installed GLM instead of bundled. |
| `ENABLE_SYSTEM_PROJECTM_EVAL` | `ON` | Use system-installed projectM-eval instead of submodule (falls back to the submodule when none is found). **An installed projectM-eval compiles the GPU per-pixel path out** (every preset evaluates per-pixel code on the CPU): the compiler walks the evaluator's internal expression tree, which only the vendored sources expose. On a machine with projectM-eval installed, pass `-DENABLE_SYSTEM_PROJECTM_EVAL=OFF` for a GPU-capable build and to run the `PerPixelGlslLowering`/`PerPixelGpuRender` tests (they skip otherwise). CI and Emscripten builds find no installed copy and use the submodule. See `docs/GPU_PERPIXEL_EVAL.md`. |
| `ENABLE_BOOST_FILESYSTEM` | `OFF` | Force `boost::filesystem` even if `std::filesystem` is available. |
| `ENABLE_OPENMP` | `OFF` | Enable OpenMP parallelization in performance-critical sections. |
| `ENABLE_HDR_RENDERING` | `OFF` | Make 16-bit float (`RGBA16F`) the *default* precision of the presets' feedback loop. The precision itself is a run-time setting in every build: `projectm_set_feedback_precision()`, `?feedback=16`, `projectm-render --feedback 16` (docs/EMSCRIPTEN.md "Feedback precision"). It is not HDR output; that is `projectm_webgpu_present_hdr()`. `ENABLE_HDR_P3` and `ENABLE_SRGB_FRAMEBUFFER` were removed: they never worked, and CMake warns about them. |
| `ENABLE_FUZZING` | `OFF` | Build the libFuzzer targets in `tests/fuzz/` (`fuzz_preset_parser`, `fuzz_hlsl_transpile`, `fuzz_eval_compile`, `fuzz_shader_passes`, `fuzz_preset_ext`, `fuzz_gltf_mesh`). Clang only; `cmake/FuzzingFlags.cmake` instruments **every** target with ASan + UBSan and forces `ENABLE_SYSTEM_PROJECTM_EVAL=OFF`. Without it, `BUILD_TESTING` builds the same harnesses as plain replay binaries for the `FuzzRegression.*` ctests. See `docs/FUZZING.md`. |
| `ENABLE_HOST_KIT` | `OFF` | Build `projectm-host-kit` (`src/host-kit/`) and its tests (`tests/host-kit/`): audio adapters, frame output and transport sync for applications that embed projectM. CI turns it on for Linux, Windows and macOS. See `docs/HOST_KIT.md`. |
| `ENABLE_RENDER_TOOL` | `OFF` | Build `projectm-render` (`src/tools/projectm-render`), the headless EGL offline renderer: preset + FLAC/WAV/MP3 in, raw RGBA frames, an MP4 (through the installed ffmpeg) and/or a pixel hash out. Linux/BSD only; CI's Linux matrix turns it on. See `docs/OFFLINE_RENDER.md`. |
| `ENABLE_WGSL_EMIT` | `ON` (`OFF` for Emscripten) | Build `WGSLGenerator` (HLSL preset shaders to WGSL, the WebGPU backend's Phase C) and define `PROJECTM_WGSL_EMIT`, which enables `ShaderTranspiler::TranspileToWgsl()`, the `WgslGenerator`/`PresetCompatWgsl` tests and WGSL generation in the shader fuzz targets. Off in the Emscripten build so the WebGL 2 bundle does not carry it; the `webgpu` flavor turns it on. See `docs/adr/0002-wgsl-shader-path.md`. |
| `ENABLE_WEBGPU` | `OFF` | Build the WebGPU render device (`Renderer/Device/Wgpu/`) next to the GL one, define `PROJECTM_WEBGPU` and install `render_webgpu.h`. Native builds need Dawn: `scripts/fetch_dawn.sh <prefix>`, then `-DCMAKE_PREFIX_PATH=<prefix>`. With Emscripten it is emdawnwebgpu, and `scripts/build_wasm.sh --flavor webgpu` sets it. Every engine-side line for it is under `#ifdef PROJECTM_WEBGPU`, so builds without it do not change. See `docs/RENDER_DEVICE.md` "The WebGPU backend". |
| `ENABLE_VERBOSE_LOGGING` | `OFF` | Compile `TRACE`/`DEBUG` log levels into release builds (hurts performance). |
| `ENABLE_DEBUG_POSTFIX` | `ON` | Append `d` to debug binary names. |
| `ENABLE_MACOS_FRAMEWORK` | `OFF` | Build macOS Framework bundles instead of plain dylibs. |
| `ENABLE_INSTALL` | `OFF` | Enable install targets when built as a CMake sub-project. |
| `ENABLE_WERROR_RATCHET` | `OFF` | Warnings as errors in the warning-clean directories (today `src/libprojectM/MilkdropPreset`). CI turns it on. |
| `PROJECTM_WASM_LTO` | `OFF` | **Emscripten only.** Build the static libs as LLVM bitcode for whole-program LTO (`scripts/build_wasm.sh --lto`). The only LTO switch: the wrapper link reads it from the build dir and refuses a disagreeing `PROJECTM_WASM_LTO` env var. |

### Using vcpkg (especially on Windows)

The repository includes `vcpkg.json`. Pass the vcpkg toolchain file when configuring:

```bash
cmake -G "Ninja" -DCMAKE_TOOLCHAIN_FILE=<path-to-vcpkg>/scripts/buildsystems/vcpkg.cmake -S <src> -B <build>
```

---

## Code Organization

### `src/api/`
Defines the stable **C API** used by all language bindings and frontends. Headers are installed under `include/projectM-4/`. Key headers:
- `projectM.h` — Convenience umbrella header
- `core.h`, `audio.h`, `render_opengl.h`, `callbacks.h`, `parameters.h`, `touch.h`, `user_sprites.h`
- `preset_prepare.h` — fork extension: load a preset in steps (begin on the render thread, prepare
  on any thread, load on the render thread) and the `KHR_parallel_shader_compile` switch; used by
  the WASM host's prepare thread
- `rhythm.h` — fork extension: tempo/beat/bar/section info, tempo hint, preset switching on bars or
  sections, transitions in beats, beat-aligned hard cuts (see `docs/AUDIO_PIPELINE.md`)
- `offline_render.h` — fork extension: `projectm_render_offline_frame()` adds one frame's audio and
  renders it at a given time on a virtual clock, shaders compiled synchronously, so two runs with the
  same seed, presets, audio and frame times give the same pixels (`src/tools/projectm-render` drives it)
- `render_webgpu.h` — fork extension, `ENABLE_WEBGPU` builds only: a WebGPU context, instances that draw
  with it (`projectm_create_webgpu()`), its render targets, `projectm_webgpu_present()` and GPU times per
  stage from timestamp queries (`projectm_webgpu_gpu_timing_*()`). See
  `docs/RENDER_DEVICE.md` "The WebGPU backend"
- `live_input.h` — fork extension: live textures a host feeds by name
  (`projectm_texture_slot_register/update/unregister()`, sampled as `sampler_<name>`, updated in
  place every frame) and host values for per-frame variables (`projectm_eval_set/clear()`: q1..q32,
  zoom, decay, ...). See `docs/LIVE_INPUT.md`
- `feedback_precision.h` — fork extension: bits per channel of the presets' feedback loop
  (`projectm_set_feedback_precision()`: auto = 8, 8 or 16; from the next preset on) and what the current preset has
  (`projectm_get_feedback_stats()`). `// feedback: 8bit` in a preset wins over it. See docs/EMSCRIPTEN.md
  "Feedback precision"
- `line_rendering.h` — fork extension: how waves, shape outlines, motion vectors and dots are drawn
  (`projectm_set_line_mode()`: smooth, or classic for one release) and how wide (`projectm_set_line_scale()`).
  `Renderer/LineRenderer` draws them all; never draw `PrimitiveType::Lines` or `Points` in new code. See docs/EMSCRIPTEN.md "Lines"
- `projectm_perf.h` — fork extension: CPU/GPU frame timings, GPU stage markers, OpenMP info (see
  `docs/PERFORMANCE.md`). `projectm_perf_enter_gpu_stage()` takes a plain `int` stage, not the
  `projectm_perf_gpu_stage` enum: a value outside `0..PROJECTM_PERF_GPU_STAGE_COUNT-1` is refused
  (nothing changes, the current stage is returned) instead of being an invalid enum value at the API boundary
- `preset_extensions.h` — fork extension: what the `[pm_ext]` blocks of the loaded preset cost
  (`projectm_get_extension_stats()`) and the limits a quality governor sets on them (feedback buffers,
  raymarch resolution). See `docs/MILK_PRESET_GUIDE.md` "The [pm_ext] section"
- `texture_reload.h` — fork extension: `projectm_reload_texture()` re-reads a loaded texture's file
  in place, so running presets sample a rewritten image without a reload (the experimental depth
  map; see `docs/EXPERIMENTAL_PRESET_HOOKS.md`)
- `frame_readback.h` — fork extension: a per-instance ring of pixel-pack buffers behind fences
  (`projectm_readback_submit/acquire()`), so a host reads every frame back without stalling the render
  loop; built on `IRenderDevice` (`Renderer/FrameReadback`). `rhythm.h`'s `projectm_set_rhythm_transport()`
  locks the beat clock to a host play head. Both are the engine half of `docs/HOST_KIT.md`

Export headers (`projectM_export.h`, `projectM_cxx_export.h`) are generated by CMake.

### `src/libprojectM/`
The core visualization engine. It is subdivided into:
- **Audio/** — `PCM`, `MilkdropFFT`, `Loudness`, `WaveformAligner`, `FrameAudioData`, `RhythmAnalyzer` (tempo, beat phase, onsets, sections → the `pm_*` preset variables). Handles all audio ingestion and feature extraction.
- **MilkdropPreset/** — Preset factory, file parser, HLSL/GLSL shader generation, equation evaluation, custom waveforms, and the Milkdrop preset format implementation.
- **Renderer/** — `Renderer`, `RenderContext`, texture managers, shader cache, transition shaders, and platform abstractions.
  Everything draws through `Renderer/Device/` (`Device::Current()`, `Device::Commands()`); only
  `Renderer/Device/Gl/` and `Renderer/Platform/` call GL. See [`docs/RENDER_DEVICE.md`](docs/RENDER_DEVICE.md).
- **UserSprites/** — `SpriteManager` and shaders for user-provided sprite overlays.
- **ProjectM.hpp/cpp** — The main orchestrator class. Owns the audio pipeline, preset manager, renderer, and time keeper.
- **ProjectMCWrapper.cpp**, **CApi\<Header\>.cpp** — Thin C wrappers around the C++ `ProjectM` and `PCM` classes, one translation unit per public header (`CApiRhythm.cpp` implements `rhythm.h`, and so on; `ProjectMCWrapper.cpp` keeps core, memory, callbacks, render_opengl, debug, logging and touch). Every export runs in `CApiGuard()` (`CApiGuard.hpp`), so no exception crosses the C ABI.

### `src/playlist/`
A separate library (`libprojectM-playlist`) for managing preset playlists: filtering, item metadata, playback order, and callbacks. It has its own C API in `src/playlist/api/projectM-4/`.

### `src/host-kit/`
`libprojectM-host-kit` (`-DENABLE_HOST_KIT=ON`, target `libprojectM::host-kit`, package `projectM4HostKit`):
audio from any thread/rate/layout into an instance (lock-free SPSC ring, in-tree polyphase resampler),
RGBA/BGRA/NV12 frames from `frame_readback.h` to a consumer thread (triple buffer), and the host transport
from the audio thread to the render thread (seqlock). Plain C++20 with no GL: GPU work stays behind the
device seam in the engine. C API in `src/host-kit/api/projectM-4/host_kit.h`; thread rules in `docs/HOST_KIT.md`.

### `src/sdl-test-ui/`
A minimal SDL2 application (`projectM-Test-UI`) for manual developer testing. It is **not installed** and is not an end-user frontend. Requires `ENABLE_SDL_UI=ON`.

### `vendor/`
Third-party code that is compiled as part of the project:
- `glad` — OpenGL loader
- `glm` — Header-only math library (skipped if `ENABLE_SYSTEM_GLM=ON`)
- `hlslparser` — HLSL-to-GLSL transpiler helpers
- `projectm-eval` — Expression evaluator for Milkdrop equations. **This is the fork `ford442/projectm-eval`, branch `context-rng`** (upstream 1.0.7 plus a per-context `rand()` stream, `projectm_eval_context_seed_rand()`), not `projectM-visualizer/projectm-eval`; `.gitmodules` points at it and `vendor/CMakeLists.txt` stops at configure time, with the fix, when the checkout lacks that symbol (an old clone: `git submodule sync vendor/projectm-eval && git submodule update --init vendor/projectm-eval`). See `docs/UPSTREAM_SYNC.md` "projectm-eval fork" for the pin and how to re-sync. Skipped if a system package is found and `ENABLE_SYSTEM_PROJECTM_EVAL=ON` (an upstream install has no per-context `rand()` stream, so `rand()` stays process-wide)
- `stb_image` — Image decoding
- `cgltf` — glTF 2.0 parsing for `[pm_ext]` mesh layers. Everything it reads is untrusted: go through `MilkdropPreset/GltfMesh`, which checks ranges first, never call it directly

---

## Development Conventions

### Build Discipline
- **Always build out-of-tree.** Never run CMake directly in the source root. Use a subdirectory like `build/` or `cmake-build/`.
- The source tree is treated as read-only; all generated files belong in `CMAKE_BINARY_DIR`.

### Changelog
- Record user-visible changes (features, fixes, API changes, deploy or hosting changes) in
  [`CHANGELOG.md`](CHANGELOG.md) in the same change. The file is keyed by **WASM bundle version**
  (`PROJECTM_WASM_BUNDLE`), not by the CMake project version or the `@projectm/web` version; its
  "Versions" section says what each number versions and when it is bumped. Add an entry under
  "Unreleased" until a bundle is cut.

### Code Formatting
- A `.clang-format` file is provided at the repository root. **Run `clang-format` before committing.**
- Based on `LLVM` style with customizations:
  - Indent: 4 spaces (no tabs)
  - No column limit (`ColumnLimit: 0`)
  - Braces on new lines after classes, functions, enums, and control statements (Allman-style)
  - Pointer alignment: left (`int* ptr`)
  - Short functions/lambdas: allowed on single line; other blocks: never
- `scripts/check_cpp_format.sh` runs `clang-format --dry-run -Werror` over a
  fixed, growing list of directories (currently `src/wasm/`, `src/host-kit/`, `src/libprojectM/Audio/`,
  `src/libprojectM/MilkdropPreset/`, `src/libprojectM/Renderer/Platform/`, `tests/cxx-interface/`,
  `tests/host-kit/`, `tests/fuzz/`) and runs in
  its own `cpp_format_gate.yml` workflow. It is deliberately not
  repo-wide yet: most of `src/libprojectM/` and `src/playlist/` are not
  clang-format clean, and a repo-wide reformat in one commit would drown
  every other diff in noise. Widen the list one reformatted directory at a
  time instead of doing it all at once.
- JavaScript has its own gate: `npm run format:check` (`scripts/check_web_format.sh`)
  runs Prettier (`.prettierrc.json`) over a growing PATHS list in that script, and
  `web_lint_gate.yml` runs it. Same rollout as the C++ one: reformat one directory
  in a commit that does nothing else, add that SHA to `.git-blame-ignore-revs`,
  then add the directory to PATHS. `.editorconfig` holds the editor defaults.
- **`EM_JS`/`EM_ASYNC_JS`/`EM_ASM*` macro bodies in `src/wasm/` are wrapped in
  `// clang-format off` / `// clang-format on`.** Those bodies are literal
  JavaScript, not C++; clang-format tokenizes `===`/`!==` as separate `==`
  and `=` operators (C++ has no triple-equals) and re-spaces them into
  `== =` / `!= =`, silently breaking the JS. Never remove those guards or
  run `clang-format -i` across an `EM_JS`/`EM_ASM` body — reformat only the
  surrounding C++.
- `src/wasm/` was mechanically reformatted to `.clang-format` in a single
  commit recorded in `.git-blame-ignore-revs`. Configure
  `git config blame.ignoreRevsFile .git-blame-ignore-revs` (or pass
  `--ignore-revs-file` to `git blame` directly) so that commit doesn't
  attribute unrelated lines to the reformat.

### Warnings ratchet
- `-DENABLE_WERROR_RATCHET=ON` (set by `build_linux.yml`) adds `-Werror` to the
  directories that build warning-free under the project's `-Wall -Wextra -Wshadow`
  set: today `src/libprojectM/MilkdropPreset`. `src/wasm/` gets `-Wall -Wextra`
  on every wrapper build and `-Werror` with `PROJECTM_WASM_WERROR=1` (set by
  `build_emscripten.yml`); `-Winvalid-pp-token` is off there because it only
  fires on JavaScript literals inside `EM_JS` bodies. Widen one clean directory at
  a time, like `check_cpp_format.sh`.

### Render-device seam
- No direct GL outside `src/libprojectM/Renderer/Device/Gl/` and
  `src/libprojectM/Renderer/Platform/`: no `gl*(` call, no `Renderer/OpenGL.h` or
  glad include. Add what you need to `IRenderDevice`/`ICommandList` and implement it
  in `GlDevice` (see [`docs/RENDER_DEVICE.md`](docs/RENDER_DEVICE.md)).
  `scripts/check_gl_seam.sh` enforces it over its `PATHS` list (`src/libprojectM`,
  `src/wasm`), and `cpp_format_gate.yml` runs it. Comments are ignored, but string
  literals are not. The same script keeps `wgpu*()` calls, `wgpu::` names and `webgpu/`
  includes inside `Renderer/Device/Wgpu/`.
- A new `IRenderDevice`/`ICommandList` call is implemented in `WgpuDevice` or `WgpuCommandList` too.
  After changing or adding a built-in GLSL shader, run `scripts/generate_builtin_wgsl.py` (naga-cli
  30.0.2) and commit the WGSL it writes; never edit `Device/Wgpu/Shaders/` by hand.
- No GL shape in the interface either (WebGPU Phase D0, #396): textures reach a draw only
  through bind groups, a program's sampler units and block slots come from its
  `ShaderModuleDesc`'s `BindGroupLayoutDesc`, buffers are written and read by handle,
  vertex buffers through a vertex input with the layout in `PipelineDesc`, copies and
  blits take handles, and scissor/dither are `RenderPassDesc` state. Since D0.5 there is
  no bound state at all: a pass names its render target (an attachment set), reads name
  their source attachment, values reach shaders only through uniform blocks (no
  `SetUniform`/`SetProgram`), a draw's constant colour is an instance-step buffer, and
  `Clear()` takes its colour. Never add a call that binds something "current" for a later
  call. The host GL state a shared-context host needs (capture/restore/reset, its framebuffer)
  is on `IGlInterop` (`IRenderDevice::GlInterop()`, nullptr off GL), not `ICommandList`.
  `scripts/check_gl_shape.sh` (also in `cpp_format_gate.yml`) fails the removed names
  (`BindTexture(`, `SetActiveTextureUnit(`, `BindBuffer(`, `SetScissor(`, `SetUniformInt(`,
  `AttachTexture(`, `SetUniform(`, `SetClearColor(`, `Capability::`, ...) outside
  `Renderer/Device/Gl/` and `Renderer/Platform/`, and `IGlInterop`'s calls outside its
  short file list. See `docs/RENDER_DEVICE.md` "No GL shape" and "No bound state".
- Handles are values whose id is the GL name on the GL backend, and
  `RenderTargetHandle{0}` is the default framebuffer. Resource wrappers capture
  `Device::Current()` when they are constructed.
- `PROJECTM_DEVICE_VALIDATION=1` turns on `ResourceStateTracker`, which logs each
  distinct feedback hazard (a texture sampled while attached to the draw target, or a
  blit or copy that reads what it writes) once, as `[RenderDevice] Feedback hazard: ...`.
  It is off by default.
- Every draw and clear is inside `BeginRenderPass()`/`EndRenderPass()`; copies, blits and
  attachment changes happen outside passes (`PROJECTM_DEVICE_VALIDATION=1` logs
  `[RenderDevice] Pass violation: ...`, and the `RenderPassValidation` ctest fails on any).
  The preset shaders' per-frame inputs are the std140 block `cbuffer _milkdrop_frame`
  (`MilkdropFrameUniforms` mirrors it), bound with a bind group per set of textures, and the
  frame is a `Renderer::RenderGraph` (`MilkdropPreset::RenderFrame()`, `ProjectM::RenderFrame()`).
  Every other value a built-in shader reads is a std140 block member too: add a uniform to the
  block and its struct in `Renderer/UniformBlocks.hpp` (written with the drawing object's
  `UniformBlockWriter`), not a plain `uniform`; `UniformBlockLayoutTest` checks each struct
  against the driver's layout. See `docs/RENDER_DEVICE.md`.
- Device changes must stay bit-identical unless they mean to change output. Check
  with the WASM goldens and `PresetCompat`, plus a before/after render of the preset
  corpora if the change touches draw order: `scripts/render_hash_corpus.sh <projectm-render> <out>`
  on both builds, then `diff` (2152 renders, four render-path variants including transitions).
- A texture that belongs to the preset's feedback loop takes its format from `RenderContext::feedbackFormat`
  (`Renderer/FeedbackFormat.hpp`), never from a compile-time switch, and what a shader writes to one is saturated:
  an 8-bit target limits its values and a float one does not. After a change there, check that 8-bit output is
  unchanged (`scripts/render_hash_corpus.sh`) and compare both precisions with
  `scripts/check_feedback_precision.py <projectm-render>`. See `docs/RENDER_DEVICE.md` "Formats".

### Engine state
- State that belongs to one engine (a `ProjectM` instance) lives in its `EngineContext`
  (`src/libprojectM/EngineContext.hpp`): random streams and seed, perf timers and GPU stage,
  transpile-cache hooks and key, render device, log callback and level. Entry points install
  it with `ScopedEngineContext`; code reaches it through `EngineContext::Current()`.
- `scripts/check_engine_globals.sh <build-dir>` (run by `build_linux.yml`) lists every writable
  static in libprojectM's objects with `nm` and fails on any not in
  `scripts/engine_globals_allowlist.txt`, where each entry says why it is process-wide.
- The WASM host wrapper has the same rule for its per-host state (`WasmHost`):
  `scripts/check_wasm_host_globals.sh <emscripten-build-dir>` (rule 5, run by
  `build_emscripten.yml`) fails on any writable static in `src/wasm/` not in
  `scripts/wasm_globals_allowlist.txt`. Page callbacks go through `PostEvent()`
  (`src/wasm/WasmEvents.hpp`), which delivers them after the frame or export, never inside it.

### Static Analysis
- A `.clang-tidy` file is provided. It enables checks from:
  - `readability-*`
  - `cppcoreguidelines-*`
  - `bugprone-*`
  - `modernize-*`
  - `performance-*`
  - `misc-*`
- Disabled checks include `magic-numbers`, `owning-memory`, `pro-bounds-pointer-arithmetic`, and `easily-swappable-parameters`.
- `scripts/check_cpp_tidy.sh` runs a narrower check list
  (`bugprone-*` minus `easily-swappable-parameters`, `performance-*` minus
  `no-int-to-ptr`/`enum-size`, `modernize-use-nullptr`,
  `readability-braces-around-statements`) over `src/wasm/` only. It is a
  **hard gate** in `build_emscripten.yml`. It reads the `src/wasm/` command
  lines from the Emscripten build dir's `compile_commands.json` (the
  `projectM_wasm` target) and adds only what `em++` would: the wasm32 target
  and the emsdk sysroot. It needs clang-tidy >= 22
  (Ubuntu's clang-tidy-18 cannot parse emsdk's libc++; CI pins
  `clang-tidy==22.1.8` from PyPI via `pipx`), `em++` on PATH, a built
  Emscripten CMake dir configured with `CMAKE_EXPORT_COMPILE_COMMANDS=ON`
  (`scripts/build_wasm_install.sh` does). It lints the files that build dir
  compiles, so CI runs it on the release and on the webgpu build dir: only the
  second has `WasmWebGpu.cpp`. Locally it skips when a
  prerequisite is missing; `CPP_TIDY_REQUIRED=1` makes that fatal. Widen the
  check list and the directory coverage together, gradually, same reasoning
  as `check_cpp_format.sh`'s PATHS list.
- `scripts/check_cpp_tidy_native.sh` runs the same check list (both scripts source
  `scripts/cpp_tidy_checks.inc.sh`) over `src/libprojectM/MilkdropPreset` with the native
  gcc/g++ command lines from a build dir configured with `CMAKE_EXPORT_COMPILE_COMMANDS=ON`
  and built. It is a hard gate in `build_linux.yml` (one matrix leg). Same prerequisites and
  `CPP_TIDY_REQUIRED=1` behaviour as the WASM script, minus em++. Widen its `DIRS` one clean
  directory at a time; fix a finding or narrow one check on that line with a `NOLINTNEXTLINE`
  that says why, never suppress a directory.

### Sanitizers
- `build_linux.yml`'s `sanitizers` job builds Debug with
  `-fsanitize=undefined,address` (static libs) and runs the full `ctest`
  suite, including `PresetCompat` over `presets/tests/`, with
  `UBSAN_OPTIONS=halt_on_error=1` and leak detection on. The clang leg adds
  `-D_GLIBCXX_DEBUG` (libstdc++'s checked iterators and containers, what MSVC's Debug build
  checks), so it builds GoogleTest from `/usr/src/googletest` with the same define: every
  C++ library linked needs it. Reproduce locally by
  passing the same `CMAKE_{C,CXX}_FLAGS` / `CMAKE_{EXE,SHARED}_LINKER_FLAGS`
  as that job. `*BenchTest.*` is filtered out there (wall-clock budgets).
  LSan suppressions live in `tests/sanitizers/lsan.supp`; do not add one
  without a comment naming the third-party library and why.
  TSAN is not wired up yet (OpenMP needs suppressions).

### Naming Conventions (enforced by `.clang-tidy`)
| Entity | Style | Example |
|--------|-------|---------|
| Classes / Structs | `CamelCase` | `class PresetFactory` |
| Methods / Functions | `CamelCase` | `void LoadPreset()` |
| Global functions with C API | `projectm_` prefix | `projectm_load_preset()` |
| Variables / Parameters | `camelBack` | `int sampleCount` |
| Private / Protected members | `m_` + `camelBack` | `int m_sampleCount` |
| Macros | `UPPER_CASE` | `#define ENABLE_FOO` |

### Symbol Visibility
- Default visibility is **hidden** for both C and C++ (`CMAKE_C_VISIBILITY_PRESET hidden`, `CMAKE_CXX_VISIBILITY_PRESET hidden`).
- Only symbols explicitly annotated with `PROJECTM_API` / `PROJECTM_CXX_EXPORT` are exported from shared libraries.
- If `ENABLE_CXX_INTERFACE=OFF` (the default), C++ symbols are **not** exported and the C API sources (`PROJECTM_C_API_SOURCES` in `src/libprojectM/CMakeLists.txt`: `ProjectMCWrapper.cpp` and the `CApi*.cpp` files) are the only exported compilation units.
- If `ENABLE_CXX_INTERFACE=ON`, the installed `libprojectM::projectM` target carries `cxx_std_20` as an `INTERFACE` compile feature (`src/libprojectM/CMakeLists.txt`): the installed C++ headers use `std::optional`/`std::span`, so a consumer must build as C++20 even when it sets no standard (MSVC defaults to C++14). The feature is only added when the option is ON.

### Logging
- The project uses an internal logging framework (see `Logging.hpp`).
- `TRACE` and `DEBUG` levels are stripped in release builds unless `ENABLE_VERBOSE_LOGGING=ON`.
- Prefer the project's logging macros over `printf` or `std::cout`.
- `src/wasm/` logs with `WASM_LOG_INFO/WARN/ERROR` (`WasmLog.hpp`), which go through `Logging` to
  the browser console and `globalThis.pmOnLog(level, message)`. `scripts/check_wasm_no_printf.sh`
  (in `cpp_format_gate.yml`) fails any `printf`/`fprintf` there.

---

## Testing Instructions

### Enabling Tests

```bash
cmake -DBUILD_TESTING=ON ...
cmake --build . --parallel
```

### Running Tests

```bash
# Run all tests via CTest
ctest --test-dir <build-dir> --verbose --build-config <Debug|Release>
```

### Test Suites

| Directory | Framework | Coverage |
|-----------|-----------|----------|
| `tests/libprojectM/` | Google Test | HLSL parser, logging, preset file parser, waveform aligner, preset compat, shader cache, temporal flash limiter (`FlashLimiterTest`, GPU, see `docs/FLASH_LIMITER.md`), the color output contract (`ColorOutputTest`, GPU: canvas alpha opaque or valid premultiplied; see `docs/EMSCRIPTEN.md` "Canvas alpha"), GPU-timer stage markers (`PerfGpuStageTest`: where each Y-flip falls), the render-device seam (`RenderDeviceTest`: the feedback-hazard tracker without GL, `GlDevice` clear/readback, state capture/restore and a real feedback draw on GPU), the user-sprite C API (`UserSpriteApiTest`, GPU), extra shader passes in presets (`ShaderPassTest`: `warp_nPasses`/`comp_nPasses` parsing without GL, pass output, refusals and leaks on GPU; see `docs/MILK_SHADER_PASSES.md`), the Shatter/StarWipe transitions and the host wipe mask for `Masked` (`TransitionLooksTest`, GPU) and the experimental `pm_depth` sampler plus `projectm_reload_texture()` (`ExperimentalDepthSamplerTest`: header parsing and rewrite without GL, in-place reload on GPU), the `[pm_ext]` section (`PresetExtensionsTest`: section split, versions, clamps, without GL) and its audio textures (`AudioTexturesTest`: spectrum levels, smoothing, history and the `audio_tex=1` gate, GPU; see `docs/MILK_PRESET_GUIDE.md` "The [pm_ext] section"), its extra feedback buffers, raymarch pass and particle systems (`FeedbackBuffersTest`, `RaymarchPassTest`, `ParticleSystemTest`, `MeshLayersTest`, GL and WebGPU, on `ExtensionTestEngine.hpp`), the feedback precision (`FeedbackPrecisionTest`, ctest `FeedbackPrecision`: the fade that stops at 24/255 in 8 bits and reaches 0 in 16, limits, the preset override, the 8-bit fallback), lines and dots (`LineRenderingTest`: the same share of the height at 1080p, 1440p and 4K, and as bright as the passes they replace; `ShaderGeneratorTest`: what the generated GLSL and WGSL of preset shaders compute) and the glTF reader behind the meshes (`GltfMeshTest`, without GL), GPU per-pixel lowering and CPU-vs-GPU render (need SDL2 + a display or `xvfb-run` on Linux, and a vendored projectM-eval, see `ENABLE_SYSTEM_PROJECTM_EVAL`), per-pixel evaluation order (`PerPixelThreadEquivalence`: which programs may run on the OpenMP pool, and `presets/tests/` rendering the same pixels on 1 and 4 threads; the thread half needs `ENABLE_OPENMP=ON`, which `build_linux.yml`'s `openmp` job sets) |
| `tests/playlist/` | Google Test | Playlist API, filter logic, item handling |
| `tests/libprojectM/` (WGSL) | Google Test + naga + Chromium | `WgslGeneratorTest` (the generator: frame-block layout against `MilkdropFrameUniforms`, bindings, swizzle stores, the GLSL path's quirks; validated with naga when `PROJECTM_NAGA` names it) and `PresetCompatWgsl` (every GLSL-passing preset of `presets/tests`, `presets/custom`, `presets/weeks` transpiles to WGSL, except `data/PresetCompat/wgsl_known_failures.txt`; `PROJECTM_WGSL_OUT_DIR` writes the modules). `scripts/check_wgsl_corpus.sh <build-dir>` adds naga validation; `node tests/webgpu/wgsl_parity.mjs <out-dir>` compiles each module with Tint and diffs WebGPU against WebGL 2. `ENABLE_WGSL_EMIT` builds only. See `docs/adr/0002-wgsl-shader-path.md` |
| `tests/libprojectM/`, `tests/host-kit/`, `tests/tools/` (WebGPU) | Google Test on Dawn | The `*Wgpu*` ctests (`ENABLE_WEBGPU` builds, any Vulkan driver, e.g. `mesa-vulkan-drivers`): the GPU suites whose device comes from `TestDevice.hpp`, the host kit and `RenderPassValidation` again with `PROJECTM_TEST_DEVICE=wgpu`, and `WgpuDeviceTest` (draw by draw against GL, and `WgpuHdrPresentTest`: the HDR surface's highlight curve, P3 matrix and alpha). `scripts/check_wgpu_parity.py <projectm-render>` compares whole frames of the preset corpora on both devices of a GLES + WebGPU build, with the ledger `tests/webgpu/wgpu_parity_known.txt`, which only shrinks. New GPU tests should draw through `TestDevice`. |
| `tests/fuzz/` | libFuzzer / replay main | Six fuzz targets for untrusted preset input (`fuzz_preset_ext` also checks the `[pm_ext]` clamps, `fuzz_gltf_mesh` the glTF files a mesh layer names). `FuzzRegression.<target>` (ctest label `fuzz`) replays `tests/fuzz/regressions/<target>/` and the seeds in every `BUILD_TESTING` build. A fixed crasher's input goes into `regressions/` in the same change. See `docs/FUZZING.md` |
| `tests/host-kit/` | Google Test | `projectM-host-kit-test` (ctest `HostKit`, `ENABLE_HOST_KIT` builds only): resampler accuracy and alias rejection, layouts/formats, overflow and a two-thread SPSC ring without GL; on GPU the frame output (BGRA/NV12 against a synchronous read), the transport bridge, feeding, and two complete hosts on two threads rendering what they render alone. Links `libprojectM::projectM` + `libprojectM::host-kit` like a host. `integrations/host-kit-smoke` (C99, against the install prefix) runs in `build_linux.yml` after `install` |
| `tests/cxx-interface/` | CMake compile test | Verifies installed C++ headers can be consumed by an external project. It sets C++20 itself and fails at configure time if the installed target does not export `cxx_std_20`, so the install must come from a build with `-DENABLE_CXX_INTERFACE=ON` (as in `build_linux.yml`) |

The CI builds both `Debug` and `Release` configurations and runs `ctest` for each.

### Browser host-layer tests (`tests/web/`)

Ownership rules (canvas size, audio players, globals), the z-index scale and the
TypeScript strategy for `html/` are in [`docs/HOST_LAYER.md`](docs/HOST_LAYER.md).

`html/` (the browser host modules), `packages/types/` (`@projectm/types`, the
host types html/ and the SDK share) and `packages/web/` (the publishable embed
SDK) are an npm workspace rooted at the repo's own `package.json`. From the
repo root:

```bash
npm install               # installs html/'s devDependencies once, hoisted
npm test                  # every tests/web/*.test.mjs (coverage-gated, see
                           # scripts/test_web_embed.sh) + the packages/web build
npm run typecheck         # tsc over html/'s four tsconfigs (DOM, strict TypeScript, worker, AudioWorklet)
npm run lint              # ESLint (eslint.config.mjs) over html/, packages/web/src, tests/web
npm run format:check      # Prettier over scripts/check_web_format.sh's PATHS list
npm run build:html        # emit html/'s TypeScript modules to the committed .js next to each
npm run check:html-build  # fail if a committed .js is not its .ts's current emit
npm run check:wasm-dts    # manifest, C++ exports, wasm-api.d.ts and the generated .js agree
```

**html/'s TypeScript modules.** Anything with a wire protocol or a union-typed
state machine is `.ts` (the context and its `context/*.ts` split, the transport,
the render worker and its bridge, the PCM ring); the leaf modules stay JSDoc. A
`.ts` module is emitted by `scripts/build_html_ts.mjs` (esbuild, ES2020, one file
at a time) to the `.js` beside it, and that `.js` is committed: it is what
deploys, what `tests/web` imports and what packages/web vendors, so deploy names
and `new URL(..., import.meta.url)` do not change. Edit the `.ts`, never the `.js`
(it says `GENERATED`), and run `npm run build:html` in the same change.
`web_lint_gate.yml` runs `check:html-build` and `check:wasm-dts`. The rule and
the strict settings are in `docs/HOST_LAYER.md` and `html/README.md`.

`scripts/test_web_embed.sh` and `scripts/check_html_types.sh` still work
standalone (each falls back to installing its own dependencies if the root
workspace hasn't been installed yet) and are what CI (`web_host_tests.yml`)
actually runs `npm test` / `npm run typecheck` through. `web_lint_gate.yml` runs
lint, format, typecheck, the emit check and the WASM API check with no `paths:`
filter, so it can be a required check.

ESLint is type-aware: each file group is parsed with the tsconfig program that
type-checks it, so the set of linted files and the set of type-checked files is
the same. The rules are the ones the host layer was bitten by:
`no-floating-promises`, `no-misused-promises`, `require-await`,
`no-unused-vars`, plus two `no-restricted-syntax` bans — assigning
`window.*`/`globalThis.*`/`self.*`/`windowRef.*` anywhere but
`projectm-globals.js` and the FLAC player's own page (publish through
`claimGlobal()`; a slot the engine glue reads by name gets an `OWNED_GLOBALS`
entry in `scripts/check_host_globals.sh` and a disable comment), and
`innerHTML`/`outerHTML` from anything but a constant string. A justified
exception carries an `eslint-disable-next-line` with the reason; an unused
disable is itself an error. `scripts/check_host_globals.sh` is the name-aware
version of the `window.*` rule (it also scans `html/context/` and `html/worklets/`).

Every `.js` that deploys is in a program, including what used to be inline page
script: `projectm-core.html` and `projectm_panel2.1ink` boot the shared page
shell (`html/projectm-app-shell.js` + `projectm-app-shell-ui.js`) with a
four-line `<script type="module">`, the redirect stubs load
`projectm-redirect-stub.js`, and `tests/web/page-modules.test.mjs` fails any
deployed page whose inline script grows past ten lines.

#### What the suite gates

`scripts/test_web_embed.sh` fails a change for exactly three reasons, and says
which:

1. **A test failed.**
2. **Coverage dropped below the floor.** The floor lives in that script as
   `COVERAGE_LINES_MIN` / `COVERAGE_BRANCHES_MIN` / `COVERAGE_FUNCTIONS_MIN`.
   Raise them as coverage improves; never lower them to make a PR pass. The run
   passes `--test-coverage-exclude='tests/**'`, which is load-bearing: without
   it node <= 22 folds the test files (~100% covered by definition) into the
   "all files" row and node >= 23 does not, so the same tree scored 74.97% in
   CI and 64.91% locally. The number now means "coverage of `html/`" on any
   node version. `--test-coverage-exclude='html/flac-player/vendor/**'` keeps
   the vendored buffer polyfill, which the flac boot test loads, out of it too. `web_host_tests.yml` pins the node major the floor was
   measured on.
3. **`tests/web/untested-modules.txt` is out of date.** A coverage floor can
   only score files the suite imported, so a module with *no* tests is
   invisible to it — and deleting a module's last test *raises* coverage. That
   ledger lists the `html/` modules no test loads, with a reason each. It only
   shrinks: writing the first test for a listed module means deleting its line,
   and a module that falls out of the suite must be given a test or an entry
   explaining why not.

#### The render-worker wire protocol

`packages/types/src/render-worker.ts` (`@projectm/types/render-worker`) is the
only place the OffscreenCanvas render-worker's wire format is written down, and
it has two implementations — `projectm-render-worker-host.ts` on the main thread
and `projectm-render-worker.ts` in the worker, each posting through a function
typed with the union it sends. The tests drive the emitted `.js`. Three test
files hold that together:

- `tests/web/projectm-render-worker-host.test.mjs` — the host half:
  `isRenderWorkerSupported`/`isRenderWorkerEnabled`, `setupRenderWorker()`'s
  message dispatch, ccall bridging and PCM handoff.
- `tests/web/projectm-render-worker.test.mjs` — the worker half. The worker is
  a *classic*, non-module Worker script: it assigns to the bare `self` global
  and expects `importScripts()` to define a global `createModule`, neither of
  which survives being imported under Node's ESM loader (`html/`'s
  `package.json` sets `"type": "module"`). `node:vm` is the way in — evaluating
  the source in a context whose global carries `self`, `importScripts`,
  `performance` and `setInterval` reproduces the classic-worker scope closely
  enough to drive the real `onmessage` handler, with no production refactor and
  no browser. Two things to know when extending it: objects built inside the vm
  carry that context's `Object.prototype`, so copy them (`{ ...message }`)
  before `assert.deepEqual`; and inject this realm's `SharedArrayBuffer` and
  `Atomics` into the sandbox, or the worker's `instanceof SharedArrayBuffer`
  check on the ring descriptor never matches.
- The last test in that file reads all three sources and asserts each message
  type declared in the union types is both posted by one side and handled by
  the other, so a type renamed on one side is a red test rather than a silent
  postMessage that goes nowhere.

#### The WASM glue stays out of the page

`tests/web/wasm-glue-dom.test.mjs` reads the `EM_JS`/`EM_ASM` bodies in `src/wasm/` and fails on
`XMLHttpRequest`, `innerHTML`, `#stat`/`#milkPath` or any hard-coded selector lookup, then runs the
bodies in Node against a `document` that throws on any access. Fetching presets, textures and songs
and writing status text belong to the host page (`html/projectm-presets.js`,
`projectm-textures.js`, `projectm-weeks-on-fire.js`); the engine reports through the callback bus
(`pmOnPresetSwitchFailed`, ...). `tests/wasm-smoke/host_contract_names.mjs` repeats the selector
check against the linked glue in CI.

#### IndexedDB and DOM in Node

`tests/web/helpers/fake-indexeddb.mjs` and `tests/web/helpers/fake-dom.mjs` are
the stand-ins for the two browser APIs the host layer cannot avoid. The
IndexedDB fake models the parts `projectm-preset-cache.js` and
`projectm-shader-cache.js` actually depend on — asynchronous requests, requests
queued from inside another request's `onsuccess` landing before `oncomplete`,
cursors that terminate on a null result. The DOM fake resolves selectors
lazily (asking for one mints and remembers an element) and installs a
hand-driven `performance.now()`, because `projectm-perf.js` throttles its HUD
to one repaint per 200 ms and against the real clock that makes the test depend
on how long the process took to get there.

GPU tests include `tests/libprojectM/TestGl.hpp`, never `<glad/gl.h>` directly: under
`USE_GLES` (Emscripten, Android) the renderer headers bring in `<glad/gles2.h>`, and glad
rejects both in one translation unit, which breaks only the Emscripten job.
`scripts/check_test_gl_includes.sh` (run by `cpp_format_gate.yml`) enforces it. Test code
must also build with MSVC: no `M_PI`, `setenv` or other POSIX-only names.

### Preset Compatibility Harness

`tests/libprojectM/PresetCompatTest.cpp` parses every `.milk` preset in `presets/tests/` (and the `[pm_ext]` fixtures in `presets/tests/ext/`) and
(optionally) `presets/custom/` and transpiles its warp/composite shaders from HLSL to GLSL,
without requiring an OpenGL context. It reports the file path and error message for any preset
that fails to parse or transpile.

```bash
# Run only the preset compatibility tests (presets/tests/ only)
ctest --test-dir <build-dir> -R PresetCompat --build-config Debug --verbose

# Or build + run directly, including presets/custom/ and optionally checking an
# additional preset directory
scripts/test_presets.sh [<preset-dir>] [<build-dir>]
```

`presets/custom/` currently contains some presets with known shader-format issues, so it is
opt-in via `PROJECTM_TEST_CUSTOM_MILK_FIXED=1` (set automatically by
`scripts/test_presets.sh` and the nightly `preset_compat.yml` workflow) to avoid breaking the
default `projectM-unittest` CTest run used by the main CI build.

To check an arbitrary preset collection without using the script, build `projectM-unittest`
and set `PROJECTM_PRESET_COMPAT_DIR` to its path before running the binary with
`--gtest_filter=*PresetCompat*`.

A parse/transpile pass does not mean a preset runs: `PresetCompat` never compiles equation code.
Equation lines are joined like Milkdrop (`PresetFileParser::GetEquationCode()`, a `;` where a newline
ends a statement), so `presets/custom/milk013`/`milk014`, which used to fail with
`[PerFrameContext] ... unexpected VAR`, now load; `PresetFileParserTest`'s
`EquationsWithoutSemicolonsCompile` compiles their equations with projectm-eval. Shader code goes
through `GetCode()` and is never joined (`docs/MILK_PRESET_GUIDE.md` "Code Assembly").

---

## CI & Deployment

GitHub Actions workflows are in `.github/workflows/`:
- `build_linux.yml` — Ubuntu 22.04/24.04 matrix (shared/static × stl/boost filesystem), runs unit tests and C++ interface test; an `openmp` job runs the unit suite with `ENABLE_OPENMP=ON`, a `float-feedback` job runs it with `ENABLE_HDR_RENDERING=ON` (16-bit feedback by default) and compares every preset's brightness in both precisions (`scripts/check_feedback_precision.py`)
- `build_windows.yml` — Visual Studio / Ninja builds with vcpkg
- `build_osx.yml` — macOS shared/static builds, with/without framework
- `build_emscripten.yml` — Emscripten WASM build, its browser tests, and the same for the `webgpu` flavor (`tests/wasm-smoke/webgpu.mjs` against the WebGL 2 bundle's pictures, `tests/wasm-smoke/gpu_switch.mjs` for `?gpu=`, `tests/wasm-smoke/benchmark_page.mjs` for the benchmark page on both backends)
- `build_android.yml` — Android NDK build (arm64-v8a, armeabi-v7a, x86_64)
- `upstream_sync_reminder.yml` — monthly upstream drift report + tracking issue (see [`docs/UPSTREAM_SYNC.md`](docs/UPSTREAM_SYNC.md))
- `cpp_format_gate.yml`, `host_layer_gate.yml`, `web_host_tests.yml`, `web_lint_gate.yml` — the format/seam/globals checks, the browser host-layer tests and ESLint + Prettier + typecheck; none has a `paths:` filter, so they can be required checks
- `graphics_perf_bench.yml` — real-GPU frame-budget benchmark; **manual dispatch only**. Real-GPU numbers come from `html/projectm-benchmark.html` instead, which anyone can open: it writes a record for `benchmark-results/devices/` (`docs/GRAPHICS_BENCHMARK_HARNESS.md` "The benchmark page"; none is committed yet). It needs a self-hosted runner labelled `gpu` and none is registered (a job whose label matches no runner queues and is cancelled after 24 hours, so the nightly schedule was removed; restore it when a runner exists). The only record in `benchmark-results/` is software GL, so no hardware baseline exists (see `docs/GRAPHICS_BENCHMARK_HARNESS.md`)
- `nightly_preset_screenshots.yml` — captures `presets/custom/` in headless Chromium; the job **fails on any capture failure not listed in `tests/wasm-smoke/known_capture_failures.txt`** (and on a listed preset that now captures fine), judged by `scripts/check_capture_report.mjs`. That ledger only shrinks: repair the preset and delete its line in the same change, never add a line to make the nightly green
- `fuzz_smoke.yml` — the six `tests/fuzz/` libFuzzer targets for 60 s each with ASan + UBSan on every push/PR, after replaying the regression corpus; no `paths:` filter, so it can be a required check. `fuzz_nightly.yml` runs each one for 30 min (fork mode, corpus cached across runs) and uploads findings as artifacts. See `docs/FUZZING.md`
- `wgsl_corpus.yml` — the WGSL shader path: generator tests, `scripts/check_wgsl_corpus.sh` (transpile + pinned naga over the three corpora) and `tests/webgpu/wgsl_parity.mjs` (Tint compile + WebGPU vs WebGL 2 pixel diff on SwiftShader; gating for `presets/tests` + `presets/custom`, report-only for `presets/weeks`); no `paths:` filter. See `docs/adr/0002-wgsl-shader-path.md`
- `webgpu_device.yml` — the native WebGPU device on Dawn (built from its pinned revision, cached) and lavapipe: the `*Wgpu*` ctests, the GL suites on GLES, and `scripts/check_wgpu_parity.py` (gating for `presets/tests` + `presets/custom`, report-only for `presets/weeks`); no `paths:` filter
- `pr_honesty.yml` — fails a PR whose body says "Not started" or "[WIP]", or whose diff is empty while the body has `Closes/Fixes/Resolves #N` (#387 closed #386 that way, with nothing built); no `paths:` filter
- `hazard_inventory.yml` — renders every preset corpus with `PROJECTM_DEVICE_VALIDATION=1` (`scripts/hazard_inventory.sh`) and uploads the feedback-hazard list (the WebGPU risk list, #315 B0); report-only

`push_release.yml` was deleted: it waited on job names that do not exist in this fork. There is no library release workflow; the `@projectm/web` npm package is published from a `web-v<version>` tag by `publish_web_package.yml` (see `packages/web/`).

Conventions shared by the push/PR workflows:
- Each has a `concurrency` group per workflow + ref: a newer push to a branch or PR cancels the
  run in flight. Runs on `main` and on tags are never cancelled (each merge needs a full result).
- `build_windows.yml` keeps vcpkg's binary cache in `vcpkg-bincache/` (the vcpkg `files`
  provider, persisted with `actions/cache`; only `main` saves it, PRs restore). The fork has no
  token for the upstream NuGet feed, so do not put `nuget` back in `VCPKG_BINARY_SOURCES`.
- A check that follows a build in the same job has a condition,
  `if: ${{ !cancelled() && steps.<what it needs>.outcome == 'success' }}`: without one, GitHub skips it
  after any earlier failure. One outdated flag snapshot hid 32 later checks of `build_emscripten.yml` that
  way, all the browser tests included, for four runs (#426). Give a new step in a build workflow the same
  condition.
- A `paths:` filter makes a workflow unusable as a *required* check (a PR that skips it waits
  forever). `cpp_format_gate`, `host_layer_gate`, `web_host_tests` and `web_lint_gate` have no
  filter and are meant to be required in branch protection (as is `fuzz_smoke`) (that setting itself lives on GitHub,
  not in this repo: `scripts/branch_protection.sh --apply`, run by a repo admin when `main` is green, requires
  every build and gate job). Do not add a `paths:` filter back to them. `graphics_harness_tests`,
  `hosting_headers` and `preset_audit` still have filters, so they must not be made required as
  they are.
- Every workflow declares top-level `permissions: contents: read`; the ones that need more say so
  (`upstream_sync_reminder.yml` adds `issues: write`, `fuzz_nightly.yml`'s `report` job adds `issues: write`
  on that job alone, `publish_web_package.yml` adds `id-token: write` on its job for npm provenance). Every job sets `timeout-minutes`.
- Third-party actions are pinned to a commit SHA with the tag in a trailing comment
  (`uses: actions/checkout@<sha> # v7`); `.github/dependabot.yml` moves the SHA and the comment
  together (weekly, grouped). Pin new actions the same way.

### Upstream maintenance (fork)

This tree tracks [projectM-visualizer/projectm](https://github.com/projectM-visualizer/projectm).
`main` is the fork (develop here). `master` is a read-only mirror of upstream `master`;
refresh it with `./scripts/sync_upstream_master.sh` and do not commit on it or merge it
into `main`. Run `./scripts/upstream_sync_check.sh` before large refactors or when
upstream ships a release. Deliberate divergences (WASM glue, OpenMP, AI presets, the
`vendor/projectm-eval` fork) are documented in `docs/UPSTREAM_SYNC.md`.

### Packaging Outputs
- CMake config files: `projectM4Config.cmake`, `projectM4Targets.cmake`
- pkg-config `.pc` files on UNIX (not for macOS frameworks)
- macOS Framework bundles when `ENABLE_MACOS_FRAMEWORK=ON`
- CPack configuration is included in the root `CMakeLists.txt`

### WASM Bundle Deployment

`deploy.py` uploads the compiled WASM/JS bundle to `storage.noahcohn.com` /
`projectm.1ink.us/`. `--with-presets` also uploads the preset corpora under the
names the site fetches them by (`presets/custom/` → `custom_milk_fixed/`,
`presets/weeks/` → `weeks_presets/`), and the `.glb` files their mesh layers name to `textures/`. It requires `DEPLOY_TOKEN` as an environment variable (no default —
see [`docs/DEPLOYMENT.md`](docs/DEPLOYMENT.md) for usage and token rotation).

**One build command.** `scripts/build_wasm.sh` (libraries, wrapper link, bundle checks; `--stage`
also stages for `deploy.py`) is what CI, `scripts/colab_build.sh` and local deploys run, so the
deployed binary is the one CI tested. Nothing may rewrite the bundle after the link (no wasm-opt
pass, no minifier): see `docs/EMSCRIPTEN.md` "Building the bundle". The bundle is the
`projectM_wasm` CMake target (`src/wasm/CMakeLists.txt`, Emscripten only, not in `ALL`); its TUs
compile with the libraries' `config.h` and compile definitions, and the shell script only picks
the link flavor and copies the output. `--flavor release|webgpu|profile|debug` picks the bundle: `webgpu`
is the one `?gpu=webgpu` loads (`projectm-v.<ver>webgpu-thread`, WebGPU only, its own build and install
directory; docs/EMSCRIPTEN.md "The webgpu flavor"); `profile`
keeps function names and splits DWARF into `projectm-v.030-thread.debug.wasm` for
`scripts/symbolize_wasm_trace.mjs`; only `release` and `webgpu` can be staged (docs/EMSCRIPTEN.md "Build flavors").

**Build flags are snapshotted.** `scripts/check_wasm_link_flags.sh <emscripten-build-dir>` (in
`build_emscripten.yml`) compares every flavor's compile and link lines with
`tests/wasm-smoke/link-flags/`. A deliberate flag change regenerates them with `--update` in the same
change (docs/EMSCRIPTEN.md "Flag matrix").

**It refuses a stale bundle.** Staging writes `<bundle>.build-id`: a source fingerprint plus the
sha256 of the linked `.wasm` and `.js`. `deploy.py` fails if the fingerprint does not match the tree
it runs from (`--allow-stale-wasm` overrides) or if any staged copy, `.br`/`.gz` included, does not
match those hashes (not overridable). `python deploy.py --check-bundle` runs both checks offline.
Staging also writes `<bundle>.symbols` (not uploaded, gitignored) for symbolizing production stack
traces; keep it per deployed version. See `docs/EMSCRIPTEN.md` "Deploy staleness guard".

**Browser floor: Safari 16.4 / Chrome 91 / Firefox 89.** The bundle uses SIMD128 but not Relaxed
SIMD (which Safari cannot compile); `scripts/check_wasm_bundle_features.sh` gates that in CI.
See `docs/EMSCRIPTEN.md` "Wasm feature floor".

**Cross-origin isolation headers are required.** This build is compiled with
`-s SHARED_MEMORY=1 -pthread`, so the hosting server *must* send
`Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp`
(or `credentialless`) — otherwise `SharedArrayBuffer`/pthreads are unavailable and the
module fails to start (reported client-side as init error code `4`). After deploying, run
`scripts/check_coop_coep.sh <url>` to verify. See
[`docs/DEPLOYMENT.md`](docs/DEPLOYMENT.md#cross-origin-isolation-coopcoep) for example
nginx/Caddy/Cloudflare configs and the cross-origin-iframe/postMessage impact.

---

## Security Considerations

- **C API is the supported integration surface.** The C++ interface (`ENABLE_CXX_INTERFACE`) is explicitly discouraged because using C++ STL types across shared-library boundaries is unsafe unless every component is built with the exact same toolchain and C++ standard library. If you must expose C++ symbols, understand the ABI risks.
- Preset files are parsed from user-provided content. The parser should be resilient to malformed input, but any changes to preset parsing or expression evaluation should be reviewed for potential memory-safety issues (buffer overruns, use-after-free) because preset data is externally supplied. `tests/fuzz/` fuzzes that surface (parser, HLSL transpiler, evaluator, shader passes); run `scripts/fuzz_run.sh` on a change to it, and add every fixed crasher's input to `tests/fuzz/regressions/` (`docs/FUZZING.md`).
- The SDL2 test UI is for development only; do not ship it as a production frontend.

---

## Cursor Cloud specific instructions

### One-time system packages (Ubuntu)

Cloud VMs need these packages before the first CMake configure (match `.github/workflows/build_linux.yml`):

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential g++ ninja-build \
  libgl1-mesa-dev mesa-common-dev libglu1-mesa-dev \
  libsdl2-dev libglm-dev libgtest-dev libgmock-dev
```

Optional for GUI demos: `xvfb`, `scrot`.

### Submodule and dependency refresh (automatic on VM startup)

Run after every pull:

```bash
git submodule update --init --recursive
```

The `vendor/projectm-eval` submodule is required when no system `projectM-eval` package is installed (typical on Ubuntu).

### Compiler selection

The default `/usr/bin/c++` on this image is **Clang**, which fails to link against `libstdc++` unless configured carefully. Use GCC explicitly:

```bash
cmake -G "Ninja Multi-Config" -S . -B cmake-build \
  -DCMAKE_CXX_COMPILER=g++ \
  -DCMAKE_C_COMPILER=gcc \
  -DBUILD_TESTING=ON \
  -DENABLE_SDL_UI=ON
```

No `-include atomic` is needed: every header that uses `std::atomic` (including `src/libprojectM/Audio/PCM.hpp`) includes `<atomic>` itself. Older instructions passed `-DCMAKE_CXX_FLAGS="-include atomic"`; drop it.

### Build, test, and install

```bash
cmake --build cmake-build --config Debug --parallel
ctest --test-dir cmake-build --verbose --build-config Debug
cmake --build cmake-build --config Debug --target install
```

`scripts/check_cpp_format.sh` is a CI-enforced format gate over the directory
list documented above (see "Code Formatting"); everywhere else, formatting is
still manual via `clang-format` (see above).

### C++ interface smoke test (optional, matches Linux CI)

The `install/` tree it consumes must come from a build configured with `-DENABLE_CXX_INTERFACE=ON`,
which the configure command above does not pass (CI does). The test sets C++20 itself and fails at
configure time if the installed `libprojectM::projectM` target does not export `cxx_std_20`.

```bash
cmake -G "Ninja Multi-Config" \
  -S tests/cxx-interface -B cmake-build-cxx-api \
  -DCMAKE_CXX_COMPILER=g++ -DCMAKE_C_COMPILER=gcc \
  -DprojectM4_DIR="$PWD/install/lib/cmake/projectM4"
cmake --build cmake-build-cxx-api --config Debug
```

### Emscripten smoke test (matches WASM CI)

Build with the same command as `.github/workflows/build_emscripten.yml`, then run its browser smoke:

```bash
source /path/to/emsdk/emsdk_env.sh
scripts/build_wasm.sh            # -> cmake-build/wasm-smoke/projectm-v.030-thread.{js,wasm}
npm install --no-save --no-package-lock playwright
npx playwright install chromium
node tests/wasm-smoke/run.mjs cmake-build/wasm-smoke/projectm-v.030-thread.js presets/tests/000-empty.milk
# runtime-checks flavor (ASSERTIONS=2, SAFE_HEAP, STACK_OVERFLOW_CHECK=2) + the host churn test:
scripts/build_wasm.sh --link-only --debug
node tests/wasm-smoke/host_churn.mjs --module cmake-build/wasm-smoke-debug/projectm-v.030-thread.js
# WebGPU flavor (docs/EMSCRIPTEN.md "The webgpu flavor") on Chromium's SwiftShader adapter:
scripts/build_wasm.sh --flavor webgpu
node tests/wasm-smoke/webgpu.mjs --webgl-module cmake-build/wasm-smoke/projectm-v.030-thread.js
node tests/wasm-smoke/gpu_switch.mjs
```

### Running the SDL2 developer test UI

The binary is **not installed**; run it from the build tree:

```bash
cd cmake-build
ln -sfn ../presets/tests presets/tests   # Debug builds use DATADIR_PATH "."
cp ../src/sdl-test-ui/config.inp config.inp
./src/sdl-test-ui/Debug/projectM-Test-UI
```

Requires `DISPLAY` and OpenGL (Mesa llvmpipe software rendering works). No ALSA/PulseAudio device is needed — the UI falls back to synthetic PCM when capture fails. Keys: `Left`/`Right` preset, `Space` lock, `f` fullscreen, `q` quit.

The UI's default framebuffer matches the browser canvas: no alpha channel requested, no depth, no stencil, no MSAA (it logs the real values at startup), and a GLES build asks for OpenGL ES 3.0 like WebGL 2 (`PROJECTM_UI_GLES32=1` for 3.2). Opt in, like `?aa=1` / `?depth=1` on the canvas, with `PROJECTM_UI_AA=1` (4x MSAA) and `PROJECTM_UI_DEPTH=1` (24-bit depth + 8-bit stencil); see `docs/EMSCRIPTEN.md` "The SDL test UI's framebuffer".

### Services

This repo has **no long-running backend services**. CI-style verification is headless `ctest`; visual verification is the optional `projectM-Test-UI` binary above.
