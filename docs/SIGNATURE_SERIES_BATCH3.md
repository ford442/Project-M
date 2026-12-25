# Signature Series — Batch 3 (2026-12)

Four new presets, one per lane, from the batch 3 ideas in
[`signature_series_briefs.md`](agents/grok/signature_series_briefs.md), and a rework of the
twelve batch 1 and 2 presets.

Companion: [`SIGNATURE_SERIES_WORKFLOW.md`](SIGNATURE_SERIES_WORKFLOW.md)

## New presets

| Preset | Lane | Tier |
|--------|------|------|
| `orbital_rave_pulsar.milk` | Zephyr Orbital | light |
| `cinematic_pedal_steel_dusk.milk` | Watershed | light |
| `redwood_dreams_stream.milk` | Redwood | light |
| `shader_swarm_sugar.milk` | Candy World | light |

None has per-pixel equations: the picture is drawn in `warp_*` and `comp_*` shaders from a
`q` bridge in `per_frame`.

| | |
|---|---|
| ![Orbital Rave Pulsar](images/signature/orbital_rave_pulsar.png) | ![Pedal Steel Dusk](images/signature/cinematic_pedal_steel_dusk.png) |
| **Orbital Rave Pulsar.** A grid tunnel with a pulsar at its far end. Bass kicks the pulses; treble lights the spokes. | **Pedal Steel Dusk.** A highway at purple hour. The lane paint rolls, tail lights recede. |
| ![Redwood Dreams Stream](images/signature/redwood_dreams_stream.png) | ![Shader Swarm Sugar](images/signature/shader_swarm_sugar.png) |
| **Redwood Dreams Stream.** A creek under the trees, reflecting them through moving water. | **Shader Swarm Sugar.** Sprinkles swirling in a striped bowl. Bass stirs; treble adds more. |

The images are frame 120 of `scripts/capture_custom_milk_screenshots.mjs` (the WASM build
in headless Chromium, software WebGL).

## Batch 1 and 2 rework

Rendered from a clean start, none of the twelve drew what its brief describes:

| Preset | Showed | Cause |
|--------|--------|-------|
| `orbital_rave_neon` | black | no light source |
| `orbital_rave_zephyr`, `orbital_rave_aurora`, `shader_swarm_galaxy` | a plain disc, faint bars, a faint glow | no light source |
| `shader_swarm_reactive`, `shader_swarm_candy` | flat colour or white | feedback gain above 1, no decay |
| `redwood_dreams_canopy`, `redwood_dreams_firefly` | flat green with white blocks | warp lerped to one colour every frame |
| `redwood_dreams_fog` | a white ring around black | the same, under a white edge fog |
| `cinematic_pedal_steel_watershed`, `_horizon`, `_rain` | white oval, mostly black, flat tan | the same |

A custom warp shader is not faded by `fDecay`, and these presets set `fWaveAlpha=0.001` with no
shapes, so the feedback loop either died or converged on a constant. The screenshot capture
passed them anyway: it loaded each preset with the host's 17-second soft cut and took the frame
after 120 frames, so the picture was still mostly the idle preset. The capture now cuts hard.

Each now draws its own bounded source (in the warp shader, the composite, or both) and decays the
feedback. Titles, lanes, tags and audio mappings are kept; the pictures are new.

## Checks

- `node scripts/audit_presets.mjs presets/custom`: 40/40 clean, 0 errors, 0 warnings.
- `PresetCompat` and `PresetCompatWgsl`: the 39 curated presets with shaders (of 40) transpile to GLSL and WGSL.
- `scripts/check_wgsl_corpus.sh` (naga 30.0.2) and `tests/webgpu/wgsl_parity.mjs`: every curated
  module is valid and within the WebGPU/WebGL 2 tolerance.
- WASM capture: 40/40 (`screenshots/custom_milk_baseline/capture_report.json`).
- **60 fps is not verified.** No real GPU was available; every render here is software
  rasterized. Run `?benchmark=1` on target hardware before featuring these on a low-end device.
