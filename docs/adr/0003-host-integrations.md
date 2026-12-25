# ADR 0003: Host integrations: the host kit, and where OBS, CLAP and VJ outputs live

- **Status:** accepted. Section 0 (the engine prerequisites and `projectm-host-kit`) is
  implemented with this ADR. Sections 1–4 (OBS source, CLAP plugin, video outputs, native
  player) are not built yet; this ADR fixes where each goes, its license, and what it must
  build on.
- **Date:** 2026-12-11
- **Scope:** `src/api/include/projectM-4/frame_readback.h` and `rhythm.h`
  (`projectm_set_rhythm_transport()`), `src/libprojectM/Renderer/FrameReadback.*`,
  `src/host-kit/`, `tests/host-kit/`, `integrations/`, the `ENABLE_HOST_KIT` option,
  [`HOST_KIT.md`](../HOST_KIT.md).
- **Changes:** the rule in `AGENTS.md` that "end-user frontends live in separate repositories".

## Context

The engine is now a multi-instance C library a host can embed. It has a per-instance
`EngineContext`, deterministic offline rendering on a virtual clock (`offline_render.h`), tempo,
beat and bar values and beat-locked switching (`rhythm.h`), live textures and host-set variables
(`live_input.h`), and rendering into a caller's framebuffer (`projectm_opengl_render_frame_fbo()`).
Its only consumers are the browser page and two developer tools, `projectm-render` and
`sdl-test-ui`.

Streaming software, DAWs and VJ rigs are where visuals run, and every host there needs the same
three things around the engine. None of them is drawing:

1. **Audio in**, on the host's audio thread, at the host's rate, in the host's layout.
2. **Frames out**: into the host's texture (OBS, Spout, Syphon) or into CPU memory without
   stalling the render loop (NDI, PipeWire, encoders).
3. **Musical time**: the host's tempo and play head, so beats and bars are the host's and not a
   guess from the audio.

`AGENTS.md` says end-user frontends live outside this repo. That keeps the repo focused. It also
means a C API change breaks a frontend nobody here builds, and the break is found by a user.

## Options

| | Where integrations live | For | Against |
|---|---|---|---|
| **A** | Each in its own repository (status quo) | License isolation (the OBS plugin is GPL). Own release cadence. Small repo. | Nothing here builds them, so a C API change breaks them silently. Every repo re-implements resampling, readback and transport. |
| **B** | Here, in `integrations/<name>/`. Each is a standalone CMake project built against the *installed* packages, which the root build never adds. | A C API change that breaks an integration fails CI in the same PR. One shared host kit. The installed packages get a real consumer. | A GPL directory in an LGPL repo. CI time and SDK downloads. |
| **C** | Host kit here, integrations in their own repos | Shares the plumbing | Still silent breakage |

## Decision

**B.** The host kit is part of the engine's build, and integrations live in `integrations/`. The
rules are below.

### 1. What lives where

| Piece | Location | Built by | Default |
|---|---|---|---|
| GPU readback ring, host transport lock | `libprojectM` (`frame_readback.h`, `rhythm.h`) | the root build | always (C API) |
| `projectm-host-kit` (audio, CPU frames, transport bridge) | `src/host-kit/`, target `libprojectM::host-kit`, package `projectM4HostKit` | the root build | `ENABLE_HOST_KIT=OFF` |
| Integrations (OBS, CLAP, players) | `integrations/<name>/`, standalone CMake projects | their own CI job, against an install prefix | never built by the root build |
| Native player | `src/player/` (planned) | the root build | `ENABLE_PLAYER=OFF` (planned) |

An integration is not built "behind an option that is OFF". The root build never builds it at
all. That is stricter than an option, because an integration can only use what the installed
headers and CMake packages export, so it cannot reach into engine internals by accident.
`integrations/host-kit-smoke/` is the template, and `build_linux.yml` builds and runs it after
`install`. The player is the exception: it ships as a CPack artifact of this build, so it lives in
`src/`.

