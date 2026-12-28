# Preset metadata format

Presets in the B3HD demo are indexed for search, filtering, quality-weighted random
selection, and the **Featured / Signature** pack. Metadata can live in **header
comments** (preferred), an optional **sidecar JSON**, or be merged from the static
audit report at manifest build time.

## Header comments (in `.milk`)

Place before `MILKDROP_PRESET_VERSION`:

```milk
// Signature Series | orbital_rave | Zephyr Orbital
// tags: rave, orbital, bass-reactive, signature
// tier: medium
// reactivity: high
// author: projectM-signature-batch-2026-07
// version: 1
// project: zephyr-orbital
// featured: true
// music: uptempo electronic
```

| Field | Values | Used for |
|-------|--------|----------|
| `tags` | comma-separated lowercase tokens | Search, filter chips |
| `tier` | `light`, `medium`, `heavy` | Performance filter; overrides audit heuristic when set |
| `reactivity` | `none`, `low`, `medium`, `high` | Audio-reactivity filter |
| `author` | free text | Display, attribution |
| `version` | semver or integer | Cache invalidation |
| `project` | lane id (`zephyr-orbital`, `watershed`, …) | Featured pack grouping |
| `featured` | `true` / `false` | Featured pack membership hint |
| `music` | free text | Description / search |
| `feedback` | `8bit` | **Read by the engine**, see below |

The first non-metadata `//` line (or `Signature Series | …` line) becomes the picker
**label** when it reads like a title.

### `feedback: 8bit`

Unlike the other fields, this one changes how the preset renders. Milkdrop's feedback loop
runs in 8 bits per channel, or in 16-bit float when the host asks for it
(`projectm_set_feedback_precision()`, `?feedback=16`; [`EMSCRIPTEN.md`](EMSCRIPTEN.md#feedback-precision)).
Nearly every preset looks the same or cleaner in 16 bits. A few depend on the rounding: they
need it to stop a feedback loop that otherwise grows, or to keep one alive that otherwise dies.
Those carry

```milk
// feedback: 8bit
```

and always run in 8 bits. The first `// feedback:` line in the file counts, whatever the case
and spacing; any other value is ignored. It is not read from the sidecar JSON.

`scripts/check_feedback_precision.py <projectm-render> [preset...]` renders each preset both ways
and lists those whose mean brightness moves by more than 20/255. These carry the line today:

| Preset (in `presets/`) | 8-bit | 16-bit |
|---|---|---|
| `weeks/Goody - Need - Ascendant remix nz+ harem nurse.milk` | 138 | 181 |
| `weeks/Zylot - Paint Spill (Music Reactive Paint Mix) nz+ awful universe of perturbing thee potentiates 4 wreathardths unli.milk` | 110 | 83 |
| `weeks/Zylot - Paint Spill (Music Reactive Paint Mix) nz+ jailbreak your life, not your iphone.milk` | 34 | 74 |
| `weeks/Zylot - Paint Spill (Music Reactive Paint Mix) nz+ nanobot jag-gel.milk` | 101 | 134 |
| `weeks/a boring mash.milk` | 67 | 10 |
| `weeks/cpe domains flacc - limited set of novelty from brain depending on mood sroams diemond daemon vhespre.milk` | 150 | 218 |
| `weeks/fleekus flokus - fucking violent and insane homicidal air molecules - beat code experiment2 gss.milk` | 39 | 77 |
| `weeks/i own everything, i own nothing, i produce everything, i produce nothing more than just a false prophet, charlatan, and a cult leader, l ron hubbard is a philosopher.milk` | 4 | 31 |
| `weeks/ougiel.milk` | 56 | 133 |

## Sidecar JSON (optional)

`presets/custom/my_preset.milk.meta.json`:

```json
{
  "tags": ["nebula", "signature"],
  "tier": "medium",
  "reactivity": "high",
  "author": "human",
  "version": 2,
  "project": "zephyr-orbital",
  "featured": true,
  "weight": 10,
  "label": "Nebula Core"
}
```

Sidecar fields override header comments. `weight` (1–20) tunes quality-weighted random
selection in the demo.

## Generated catalog fields

`scripts/generate_custom_preset_manifest.mjs` and `scripts/build_featured_pack.mjs`
emit entries like:

```json
{
  "file": "milk011.milk",
  "label": "Nebula Core WASM upgrade v2",
  "status": "ok",
  "meanRgb": 2.57,
  "tags": ["signature", "nebula"],
  "tier": "medium",
  "reactivity": "high",
  "author": "kimi",
  "version": 1,
  "project": null,
  "featured": true,
  "weight": 12
}
```

- **`status`**: `ok` | `broken` | `unknown` — from screenshot capture baseline
- **`tier` / `reactivity`**: header → sidecar → `docs/preset_audit_report.json` → heuristic
- **`weight`**: computed for weighted random (higher = more likely on “Random ✓”)

## Demo consumption

| File | Role |
|------|------|
| `html/custom_presets_manifest.json` | Full `presets/custom/` catalog |
| `html/featured_pack_manifest.json` | Curated 30–50 showcase presets (custom + optional weeks) |
| `html/projectm-preset-library.js` | Filter, favorites, weighted pick, cache |
| `html/projectm-preset-picker.js` | Browser UI |

Enable enhanced picker: `?presetLibrary=1` (default ON when manifest includes `schemaVersion` ≥ 2).

Favorites persist in `localStorage` (`projectm:presetFavorites`). Featured pack bytes
cache in IndexedDB (`projectm-preset-cache`).

## Maintenance

```bash
# Regenerate catalogs after adding/editing presets
node scripts/generate_custom_preset_manifest.mjs
node scripts/build_featured_pack.mjs

# Optional: refresh audit tiers first
node scripts/audit_presets.mjs presets/custom --json docs/preset_audit_report.json
```
