Minimal presets for the `[pm_ext]` section (#398, `docs/MILK_PRESET_GUIDE.md` "The [pm_ext] section").

- `40x`: the audio textures (`audio_tex=1`), which this build renders.
- `41x`: the blocks this build reads, checks and clamps but does not render yet (particles,
  mesh, raymarch, feedback buffers). Each renders as its base preset, which is also what
  Milkdrop and other players show.
- `490`: a section from a newer format version, with unknown keys and values out of range.

PresetCompat, PresetCompatPrepared, PresetCompatWgsl, the render-hash corpus
(`scripts/render_hash_corpus.sh`) and the `fuzz_preset_ext` seeds cover this directory.