### 2. GPU readback is the engine's; the host kit has no GL

The readback ring (pixel-pack buffers behind fences) lives in libprojectM, behind the render-device
seam (`Renderer/FrameReadback`, through `IRenderDevice`). It does not live in the host kit, for
three reasons:

- **The GL loader.** A separate library would need its own glad copy and its own load proc, and
  with hidden visibility it could not share the engine's. The engine's ring uses the instance's
  device.
- **Lifetime.** The ring belongs to the instance and is destroyed with it, inside the instance's
  engine scope. No handle can outlive the context it was made on.
- **The second backend.** A WebGPU device (ADR 0002, Phase D) implements `ReadPixels` into a
  mappable buffer and fences differently. A ring built on `IRenderDevice` moves with it, and a GL
  ring in the host kit would not.

`IRenderDevice` already had asynchronous `ReadPixels` into a PixelPack buffer and fences (the
WASM frame capture uses them). The ring needed one device change: `GlDevice::PollFence()` now
passes `GL_SYNC_FLUSH_COMMANDS_BIT`, so a fence is sent to the GPU even when nothing else flushes
before the next poll. Without it, a loop that only polls could wait forever. Pixels are
unchanged.

The host kit is plain C++20 with no GL. It converts what the ring returns (RGBA8, BGRA8, NV12
BT.709 limited range) and hands the newest frame to a consumer thread through a lock-free triple
buffer. A host that can use the texture itself (OBS, Spout, Syphon) renders into its own FBO and
uses none of this.

### 3. Transport sync is in the engine's beat clock

`projectm_set_rhythm_transport()` locks `RhythmAnalyzer`'s clock to a host play head: tempo, song
position in beats, bar start, beats per bar, playing. Beat index, beat phase and bar phase are the
host's. A beat is reported once when the position crosses an integer, including beat 0 at the end
of a count-in. A jump backwards, or more than a beat ahead, moves the clock without a beat event,
so scrubbing and loop points do not fire spurious beats or switch presets. Everything built on
the clock follows: `pm_*` preset variables, beat-locked switching, transitions in beats. A tempo
hint is ignored while a transport is set. Clearing the transport continues the audio clock from
where the transport left it. Bars may be 1 to 32 beats when a transport sets them. The audio
analysis stays at four.

The host kit's transport bridge carries the play head from the audio thread (a seqlock: lock-free,
real-time safe) to the render thread, extrapolated to the render time by at most one second. Its
clock is either the host kit's monotonic clock or the host's own time base, which an offline
renderer or a plugin with a sample counter uses.

### 4. Resampling is written in-tree

The issue suggested `r8brain-free` or an in-tree polyphase filter. The in-tree one is about 200
lines: Kaiser-windowed sinc (beta 8.6), 64 taps at the lower rate (stretched by the ratio when
downsampling), 512 linearly interpolated phases, unity DC gain per phase, no allocation after
construction, and no delay to compensate (output time 0 is input time 0). Measured from 8 to 192
kHz into 44.1 kHz: a 1 kHz sine at 91–137 dB SNR, a 15 kHz sine at 97 dB, and content above the
output's Nyquist frequency at −90 dB or lower. That is better than the 8-bit-ish waveform and
512-bin spectrum the engine reads. A dependency would add a license line and a vendoring decision
and buy nothing measurable here. If a future consumer needs better (an audio-quality pass-through,
which a visualizer does not have), r8brain-free (MIT) is the replacement.

### 5. Threading contract

- An instance belongs to one thread at a time: the thread whose GL context is current when
  `projectm_create()` and every later call run. Which thread that is does not matter. It does not
  have to be the thread that loaded the library or a thread created by any particular API.
  Instances on different threads with different contexts run in parallel and render exactly what
  they render alone.
