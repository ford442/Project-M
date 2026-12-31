# Mash-ups and mutations

A new preset from the parts of others, checked before it is kept (#431). Press
**Mash-up** on `projectm-core.html` (or `M` on `projectm_panel2.1ink`), again
until one is good, then **Keep** it, download it or copy a link to it.

It is host-page code: the engine loads an ordinary `.milk` text.

| Module | What it does |
|--------|--------------|
| `html/projectm-mashup.ts` | split a preset into parts, put parts together, mutate numbers; pure text handling |
| `html/projectm-mashup-recipe.ts` | the corpus manifest, seeded donor choice, the recipe and its link text |
| `html/projectm-mashup-judge.ts` | is a picture black, white, flat or frozen |
| `html/projectm-mashup-session.ts` | load, check, retry, undo, locks, evolve; no DOM |
| `html/projectm-mashup-store.ts` | saved mash-ups in IndexedDB |
| `html/app-shell/mashup.js`, `mashup-ui.js` | the page's commands and panel, loaded on first use |
| `html/context/mashup.ts` | `ProjectMContext.mashup()` |

## The parts

| Slot | From the donor |
|------|----------------|
| General | decay, built-in wave, borders, motion vectors, echo and filters |
| Motion | per-frame and per-pixel equations, and the values they start from (`zoom`, `rot`, ...) |
| Waves and shapes | `wavecode_*`, `shapecode_*` and their equations |
| Warp shader | `warp_*` and its passes |
| Composite shader | `comp_*` and its passes |
| Layers (optional) | the `[pm_ext]` section: particles, meshes, raymarch; one mash-up in five gets one, and the engine's cost limits apply as to any preset |

Parts read variables that other parts set. When a wave, shader or layer reads
`q` values or per-frame variables that the chosen motion does not set, the
donor's own per-frame equations for them are added, renamed where they would
collide with the motion's. Donor choice also prefers a motion that already sets
what the others read.

`composeMilk()` renumbers equation lines, writes `PSVERSION*` to match the
shaders it took, and leaves out shader code that version does not allow. Every
file starts with comment lines that name its donors, seed and corpus version.

Preset text is untrusted. It is parsed the way the engine parses it
(`PresetFileParser`), never evaluated, limited to 1 MiB, and comments from a
donor cannot become directives.

## Mutate

Mutate changes numeric header values inside the ranges each one accepts, turns
colors in HSV (so they do not end as mud) and nudges constants in equations.
Shader code is left alone. A mutation is part of the recipe, so it survives a
link; the newest 24 are kept.

## The check

A candidate loads on the running engine while the preset before it keeps
playing (the engine's prepare thread). Once it is on screen the page looks at
seven frames over about a second and rejects a picture that is black, white,
one flat color or not moving, or a load that logged an engine error. After five
attempts it gives up: **Mash-up** shows a normal preset, while re-roll, mutate
and links go back to what was playing. "Passes" means it is a picture that
moves, not that it is a good one.

It judges the live picture rather than rendering in a second, hidden engine:
creating one took about 94 ms on the main thread, longer than the 50 ms a
mash-up may cost a frame.

- **The cut is hard.** The web host's soft cut takes 17 s.
- **The flash limiter is on** ([`FLASH_LIMITER.md`](FLASH_LIMITER.md)) whenever
  a generated preset is on screen, and cannot be switched off until it leaves.
- **A fade is waited out.** A new preset starts from the old picture, and the
  limiter lets brightness change only gradually, so a black preset looks lit at
  first. While the brightness keeps moving one way the check takes more frames,
  up to about 6 s more, and judges the newest seven.
- **A hidden page** draws nothing, so the candidate is accepted unseen.

The thresholds are `LIMITS` in `projectm-mashup-judge.ts`. Of the 487 presets in
the collection, 416 pass the same judge (rendered natively): the others are
dark, static or log an error. Of 100 mash-ups with seed 1, 90 pass at the first
attempt and all 100 within five; `build_linux.yml` requires 95.

## Commands, panel, evolve

`mashup`, `mutateMashup`, `undoMashup`, `keepMashup`, `rerollMashup` (slot
0..5), `lockMashupSlot`, `evolveMashup` and `showMashup` are commands in
`projectm-commands.ts`, so the panel, keyboard shortcuts (`M`, `X`, `Z`, `K`, on
pages that have shortcuts) and the phone remote share them.

The panel shows each part's donor, with **Keep** (lock that part, change the
rest) and re-roll. **Evolve** re-rolls one unlocked part every 4, 8 or 16 bars,
or at each section change (the engine's `bar` and `section` events).

The preset lock stops mash-ups too. Like any preset, a mash-up is replaced by
the next automatic switch: lock it, or **Keep** it.

## Keeping and sharing

**Keep** stores the preset's text, name, seed and donors in IndexedDB
(`projectm-mashups`). Saved ones are listed in the panel, not among the file
favorites. **Download .milk** saves the file itself.

**Copy Link** on a mash-up gives `?mashup=1.<corpus>.<seed>.<donors>...`: the
same donors, seed, locks and mutations. A link made before the collection
changed still opens if its donors exist, and says it may look different.

The random values of the engine are seeded from the recipe's seed, as with
[replay links](HOST_LAYER.md#replay-links).

## SDK

```js
const made = await context.mashup({ corpusUrl: '/mashup_corpus.json' });
// { name, seed, donors, recipe, text } or null
await context.mashup({ recipe: made.recipe }); // the same preset again
```

`corpusUrl` defaults to `mashup_corpus.json` next to the WASM bundle. The
`@projectm/web` package does not carry the corpus or its presets: a packaged
host serves them and passes `corpusUrl`, and `presetBases` if the presets are
not under `custom_milk_fixed/` and `weeks_presets/`.

## The corpus

`html/mashup_corpus.json` lists the presets mash-ups are made from, what each
has to give, and which of its parts the engine rejects (never taken). It is
generated; regenerate it after adding, removing or editing a preset in
`presets/custom` or `presets/weeks` (a test fails otherwise):

```bash
node scripts/generate_mashup_corpus.mjs
```

Presets that need a depth map or a live texture are left out. `deploy.py` ships
the manifest; `--with-presets` ships the presets it names.

The rejected parts are in `scripts/mashup_faulty_parts.json`, written by:

```bash
node scripts/mashup_batch.mjs <projectm-render> --originals --write-faults
```

## Scripts and tests

Make candidates in bulk, for a person to curate into `presets/`:

```bash
node scripts/mashup_batch.mjs <projectm-render> --count 100 --seed 1 --out mashups/
```

Check that every preset renders the same frames after split and compose:

```bash
node scripts/check_mashup_roundtrip.mjs <projectm-render>
```

`tests/web/projectm-mashup*.test.mjs` cover the modules, including malformed
input. `tests/wasm-smoke/mashup_page.mjs` drives the real page with a built
bundle, in the render worker and on the main thread.
