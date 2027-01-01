# ADR 0002: The WGSL shader path of the WebGPU backend

- **Status:** accepted. Phase C (this ADR's decision) is implemented: the generator, the
  `PresetCompatWgsl` corpus mode, naga validation and the Tint/WebGL parity harness, all in CI
  (`wgsl_corpus.yml`). Phases D0 and D0.5 (the device interface without GL's shape or bound
  state) are in, and so are Phase D, `WgpuDevice` on Dawn (section 7) and in the browser
  (section 8), and Phase F, the `?gpu=` switch. Phase E, compute per-pixel, is not.
  [Phases](#phases) lists what landed where and what is left.
- **Date:** 2026-11-26
- **Scope:** `vendor/hlslparser/src/WGSLGenerator.{h,cpp}`, `ShaderTranspiler::TranspileToWgsl()`,
  the `ENABLE_WGSL_EMIT` option, `tests/libprojectM/WgslGeneratorTest.cpp`,
  `PresetCompatWgsl` in `tests/libprojectM/PresetCompatTest.cpp`, `scripts/check_wgsl_corpus.sh`,
  `tests/webgpu/wgsl_parity.mjs`, `.github/workflows/wgsl_corpus.yml`
- **Supersedes:** the Phase 2 spike section of [`GPU_PERPIXEL_EVAL.md`](../GPU_PERPIXEL_EVAL.md),
  which chose the same option but built nothing.

## Context

Preset warp and composite shaders are HLSL in Direct3D 9's dialect. The vendored hlslparser
parses them into an `HLSLTree`, and `GLSLGenerator` prints GLSL 3.30 or ESSL 3.00 from that tree.
WebGPU accepts only WGSL. The render device seam is now WebGPU-shaped (pipelines, std140 uniform
buffers, bind groups, render passes, a render graph: [`RENDER_DEVICE.md`](../RENDER_DEVICE.md)
B1.1–B2), so the shader language is the remaining blocker for a second backend.

The GLSL generator encodes Milkdrop behavior that presets depend on, and a WGSL path has to keep
all of it, or a preset looks different on WebGPU:

- DX9's multiply, where `0 * x` is 0 even for an infinite or NaN `x` (`Flag_AlternateNanPropagation`);
- `abs()` around the argument of `sqrt`, `log`, `log2`, `log10`, `rsqrt` and the base of `pow`
  (DX9 takes the absolute value; projectM issue #724), and `pow(x, 1)` is `x` even for `x < 0`;
- shader model 3's `acos`/`asin`, defined beyond [-1, 1];
- float `%` and `fmod()` as GLSL's floor-based `mod()`;
- HLSL's matrix model: `floatRxC`, row-major constructors, `m[i]` as row *i*, `_m01` element swizzles;
- implicit vector truncation and zero padding, scalar swizzles (`x.xxx`), uniform writes through a
  local copy (`HLSLTree::ReplaceUniformsAssignments()`).

The issue asked for an IR stage after hlslparser and for reflection (bindings, uniform layout)
from that IR, not from a regex.

## Options

| Option | Shipped size (measured 2026-11-26) | Correctness | Reflection |
|---|---|---|---|
| **A. Tint (via Dawn) in the runtime** | Not built here. Tint reads WGSL and SPIR-V, not GLSL, so our GLSL would first need glslang (GLSL→SPIR-V) in the bundle too: two compilers, several MB, on the preset-switch path. | Translates the GLSL generator's output, so it inherits its semantics; but it is a second compiler stack behind ours, and a translation failure is in C++ we do not own. | From SPIR-V, after the fact. |
| **B. naga in the runtime** (`glsl-in` + `wgsl-out`) | **851 KB** wasm32 (`opt-level = "z"`, LTO, stripped), **261 KB** gzipped: a probe crate converting one GLSL fragment shader (`naga 26`). Over the 500 KB ceiling `GPU_PERPIXEL_EVAL.md` set for this option. | Same as A, with naga's GLSL front end, which is less complete than glslang's. | naga's module, after the fact. |
| **C. Our own WGSL emitter from `HLSLTree`** | **109 KB** text at `-Os` (182 KB at `-O2`), x86-64, against 35 KB for `GLSLGenerator`; 0 in today's WebGL 2 bundle (`ENABLE_WGSL_EMIT` is off for Emscripten). | Walks the same tree as the GLSL generator and keeps its quirks by construction; every rule says what GLSL rule it mirrors. | Directly from the tree: bindings and layouts are what the generator emitted. |

## Decision

**C: a `WGSLGenerator` next to `GLSLGenerator` in `vendor/hlslparser`.** naga is used, but only
in CI as a validator (option C of the spike); Chromium's Tint is the second validator and the
parity reference. Neither is linked into anything.

### 1. Where it runs

- `cmake -DENABLE_WGSL_EMIT=ON` (default on everywhere except Emscripten) adds
  `WGSLGenerator.cpp` to `hlslparser` and defines `PROJECTM_WGSL_EMIT`. A future WebGPU
  Emscripten flavor turns it on; the WebGL 2 bundle stays unchanged.
- `ShaderTranspiler::TranspileToWgsl()` takes exactly the inputs of `TranspileToGlsl()` and
  shares its preprocessing, declaration rewriting and parse (`ParsePresetShader()`), so a shader
  means the same thing on both paths and only the printer differs. It returns the WGSL and a
  `WGSLGenerator::Reflection`.
- Fragment shaders only. The built-in GLSL shaders (warp/composite vertex shaders, blur, copy,
  transitions, sprites: about 40 files) are authored in GLSL. Their WGSL is generated from it
  (section 7).

### 2. The module the generator writes

- `diagnostic(off, derivative_uniformity);` Preset code samples textures inside branches on
  computed values; GLSL accepts that and WGSL rejects it unless the diagnostic is off.
- **Bind group 0, uniform buffers.** Each `cbuffer` is a `var<uniform>` struct, in source order.
  `_milkdrop_frame` is binding 0 and has the same layout as the std140 block the GL path binds
  (`MilkdropFrameUniforms`): every member is a vec4 or a `float4x3`, which is `mat3x4f`, three
  vec4 columns, as std140's `mat3x4`. `WgslGenerator.FrameBlockLayoutMatchesMilkdropFrameUniforms`
  checks every offset against `offsetof()`. The `texsize_*` inputs are their own cbuffer,
  `_pm_texsize` (written by the transpiler since D0.5, one `float4` per texture, sorted by name; the GL
  path binds the same block on slot 3). A preset's own plain uniforms (`uniform float4 foo;`) are
  members of one more block, `pmw_globals`, at the next binding.
  Layouts follow WGSL's uniform-address-space rules (vec3 aligns to 16, a matrix is C columns of
  vecR); arrays and bools in uniform buffers are refused.
- **Bind group 1, textures.** Each HLSL `sampler2D`/`sampler3D` becomes a texture and a
  sampler, `<name>_tex` at binding 2k and `<name>_smp` at 2k+1, in declaration order. Cube,
  shadow, MS and array samplers are refused (no preset uses them).
- **Stage interface.** Inputs `TEXCOORDn` at location n, `COLORn` at 8 + n, `SV_Position`/`VPOS`
  as `@builtin(position)`. Outputs `COLORn`/`SV_Targetn` at location n (the warp shader writes
  the image to 0 and the motion-vector UVs to 1), `SV_Depth` as `@builtin(frag_depth)`, clamped
  as the GLSL generator does. The entry point is `fs_main`; the preset's `PS` stays a function
  that it calls with pointers for the outputs.
- **Reflection** lists all of the above: each binding's group, number, kind, WGSL name and HLSL
  source name, each uniform block's size and member offsets, and the stage variables. It is what
  Phase D builds bind group layouts from, and what the parity harness uses to feed both APIs.

### 3. Semantics kept from the GLSL path

Each of the quirks under Context is implemented the same way, most as small WGSL functions the
module carries (`pmw_mul_*`, `pmw_mod_*`, `pmw_acos_*`, `pmw_<matrix>_from_*`, `pmw_row_*`).
**Float literals** come from one helper both generators call, `String_FormatFloatLiteral()`
(`vendor/hlslparser/src/Engine.cpp`): the C locale and the fewest significant digits, six to nine,
that read back as the same float, so `43758.5453` is `43758.547`. A literal that six digits already
got right keeps its text (`0.1`, `2.5`, `1e+20`). The GLSL generator used to print them through an
`ostream` at its default precision (`String_FormatFloat()`), six digits, so `43758.5453` was
`43758.5` on GL, and this generator matched it bug for bug: printing the exact value on WGSL alone
made the two `frac(sin(x) * 43758.5453)` hash presets of `presets/custom` differ on 1.5% and 3.5%
of their pixels. Follow-up 1 fixed both printers in one change; the CHANGELOG entry lists the
presets whose shaders it changed. A literal that overflows a float is an error in both generators
(WGSL and GLSL have no spelling for infinity), and WGSL no longer rounds an integer literal used as
a float, which GL prints as the integer.

### 4. What WGSL needs that GLSL did not

- Assignment and `++` are statements only; an assignment inside an expression is refused.
  A store to a multi-component swizzle (`ret.xy = ...`, `uv.xy *= 2`) becomes a temporary and
  per-component stores. Chains of swizzles fold first: the header's `uv` is `_uv.xy`, so
  `uv.y = ...` is `_uv.xy.y = ...`, which is stored as `_uv.y`.
- Parameters are immutable: each value parameter is copied into a variable of its own name.
  `out`/`inout` parameters are `ptr<function, T>`.
- No `?:`: `select()`, which evaluates both sides; WGSL expressions have no side effects, so
  nothing changes.
- No overloading: the second user function `foo` with other parameter types is `foo_1`.
- WGSL keywords, reserved words (`target`, `filter`, `smooth`, `set`, `mod`, ...) and predeclared
  names (`step`, `mix`, `vec3f`, ...) are renamed `pmw_u_<name>`; names starting `__` or `pmw_` too.
- A function with a return type gets a trailing zero-value return, since HLSL lets a path fall
  off the end.
- **Shader-creation-time constant evaluation.** WGSL evaluates const-expressions when the module
  is created and rejects it for `log(0.0)`, `1.0 / 0.0`, `inverseSqrt(0.0)`, `normalize(vec2f(0))`,
  `clamp(x, 0.1, 0.0)` or `smoothstep(0.5, 0.5, x)`; GLSL compiles all of them and returns inf,
  NaN or its own definition at run time. Two presets of `presets/weeks` hit the `clamp` case in
  Tint (naga accepted them). `clamp` and `smoothstep` are emitted as GLSL defines them
  (`min(max(x, lo), hi)`, the Hermite formula); a constant divisor or a constant argument of a
  domain-checked builtin goes through an identity function (`pmw_runtime_*`), which makes it a
  runtime value as on GL.
- HLSL lets `normalize()` and `dot()` take scalars; WGSL does not (`x / abs(x)`, `a * b`).
- `float4 a[2] = { 1, 2, 3, 4, 5, 6, 7, 8 };` fills the elements from the flat list; the GLSL
  generator emits invalid GLSL for it, so such a preset renders on WebGPU and not on GL.

### 5. Y convention for Phase D

The WebGPU backend negates clip-space y in every vertex stage. Row 0 of each render target is
then GL's bottom row, so texture memory, `@builtin(position)` and `dpdy()` agree with GL, and the
generator does not need to know. The parity harness renders this way and compares the two images
row for row, without flipping either.

### 6. Verification and the tolerance budget

| Check | Where | Result on 2026-11-26 |
|---|---|---|
| Transpile: every preset whose shaders transpile to GLSL transpiles to WGSL | `PresetCompatWgsl.CorporaTranspileExceptTheLedger` (ctest `PresetCompat`) | tests 8/8, custom 29/29, weeks 404/404 presets with shaders (47, 35 and 426 presets; the rest have no shader, or fail GLSL too) |
| Validate: naga accepts every module | `scripts/check_wgsl_corpus.sh` (naga 30.0.2) | 863/863 modules |
| Tint accepts the module and a render pipeline builds from the reflection | `tests/webgpu/wgsl_parity.mjs` (Chromium 158, SwiftShader adapter) | tests + custom: 70/70 modules |
| Parity: the WGSL on WebGPU against its GLSL ES twin on WebGL 2, same uniforms, textures, samplers and varyings, 64×64 | same | tests + custom: **101/101 render-target outputs bit-identical** (max channel delta 0) |
| The same over presets/weeks (report-only in CI) | same, `--timeout 30` | 863 modules of all three corpora in 794 s: 841 compared, 0 Tint errors, 0 outside tolerance; of their 1271 outputs 4 differ, by at most 1/255. Not compared: 17 modules that outran the 30 s timeout on SwiftShader and 5 whose GLSL ES WebGL 2 rejects (`sample` is reserved in ESSL, a flat `float4 a[5]` initializer, a function without a return, a type error), all from presets/weeks. 382 of its 404 presets with shaders were compared on every module. |

**Tolerance budget:** a module is within tolerance when at most 1% of its pixels differ by more
than 8/255 in any channel (`TOLERANCE` in `wgsl_parity.mjs`). It is not zero because on real GPUs
the two APIs reach the driver through different compilers (ANGLE vs Tint/Dawn), which may
contract multiply-adds or choose other transcendental approximations differently; on SwiftShader
both end in the same backend and agree exactly. Shaders that hash a coordinate
(`frac(sin(x) * 43758.5453)`) magnify any such difference to a different noise value, so they are
where a GPU run will show the budget's limits first.

The issue's acceptance criterion of ≥ 95% of `presets/custom` rendering within tolerance is met
at the shader level: 29 of the 29 presets with shaders (100%). The other six use the built-in
shaders, which have no WGSL yet. The whole-frame version of the check (warp mesh, blur chain,
composite, feedback over many frames) needs `WgpuDevice` and is part of Phase D's acceptance.
`presets/weeks` runs in CI too, but only reports: some of its shaders take minutes on a software
rasterizer and are counted as timeouts, not failures. Before the constant-evaluation guards of
section 4, the same run found the two presets whose `clamp` Tint rejected.

The three checks share `tests/libprojectM/data/PresetCompat/wgsl_known_failures.txt`
(`transpile`/`validate`/`parity` lines), which only shrinks. It is empty.

### 7. Phase D: the device on Dawn

**The built-in shaders: one source, and it stays GLSL.** The issue offered (a) porting the ~43 shaders to
the HLSL dialect that feeds both generators, or (b) hand-written `.wgsl` twins. (a) changes the GLSL text
the WebGL 2 bundle carries, which has to stay byte-identical, and (b) is two sources to keep alike. What
is built instead: `scripts/generate_builtin_wgsl.py` translates the GLSL with naga (30.0.2, the version
that validates the corpus) into committed WGSL files, and CI fails when they are not what the GLSL
translates to. naga runs at development time only, so the size argument against it above does not apply.
The script writes the entry points, bindings, `Y` convention and point expansion around naga's output
itself. It writes `pow(x, 2.0)` as a product: WGSL's `pow()` of a negative base is NaN on some
drivers, where the GLSL compilers folded the constant exponent.

**Dawn.** `scripts/fetch_dawn.sh` clones the revision of release `v20261223.164059`, builds the monolithic
shared library with the Vulkan backend only and installs it in a prefix; `find_package(Dawn)` takes it from
there. Not `FetchContent`: it would put Dawn's 791 build steps and 1.4 GB of source and objects into every
new build directory. The release's prebuilt archives were not evaluated: they could not be downloaded where
this was written. The cost is one build of about seven minutes on four cores, which CI
caches by the script's hash, and 16 MB installed (`libwebgpu_dawn.so` is 14.5 MB). Nothing of it is in a
build without `ENABLE_WEBGPU`.

**The adapter in CI is lavapipe, not SwiftShader.** It is a package (`mesa-vulkan-drivers`), and it shares its
rasterizer with llvmpipe, which draws the GL side of the whole-frame check. Two different rasterizers would
differ by more than the tolerance before projectM does anything.

**Whole-frame parity** (`scripts/check_wgpu_parity.py`, 256x192, seed 1, frames 1, 8 and 15, WebGPU against
GL ES 3.2, all four channels). Measured on 2026-12-29 with Mesa 25.2.8, after lines and dots became quads (#428); in
brackets the numbers of 2026-12-25, when each API's own line and point primitives drew them:

| Corpus | Presets | Every pixel within 1/255 | At most 1% of the pixels over 1/255 | Gate |
|---|---|---|---|---|
| `presets/tests` (with `ext`) + `presets/custom` | 101 (95) | 93 (67) | 101 (94) | fails CI |
| `presets/weeks/wof` | 17 | 16 (4) | 17 | reports |
| `presets/weeks` | 422 (420) | 238 (44) | 390 (157) | reports |

The issue asked for 1/255 in every pixel. The gate allows 1% of the pixels more because presets feed their
frame back: one rounding step in a pixel of frame 1 is moved, scaled and sharpened by every later frame. The
measure for how much of that is rounding is GL against itself: two GL runs, of which only one has llvmpipe's 8-bit
shortcut for bilinear filtering, agree within the same tolerance on **29** of the 426 `presets/weeks`,
9 of them exactly (2026-12-25). The ledger is empty since #428: `milk013`, the one preset in it, is within 1/255 in
every pixel. Four more `presets/weeks` cannot be compared, because GL rejects one of their shaders (section 4) and
shows the fallback.

Soft transitions are not in it. Eight of their shaders turn a 31-bit random number into a position or angle
with `mod(x * 0.001, 0.6)`, where a float's step is as large as the result; `WgpuDeviceParityTest` compares the
others.

### 8. Phases D and F in the browser: the `webgpu` bundle and `?gpu=`

**One backend per bundle.** `scripts/build_wasm.sh --flavor webgpu` links the same wrapper and engine with
emdawnwebgpu, and its hosts draw with `WgpuDevice` only. The release bundle has none of it: its `.wasm` and its glue
are byte for byte what they were before Phase D.
A bundle with both would have made every WebGL 2 visitor download Dawn's bindings, the generator and the WGSL shaders. The flavor's
libraries are compiled differently, so it has a build directory of its own.

**The page brings the device.** Of the ways to get a `GPUDevice` into a module that cannot wait, the issue named two:
request it in JS before the module starts and pass it to `preinitializedWebGPUDevice`, or split `create_host` in
begin and finish. The first is one device per module, while the bundle has several hosts, and one lost device would
take all of them down. The second changes the ABI for every host. What is built is the first, per canvas:
the page requests the device and stores it on the canvas object, and `create_host_with_config()`, which already names
its canvas, imports it from there. Creation stays one synchronous call, a lost device concerns one host, and there is no
ASYNCIFY and no JSPI. `docs/EMSCRIPTEN.md` "The webgpu flavor" has the contract.

**A lost device** is replaced by a new one, where WebGL restores the same context. So the page's holder
(`html/projectm-webgpu.ts`, and `html/worker/webgpu.ts` in the render worker) asks for the new one and announces
it with two events, and everything after that, the overlay, the engine's teardown and the replay, is the code that
handles a lost WebGL context.

**`?gpu=webgl|webgpu|auto`** chooses the bundle before anything is loaded. `pm/builds.json` lists the WebGPU build in
the version's own entry (`gpu.webgpu`), so there is still one version number per release. The default is `webgl`.
`auto` is for the page that wants WebGPU where it is available. Falling back is never an error.

**Parity in the browser** is looser than section 7's. In Chromium the WebGL side is ANGLE and the WebGPU side
Dawn, and even on one SwiftShader the two put pixels along edges and lines differently. `tests/wasm-smoke/webgpu.mjs`
asks for a mean SSIM of 0.96 and a mean colour within 3/255 over six presets at three frames; it measured 0.967 to 0.997. A picture
that is one pixel off scores 0.958 or less, a flipped one 0.86.

**Size.** 2.68 MB of `.wasm` and 186 KB of glue, against 2.00 MB and 203 KB: 30% more, or 16% more as Brotli.

Measured again with #429 Phase 0 (emsdk 6.0.6, `.wasm` plus glue, uncompressed): 3,122,696 bytes against 2,428,799
before it, 28.6% more; 3,131,411 against 2,428,830 with it, 28.9% more. GPU timing by timestamp queries added 9.4 KB
of `.wasm` to the WebGPU flavor and 31 bytes to the WebGL 2 one. That leaves about 26 KB under the 30% limit for
Phases 1 to 3 of #429, which will not be enough: the limit has to be raised there, with what it buys.

Measured again with the move to emsdk 7.0.5 (same units): 3,131,960 bytes against 2,429,389 on 6.0.6, 28.9% more;
3,279,481 against 2,493,965 on 7.0.5, **31.5% more, over the 30% limit**. No engine code changed: the WGSL
generator and `hlslparser` compile 85 KB larger in this flavor and 6 KB larger in the WebGL 2 one. Nothing enforces the limit.

## Consequences

- A change to the GLSL generator's semantics now needs the same change in `WGSLGenerator.cpp`;
  the parity harness shows a mismatch as a pixel diff on the corpus.
- Preset input reaches one more code path. `fuzz_hlsl_transpile` and `fuzz_shader_passes` run
  every shader that transpiles to GLSL through the WGSL generator as well.
- The WebGL 2 bundle does not change. The WebGPU flavor carries the generator and the built-in WGSL; it is
  30% over the WebGL 2 bundle, which was the spike's budget for it. Phase E has to fit in that or raise it.
- A release has two bundles to build, test and deploy. The second is optional: a version without one draws with
  WebGL 2 whatever `?gpu=` says.

## Phases

The WebGPU backend's phases, tracked in #396 (which supersedes #370, #373 and #386, closed
without anything built). A phase is done when its pull request is merged.

| Phase | What | Pull request |
|---|---|---|
| A | Every GL call behind `Renderer/Device` (`IRenderDevice`/`ICommandList`, `GlDevice`), the seam gate | #308 |
| B0 | The feedback-hazard inventory over the preset corpora | #344 |
| B1.1, B1.2 | No per-frame allocations; pipelines (`PipelineDesc`, cached by hash) | #364 |
| B1.3–B2 | Uniform buffers, bind groups, render passes, the render graph | #374 |
| C | HLSL to WGSL (`WGSLGenerator`), this ADR, the corpus and parity checks | #377 |
| C | The built-in shaders' uniforms as std140 blocks | #378 |
| C | Float literals printed with the author's digits in both generators | #392 |
| D0 | The interface without GL's shape: `ShaderModuleDesc` + `BindGroupLayoutDesc`, textures only through bind groups, buffers by handle, vertex inputs and the layout in `PipelineDesc`, copies on handles, scissor/dither as pass state, no line width; `check_gl_shape.sh` ([`RENDER_DEVICE.md`](../RENDER_DEVICE.md) "No GL shape") | #406 |
| D0.5 | No bound state: render targets as attachment sets named by the pass, reads that name their source; uniforms only through std140 blocks (`texsize_*` as `_pm_texsize`); a draw's constant colour as an instance-step buffer; clear colour as an argument; host GL state on `IGlInterop`; `check_gl_shape.sh` extended ([`RENDER_DEVICE.md`](../RENDER_DEVICE.md) "No bound state") | #418 |
| D | `WgpuDevice` natively, on Dawn: the device, the built-in shaders in WGSL, `render_webgpu.h`, the GPU suites and the whole-frame parity check on WebGPU (section 7; [`RENDER_DEVICE.md`](../RENDER_DEVICE.md) "The WebGPU backend") | #423 |
| D | `WgpuDevice` in the browser, on emdawnwebgpu: the `webgpu` bundle flavor (section 8; [`EMSCRIPTEN.md`](../EMSCRIPTEN.md) "The webgpu flavor") | #424 |
| E | Compute per-pixel | not started |
| F | The `?gpu=` host switch, `gpu` in `pm/builds.json`, device-lost recovery, WebGPU in the render worker (section 8) | #424 |

### Follow-ups

1. Print float literals exactly in both generators (up to nine significant digits), with the
   golden images and the corpus hashes checked in the same change. Done: section 3.
2. Phase D in the browser: `WgpuDevice` with emdawnwebgpu (`--use-port=emdawnwebgpu`), a `webgpu`
   flavor of the bundle and a device that arrives asynchronously. Done: section 8.
3. Phase E: a WGSL printer for `PerPixelGlslLowering`'s plan, writing the warp mesh from a
   compute shader.
4. Phase F: `?gpu=webgpu|webgl` with auto-detect and device-lost replay. Done: section 8. Still open:
   GPU timestamps (`timestamp-query`) in the perf HUD. WebGL stays the default until the WebGPU bundle has
   run on real GPUs: every measurement here is from software rasterizers.
