# Weeks on Fire presets

Original Milkdrop 2 presets for projectM, themed on the Weeks on Fire short-film series.
Each one draws its whole scene on the GPU (warp and composite shaders, `PSVERSION_WARP=3`,
`PSVERSION_COMP=3`), follows the music through projectM's musical-time variables (`pm_*`,
`docs/MILK_PRESET_GUIDE.md` "Musical Time") and falls back to classic `bass_att` reactivity
while the tempo is unknown. The metadata header of each file (`tags`, `tier`, `reactivity`,
`music`, `project: weeks-on-fire`) follows `docs/PRESET_METADATA.md`.

| File | Scene | Waves and shapes | Look |
|---|---|---|---|
| `wof_laser_serpent.milk` | Episode 3, Laser Snakes | Two serpents (waves 0 and 1), each body following its head along a Lissajous path; glowing heads (shape 0) | Neon green and cyan on a black-teal void; trails cool green to teal to blue; three swept laser beams through smooth haze; chromatic aberration on the kick |
| `wof_burning_cabaret.milk` | Cabaret fire | Rising embers (wave 0), the spectrum feeding the flame line (wave 1), sequins glinting on the hi-hats (shape 0) | Flame tongues of noise-driven height that cool white to gold to crimson; velvet curtain folds; a swaying gold spotlight; a marquee of bulbs chasing on the bar |
| `wof_hoa_morning_after.milk` | Episode 4, HOA / Morning After | Seven HOA memo sheets tumbling and falling (shape 0), a compliance chart from the spectrum (wave 0) | Ruled legal-pad paper with a red margin; cold blue-grey smoke rising off the sheets; paper edges smouldering orange on the kick; pale dawn from the upper right |
| `wof_night_basketball_court.milk` | Night basketball cutaways | Cyan and magenta lasers sweeping from the light towers (waves 0 and 1), a ball that hits the floor on the beat (shape 0) | A court in perspective with lane, free-throw circle and three-point arc, a glossy floor reflecting the lights, backboard with an LED edge, orange rim, floodlight cones, a colour strobe on the beat |

## How they are built

Shared structure, so the four behave alike in a playlist:

- **Q bridge** (per-frame code to shaders, waves and shapes):

  | q | Meaning |
  |---|---|
  | `q1` | Kick envelope: `pow(1 - pm_beat_phase, 4)` scaled by the bass level when the tracker is sure (`pm_rhythm_conf`), `bass_att` above its average otherwise. A soft floor keeps the beat visible in quiet passages. |
  | `q2` | Mid energy (`mid_att`) |
  | `q3` | Treble / hi-hat sparkle (`treb_att`, `pm_onset_hi`) |
  | `q4` | Music clock: advances faster when the song is louder, so motion speeds up with the energy |
  | `q5` | Warp decay (the warp shaders apply it, Milkdrop 2 style) |
  | `q6` | Bar phase (`pm_bar_phase`, or a 120 BPM clock while unsure) |
  | `q7` | `1/aspecty`: custom waves multiply their y by it, so `y = 0.5 + py*q7` spans the screen height at any aspect ratio |
  | `q8` | `pm_section % 3`: each preset changes one detail (accent beam, curtain colour, dawn warmth) when the song changes section |
  | `q9` | Smoothed loudness |
  | `q10`-`q12` | Preset-specific (laser sweep, spotlight position, ball phase, strobe) |

- **No blowout.** New light enters the feedback buffer through waves and shapes, or through
  `max()` in the warp shader (the cabaret's flames), never by adding every frame. Composites end
  with a filmic shoulder (`1 - exp(-k*col)`) and `saturate()`. Once running, the mean stays
  between about 15 and 75 of 255 (Laser Serpent, neon on black, is the darkest; HOA the
  brightest), so a cut between them does not pump the brightness.
- **Smooth transitions.** The composite paints a backdrop on its own (haze, velvet, paper, the
  court), so the first frame is a finished picture and a soft cut never blends against black.
  Every radial and geometric term works in `(uv - 0.5) * aspect.xy`, so circles stay circles at
  any aspect ratio.
- **Smooth noise.** Flow fields, flames and haze read `sampler_noise_hq`/`noise_mq` (interpolated);
  `noise_lq` is per-texel white noise and is used for film grain only.
- **Cheap per-pixel code.** Two lines per preset (mesh zoom/rot/dx/dy) that lower to the GPU
  per-pixel path. At most 8 texture reads per pixel in any pass; audit tier `medium`.

Coordinate conventions these presets rely on: in shaders `uv.y` grows downward, and sampling
the previous frame at `uv + (0, d)` with `d > 0` moves the picture up. Custom shapes use
`x, y` in 0..1 over the full screen with `y` up. Custom waves use `y` up, scaled by the aspect
ratio (hence `q7`).

## Checking a change

```bash
# parse + HLSL -> GLSL transpile
scripts/kimi_validate_preset.sh presets/weeks/wof/wof_laser_serpent.milk
# static audit
node scripts/audit_presets.mjs presets/weeks/wof
# ctest: PresetCompat + prepared GLSL + WGSL for this folder, and the GPU render check
ctest --test-dir <build-dir> -R 'WeeksOnFire|PresetCompatWgsl' --build-config Release
xvfb-run -a <build-dir>/tests/libprojectM/Release/projectM-unittest --gtest_filter='PerPixelGpuRenderTest.WeeksOnFire*'
# offline render with music, and a soft cut into the next preset (docs/OFFLINE_RENDER.md)
<build-dir>/src/tools/projectm-render/Release/projectm-render --preset presets/weeks/wof/wof_burning_cabaret.milk \
    --then presets/weeks/wof/wof_hoa_morning_after.milk --audio song.flac --duration 20 --output - |
  ffmpeg -f rawvideo -pix_fmt rgba -s 1280x720 -r 60 -i - -i song.flac -vf vflip qa.mp4
```

`PerPixelGpuRenderTest.WeeksOnFirePresetsRender` fails if a preset's per-pixel code leaves the
GPU path, its first frame is nearly black, it saturates or washes out after 40 frames, or a
known tempo no longer changes the picture.

In the browser: `html/projectm-core.html?localPresets=1` (drop the `.milk` on the Local Preset
Loader) or `?devPreset=1&devPresetUrl=...` to hot-reload one while editing
(`docs/SIGNATURE_SERIES_WORKFLOW.md`). `deploy.py --with-presets` uploads this folder as
`weeks_presets/wof/`. The `?mode=weeks_on_fire` page lists only the top level of
`weeks_presets/`, so these four are not in its random pool yet.

## Music

Tuned on a synthetic 124 BPM track (intro, drop, breakdown) and `tests/tools/data/beat-10s.flac`.
They read best with:

- Laser Serpent: driving synth rock or electronic, 110-140 BPM
- Burning Cabaret: torch songs, swing, glam rock; the fire follows the kick and the spectrum, so slow songs give a low, smouldering fire
- HOA Morning After: deadpan indie, lo-fi, slow-burn post-rock
- Night Basketball Court: hip-hop, house, big-beat, 85-130 BPM; the ball needs a steady beat to land on it
