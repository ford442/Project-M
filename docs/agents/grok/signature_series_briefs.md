# Signature Series — creative briefs (batch 1)

Seed briefs for AI agents. Copy one brief per generation task into
[`preset_generation_prompt.md`](preset_generation_prompt.md) sessions.

---

## orbital_rave_zephyr

- **Lane:** Zephyr Orbital · `orbital_rave_*`
- **Music:** uptempo electronic, drum & bass, festival drops
- **Look:** cyan/magenta neon tunnel; kaleidoscope segments; bass pumps tunnel depth
- **Audio:** `bass_att` → tunnel scale + hue; `treb_att` → strobe on composite highlights
- **Avoid:** heavy CPU per_pixel; muddy brown palette

---

## orbital_rave_neon

- **Lane:** Zephyr Orbital
- **Music:** synthwave / electro house
- **Look:** dual-ring orbit trails, electric blue + hot pink, faster spin than zephyr
- **Audio:** `bass` hits widen warp; `mid_att` shifts ring color

---

## cinematic_pedal_steel_watershed

- **Lane:** Watershed · `cinematic_pedal_steel_*`
- **Music:** pedal steel, ambient country, slow ballads
- **Look:** golden hour grade, soft vignette, horizontal drift like landscape pan
- **Audio:** `mid_att` warms shadows; gentle `vol` bloom in composite

---

## cinematic_pedal_steel_horizon

- **Lane:** Watershed
- **Music:** cinematic ambient, long pads
- **Look:** blue hour horizon band, film grain hint, very slow zoom out
- **Audio:** `bass_att` subtle letterbox pulse (vignette breathing)

---

## redwood_dreams_canopy

- **Lane:** Redwood · `redwood_dreams_*`
- **Music:** nature ambient, acoustic, low energy
- **Look:** deep green canopy, vertical upward drift, dappled light rays in composite
- **Audio:** `mid` drives sun shaft intensity; calm when quiet

---

## redwood_dreams_fog

- **Lane:** Redwood
- **Music:** misty morning, minimal percussion
- **Look:** desaturated greens, fog washes edges, soft echo in warp
- **Audio:** overall `vol` modulates fog density via composite lerp

---

## shader_swarm_candy

- **Lane:** Candy World · `shader_swarm_*`
- **Music:** playful pop, chiptune, bubblegum bass
- **Look:** pastel candy colors; 4–6 offset samples in warp = particle swarm
- **Audio:** `treb_att` increases swarm spread and sparkle

---

## shader_swarm_reactive

- **Lane:** Candy World
- **Music:** funk / disco edits with sharp hats
- **Look:** rainbow swarm orbits center; beat-synced composite flashes (subtle)
- **Audio:** `bass_att` + `treb_att` split — bass pulls inward, treble adds sparks

---

## orbital_rave_aurora (batch 2)

- **Lane:** Zephyr Orbital
- **Music:** ambient techno, downtempo electronic
- **Look:** cyan/teal aurora curtains in a slower tunnel; softer than zephyr
- **Audio:** `mid_att` → palette; `treb_att` → composite shimmer

---

## cinematic_pedal_steel_rain (batch 2)

- **Lane:** Watershed
- **Music:** rainy ambient, pedal steel ballads
- **Look:** window-rain UV ripples, sparse drops, warm grade
- **Audio:** `mid_att` warms composite tint

---

## redwood_dreams_firefly (batch 2)

- **Lane:** Redwood
- **Music:** summer evening, acoustic
- **Look:** forest drift + treble twinkles (fireflies in composite)
- **Audio:** `treb_att` drives spark intensity

---

## shader_swarm_galaxy (batch 2)

- **Lane:** Candy World
- **Music:** space ambient, downtempo
- **Look:** deep-blue spiral swarm, galactic core glow
- **Audio:** `bass_att` + `mid_att` tint the swarm

---

## Expansion ideas (batch 2 — shipped 2026-07)

