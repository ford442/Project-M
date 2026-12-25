# Signature Series — Preset Creation Workflow

Repeatable pipeline for high-quality new `.milk` presets, from visual/music idea through
AI generation, B3HD demo iteration, optimization, and commit with metadata.

Companion to [`PRESET_ROADMAP.md`](PRESET_ROADMAP.md) (issue [#113](https://github.com/ford442/Project-M/issues/113))
and [`presets/agent_manifest.json`](../presets/agent_manifest.json).

## End-to-end flow

```mermaid
flowchart LR
  A[Idea + brief] --> B[AI draft .milk]
  B --> C[Static audit]
  C --> D[Parse/transpile validate]
  D --> E[B3HD demo + hot-reload]
  E --> F[Iterate / optimize]
  F --> G[Screenshot + manifest]
  G --> H[Commit with metadata]
```

| Step | What | Command / tool |
|------|------|------------------|
| 1. **Idea** | One-paragraph visual + music mood; tie to a project lane (see below) | `docs/agents/grok/signature_series_briefs.md` or `docs/milk0xx_creative_brief.md` template |
| 2. **Generate** | Grok / Kimi / Claude draft using pitfall checklist | `docs/agents/grok/preset_generation_prompt.md` |
| 3. **Static audit** | Hazards, tier, GPU migration hints | `node scripts/audit_presets.mjs presets/custom/your_preset.milk` |
| 4. **Validate** | Parse + HLSL→GLSL transpile (no GPU) | `scripts/kimi_validate_preset.sh presets/custom/your_preset.milk` |
| 5. **Demo** | Live edit, audio reactivity, 60fps check | B3HD: `html/projectm-core.html?devPreset=1&localPresets=1` |
| 6. **Optimize** | Move heavy `per_pixel` → `warp_`/`comp_` `shader_body`; benchmark | [`docs/BENCHMARKING.md`](BENCHMARKING.md), `scripts/optimize.sh --bench wasm` |
| 7. **Capture** | Reference screenshot for picker badges | `node scripts/capture_custom_milk_screenshots.mjs` (optional) |
| 8. **Manifest** | Picker + agent registry | `node scripts/generate_custom_preset_manifest.mjs` |
| 9. **Commit** | Metadata header in file + manifest/agent_manifest update; `git add -f` the preset (`.gitignore` ignores `presets/custom`) | See [Metadata block](#metadata-block) |
| 10. **Promote** | Draft/quarantine → `presets/custom/` | `node scripts/promote_preset.mjs <file> --skip-capture-check` |

## Project lanes (creative direction)

Tie each preset to at least one lane so the Signature Series stays coherent across demos
and sibling projects:

| Lane | Prefix | Mood | Audio focus | Example sibling project |
|------|--------|------|-------------|-------------------------|
| **Zephyr Orbital** | `orbital_rave_*` | Neon orbit, tunnel spirals, rave energy | `bass_att` → spin/warp speed | Zephyr orbital visualizer |
| **Watershed** | `cinematic_pedal_steel_*` | Warm amber, slow pans, film grain | `mid_att` → color grade | Watershed ambient sets |
| **Redwood** | `redwood_dreams_*` | Forest greens, mist, gentle drift | Low `vol` → fog density | Redwood / nature installs |
| **Candy World** | `shader_swarm_*` | Playful candy palette, particle swarms | `treb_att` → sparkle/swarm | Candy World UI skins |

Expand on the successful **`fractal_echo_*`** pattern: GPU `shader_body` for warp/composite,
minimal CPU `per_pixel` (`zoom`/`rot`/`warp` constants only), `q1..q12` bridge in `per_frame`.

## AI generation (Grok / Kimi / Claude)

1. Copy `docs/agents/grok/preset_generation_prompt.md` into your agent session.
2. Attach a creative brief (`docs/agents/briefs/milk011_creative_brief.md` as reference) or a row from
   `docs/agents/grok/signature_series_briefs.md`.
3. Require output: single `.milk` file with metadata header (below).
4. Run `docs/agents/grok/preset_review_checklist.md` before accepting the draft.

**Kimi CLI quick loop:**

```bash
# Validate after each edit
scripts/kimi_validate_preset.sh presets/custom/orbital_rave_zephyr.milk cmake-build-verify

# Upgrade pass (optional)
scripts/kimi_upgrade_preset.sh presets/custom/orbital_rave_zephyr.milk
```

## B3HD demo — hot-reload & live editing

Enable the developer panel:

```
html/projectm-core.html?devPreset=1&localPresets=1
```

Optional poll a preset file from a local static server (e.g. `python -m http.server 8765`):

```
?devPreset=1&devPresetUrl=http://127.0.0.1:8765/custom_milk_fixed/orbital_rave_zephyr.milk&devPollMs=1500
```

Features (`html/projectm-preset-dev.js`):

- **Drop / file picker** — reload on select (extends `localPresets=1`).
- **Poll URL** — auto-reload when the file changes (ETag / length).
- **Inline editor** — edit `.milk` text, `Ctrl+S` / Apply to reload.
- **Param tweaker** — sliders for `fDecay`, `zoom`, `rot`, `warp`, wave RGB; Apply patches header values.

TOML authoring (optional):

```bash
node scripts/toml_to_milk.mjs presets/drafts/orbital_rave_zephyr.toml -o presets/custom/orbital_rave_zephyr.milk
```

Then open the demo with `devPresetUrl` pointing at the output file.

## Optimization checklist (before merge)

- [ ] `per_pixel` ≤ 3 lines OR logic moved to `warp_`/`comp_` `shader_body`
- [ ] A light source and a decay: a custom warp shader is not faded by `fDecay`. Render from a clean start
  (`projectm-render`, [`OFFLINE_RENDER.md`](OFFLINE_RENDER.md)) and look at the frames; a capture that
  switches into the preset can carry the previous picture in its feedback
- [ ] `node scripts/audit_presets.mjs` → tier `light` or `medium` (not `heavy` without warp shader)
- [ ] `scripts/kimi_validate_preset.sh` exits 0
- [ ] B3HD holds **≥ 55 fps median** on target hardware (`?benchmark=1` or `scripts/benchmark_presets_wasm.mjs`)
- [ ] No `preset_switch_failed` in console; `is_preset_ready()` within ~5s

## Metadata block

Every Signature Series preset **must** start with:

```milk
// Signature Series | orbital_rave | Zephyr Orbital
// tags: rave, orbital, bass-reactive, medium
// author: your-handle
// project: zephyr-orbital
// music: uptempo electronic / drum & bass
```

A preset built on the `pm_*` variables adds `pm-rhythm` to its tags.

Register the file in `presets/agent_manifest.json` → `signature_series.presets` after validation.

## First batch (2026-07)

| File | Lane | Status |
|------|------|--------|
| `orbital_rave_zephyr.milk` | Zephyr Orbital | draft |
| `orbital_rave_neon.milk` | Zephyr Orbital | draft |
| `cinematic_pedal_steel_watershed.milk` | Watershed | draft |
| `cinematic_pedal_steel_horizon.milk` | Watershed | draft |
| `redwood_dreams_canopy.milk` | Redwood | draft |
| `redwood_dreams_fog.milk` | Redwood | draft |
| `shader_swarm_candy.milk` | Candy World | draft |
| `shader_swarm_reactive.milk` | Candy World | draft |

Target: **5–10** presets in the first batch; expand with `orbital_rave_*` / `shader_swarm_*` variants once the workflow is stable.

## Batch 2 (2026-07)

| File | Lane | Status |
|------|------|--------|
| `orbital_rave_aurora.milk` | Zephyr Orbital | curated (capture pending) |
| `cinematic_pedal_steel_rain.milk` | Watershed | curated (capture pending) |
| `redwood_dreams_firefly.milk` | Redwood | curated (capture pending) |
| `shader_swarm_galaxy.milk` | Candy World | curated (capture pending) |

Release notes: [`SIGNATURE_SERIES_BATCH2.md`](SIGNATURE_SERIES_BATCH2.md)

## Rhythm batch (2026-10)

Showcases for the `pm_*` musical-time variables
([`MILK_PRESET_GUIDE.md`](MILK_PRESET_GUIDE.md#musical-time-pm_-variables)): motion that
lands *on* the beat and changes with the song's structure, instead of thresholding
`bass_att`. Both fall back to classic audio reactivity while the tempo is unknown
(`pm_rhythm_conf`), and `PerPixelGpuRenderTest.RhythmShowcasePresetsFollowTheRhythm`
checks that they render and follow the rhythm values.

| File | Lane | Musical time used | Status |
|------|------|-------------------|--------|
| `orbital_rave_beatlock.milk` | Zephyr Orbital | Kick on `pm_beat_phase`, one tunnel segment per bar (`pm_bar_phase`), fold count per `pm_section`, downbeat flash | curated (capture pending) |
| `shader_swarm_onsets.milk` | Candy World | Kick bloom (`pm_onset_lo`), hi-hat sparkle (`pm_onset_hi`), palette by `pm_centroid`, folds per `pm_section` | curated (capture pending) |

Try them with `projectm-core.html?switchOn=bars&transitionBeats=1&rhythmDebug=1`.

## Batch 3 (2026-12)

| File | Lane | Status |
|------|------|--------|
| `orbital_rave_pulsar.milk` | Zephyr Orbital | curated, captured |
| `cinematic_pedal_steel_dusk.milk` | Watershed | curated, captured |
| `redwood_dreams_stream.milk` | Redwood | curated, captured |
| `shader_swarm_sugar.milk` | Candy World | curated, captured |

Release notes: [`SIGNATURE_SERIES_BATCH3.md`](SIGNATURE_SERIES_BATCH3.md). The same drop
reworked the twelve batch 1 and 2 presets above, which did not render their briefs from a
clean start.

## Milkdrop+ batch (2026-12)

One showcase per `[pm_ext]` block ([`MILK_PRESET_GUIDE.md`](MILK_PRESET_GUIDE.md#the-pm_ext-section)). Each is a complete preset without its
block, which is what Milkdrop and older builds show.

| File | Lane | Block | Status |
|------|------|-------|--------|
| `cinematic_pedal_steel_ripples.milk` | Watershed | `feedback_count=3`: a wave equation, 16 bits per height | curated (capture pending) |
| `orbital_rave_gyroid.milk` | Zephyr Orbital | `raymarch_shader_` in the warp layer | curated (capture pending) |
| `shader_swarm_confetti.milk` | Candy World | two `particles_N_` systems, one per layer | curated (capture pending) |
| `redwood_dreams_grove.milk` | Redwood | four `mesh_N_` layers of one glTF file | curated (capture pending) |

Release notes: [`SIGNATURE_SERIES_MILKDROP_PLUS.md`](SIGNATURE_SERIES_MILKDROP_PLUS.md)

A mesh a preset names goes next to it in `presets/custom/` (`git add -f`), written by
`scripts/generate_preset_meshes.py` so that its origin is known. `deploy.py --with-presets` uploads it to `textures/`,
where the page looks for it.

## Promotion criteria (draft → presets/custom)

`scripts/promote_preset.mjs` enforces:

1. Static audit — zero `error` findings
2. Transpile — `kimi_validate_preset.sh` passes (when build dir exists)
3. Tier — `light` or `medium` (unless `--allow-heavy`)
4. Capture — no `broken` entry in `screenshots/custom_milk_baseline/capture_report.json` (skip with `--skip-capture-check` for new presets)

Quarantined presets live in `presets/quarantine/`; see `presets/quarantine/README.md`.

## Related docs

- [`kimi_preset_authoring_plan.md`](agents/kimi_preset_authoring_plan.md) — Kimi runbook, pitfall list
- [`WRITING_NEW_MILK_PRESETS_GUIDE.md`](WRITING_NEW_MILK_PRESETS_GUIDE.md) — Milkdrop equation reference
- [`PERFORMANCE.md`](PERFORMANCE.md) — Profiling and 60fps governor
- [`docs/agents/grok/preset_review_checklist.md`](agents/grok/preset_review_checklist.md) — Agent review gate
