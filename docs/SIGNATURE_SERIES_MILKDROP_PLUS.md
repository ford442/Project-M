# Signature Series — Milkdrop+ batch (2026-12)

One showcase preset per `[pm_ext]` block (#417), one per lane. The keys are described in
[`MILK_PRESET_GUIDE.md`](MILK_PRESET_GUIDE.md#the-pm_ext-section).

| | |
|---|---|
| ![Pedal Steel Ripples](images/signature/cinematic_pedal_steel_ripples.png) | ![Orbital Rave Gyroid](images/signature/orbital_rave_gyroid.png) |
| **Pedal Steel Ripples** (`feedback_count=3`). The lake is a wave equation: one buffer holds its height, one the height a frame ago. Bass hits drop something in. | **Orbital Rave Gyroid** (`raymarch_shader_`). A latticed ring in the warp layer, so the feedback pulls its light outwards. |
| ![Shader Swarm Confetti](images/signature/shader_swarm_confetti.png) | ![Redwood Dreams Grove](images/signature/redwood_dreams_grove.png) |
| **Shader Swarm Confetti** (`particles_N_`). A fountain over the composite, sugar dust in the feedback image. | **Redwood Dreams Grove** (`mesh_N_`). One generated tree, four times, at four depths in the mist. |

The images are frame 180 of `projectm-render` (native, software GL, 640x480).

## Things to copy

- **16 bits in an 8-bit buffer.** The feedback buffers hold 8 bits per channel, too few for a wave that fades slowly.
  `cinematic_pedal_steel_ripples` splits a height into two channels and marks a written pixel in the third, so
  that the black of the first frame reads as still water. A split value cannot be filtered: it is read with
  `sampler_pc_pm_fb1` and interpolated in the shader.
- **`#ifdef PM_FEEDBACK_COUNT`** around `ret1` and `ret2` keeps the warp shader valid for players without the section.
- **`packed` is a reserved word in GLSL.** The HLSL is not renamed on the way, so a variable of that name does not
  compile.
- **`rand(5)` is a fraction in projectM.** Take `floor()` before comparing it with `equal()`.
- **One mesh, several layers.** Each `mesh_N_` block may name the same file; the fog in its shader is a constant per block.

## Checks

- `node scripts/audit_presets.mjs presets/custom`: 44/44 clean, 0 errors, 0 warnings.
- `PresetCompat` and `PresetCompatWgsl`: all four transpile to GLSL and WGSL.
- Rendered with and without the `[pm_ext]` section from a clean start: both draw a picture, and it is not the same one.
- **Not checked:** the WASM capture (no Emscripten build was available; until it runs the picker shows them as
  untested) and 60 fps on real hardware. Capture pages load no textures, so `redwood_dreams_grove` is
  captured without its trees.