- `HostKitThreading.TwoHostsOnTwoThreadsRenderWhatTheyRenderAlone` tests that. Each worker thread
  creates, drives and destroys an instance, an audio adapter, an output and a transport. Both run
  at once and are compared, hash by hash, with serial runs.
  `EngineParallelRenderTest.TwoSeededEnginesInParallelThreadsAreDeterministic` does the same for
  the engine alone.
- Host-kit objects are independent of instances. Push and publish are for one producer thread
  (the audio thread) and are lock-free and allocation-free. Feed, pump and apply are for the
  render thread. Take is for one consumer thread. `HOST_KIT.md` has the table.
- Plugins run on host-owned GUI and render threads. A plugin must make its context current before
  every engine call, on whatever thread the host gives it. Nothing in the engine caches "the"
  render thread.

### 6. Licenses

The engine is LGPL-2.1-only. Nothing LGPL code links may impose a stronger license, so GPL and
proprietary code only ever sits on the integration side of the boundary.

| Dependency | License | Used by | Notes |
|---|---|---|---|
| libprojectM, host kit | LGPL-2.1-only | everything | The host kit is LGPL like the engine and has no third-party dependencies |
| cgltf (`vendor/cgltf`) | MIT | libprojectM: the `[pm_ext]` mesh layers (#417) | Single header, compiled in. `vendor/cgltf/LICENSE` |
| libobs / obs-plugintemplate | GPL-2.0-or-later | `integrations/obs-projectm` | A plugin linking libobs is GPL-2.0+. Its directory carries its own `LICENSE`. GPL-2.0+ may link LGPL-2.1 |
| CLAP SDK | MIT | `integrations/clap-projectm` | Header-only |
| `free-audio/clap-wrapper` | MIT | VST3/AU from the CLAP plugin | |
| VST3 SDK | MIT since 3.8 (Oct 2025) | clap-wrapper's VST3 target | Checked 2026-12. 3.7.x and earlier were proprietary or GPLv3 only, so pin ≥ 3.8. The "VST" name and logo follow Steinberg's trademark rules separately |
| Apple AudioUnit SDK | Apache-2.0 | clap-wrapper's AUv2 target | |
| pugl | ISC | the CLAP plugin's GL window | |
| Spout2 | BSD-2-Clause | host-kit Spout sender (Windows) | |
| Syphon framework | BSD-2-Clause | host-kit Syphon sender (macOS) | |
| PipeWire (`libpipewire`) | MIT | host-kit PipeWire video node (Linux) | Found with `pkg-config` |
| NDI SDK | proprietary (headers MIT, runtime under NDI's EULA) | host-kit NDI sender | **Never vendored, fetched or required.** `ENABLE_HOST_KIT_NDI=OFF` by default, found with `find_package`, runtime loaded dynamically (as NDI recommends) so no binary we ship links it |
| SDL3 | zlib | `src/player` | |
| Dear ImGui (docking) | MIT | `src/player` | |
| r8brain-free | MIT | not used | The in-tree resampler (section 4) |

Third-party code for integrations is fetched at configure time (`FetchContent`, pinned to a commit
or release hash) or found with `find_package`. It never goes into `vendor/`, which stays the
engine's.

### 7. Support matrix

| Component | Linux | Windows | macOS | CI |
|---|---|---|---|---|
| `frame_readback.h`, rhythm transport | ✔ | ✔ | ✔ | GPU tests on Linux (Mesa llvmpipe). They build and skip elsewhere |
| `projectm-host-kit` | ✔ | ✔ | ✔ | Built and tested on all three (`build_{linux,windows,osx}.yml`). GPU tests run on Linux only |
| Installed-package consumer (`integrations/host-kit-smoke`) | ✔ | planned | planned | `build_linux.yml` |
| OBS source | GL path (FBO, no copy) | D3D11 renderer: CPU path through `projectm_host_output` + `obs_source_output_video()`, then `WGL_NV_DX_interop2` for no copy | GL path. Metal renderer: CPU path | planned: OBS 31 SDK, three OSes |
| CLAP (+VST3/AU via clap-wrapper) | ✔ | ✔ | ✔ (AU) | planned: `clap-validator` |
| Spout2 | – | ✔ | – | planned: sender smoke test |
| Syphon | – | – | ✔ | planned: sender smoke test |
| PipeWire video node | ✔ | – | – | planned |
| NDI | ✔ | ✔ | ✔ | never in CI (proprietary SDK) |
| Native player | ✔ | ✔ | best effort | planned: CPack artifacts for Linux and Windows |

The OBS row records a constraint the issue did not mention. OBS on Windows renders with Direct3D 11
by default, and the engine is GL. "Render into OBS's own graphics context" holds only where OBS
runs GL. On D3D11 the source renders on its own GL context and either goes through the CPU (the
host kit's NV12 or BGRA output) or shares a texture with `WGL_NV_DX_interop2`. The plugin picks at
runtime from `gs_get_device_type()`.

### 8. `sdl-test-ui`

It stays a developer tool, unchanged, until the native player covers its role. That role is to
open a preset directory, cycle presets and show the default framebuffer with the canvas's
attributes (`docs/EMSCRIPTEN.md`, "The SDL test UI's framebuffer"). The change that adds the
player to CPack deletes `src/sdl-test-ui/` and moves those framebuffer switches to the player.

## What each next piece builds on

1. **OBS source** (`integrations/obs-projectm`, GPL-2.0+). `obs_source_add_audio_capture_callback`
   feeds `projectm_host_audio_push_planar()` (OBS audio is planar float). `video_render` applies
   the transport bridge, feeds, and renders into a `gs_texrender` on the GL renderer, or into its
   own context plus the host-kit output on D3D11. Playlists come from `libprojectM::playlist`. The
   flash limiter (`projectm_set_flash_limit_enabled`) is **on by default** and a property can turn
   it off. Hotkeys handle next, previous and lock, and an `obs-websocket` vendor request switches
   presets. Acceptance: a frame-hash test against `projectm-render` over the same audio.
2. **CLAP plugin** (`integrations/clap-projectm`, MIT/LGPL). The audio thread does
   `push_interleaved()` and `transport_publish()` from `clap_event_transport` (`tempo`,
   `song_pos_beats`, `bar_start`, `tsig_num`), timestamped with the block's sample position. The
   GUI timer applies, feeds and renders into the pugl window. Parameters map to `projectm_eval_set`
   (q1..q8). MIDI notes and CC switch presets. Acceptance: beats at a fixed tempo match
   `RhythmTransportDrivesTheBeatGrid`'s grid, and `clap-validator` passes.
3. **Video outputs** (host kit, each optional: `ENABLE_HOST_KIT_SPOUT`, `_SYPHON`, `_PIPEWIRE`,
   `_NDI`). Spout and Syphon take the FBO's texture directly, with no readback. PipeWire and NDI
   take `projectm_host_output` frames (NV12 or BGRA).
4. **Native player** (`src/player`, SDL3 + Dear ImGui). Includes a preset browser, playlist, audio
   device picker with WASAPI loopback on Windows, a per-frame variable inspector and the
   `projectm_perf.h` HUD. It uses the same host-kit outputs.

## Acceptance (from the issue) and where it stands

- [x] ADR 0003: placement, licenses per dependency, support matrix (this document).
- [x] `projectm-host-kit` C API with tests: readback ring without stalls, fence-gated
  (`FrameReadbackTest.*`, `HostKitGpuTest.Output*`); resampler accuracy (`HostKitAudio.Resampler*`);
  two instances on two threads (`HostKitThreading.*`).
- [ ] OBS source: three OSes, renders from OBS audio, frame-hash test.
- [ ] CLAP plugin: `clap-validator`, transport-synced beats match the offline grid. The engine half
  is `FrameReadbackTest.RhythmTransportDrivesTheBeatGrid`.
- [ ] Spout and Syphon sender smoke tests, PipeWire node.
- [ ] Native player as a CPack artifact for Linux and Windows.
