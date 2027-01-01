# Upstream sync (projectM-visualizer/projectm)

This fork (`ford442/Project-M`) tracks **[projectM-visualizer/projectm](https://github.com/projectM-visualizer/projectm)** for
library fixes, Milkdrop compatibility, rendering, audio, and WASM work — while keeping
significant custom additions (B3HD demo, AI preset pipeline, OpenMP/SIMD, experimental
integrations).

Tracked in issue [#116](https://github.com/ford442/Project-M/issues/116) (Preset Modernization M3).

## Branch layout

| Branch | Role |
|--------|------|
| **`main`** | Fork development. Cherry-pick selected upstream fixes here. Do **not** merge `master` into `main`, rebase `main` onto `master`, or use GitHub “Sync fork” on `main`. |
| **`master`** | Read-only mirror of `projectM-visualizer/projectm` `master`. Refresh it to see the next upstream changes. Do **not** commit on it. |

### Refresh the upstream mirror

```bash
./scripts/sync_upstream_master.sh
```

Equivalent:

```bash
git fetch upstream
git push origin upstream/master:master
```

`upstream` is the parent repo (`projectM-visualizer/projectm`). Its push URL is set to `DISABLE` so a stray `git push upstream` cannot overwrite the original.

To inspect what upstream gained since the last fork review (still compared against **`main`**, not merged):

```bash
git log --oneline main..master
./scripts/upstream_sync_check.sh
```

Then cherry-pick onto a branch off `main` as usual. Never fast-forward `main` to `master`.

## Cadence

| Trigger | Action |
|---------|--------|
| **Every ~5 weeks** | Run `scripts/upstream_sync_check.sh` (GitHub Action fires on the 1st of each month) |
| **Upstream release** (`v4.x.x` tag) | Run check within a week; read release notes |
| **Before large fork refactors** | Re-run check to avoid duplicating upstream fixes |

Target review time: **30–60 minutes**. Only deep-merge when a backport is approved.

## Quick start

```bash
# One-shot report (stdout)
./scripts/upstream_sync_check.sh

# Markdown report (paste into issue #116 or a PR)
./scripts/upstream_sync_check.sh --markdown

# Exit non-zero if upstream has commits since merge-base (optional CI gate)
./scripts/upstream_sync_check.sh --check
```

The check script works **without** configuring `upstream` — it fetches to `refs/remotes/upstream-sync/master`. If the remote is missing, `scripts/sync_upstream_master.sh` adds it as read-only.

## Review checklist

For each sync period, scan upstream for:

### 1. Milkdrop compatibility
- [ ] `MilkdropPreset/` parser, equation evaluator glue, shader transpiler
- [ ] `vendor/hlslparser`, `vendor/projectm-eval` submodule bumps (the latter is the fork's own repo, see [projectm-eval fork](#projectm-eval-fork))
- [ ] Preset compat / regression tests in `presets/tests/`

### 2. Shader / rendering
- [ ] `Renderer/`, FBO lifecycle, transitions, blur, sRGB/HDR paths
- [ ] GLES vs GL parity (fork uses GLES3 in WASM)

### 3. Audio / beat detection
- [ ] `Audio/PCM.cpp`, `Loudness.cpp`, `MilkdropFFT.cpp`, `WaveformAligner.cpp`
- [ ] C API: `projectm_set_beat_sensitivity`, PCM add functions

### 4. WASM / Emscripten
- [ ] Upstream `ENABLE_EMSCRIPTEN` / `projectM_emscripten` if added
- [ ] Compare with fork-only `projectM_emscripten.cpp`, `scripts/wasm_link_common.inc.sh`
- [ ] **Do not** blindly replace fork WASM glue — merge surgically

### 5. Preset authoring / equations
- [ ] New evaluator builtins, `projectm-eval` releases (merge them into the fork's `context-rng` branch, see [projectm-eval fork](#projectm-eval-fork))
- [ ] Documentation in `docs/` on preset format

### 6. CI / packaging
- [ ] CMake options, vcpkg baseline — low priority unless blocking security

Record findings in the **Backport log** (below) and open a fork PR per accepted change.

## Backport workflow

1. Run `upstream_sync_check.sh --markdown` → save output.
2. For each candidate commit: `git cherry-pick <sha>` on a branch **or** manual port if paths diverged.
3. Run fork verification:
   ```bash
   cmake --build cmake-build --config Debug --target projectM-unittest
   ctest --test-dir cmake-build -R PresetCompat --build-config Debug
   # WASM smoke if Emscripten-related:
   # scripts/build_wasm_smoke_wrapper.sh && node tests/wasm-smoke/run.mjs ...
   ```
4. Update the backport log with PR link and fork version.

Prefer **cherry-pick** for isolated fixes in `src/libprojectM/`. Avoid merging upstream `html/` or
`projectM_emscripten.cpp` wholesale.

## Deliberate divergences (do not “sync away”)

| Area | Fork behavior | Upstream |
|------|---------------|----------|
| **WASM host** | `projectM_emscripten.cpp`, `html/projectm-*.js`, dual-FBO transitions, perf HUD, quality governor | Minimal / different Emscripten entry |
| **Staged preset loading** | `projectM-4/preset_prepare.h` (`projectm_preset_prepare_*`, `projectm_load_prepared_preset`, `projectm_poll_pending_preset`), `PresetPrepareJob`, `MilkdropPreparedPreset`, speculative transpile in `MilkdropShader`, deferred link via `KHR_parallel_shader_compile`; `LoadPresetFile()` runs through the same job | Single synchronous `LoadPresetFile()` |
| **Live input** | `projectM-4/live_input.h`: live textures (`projectm_texture_slot_*`, `TextureManager` live slots, `IRenderDevice::WriteTexture`) and host per-frame variables (`projectm_eval_set/clear`, applied in `MilkdropPreset::PerFrameUpdate()`); see `docs/LIVE_INPUT.md` | Textures only from files or the load callback; no way to set preset variables from the host |
| **Expression evaluator** | `vendor/projectm-eval` is the fork `ford442/projectm-eval`, branch `context-rng`: upstream 1.0.7 plus a per-context `rand()` stream and `projectm_eval_context_seed_rand()`. See [projectm-eval fork](#projectm-eval-fork) | `projectM-visualizer/projectm-eval` (shared static `rand()` stream) |
| **Milkdrop+ (`[pm_ext]`)** | Audio textures, feedback buffers, raymarch pass, GPU particles and glTF mesh layers (#398, #417), and `vendor/cgltf` (MIT, v1.15, unmodified header; how to update it is in `vendor/cgltf/README.md`), which only the mesh layers use | Milkdrop keys only; no glTF code |
| **OpenMP + SIMD** | `ENABLE_OPENMP`, `cmake/EmscriptenOpenMP.cmake`, wasm `-msimd128`, parallel per-pixel / PCM | Typically off / not wasm-tuned |
| **Preset corpus** | `presets/custom/`, `presets/weeks/`, Signature Series, `docs/agents/grok/` | Upstream preset packs are separate repos |
| **Equation lines** | `PresetFileParser::JoinEquationLines()` adds the `;` that presets with one statement per line leave out, and joins lines only where the break is inside a token | Lines joined with nothing in between, like Milkdrop |
| **Demo UI** | B3HD panel, preset library, FLAC/MOD PCM bridge, `?audioTest=1`, featured pack | SDL test UI only in tree |
| **Experimental** | Depth Anything / Transformers.js / glTF hooks in `projectm.1ink`, `projectm_new.1ink` (not in slim `projectm-core.html`) | Not present |
| **AI authoring** | `scripts/audit_presets.mjs`, `kimi_*`, `toml_to_milk.mjs`, capture baselines | Not present |
| **Deployment** | `deploy.py`, COOP/COEP docs, custom CDN paths | N/A |
| **Remote / branches** | `origin` → `ford442/Project-M` (`main` = fork, `master` = upstream mirror) | `projectM-visualizer/projectm` (`master`) |

When upstream adds a feature the fork also wants (e.g. PCM thread safety), **port the fix** but keep
fork-specific surrounding code.

## projectm-eval fork

`vendor/projectm-eval` is **not** upstream's repository. `.gitmodules` points it at the fork:

```ini
[submodule "vendor/projectm-eval"]
	path = vendor/projectm-eval
	url = https://github.com/ford442/projectm-eval.git
	branch = context-rng
```

The pin is whatever `git ls-tree HEAD vendor/projectm-eval` says. At the time of writing
(2026-12-05) that is `8e330d1` ("Fix compile-error leak and saturate float-to-integer
conversions"), two commits on top of upstream projectm-eval 1.0.7 (`22fb0cf`, "Bump version to
1.0.7"): `6f87e32` ("Give each context its own rand() stream"), then the fuzzing fixes
(`docs/FUZZING.md` "Findings so far"). The `branch = context-rng`
line only tells `git submodule update --remote` which branch to follow; the commit recorded in
this repo is what is checked out. It landed in [#341](https://github.com/ford442/Project-M/pull/341).

**What the fork adds.** Upstream's `rand()` drew from one static Mersenne Twister shared by every
evaluator context, so contexts on different threads raced on it and one context's draws shifted
another's. In the fork the stream lives in the compile context, and there is a new C API,
`projectm_eval_context_seed_rand(ctx, seed)` (`projectm-eval/api/projectm-eval.h`). Unseeded
contexts start from Milkdrop's default seed (`0x4141f00d`); expression nodes built without a
context fall back to a process-wide stream. libprojectM calls it from
`src/libprojectM/MilkdropPreset/EvalRandom.hpp` (`SeedEvalRandom()`), so `rand()` in preset code
follows the engine's seed (`projectm_set_seed()`, see `EngineContext`) and engines do not disturb
each other. An installed (system or vcpkg) projectM-eval does not have the symbol; with one,
`SeedEvalRandom()` compiles to a no-op and `rand()` stays on the single process-wide stream. The
default `ENABLE_SYSTEM_PROJECTM_EVAL=ON` falls back to the vendored sources when nothing is installed.

The fork also fixes two fuzzing findings (`8e330d1`): a leak on the compile-error path of a function
call, and the float-to-integer conversions of `%`, `|`, `&`, `loop()` and memory indices, which are
now defined (saturating, NaN to 0) instead of undefined behavior. An installed upstream
projectM-eval still has the old behavior: `x % 1e308` and similar give the platform's result there.

**Re-syncing with upstream.** Merge upstream into the fork's branch, then bump the submodule here:

```bash
cd vendor/projectm-eval
git remote add upstream https://github.com/projectM-visualizer/projectm-eval.git   # once
git fetch upstream --tags
git checkout context-rng
git merge <upstream release tag or commit>   # keep projectm_eval_context_seed_rand() and its tests
# build and run projectm-eval's own tests, then publish the branch (needs push access to the fork):
git push origin context-rng
cd ../..
git add vendor/projectm-eval                  # records the new merge commit as the pin
```

Then verify the way an upstream bump is verified (see "Backport workflow"), with the vendored
evaluator: configure with `-DENABLE_SYSTEM_PROJECTM_EVAL=OFF`, run the full `ctest`, including
`PerPixelGlslLowering` and `PerPixelGpuRender`, which only run against vendored sources. Evaluator
semantics are mirrored in the GPU per-pixel path (the 1.0.7 epsilon change needed a matching
change there, see the 2026-10-08 log row), so read upstream's changes to operators and builtins,
not just whether it merges cleanly. Record the bump in the Backport log below.

**An old clone whose submodule still points at upstream.** A clone made before the move has
`submodule.vendor/projectm-eval.url` in its `.git/config` set to
`https://github.com/projectM-visualizer/projectm-eval.git`. The fork's commit cannot be fetched from
there, so the submodule stays on an upstream commit (or empty) and the build fails. Re-read the URL
from `.gitmodules` and fetch the pinned commit:

```bash
git submodule sync vendor/projectm-eval
git submodule update --init vendor/projectm-eval
git submodule status vendor/projectm-eval   # no leading '+' or '-'
```

`vendor/CMakeLists.txt` now checks this at configure time (only when no external projectM-Eval is
used). It stops with a `FATAL_ERROR` that prints the same `git submodule sync` /
`git submodule update --init` instruction when the vendored `projectm-eval.h` has no
`projectm_eval_context_seed_rand`, and with `git submodule update --init --recursive` when the
directory is empty. Without the check, a stale submodule failed deep in the compile with
"projectm_eval_context_seed_rand was not declared".

## Backport log

| Date | Upstream | Action | Fork PR / notes |
|------|----------|--------|-----------------|
| 2026-07-10 | `16f40af10` PCM mutex | Already present | `PCM::m_pcmMutex` in tree |
| 2026-07-10 | `76c8ff7e8` HLSLParser preprocessor stack | **Evaluate** | Compare `vendor/hlslparser` |
| 2026-07-10 | `83292ed44` MilkdropShader sampler-in-comments | **Evaluate** | Preset compat + hlslparser tests |
| 2026-07-10 | `98101f56f` Detach FBO textures before delete | **Evaluate** | `Renderer/` leak fix |
| 2026-07-10 | `7778852ff` projectm-eval 1.0.6 | **Evaluate** | `git submodule status vendor/projectm-eval` |
| 2026-07-10 | `149bfc439` CI actions v4→v7 | Skip / cherry-pick later | Low impact on library |
| 2026-07-10 | GLAD + `projectm_create_with_opengl_load_proc` | Skip for WASM | Native/desktop only |
| 2026-07-18 | `76c8ff7e8` HLSLParser preprocessor stack | **Backported** | On `main`; verified in [#142](https://github.com/ford442/Project-M/pull/142) |
| 2026-07-18 | `83292ed44` MilkdropShader sampler-in-comments | **Backported** | On `main`; verified in [#142](https://github.com/ford442/Project-M/pull/142) |
| 2026-07-18 | `98101f56f` Detach FBO textures before delete | **Backported** | On `main`; verified in [#142](https://github.com/ford442/Project-M/pull/142) |
| 2026-07-18 | `7778852ff` projectm-eval 1.0.6 | **Backported** | Submodule was at `da885dc` then (upstream's own repo); verified in [#142](https://github.com/ford442/Project-M/pull/142). Superseded by the fork pin, see [projectm-eval fork](#projectm-eval-fork) |
| 2026-07-18 | `149bfc439` CI actions v4→v7 | **Deferred** | Low library impact; cherry-pick when touching workflows |
| 2026-07-18 | GLAD + `projectm_create_with_opengl_load_proc` | **Rejected** | Desktop-only; fork already ships GLAD + resolver; no WASM value |
| 2026-07-18 | `2f2441413` libprojectM 4.2.0 version bump | **Deferred** | Metadata-only upstream commit; no functional delta since merge-base |
| 2026-08-01 | `2f2441413` libprojectM 4.2.0 version bump | **Already present** | `CMakeLists.txt` is `VERSION 4.2.0`; no functional library delta |
| 2026-08-01 | `149bfc439` CI actions v4→v7 | **Deferred** | Native/upstream-shaped jobs already `@v7`; fork-only workflows still mixed v4/v7; no library impact |
| 2026-08-01 | `76c8ff7e8` / `83292ed44` / `98101f56f` / `7778852ff` | **Backported** | Unchanged since [#142](https://github.com/ford442/Project-M/pull/142) (HLSLParser stack, sampler-in-comments, FBO detach, projectm-eval 1.0.6) |
| 2026-08-01 | GLAD + `projectm_create_with_opengl_load_proc` | **Rejected** | Unchanged: desktop-only; fork already ships GLAD + resolver |
| 2026-10-08 | `1952761b9` projectm-eval 1.0.7 | **Backported** | Submodule was at `22fb0cf` (upstream 1.0.7) at the time of this row; it is no longer the pin: since 2026-10-29 the submodule points at the fork commit `6f87e32`, one commit on top of `22fb0cf` ([projectm-eval fork](#projectm-eval-fork)). 1.0.7 switches `!`/`==`/`!=`/`&&`/`||`/`/`/`/=`/`pow` from a 1e-300 to the ns-eel2 1e-5 epsilon; `PerPixelGlslLowering` emits the same comparisons (new differential test `ZeroAndEqualityTestsUseTheEvaluatorEpsilon`) |
| 2026-10-08 | `6f64807` custom waveform OOB read, `4fcb73e` stb_image decoder pointer guards, `c1469f0` self-referential shader macro loop | **Backported** | Clean cherry-picks; all three reachable from untrusted preset/texture input |
| 2026-10-08 | `0517660` HLSL `%` types + operator precedence, `a4e86cd` hlslparser number tokenizer (quadratic → linear) | **Backported** | `a4e86cd` test file merged by hand (fork has extra preprocessor tests) |
| 2026-10-08 | `494269e` beat detection from L+R | **Backported** | Ported by hand (context conflict); `RhythmAnalyzer` already reads L+R and is unaffected |
| 2026-10-08 | `dd89dfb` `projectm_pcm_get_max_samples()` returns 576 | **Backported** | No fork caller depended on 480 |
| 2026-10-08 | `411811b` log C API creation exceptions, `a03a37a` GLResolver app-managed EGL fallback, `e98fca8` GLES 3.0 minimum | **Backported** | `e98fca8` matches WebGL2 (GLES 3.0) |
| 2026-10-08 | `88f23c7` user sprite expression variable API | **Backported** | New C API; not exported to WASM yet |
| 2026-10-08 | `0550c3b` GLM 1.0.3, `2496241` vendored GLM target fix | **Backported** | Clean; WASM build verified by CI only |
| 2026-10-08 | `60376df` playlist wrapper arg, `397f15e` build metadata, `c3ae07d`, `359bf78`, `d896766`, `1e7ef78`, `fea4963` | **Backported** | Small CMake/vcpkg/CI/README fixes. `397f15e` also drops the fork's undefined `ENABLE_SHARED_LINKING` summary line |
| 2026-10-08 | `6dc41fa` / `bc78b7f` build-doc consolidation | **Skipped** | Fork removed `BUILDING*.md`/`EMSCRIPTEN.md` and keeps its own `AGENTS.md` + `docs/` |
| 2026-10-08 | `2fc0d00` PNG oxipng | **Skipped** | Fork deleted those `docs/web/` images |
| 2026-10-29 | (fork change, not an upstream commit) `vendor/projectm-eval` moved to `ford442/projectm-eval` at `6f87e32` | **Fork divergence** | Landed in [#341](https://github.com/ford442/Project-M/pull/341). Gives each evaluator context its own `rand()` stream so engines can be seeded independently; see [projectm-eval fork](#projectm-eval-fork) |
| 2026-12-05 | (fork change, not an upstream commit) `vendor/projectm-eval` pin `6f87e32` → `8e330d1` | **Fork divergence** | Compile-error leak fix and saturating float-to-integer conversions (`docs/FUZZING.md` "Findings so far"). Candidates to offer upstream: neither depends on the `rand()` change |
| 2026-11-06 | `7b6b04d` VCS version only from projectM's own `.git` | **Backported** | Clean cherry-pick; `EXISTS` also matches the `.git` file of a worktree |
| 2026-11-06 | `349b7cc` README Android TV / Google TV section | **Skipped** | End-user README; fork keeps its own docs |
| 2027-01-01 | `65fbf384` `for` loops with several increments (`i++, x += 0.1`) | **Backported** | The WGSL generator got the same: a `loop` with a `continuing` block, since a WGSL `for` header takes one statement |
| 2027-01-01 | `9bc0e29c` int * int keeps its type with the NaN-safe multiply, `ec898197` macro whitespace and statement macros, `23812023` unused functions left out | **Backported** | hlslparser. Unused functions are left out of the WGSL too |
| 2027-01-01 | `6f703726` `any`/`all`/`saturate(bool)`, sampler and swizzle fixes, `5661e7bc` skip equation code that does not compile, `c8b6bc16` `sampler_state` blocks, `eae22de4` regex helper | **Backported** | Ported to `ShaderTranspiler`, which the GLSL path, the WGSL path and the prepare thread share. Skipped per-pixel code also keeps the preset off the GPU per-pixel path |
| 2027-01-01 | `2f7787eb` samplers named through macros, `7c5281a2` samplers without the `sampler_` prefix, `8624ecc0` random textures without a matching file | **Backported** | Hand-ported. An unprefixed sampler is renamed to the prefixed name before anything else reads the code, instead of upstream's second kind of descriptor |
| 2027-01-01 | `a2c56d27` blur textures shifted by Direct3D's half-pixel offset | **Backported** | **Changes the picture of every preset that reads a blur texture**, 373 of the 550 in `presets/`. WGSL twins regenerated |
| 2027-01-01 | `9af66f40` `GetFloat()` independent of the C locale | **Backported** | Reads the numeric prefix first: libc++ streams refuse `0.95f`, which `std::stof()` accepted |
| 2027-01-01 | `182a09d4` `idle://` without a preset name | **Backported** | Fixed in `ParseExtension()`, because the fork loads through `PreparePresetFromFile()` |
| 2027-01-01 | `b4b13434` playlist filter separator, `d6f50ec9` file names that cannot be converted and history shifted twice, `a764b269` missing directory | **Backported** | The fork's `AddPath()` already used the `error_code` overloads; `a764b269` only added its test |
| 2027-01-01 | `b491eecd` PCM samples outside the valid range, `9e26f5b5` `glGetStringi` calling convention, `50190649` PKM/PVR loaders removed, `666e0682` linking an external projectM-Eval | **Backported** | `50190649` removes image decoders reachable from untrusted texture files |
| 2027-01-01 | `e851d9fd` / `569b46e3` equation lines joined without a line break | **Partly ported** | The fork keeps the `;` it adds between statements. Lines are now joined into one where the break is inside a name, number or operator. Upstream's map from compile errors to preset lines is not ported |
| 2027-01-01 | `331eea5b`, `a384daee`, `656d9231`, `f8fe6cd4`, `18eaf6e0`, `245bfc98`, `90604063`, `9234df8c`, `034c6ef0` | **Already present** | Covered by the render-device seam, `ScopedTightRows`, the array initializers, the direct blur path, the classic-locale streams and `ShaderPrelude` |
| 2027-01-01 | `f70fbfa9` / `bd0933af` 10-bit feedback | **Skipped** | The fork has `projectm_set_feedback_precision()` (8 or 16 bits) |
| 2027-01-01 | `18296364` retry a refused shader with the NaN-safe multiply as a select | **Deferred** | For PowerVR drivers; cannot be tested here, and the fork links asynchronously |
| 2027-01-01 | `ead911a3` 10-bit motion-vector map without half-float targets | **Deferred** | Needs an RGB10_A2 `TextureFormat` in both backends. `IRenderDevice::CanRenderTo()` is the place to ask |
| 2027-01-01 | `f7641f26` touch waveforms | **Deferred** | A feature written in direct GL; it needs a port to the device seam |
| 2027-01-01 | `32460074`, `1378820a`, `7e2a4534` shape batching | **Skipped** | Speed only, and the fork's `CustomShape`/`LineRenderer` differ |
| 2027-01-01 | `296872ef`, `75553b50`, `a4af8ffc` UWP, `3b068e78` VS template, `db2b2eea` README | **Skipped** | No fork target |

*Update this table after each sync review.*

### Latest sync snapshot (2027-01-01)

```
Merge-base: 2f2441413 (2026-07-15, libprojectM 4.2.0)
Upstream master: a764b269 (71 commits since merge-base, 45 since the last review at 349b7cc)
Of the 45: 21 backported or ported by hand, 2 partly ported, 9 already present, 3 deferred, 10 skipped
```

Verification on this review: Linux Debug build (gcc, `ENABLE_WERROR_RATCHET=ON`, vendored projectm-eval)
with the full `ctest` under `xvfb-run`, `presets/custom` included; `scripts/check_wgsl_corpus.sh` with
naga 30.0.2 (993 modules, 0 rejected); the format, seam and globals checks; and an Emscripten 7.0.5
release build with its link-flag check and golden images.

`scripts/render_hash_corpus.sh` before and after: with the blur fix left out, 47 of the 550 presets
render differently, all in `presets/weeks/`, and each of them logged a shader or equation error
before. Some of those multiply the picture by a random texture (`sampler_rand00`): without texture files
they are now black, as in upstream, where the fallback composite shader used to show the picture.

## GitHub Action

`.github/workflows/upstream_sync_reminder.yml` runs monthly, executes the check script, uploads a
report artifact, and opens a GitHub issue (label `upstream-sync`) when upstream is ahead of the
merge-base or a new upstream release landed since the last run.

## Related

- [`AGENTS.md`](../AGENTS.md) — build/test reference
- [`docs/PRESET_ROADMAP.md`](PRESET_ROADMAP.md) — issue #116
- [`docs/EMSCRIPTEN.md`](EMSCRIPTEN.md) — WASM-only behavior
- [`docs/PERFORMANCE.md`](PERFORMANCE.md) — OpenMP/SIMD fork work