- `orbital_rave_aurora` — slower orbital, northern-lights palette ✓
- `cinematic_pedal_steel_rain` — Watershed rain-on-window refraction in warp ✓
- `redwood_dreams_firefly` — treble twinkles as fireflies (composite) ✓
- `shader_swarm_galaxy` — deeper blues, spiral swarm ✓

See [`docs/SIGNATURE_SERIES_BATCH2.md`](../../SIGNATURE_SERIES_BATCH2.md) for release notes.

## orbital_rave_pulsar (batch 3)

- **Lane:** Zephyr Orbital
- **Music:** festival drops, big-room house
- **Look:** grid tunnel with a pulsar at its far end; four rotating beams leave trails
- **Audio:** `bass` hits kick the pulses and brighten the rings; `treb_att` lights the tunnel's spokes

---

## cinematic_pedal_steel_dusk (batch 3)

- **Lane:** Watershed
- **Music:** pedal steel ballads, alt-country
- **Look:** purple-hour highway: crescent moon, ridges, rolling lane paint, receding tail lights
- **Audio:** `bass_att` sets the driving speed and headlight pool; `mid_att` warms the sunset band

---

## redwood_dreams_stream (batch 3)

- **Lane:** Redwood
- **Music:** acoustic, nature ambient
- **Look:** trunks and low sun over a creek that reflects them through moving water; drifting leaves
- **Audio:** `bass_att` deepens the ripples; `mid_att` brightens the sun; `treb_att` the glints

---

## shader_swarm_sugar (batch 3)

- **Lane:** Candy World
- **Music:** bubblegum bass, hyperpop
- **Look:** saturated sprinkles swirling in a striped candy bowl
- **Audio:** `bass_att` stirs faster; `treb_att` adds sprinkles

---

## Writing a brief that renders

A custom warp shader replaces the engine's decay, and most presets set `fWaveAlpha=0.001`
with no shapes. Say in the brief where the light comes from (a source drawn by the warp
shader, a scene drawn by the composite, a wave or a shape) and how the feedback decays.
Check the draft from a clean start (`projectm-render`, [`docs/OFFLINE_RENDER.md`](../../OFFLINE_RENDER.md)):
a capture that switches into the preset can show the previous preset's picture in its feedback.

## Expansion ideas (batch 4+)

- `orbital_rave_lattice` — wireframe solids in the tunnel, `pm_beat_phase` kicks
- `cinematic_pedal_steel_first_light` — dawn variant of Dusk
- `redwood_dreams_rainfall` — drops on the Stream's water
- `shader_swarm_fizz` — rising soda bubbles

---

## cinematic_pedal_steel_ripples (Milkdrop+)

- **Lane:** Watershed
- **Music:** pedal steel, slow ballads
- **Look:** a lake at sunset, clouds and sun reflected; rings spread, cross and fade
- **Audio:** each `bass` hit drops something into the water; `mid_att` lights the clouds, `treb_att` the glints
- **Block:** `feedback_count=3` (height now, height one frame ago)

---

## orbital_rave_gyroid (Milkdrop+)

- **Lane:** Zephyr Orbital
- **Music:** techno, neon club
- **Look:** a latticed ring with moons, turning, dragging its light into the wormhole behind it
- **Audio:** `bass_att` turns it, `bass` hits swell and flash it, `treb_att` grows the moons
- **Block:** `raymarch_shader_`, 48 steps, warp layer

---

## shader_swarm_confetti (Milkdrop+)

- **Lane:** Candy World
- **Music:** bubblegum pop, hyperpop
- **Look:** a confetti fountain over a turning lollipop, sugar dust with trails around it
- **Audio:** `bass` hits throw the confetti higher, `treb_att` brightens the dust
- **Block:** `particles_0_` (overlay), `particles_1_` (feedback)

---

## redwood_dreams_grove (Milkdrop+)

- **Lane:** Redwood
- **Music:** ambient folk, field recordings
- **Look:** low-poly redwoods at four depths in drifting morning mist, sun behind them
- **Audio:** `bass_att` sways the trees, `mid_att` warms the sun, `treb_att` lights the motes
- **Block:** four `mesh_N_` layers
