Minimal presets for the `[pm_ext]` section (#398, `docs/MILK_PRESET_GUIDE.md` "The [pm_ext] section").

- `40x`: the audio textures (`audio_tex=1`), which this build renders.
- `41x`: one preset per block. `413`, `414`: feedback buffers (`feedback_count`), rendered.
  `412`, `415`: the raymarch pass in both layers, rendered. `410`: a particle system, rendered. `411`: a mesh,
  rendered; its `test-cube.glb` is written by `scripts/generate_preset_meshes.py`. Without its block each renders as
  its base preset, which is also what Milkdrop and other players show.
- `490`: a section from a newer format version, with unknown keys and values out of range.

PresetCompat, PresetCompatPrepared, PresetCompatWgsl, the render-hash corpus
(`scripts/render_hash_corpus.sh`) and the `fuzz_preset_ext` and `fuzz_gltf_mesh` seeds cover this directory.
