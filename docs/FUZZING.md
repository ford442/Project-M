# Fuzzing

Preset files are untrusted input (AGENTS.md, "Security Considerations"). They come from preset
packs, drag-and-drop and the network, and libprojectM parses them, transpiles their HLSL and
compiles and runs their equations. `tests/fuzz/` holds libFuzzer targets for each of those stages, plus one for the `[pm_ext]` section and one for the glTF files it can name.
CI runs them on every push and every night (#351).

## Targets

| Target | Input | What runs | Seeds | Dictionary |
|---|---|---|---|---|
| `fuzz_preset_parser` | a whole `.milk` file | `PresetFileParser::Read()`, then `GetCode()` for the code prefixes and the typed getters for common keys | `presets/tests/`, the parser and compat fixtures in `tests/libprojectM/data/` | `milk.dict` |
| `fuzz_hlsl_transpile` | one preset shader, as `GetCode("warp_")` returns it (`shader_body { ... }`) | `ShaderTranspiler::PreprocessPresetShader()` + `TranspileToGlsl()` (hlslparser), as a warp shader and as a composite shader. This is the path PresetCompat checks | the warp/comp shaders of the presets above, plus `tests/fuzz/seeds/fuzz_hlsl_transpile/` | `hlsl.dict` |
| `fuzz_eval_compile` | Milkdrop equation code | `projectm_eval_code_compile()` in a fresh context with the per-frame and per-pixel variables registered, then one `projectm_eval_code_execute()` | the equation blocks of the presets above, plus `tests/fuzz/seeds/fuzz_eval_compile/` | `eval.dict` |
| `fuzz_shader_passes` | a whole `.milk` file | reads the file the way `PresetState` does (shader versions, `ExperimentalDepthSampler::ShaderCode()`, `PresetState::ReadShaderPasses()` for `warp_nPasses`/`comp_nPasses`, and the `[pm_ext]` `feedback_count` outputs and `raymarch_shader_`, #229), then transpiles every stage and pass shader | as `fuzz_preset_parser` (`310`/`311` are the pass fixtures) | `milk.dict` |
| `fuzz_preset_ext` | a whole `.milk` file | `PresetFileParser` splits off the `[pm_ext]` section (#398) and `PresetExtensions::Read()` reads it into typed blocks; the harness **aborts if a result breaks a clamp** below. For `audio_tex=1` it runs the audio-texture name lookup on every sampler the stage shaders reference | `presets/tests/ext/`, `tests/fuzz/seeds/fuzz_preset_ext/` | `ext.dict` |
| `fuzz_gltf_mesh` | a whole `.glb` or `.gltf` file | `GltfMesh::Parse()` (cgltf, then projectM's own range checks), as a preset's `mesh_N_file` is read; the harness **aborts if the mesh breaks a bound** below | `presets/tests/ext/*.glb`, `tests/fuzz/seeds/fuzz_gltf_mesh/` | `gltf.dict` |

A harness catches only the exceptions the engine itself handles at that point:
`Renderer::ShaderException` from preprocessing, which `MilkdropShader` catches, and
`MilkdropPresetLoadException` from `ReadShaderPasses()`. Any other exception, such as an
`std::out_of_range` from a bad offset, reaches libFuzzer as a crash.

`fuzz_eval_compile` has a **loop budget**. Each `loop(n, ...)` or `while(...)` runs up to 1048576
times (`MAX_LOOP_COUNT` in projectm-eval), so nested loops would take hours. That cost is known and
bounded. It is not a memory bug, and without a limit it would bury real findings under timeouts. (A
loop around `memset()`/`memcpy()` is not bounded by that: the evaluator's per-execution work budget
stops it, see "Findings so far".) So the harness skips any input with more than one `loop`/`while` keyword, and any input with one
keyword that is longer than 256 bytes.

### `[pm_ext]` clamps

`PresetExtensions::Read()` never fails: what it cannot use becomes a warning. What it returns is
bounded, so the renderers of the extension blocks (#398 phases 2-5) can size buffers and loops
from it. `fuzz_preset_ext` checks every line of this table on every input; a violation is a
finding (an `abort()` with the line's text).

| Value | Bound |
|---|---|
| `pm_ext_version` | 0 (no usable section: nothing enabled) or the declared version, from 1 on |
| `feedback_count` | 1..4 |
| particle systems | at most 4, indices 0..3, each once |
| `particles_N_count` | 1..1048576 (the CPU path simulates at most 4096) |
| `particles_N_life` | finite, 0.01..60 s |
| `particles_N_texture` | empty, or 1..64 of `[A-Za-z0-9_]` |
| mesh layers | at most 4, indices 0..3, each once |
| `mesh_N_file` | 1..128 of `[A-Za-z0-9_.-]`, not starting with `.`, no `..`, ends in `.glb`/`.gltf` (any case): a base name, never a path |
| `mesh_N_material=shader` | only with a non-empty `mesh_N_shader_` |
| raymarch pass | only with a non-empty `raymarch_shader_`; `raymarch_steps` 1..256 |
| warnings | at most 33 (32 and an "... and N more" line) |

### glTF meshes

`GltfMesh::Parse()` refuses a file or returns a mesh that the renderer can upload and draw without
looking at it again. `fuzz_gltf_mesh` checks that on every input:

| Value | Bound |
|---|---|
| vertices | 1..65536; positions, normals, texture coordinates and colors finite |
| positions | inside the unit sphere |
| normals | unit length |
| colors | 0..1 |
| indices | 3..393216, a multiple of 3, each below the vertex count |

The memory behind it is bounded too: a file is at most 16 MiB and cgltf may hold at most 64 MiB for
it, so a few bytes of JSON that ask for gigabytes are refused. Files the glTF names are never opened.

## Two builds of the same targets

- **`-DENABLE_FUZZING=ON`** (clang only) builds real libFuzzer binaries. `cmake/FuzzingFlags.cmake`
  instruments every target with coverage, ASan and UBSan (`-fno-sanitize-recover=all`), including
  libprojectM's object libraries, hlslparser and the vendored projectm-eval. It forces
  `ENABLE_SYSTEM_PROJECTM_EVAL=OFF`, because an installed evaluator would not be instrumented.
- **`-DBUILD_TESTING=ON` without `ENABLE_FUZZING`** works with any compiler, MSVC included. It
  links the same harnesses with `tests/fuzz/FuzzReplayMain.cpp`, which runs each input file once.
  This is how the ordinary Debug/Release and sanitizer jobs in `build_linux.yml` replay the
  regression corpus.

Both builds register one ctest per target, `FuzzRegression.<target>` (label `fuzz`). Each one
replays `tests/fuzz/regressions/<target>/` plus that target's checked-in seeds.

## Running locally

```bash
cmake -G Ninja -S . -B cmake-build-fuzz \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DENABLE_FUZZING=ON -DBUILD_SHARED_LIBS=OFF -DENABLE_PLAYLIST=OFF
```

```bash
cmake --build cmake-build-fuzz --parallel --target fuzz_preset_parser fuzz_hlsl_transpile fuzz_eval_compile fuzz_shader_passes fuzz_preset_ext fuzz_gltf_mesh
```

```bash
ctest --test-dir cmake-build-fuzz -L fuzz --output-on-failure
```

```bash
scripts/fuzz_run.sh cmake-build-fuzz 300 fuzz-work            # all six, 5 min each, in parallel
```

```bash
scripts/fuzz_run.sh cmake-build-fuzz 600 fuzz-work fuzz_eval_compile
```

On Ubuntu, clang needs `libclang-rt-18-dev`, which provides the libFuzzer and sanitizer runtimes.
`scripts/fuzz_run.sh` seeds `fuzz-work/corpus/` with `tests/fuzz/extract_seeds.py`, passes the
regression corpus as a read-only extra corpus and writes findings to `fuzz-work/artifacts/<target>/`.
It exits 1 if any target produced a finding. To reproduce a finding, run the target on it:
`cmake-build-fuzz/tests/fuzz/fuzz_hlsl_transpile fuzz-work/artifacts/fuzz_hlsl_transpile/crash-...`.

## CI

- **`fuzz_smoke.yml`** runs on every push and PR. It replays the regression corpus, then fuzzes each
  target for 60 s with ASan + UBSan. It has no `paths:` filter, so it can be a required check.
- **`fuzz_nightly.yml`** runs daily and on manual dispatch. Each target gets its own runner and
  30 min in libFuzzer fork mode (`-fork=4`). The corpus carries over between runs through the actions
  cache and is minimized (`-merge=1`) at the end of each run. Findings and logs are uploaded as the
  `fuzz-findings-<target>` artifact, and a finding fails the job. A `report` job then opens one
  issue titled "Fuzz nightly: findings need triage" naming the targets and linking the run (or
  comments on the open one), and closes it on the next green night, so a finding does not sit in an
  artifact nobody downloads.

## When a fuzzer finds something

1. Reproduce it with the target binary and the input.
2. Fix the bug. Do not teach the harness to skip the input, unless the input is outside what the
   engine can receive. The loop budget above is the one such case today.
3. Add the input to `tests/fuzz/regressions/<target>/` in the same change, under a name that says
   what it is (e.g. `identifier-over-255-chars`). Each `FuzzRegression.<target>` test then replays
   it in every CI build, libFuzzer or not.
4. Add a `CHANGELOG.md` entry if the bug could be reached from a preset.

## Findings so far

Fixed (inputs in `tests/fuzz/regressions/`). Each one was reachable from a preset file in every
build, browser included. A hang freezes the thread that loads the preset, which is the render
thread or the WASM prepare thread.

| Found by | Bug | Fix |
|---|---|---|
| `fuzz_hlsl_transpile` | An identifier longer than 255 characters in a preset shader was `memcpy`'d into the tokenizer's 256-byte `m_identifier` buffer: memory corruption on preset load | `vendor/hlslparser/src/HLSLTokenizer.cpp` rejects it with a syntax error |
| `fuzz_shader_passes` | `()` or `{}` with nothing inside, as an expression, returned a null expression that callers (`!`, the comma-list walk) dereferenced | `vendor/hlslparser/src/HLSLParser.cpp` rejects it with a syntax error |
| `fuzz_hlsl_transpile` | **Hang.** `#if`/`#ifdef`/`#elif` followed by an unterminated `/*` (or at the very end of the source) looped forever waiting for an end of line | the preprocessor loops also stop at end of stream |
| `fuzz_hlsl_transpile` | **Hang.** A NUL byte or the end of the source inside a `#define` value looped forever the same way | the `#define` value loops also stop at end of stream |
| `fuzz_hlsl_transpile` | A `#define` that failed to parse (e.g. a bare `#define` before a NUL) stayed registered with a null value, which the next pass passed to `strlen()`: a segfault | the macro gets an empty value when it is registered |
| `fuzz_hlsl_transpile` | **Hang.** A macro whose value names itself (`#define t (t + 1)`), or a cycle of macros, was re-expanded forever, growing each round. (`c779916` only caught the exact `#define t t` case) | the preprocessor gives up after 64 expansion rounds or a 64 KiB value |
| `fuzz_hlsl_transpile` | **Uncaught exception** (8 nightly crashes, one cause). A macro body's `#<n>#` argument placeholder was read with `std::stoi`, so `#` followed by anything but a number threw `std::invalid_argument` out of the preprocessor, which only `ShaderException` is caught from | the placeholder is parsed with `std::from_chars`; one that does not name an argument expands to nothing (`vendor/hlslparser/src/HLSLParser.cpp`). Inputs: `regressions/fuzz_hlsl_transpile/macro-argument-placeholder-not-a-number-1..8` |
| `fuzz_gltf_mesh` | Before release: a mesh normal with one NaN component stayed NaN, because `std::max()` returns or drops a NaN depending on where it is | `GltfMesh.cpp` replaces such a normal by (0, 0, 1). Input: `regressions/fuzz_gltf_mesh/normal-with-one-nan.glb` |
| MSVC's debug iterators (`ParticleRandomTest` on Windows, #426) | `ParticleSystem::ReplaceRandCalls()` built a reversed iterator range for a `rand(` that ends the program, and read the rest of the text again for each `rand(` that is never closed, which is quadratic. No sanitizer saw it: the read stayed inside the string's buffer | one pass with the parentheses matched beforehand. `fuzz_preset_ext` now runs the function on every particle program, and the clang sanitizer job in `build_linux.yml` builds with `-D_GLIBCXX_DEBUG`, which reports such a range on Linux. Input: `regressions/fuzz_preset_ext/particle-rand-not-closed.milk` |

The projectm-eval findings were fixed in the fork `ford442/projectm-eval` (see
`docs/UPSTREAM_SYNC.md` "projectm-eval fork"): `8e330d1` (leak, integer conversions) and `82a3e8d`
(work budget, on branch `claude/vibrant-edison-3ycixk` until it is merged to `context-rng`), and
pinned here. A fix there lands by pushing to that branch and bumping the submodule pin, not by
changing files under `vendor/projectm-eval/` in this repo.

| Found by | Bug | Fix |
|---|---|---|
| `fuzz_eval_compile` | **Leak.** A function call with the wrong argument count or an unknown name, such as `loop(x)`, leaked the argument list and the function name: `prjm_eval_compiler_create_function()` returned an error and the grammar action `YYERROR`ed, and Bison runs no `%destructor` on the RHS of the rule that raised the error. `tests/sanitizers/lsan.supp` hid it with `leak:prjm_eval_parse`, which matched every leak allocated during parsing | `create_function()` frees the argument list on both error paths, the `PRJM_EVAL_FUNC` macro frees the name before `YYERROR`. The suppression is gone. Input: `regressions/fuzz_eval_compile/wrong-arg-count-leak` |
| `fuzz_eval_compile` | **UB.** `%`, `\|`, `&`, `loop()` counts, `megabuf`/`gmegabuf` indices and the `memcpy`/`memset`/`freembuf` arguments cast doubles to integers unchecked, so `x % 1e308` was `float-cast-overflow` (and `-1e308 % -1` an `INT64_MIN % -1` trap on x86). x86 produced `INT_MIN`, wasm saturated, so native and browser builds disagreed | The conversion saturates (`projectm-eval/Saturate.h`), below. `tests/fuzz/CMakeLists.txt` no longer builds projectm-eval with `-fno-sanitize=float-cast-overflow`. Input: `regressions/fuzz_eval_compile/float-to-int-saturation` |
| `fuzz_eval_compile` | **Stall** (5 timeouts and a slow unit in the nightly). `loop()` is capped at 1048576 iterations and `memset`/`memcpy` at megabuf's 8388608 entries, but a loop around a memset multiplied them: `loop(454, ... memset(-cx, 1e308, 1e308) ...)` writes the whole megabuf each iteration (the saturating casts turn 1e308 into a clamped 8M-entry `memset`). The tests ran for minutes; a preset could freeze the render thread | **Work budget** (`projectm-eval/WorkBudget.h`): an execution spends at most 2^25 units (four full megabuf clears), one per loop/while iteration and one per megabuf entry written or copied, from a thread-local counter reset by `projectm_eval_code_execute()` and by compile. Exact counting, so native and WebAssembly stop at the same point. `memcpy` is charged only for the entries that fit behind both offsets. Fork commits `3d89075` and `82a3e8d` (`WorkBudgetTest`). A build against an *installed* projectm-eval (Windows/vcpkg) has no budget, so the harness skips loop-plus-`memset`/`memcpy` inputs there (they still replay in every vendored build). Inputs: `regressions/fuzz_eval_compile/loop-memset-stall-1..6` |
| `fuzz_eval_compile` | **Slow unit, not a bug** (fuzz smoke on #411, 10 s). One `loop()` at Milkdrop's own cap of 1048576 iterations around a heavy body (a 235-byte mutation of `loop(033333333333333333333334, ...)`) runs 0.7 s natively and about 10 s under ASan + UBSan on a shared 2-core runner, which is libFuzzer's slow-unit and `-timeout=10` threshold. It is bounded work with no memory error, and the work budget does not count a loop body's cost | None in the evaluator. The harness allows 96 bytes of code around a loop under libFuzzer (`PROJECTM_FUZZ_LIBFUZZER`), 256 when replaying a corpus, so the smoke job cannot flake on it. The six `loop-memset-stall-*` regressions are 112 to 235 bytes and still replay in full |

**The evaluator's integer conversion.** Every float-to-integer conversion in projectm-eval is
WebAssembly's saturating truncation, on every platform: truncate toward zero; a value above the
destination type's maximum becomes the maximum, one below its minimum the minimum (infinities
included); NaN becomes 0. The destination is `int64_t` for `%`, `|`, `&` and `loop()` counts and
`int32_t` for memory indices and counts. `x % -1` is 0 (so `INT64_MIN % -1` never runs), and
`memcpy()`/`memset()` do their offset arithmetic in 64 bits. So `5 % 1e308` is `5`, `1e308 | 0` is
`INT64_MAX` (`2^63` as a double), and `megabuf(1e308)` addresses nothing. This changed the result of
expressions that already overflowed; nothing in range changed. `PerPixelGlslLowering` saturates the
same way (`docs/GPU_PERPIXEL_EVAL.md`), so the CPU and GPU per-pixel paths still agree.
