# Graphics benchmark & golden-image harness

Reproducible frames for the projectM WASM renderer, and a frame-budget record
that can say whether a change made things slower.

Companion to [`GRAPHICS_PERF_RECOVERY_PLAN.md`](GRAPHICS_PERF_RECOVERY_PLAN.md),
which tracks [#174](https://github.com/ford442/Project-M/issues/174). That plan's
standing caveat was that **no sub-issue had a measured before/after** — every
finding in it was reached by reading and writing the tree. This is the machinery
for changing that.

---

## Why this exists

Two open projects — [#227](https://github.com/ford442/Project-M/issues/227)
(GPU per-pixel eval on WebGL2, then a WGSL emitter, WebGPU last; see
[`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md)) and
[#229](https://github.com/ford442/Project-M/issues/229)
(Milkdrop 2 multi-pass shaders) — are both *"change how a frame is produced and
keep it looking the same"*. Without a golden-image gate the only regression
detector is somebody noticing a preset looks off, weeks later. And the rest of
#174's backlog is blocked on being able to measure at all. Phase 1 of #227
has since landed, and it verifies parity with two headless suites of its own
(`PerPixelGlslLoweringTest`, `PerPixelGpuRenderTest`) rather than through this
harness — the warp mesh is a feedback system, so comparing a long frame sequence
pixel-wise diverges on chaotic presets for reasons that are not regressions. It
still owes this harness the frame-time half of its acceptance.

---

## The hard part: making a frame reproducible

A Milkdrop frame is a function of **(preset, audio history, frame index, RNG,
time)**. All five have to be pinned, or a golden image is a photograph of one
run rather than a description of the renderer.

| Input | How it is pinned | Where |
|---|---|---|
| Preset | One preset per page load, written into MEMFS. | `deterministic_capture.html` |
| Audio | `generateDeterministicBlock(frameIndex)` — every sample a pure function of its absolute index — one block per rendered frame, through the WASM PCM ring. | `html/projectm-synthetic-audio.js` |
| Frame index | The RAF main loop is **paused**; the harness calls `render_frame()` itself, once per audio block. | `set_render_loop_paused()` |
| RNG | `set_deterministic_seed()` before `init()`: every engine created afterwards gets its own stream from that seed (`projectm_create_seeded()`), so the process default is left alone. One engine only: `pm_set_host_deterministic_seed(host, ...)`. | `src/wasm/WasmDeterminism.cpp`, `src/libprojectM/EngineContext.cpp` |
| Time | Virtual clock: frame N happens at exactly N/fps, pushed into the engine via `projectm_set_frame_time()`. | `src/wasm/WasmDeterminism.cpp` |

Three of those deserve their reasoning spelled out, because each replaced
something that looked like it already worked.

**Audio was the one that had to be fixed first.** Before the SAB PCM ring
([#235](https://github.com/ford442/Project-M/issues/235)) landed, audio reached
the engine sampled per animation frame, so how much audio a frame had seen was a
function of how the machine scheduled the browser. You cannot golden-image a
renderer whose input varies with frame timing. The ring made ingest frame-exact;
this harness supplies a schedule that is a pure function of the frame index, so
"the audio history behind frame 300" is now a fixed thing.

**Frames are pumped, not animated.** `start_render()` registers an Emscripten
main loop driven by `requestAnimationFrame`. Under RAF, "frame 300" is a
different amount of accumulated feedback on every run and every machine — and
the Milkdrop feedback buffer accumulates, so that difference is permanent, not
transient. The capture pauses the loop straight after `start_render()` and drives
`render_frame()` directly.

**RNG seeds do not depend on call ordering.** `RandomSeed::Get(domain)` is a pure
function of (host seed, call-site name). The obvious alternative — one global
generator handing out successive values — makes every seed depend on how many
draws happened before it, so adding a log line or a lazily-constructed object
silently reshuffles the whole set and invalidates every golden. The cost is that
two objects in the same domain (the two `PresetState`s alive during a crossfade)
draw the same values; for a harness rendering one preset per page that is the
behaviour you want.

### What is *not* pinned

- **The GPU.** Same inputs on two drivers still differ in low bits. That is why
  the golden comparison is perceptual (below) and why goldens are produced by one
  known rasterizer.
- **libc `rand()`.** `MilkdropShader`'s per-frame `rand_frame` uniform draws from
  it. `projectm_set_deterministic_seed()` calls `srand()`, which pins the stream,
  but a single global sequence only reproduces when the sequence of draws from it
  is identical. True for a deterministic single-engine frame schedule; not true
  if two engines render interleaved in one process.
- **OpenMP thread count.** `MilkdropNoise` seeds per thread index, so the noise
  textures are reproducible for a fixed thread count and change if the pool size
  changes. Pin threads when regenerating goldens.

---

## Two gates, two runners

Getting this backwards produces a perf gate that flaps and gets disabled within a
month, so it is worth being explicit:

| | Golden images | Frame budget |
|---|---|---|
| Question | Did the picture change? | Did it get slower? |
| Runner | Hosted, software GL (ANGLE/SwiftShader) | Real GPU (self-hosted or nightly) |
| Runs | Every PR, blocking | Nightly / on demand |
| Why | SwiftShader is deterministic and free. Its **timings are meaningless**. | Only real GL produces numbers worth comparing. |
| Workflow | `build_emscripten.yml` (where the WASM bundle already exists) | `graphics_perf_bench.yml` |

`compareBenchmarks()` enforces the split in code, not just in documentation: a
record marked `softwareGl`, or a comparison across two different runners, is
reported and **never gates**.

---

## Running it

Everything below assumes an Emscripten build has produced a smoke bundle:

```bash
emcmake cmake -S . -B cmake-build -DCMAKE_INSTALL_PREFIX="$PWD/install"
emmake cmake --build cmake-build --parallel
(cd cmake-build && emmake make install)
INSTALL_DIR="$PWD/install" OUT_DIR="$PWD/cmake-build/wasm-smoke" \
  scripts/build_wasm_smoke_wrapper.sh
```

### Harness unit tests (no browser, no toolchain)

```bash
scripts/test_graphics_harness.sh
```

Covers PNG round-tripping, the perceptual diff and its tolerances, the
frame-budget percentiles and the regression gate, and the deterministic audio
schedule. These decide whether a PR goes red, so they are tested like production
code.

### Determinism self-check — run this before trusting anything else

```bash
node tests/wasm-smoke/golden_images.mjs \
  --module cmake-build/wasm-smoke/projectm-v.030-thread.js --self-check
```

Captures every preset twice in one browser and requires **byte-identical**
output. Not a tolerance — zero differing pixels. If this fails, some frame input
is still unpinned and every golden comparison is noise.

### Golden images

```bash
# Compare against the committed goldens (this is the gate)
node tests/wasm-smoke/golden_images.mjs --module cmake-build/wasm-smoke/projectm-v.030-thread.js

# Regenerate them (review the PNGs before committing — --update accepts whatever rendered)
node tests/wasm-smoke/golden_images.mjs --module ... --update

# One preset, on the machine's real GL, for a local look
node tests/wasm-smoke/golden_images.mjs --module ... --gpu --preset presets/tests/110-per_pixel.milk
```

Failures write a `golden | actual | diff` triptych to `benchmark-results/golden/`
and CI uploads it as an artifact. Reviewing a visualizer change without seeing
the pixels is guesswork.

`PROJECTM_CHROMIUM_EXECUTABLE` overrides the browser binary, for environments
that ship a Chromium other than the one Playwright pins.

### Frame budget

```bash
node scripts/benchmark_presets_wasm.mjs cmake-build/wasm-smoke/projectm-v.030-thread.js \
  --audio-load --out benchmark-results/preset-benchmark.json
node scripts/record_frame_budget.mjs --input benchmark-results/preset-benchmark.json --runner my-gpu-box
node scripts/compare_benchmark_results.mjs \
  --base benchmark-results/<base-sha>.json --head benchmark-results/<head-sha>.json
```

`record_frame_budget.mjs` projects the benchmark page's rich output onto the
narrow, stable shape the gate reads, keyed by commit, so `benchmark-results/`
accumulates one record per commit.

### Hardware baseline

No number in `docs/GRAPHICS_PERF_RECOVERY_PLAN.md` has been measured on a real
GPU yet, and every committed record so far is `softwareGl: true`. Until a
hardware record is on `main`, nothing here supports a "60 FPS recovered" claim.

**Preset set.** `presets/benchmark_hardware.json` — one preset per render shape
the graphics work changes, so an A/B is not decided by which presets happened to
be sampled:

| Category | Preset | What it isolates |
|---|---|---|
| `baseline` | `presets/tests/000-empty.milk` | fixed per-frame cost |
| `no-composite` | `presets/tests/110-per_pixel.milk` | old-school preset: two Y-flips (pre-composite + third flip) |
| `custom-warp` | `presets/custom/milk012.milk` | custom warp shader: pre-warp flip + pre-composite flip |
| `blur3` | `presets/tests/280-compshader-blur3.milk` | full blur chain every frame, one flip |
| `dual-fbo-cut` | `milk012 → presets/custom/milk015.milk`, `mode: "crossfade"` | only frames rendered mid-blend: both presets into the Dual-FBO pair + the compositor |

The flip counts per shape are pinned by `tests/libprojectM/PerfGpuStageTest.cpp`.
The crossfade entry samples soft cuts from the previous entry, back and forth,
counting a frame only if `transition_is_active()` when it was reported.

**What a record carries** besides `frameMs`/`gpuMs`: `gpuStagesMs` — p50/p95 per
GPU stage (`warp`, `blur`, `shapes`, `copy`, `composite`, `present`, `other`;
one `TIME_ELAPSED` query each, so they sum to `gpuMs`) — and the CPU
`perPixelEvalMs`, which is what the Y-flip copies are weighed against.
`compare_benchmark_results.mjs` prints `formatGpuStageTable()` under the p95
gate table; it is informational and never gates.

**Running it.**

- *CI*: `graphics_perf_bench.yml`, nightly and on dispatch, on a runner labelled
  `[self-hosted, gpu]`. It uploads the record as an artifact; it does not commit.
- *Manually*, on any machine with a GPU and Chrome (headed, so the browser uses the
  real GPU — check the `gpu` field of the record and `softwareGl: false`):

  ```bash
  PROJECTM_BENCH_MANIFEST=presets/benchmark_hardware.json \
    node scripts/benchmark_presets_wasm.mjs cmake-build/wasm-smoke/projectm-v.030-thread.js \
    --headed --out benchmark-results/preset-benchmark.json
  node scripts/record_frame_budget.mjs --input benchmark-results/preset-benchmark.json \
    --runner "<stable machine name>"
  node --input-type=module -e "import { readFileSync } from 'node:fs';
    import { formatGpuStageTable } from './tests/wasm-smoke/lib/frame-budget.mjs';
    console.log(formatGpuStageTable(JSON.parse(readFileSync('benchmark-results/'
      + process.argv[1] + '.json', 'utf8'))));" "$(git rev-parse HEAD)"
  ```

  (`PROJECTM_CHROMIUM_EXECUTABLE=/path/to/chrome` uses an installed Chrome
  instead of Playwright's Chromium.)

**Committing it.** Commit `benchmark-results/<sha>.json` for a commit on `main`
(from the CI artifact or a manual run). The gate only ever compares records from
the same `runner`, so keep the runner name stable per machine. A record with no
`gpuStagesMs` came from a browser without `EXT_disjoint_timer_query_webgl2`
(Safari, most mobile). It cannot answer the Y-flip question, so
`compare_benchmark_results.mjs` refuses it as `--base` (exit 2), and likewise a
hardware record missing `gpuStagesMs.copy` or `perPixelEvalMs` on any preset. As
`--head` it is still compared, with a note that it cannot become the next base.
The full capture procedure is
[GRAPHICS_PERF_RECOVERY_PLAN.md "Hardware capture contract"](GRAPHICS_PERF_RECOVERY_PLAN.md#hardware-capture-contract).

### The benchmark page

`html/projectm-benchmark.html` (deployed next to `projectm-core.html`) measures the device it is
opened on, with no runner, no toolchain and no upload. It is how real-GPU numbers get into this
repo while there is no self-hosted GPU runner.

**What it runs.** Five presets from `presets/custom`, one per kind of load (`BENCHMARK_PRESETS` in
`html/projectm-benchmark-suite.js`):

| Category | Preset |
|---|---|
| `light` | `milk008.milk` (no shaders, no per-pixel code) |
| `per-pixel` | `milk011.milk` (per-pixel equations, warp and composite shaders, blur) |
| `shader` | `milk001_variant.milk` (a long composite shader) |
| `particles` | `shader_swarm_confetti.milk` (`[pm_ext]` particles) |
| `raymarch` | `orbital_rave_gyroid.milk` (`[pm_ext]` raymarch pass) |

over {WebGL 2, WebGPU} x {8-bit, 16-bit feedback} x {1080p, 1440p, 4K}: 12 groups, 60 runs. A full
run takes about ten minutes; "Quick run" samples 200 frames per preset instead of 600.

**How.** Each group is one engine (`ProjectMContext`) on a fresh page: the page reloads itself
between groups and keeps its progress in `sessionStorage`, so a lost device or a crashed tab costs
one group (a group that takes the page down twice is skipped, with the reason in the record). The
canvas has the group's size in device pixels whatever the screen is (`devicePixelRatio: 1`, scaled
down on screen with a CSS transform, which changes what is shown and not what is drawn). The
governor is off, the mesh is 80x60, rendering is on the main thread, and the engine hears the same
synthetic audio in every run (`generateDeterministicBlock()`). A preset is loaded with a hard cut;
sampling starts after the warm-up frames, at least a second, and never while its shaders still link.
Frames of a hidden tab are thrown away and the preset starts over.

**What a run records**: `frameMs` (the engine's CPU time per frame), `intervalMs` (time between two
frames on the page, which is what the eye sees), each with p50/p95/p99; `droppedFrames` and
`droppedShare` (intervals over 25 ms, one and a half frames at 60 Hz, whatever the display's rate);
`gpuMs` and `gpuStagesMs` where the browser times the GPU (`EXT_disjoint_timer_query_webgl2` on
WebGL 2, `timestamp-query` on WebGPU); `perPixelEvalMs` and which path ran it. The record is a
`projectm.frame-budget/1` whose `presets` are the runs, keyed `<file> @ <backend> <size> <bits>-bit`.

**What it says about the device**: a class (`integrated`, `discrete`, `apple`, `mobile`,
`software`), a vendor, WebGPU's adapter architecture, the operating system family, the browser
family and major version, the core count, the display's frame rate and the screen size. The
renderer string and the user agent are read to derive these and are not stored. `softwareGl` is
true when the browser draws without a GPU.

**Reading the numbers.**

- Frame intervals are rounded to the display's refresh. Two backends that both keep up show the
  same interval; compare them on `frameMs` + `gpuMs`.
- Chrome rounds WebGPU timestamps to 100 microseconds, so one frame's `gpuMs` is coarse. The
  summaries average hundreds of frames.
- WebGPU's `gpuMs` covers render passes only (timestamps are written at the start and end of a
  pass, nowhere else): copies between passes are not in it. WebGL 2's timer brackets every command.
  A small WebGPU advantage in `gpuMs` can be that difference.
- Without GPU times on both backends, only CPU time can be compared, and a backend that moved work
  to the GPU looks cheaper than it is. `compare_frame_budget.mjs` says how many runs that affects.

**Comparing records.**

```bash
node scripts/compare_frame_budget.mjs a.json b.json     # two devices, run by run, and each one's backends
node scripts/compare_frame_budget.mjs a.json            # one device: WebGPU against WebGL 2
```

It describes and never gates (exit 0; 2 for a file that is not a benchmark-page record): two
machines' numbers are not a regression test. `compare_benchmark_results.mjs` stays the gate for
base and head on one runner.

**Optimise for this device.** The results page offers to store what the record supports, in this
browser's `localStorage`, under the storage keys of `?gpu=`, `?maxDpr=` and `?meshQuality=`
(`recommendSettings()`): the backend that kept its frame rate in more 8-bit runs (between equals,
WebGPU only when its frames cost at least 10 % less CPU + GPU time and both were timed); a
`devicePixelRatio` cap from the largest canvas every preset held; and the governor's starting tier
(1 when not even 1080p held, by way of the mesh size the governor starts from). The URL parameters
still override the stored values, and "Forget stored settings" removes them.

**Committing a record.** Download it and commit it as
`benchmark-results/devices/<class>-<vendor>-<yyyy-mm-dd>.json` (the name the page suggests). Do not
commit a `softwareGl: true` record there. **There are none yet**: this change adds the page; the
records have to come from people's machines. The questions waiting for them are in
`benchmark-results/devices/README.md`.

Tests: `tests/web/projectm-benchmark-suite.test.mjs` and `projectm-benchmark-page.test.mjs`
(bookkeeping and the page without an engine), `tests/graphics-harness/frame-budget-matrix.test.mjs`
(the reader), and `tests/wasm-smoke/benchmark_page.mjs`, which runs the page end to end in Chromium
on both backends in `build_emscripten.yml`.

---

## How the comparison decides

**Golden images** — two numbers, failing different regressions:

- `ssim` (structural similarity) catches *the picture changed*: a flip, a shifted
  mesh, a dropped blur pass, a preset that stopped reacting. Insensitive to
  uniform small shifts in level.
- `differingFraction` (share of pixels off by more than `pixelThreshold` on any
  channel) catches localized damage that a whole-image SSIM average dilutes.

Both must pass. Tolerances live in `tests/wasm-smoke/golden/manifest.json`. Byte
equality is deliberately **not** the cross-machine gate — a byte-exact gate on a
visualizer goes red on its first driver bump and is switched off a week later.
It *is* the same-machine determinism gate, where it is exactly right.

**Frame budget** — relative, one-sided, on p95:

- Fails when p95 rises more than `--max-regression-pct` (default 15%) against the
  base run **on the same runner**.
- A delta under `--min-absolute-delta-ms` (default 0.5 ms) is called unchanged
  whatever the percentage: 0.30 → 0.36 ms is +20% and means nothing.
- p95, not mean (the mean hides the stalls that make a visualizer look broken)
  and not p99 (on a few hundred frames that is one sample).
- Never an absolute target. CI runners are too noisy; an absolute gate is red on
  arrival.

---

## Acceptance criteria, and where each is checked

| Criterion | Where | Measured |
|---|---|---|
| Two consecutive runs on an unchanged commit produce byte-identical captures under software GL | `--self-check`, blocking in `build_emscripten.yml` | Yes — all 13 presets, both frames, 0 differing pixels |
| A deliberately introduced one-pixel Y-flip in `CopyTexture` fails the gate | Property tested directly in `tests/graphics-harness/image-diff.test.mjs` ("a one-pixel horizontal shift", "a vertical flip"); end to end by the golden gate | Yes — a one-pixel Y offset in `TryBlit()`'s destination rectangle failed 22 of 26 checks (exit 1); a clean rebuild then matched every golden at ssim 1.00000 |
| `benchmark-results/` accumulates per-commit JSON | `scripts/record_frame_budget.mjs`, run nightly | Plumbing exercised on software GL; a *gateable* baseline still needs a GPU runner |
| A PR regressing p95 by >15% is red, with a table showing which presets moved | `scripts/compare_benchmark_results.mjs`, tested in `frame-budget.test.mjs` | Unit-tested; not yet exercised against two real GPU records |

The four checks that survived the injected Y-offset were the sparsest presets
(a thin waveform on black) at frame 300, where a one-pixel shift moves less than
0.2% of the pixels. Nothing about the gate is wrong there — it is the honest
sensitivity floor of a perceptual comparison on a near-empty frame, and it is
the reason the manifest pairs SSIM with a differing-pixel fraction instead of
trusting either alone.

---

## The goldens

`tests/wasm-smoke/golden/images/` holds 26 PNGs — 13 presets at frames 60 and
300 — captured on ANGLE/SwiftShader from an Emscripten build of this tree. The
CI step gates against them; it only falls back to uploading a candidate set as
the `golden-images-bootstrap` artifact when that directory is empty.

Regenerate on the same runner kind that produced the originals (software GL),
and re-review whenever a change legitimately alters output — `--update` accepts
whatever rendered, including a regression.

### What the first capture cost

The determinism claims above were written against the code; capturing the set
found four things that reading could not, all of which produced a
plausible-looking image rather than an error:

1. **The preset never loaded.** `load_preset_file()` returns with the load only
   started. At the time it yielded to the browser (`emscripten_sleep(0)`, under
   ASYNCIFY); today it queues the load on the host's prepare thread and the
   preset is activated from a zero-delay timer. Either way, the settle loop
   pumped frames synchronously and never let the load finish, so every capture
   died at "Preset not ready after 30 settle frames". The page now waits for
   the load to complete — in event-loop turns, rendering nothing, so the settle
   count stays fixed.
2. **No audio reached the engine.** The host-side ring writer reads
   `Module.HEAPF32.buffer`, and `HEAPF32` was not in `EXPORTED_RUNTIME_METHODS`;
   `readPcmRingDescriptor()` returned null, the direct fallback needed the same
   view, and `feedPcmToModule()` silently dropped every block. Since
   [#235](https://github.com/ford442/Project-M/issues/235) made the ring the only
   ingest, that view is part of the host API. The capture page now asserts one
   fed block per rendered frame rather than trusting the wiring.
3. **The engine's clock was still real at preset-load time.** `TimeKeeper` only
   adopts the virtual clock inside `RenderFrame()`, and `StartPreset()` stamps
   the *current* `m_currentTime` as the preset's start. Loading before any frame
   had run therefore anchored `time` (and the transition's progress) to however
   long shader compilation took — the single largest source of run-to-run
   divergence, and invisible until audio was flowing to make the renderer react.
   The page pumps one priming frame before the load, then restarts the count.
4. **Every capture was a picture of a crossfade.** The default (soft) cut left a
   transition running through the capture frames, so each golden showed the
   default preset blending into the subject. The page loads with a hard cut;
   `load_preset_file_hard` had to be added to the exported API to allow it.

With those four fixed, all 13 presets are byte-identical across two runs.

---

## Files

| Path | What |
|---|---|
| `tests/wasm-smoke/deterministic_capture.html` | The reproducible-frame capture page |
| `tests/wasm-smoke/golden_images.mjs` | Golden gate runner (`--self-check`, `--update`, `--gpu`) |
| `tests/wasm-smoke/golden/manifest.json` | Preset set, capture frames, tolerances |
| `tests/wasm-smoke/lib/png.mjs` | Dependency-free PNG read/write |
| `tests/wasm-smoke/lib/image-diff.mjs` | SSIM + per-pixel diff, tolerance policy, triptychs |
| `tests/wasm-smoke/lib/frame-budget.mjs` | Percentiles, the regression gate, the Markdown tables (p95 gate, per-stage GPU) |
| `presets/benchmark_hardware.json` | The hardware baseline's preset set, one per render shape |
| `tests/wasm-smoke/lib/harness-runtime.mjs` | Static server (COOP/COEP), Chromium launch modes |
| `scripts/record_frame_budget.mjs` | Benchmark run → per-commit record |
| `scripts/compare_benchmark_results.mjs` | Base vs head → table + exit code |
| `html/projectm-benchmark.html`, `html/projectm-benchmark.js` | The benchmark page: one engine per group, reload between groups |
| `html/projectm-benchmark-suite.js` | Its matrix, progress, record, device class and recommendation |
| `tests/wasm-smoke/lib/frame-budget-matrix.mjs` | Reading benchmark-page records: pairing runs, WebGPU against WebGL 2 |
| `scripts/compare_frame_budget.mjs` | Two devices' records (or one) → tables; never gates |
| `tests/wasm-smoke/benchmark_page.mjs` | The page end to end in Chromium |
| `benchmark-results/devices/` | Records from real devices (none yet) |
| `scripts/test_graphics_harness.sh` | Harness unit tests + manifest validation |
| `src/libprojectM/RandomSeed.{hpp,cpp}` | Process-global RNG seed policy |
| `src/wasm/WasmDeterminism.cpp` | Virtual clock, seed switch, main-loop pause |
