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
| `wof_house_of_mirrors.milk` | Episode 1, the glamorous swap | A rally in the mirrors: ball (shape 0) and red paddles that flash on the hit (shape 1), the waveform as the table line (wave 0) | A corridor of neon frames receding inside itself; two side panels bent like funfair glass; a low chandelier; the town glowing under the frame |
| `wof_fire_wheel.milk` | Episode 1, the wheel is on fire | Sparks flung off the rim and falling as ash (wave 0) | A burning ten-spoke wheel that kicks forward on the beat, in front of a gothic estate with lit lancet windows; reflection on the wet drive |
| `wof_laundry_room.milk` | Episode 2, the building's laundry room | Four pieces of laundry in each of eight drums (shape 0) | Every drum is its own vortex, turning against its neighbour; one dryer thumps on the beat and glows amber; fluorescent tubes, enamel, mopped floor |
| `wof_studio_huddle.milk` | Episode 2, the 480p studio huddle | A one-octave keyboard of twelve pads playing an eighth-note line (shape 0), the bass trace (wave 0) | A CRT feed: three writers under a softbox, a camera crane, the WEEK ON FIRE neon; scan lines, chroma lag, a rolling tracking band |
| `wof_laser_snake_battle.milk` | Episode 3, Halloween snake battle | Yellow, red and blue serpents with packed trails (waves 0 to 2), sparks where the beams land (wave 3) | Denser Laser Serpent: six beams in three colours, a different colour firing on each beat; night yard with moon, bare trees, jack-o'-lanterns, lit ground fog |
| `wof_hoa_item_three.milk` | Episode 4, the emergency HOA session | Two things that wave behind the window (waves 0 and 1) | Beige clubhouse and folding-chair residents; a violet portal behind blinds whose slats open on the kick; recycling-bin swatches, memo board, the Two at the back with wine |
| `wof_long_way_up.milk` | Episode 5, the ridge | Three signals ducting sideways from the tower (waves 0 to 2), campfire sparks (wave 3) | Mountains in haze under a golden, blue or night sky (one per section); a black lattice tower whose beacon marks the beat |
| `wof_night_highway.milk` | Episode 5, the drive | Street lamps stretching past (shape 0), the radio trace on the console (wave 0) | A bending two-lane road from behind a red-lit dashboard; the yellow line runs on the music clock; a KEEP GOING billboard comes by |
| `wof_cabaret_ballroom.milk` | Cabaret ballroom | Two dancers made of ribbon, left and right channel in the hems (waves 0 and 1) | A mirrorball whose light spots are cast onto wall and parquet in perspective; velvet; the city burning outside the arched windows |
| `wof_snow_on_glass.milk` | Ice and snow | A six-armed ice crystal whose needles are the spectrum (wave 0) | Frost creeping in from the edges, three layers of falling snow, a blurred city behind the pane; a section change melts the crystal back |
| `wof_neon_pachinko.milk` | Neon pachinko | Eight balls stepping down the pins, one row per eighth note (shape 0), coins on the jackpot (wave 0) | Neon tube frame, brass pins that light when hit, three reels that land on 7 7 7 on the downbeat, a wet street below |
| `wof_basketball_buzzer_beater.milk` | Night basketball, under the rim | A shot that drops through the net on the downbeat, strobed on the sixteenths (shape 0); the net (wave 0) | Hoop, chain-link fence and skyline; a shot clock counting beats from 23; the backboard edge goes red at zero |
| `wof_lace_waterfall_live.milk` | Lace Waterfall in concert | Twin guitars, one per channel, arcing up to the truss (waves 0 and 1) | A lace curtain woven row by row at the top and carried down whole pixels at a time until it frays into mist; truss, crossing beams, two guitarists, flame jets, raised hands |
| `wof_through_the_lace.milk` | Through the Lace | The scalloped hem of the curtain, moved by the waveform (wave 0) | A lace curtain in a window with the sun behind it; every hole throws its own shaft of light and the same pattern lies on the floor in perspective; the light surges on three beats of the bar and rests on the fourth |
| `wof_two_chairs_one_mirror.milk` | Rubella and Lillith, face to face | The two profiles, left and right channel (waves 0 and 1), and their hair, combed out by the feedback (waves 2 and 3) | Two faces that share one outline, rose gold and cold blue, with the mirror between them; they trade sides every 16 beats; vanity bulbs, black lace, the town burning in the glass |
| `wof_corridor_closing.milk` | The building corridor | The hum on the handrails, left and right channel in perspective (waves 0 and 1) | Wallpaper, doors with light under them, one tube that fails; the hall lurches forward on the kick while Rubella stands still with mug and laundry basket; the end wall arrives in six steps until E X I is at her shoulder |
| `wof_lightning_twice.milk` | Lightning strikes the same mark twice | The bolt and its forks (waves 0 and 1), the bass line around the outer ring (wave 2), sparks (wave 3) | A warehouse with a broken skylight; eight acid-green lasers draw a bullseye on the wet floor and the bolt hits it, the same bolt twice in a bar; in every third section the bullseyes multiply |
| `wof_daisy_bell.milk` | The flower tandem in the daisy field | Two hat ribbons, one per channel (waves 0 and 1), petals on the wind (shape 0) | Eight rows of daisies, poppies and cornflowers sliding past at golden hour; for part of every 24 beats the picture is a scratched black-and-white print in which only the bicycle's flowers, the ribbons and the petals keep their colour |
| `wof_kick_line.milk` | Heels or No Entry, the cabaret from the stalls | The spectrum over the footlights (wave 0), tinsel on the hi-hats (wave 1), the light each shoe draws (wave 2 and shape 0) | Seven dancers in plumes who kick on the beat, right leg then left; two follow spots in the smoke, a sunburst of bulbs, footlight shells, and a marquee that says HEELS OR NO ENTRY one word per beat |

## How they are built

Shared structure, so all of them behave alike in a playlist:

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
  | `q13`, `q14` | `aspecty`, `aspectx` for custom shapes: `x = 0.5 + px*q14; y = 0.5 - py*q13; rad = 2*R*q13` puts a shape at the shader's `p` with radius `R`. The first four presets do not set them. |
  | `q15`-`q18` | More preset-specific values; the header of each file lists its own |

- **No blowout.** New light enters the feedback buffer through waves and shapes, or through
  `max()` in the warp shader (the cabaret's flames), never by adding every frame. Composites end
  with a filmic shoulder (`1 - exp(-k*col)`) and `saturate()`. Once running, the mean stays
  between about 15 and 80 of 255 (Laser Serpent, neon on black, is the darkest; HOA Morning
  After, Long Way Up, Through the Lace and Daisy Bell are the brightest), so a cut between them does not pump
  the brightness.
- **Smooth transitions.** The composite paints a backdrop on its own (haze, velvet, paper, a
  court, a landscape, a room), so the first frame is a finished picture and a soft cut never blends against black.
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
# this folder's PresetCompat, prepared GLSL and WGSL tests, and the GPU render check. These are
# gtest filters: ctest registers whole suites only (ctest -R 'PresetCompat|PerPixelGpuRender')
<build-dir>/tests/libprojectM/Release/projectM-unittest --gtest_filter='WeeksOnFire/*:PresetCompatWgsl*'
xvfb-run -a <build-dir>/tests/libprojectM/Release/projectM-unittest --gtest_filter='PerPixelGpuRenderTest.WeeksOnFire*'
# offline render with music, and a soft cut into the next preset (docs/OFFLINE_RENDER.md)
<build-dir>/src/tools/projectm-render/Release/projectm-render --preset presets/weeks/wof/wof_burning_cabaret.milk \
    --then presets/weeks/wof/wof_hoa_morning_after.milk --audio song.flac --duration 20 --output - |
  ffmpeg -f rawvideo -pix_fmt rgba -s 1280x720 -r 60 -i - -i song.flac -vf vflip qa.mp4
# in the browser engine (scripts/build_wasm.sh first). WebGL 2 refuses names that desktop GL accepts:
# a shader variable called `patch` passes everything above and fails here
PROJECTM_WASM_JS=cmake-build/wasm-smoke/projectm-v.030-thread.js node tests/wasm-smoke/capture_presets.mjs \
    --preset presets/weeks/wof/wof_laser_serpent.milk --out /tmp/wof-capture
```

`PerPixelGpuRenderTest.WeeksOnFirePresetsRender` renders every `.milk` in this folder and fails if a preset's per-pixel code leaves the
GPU path, its first frame is nearly black, it saturates or washes out after 40 frames, or a
known tempo no longer changes the picture.

In the browser: `html/projectm-core.html?localPresets=1` (drop the `.milk` on the Local Preset
Loader) or `?devPreset=1&devPresetUrl=...` to hot-reload one while editing
(`docs/SIGNATURE_SERIES_WORKFLOW.md`). `deploy.py --with-presets` uploads this folder as
`weeks_presets/wof/`, where the `?mode=weeks_on_fire` page finds it: about half of the presets that mode
picks come from this folder and the rest from the community corpus one level up
(`html/projectm-weeks-on-fire.js`).

## Music

Tuned on a synthetic 124 BPM track (intro, drop, breakdown) and `tests/tools/data/beat-10s.flac`.
The new presets were also checked with the songs from the show that have audio.

### Pairings

The Weeks on Fire tracks (Minimax prompt sheets in the show repository's `songs/`) that fit each
preset. BPM is from the prompt sheet; "audio" marks the tracks that had a rendered file there when this
table was written.

| Preset | Tracks | Otherwise |
|---|---|---|
| Laser Serpent | Halloween Snake Battle (170, audio), The Monster Mash Finale (138, audio) | Driving synth rock or electronic, 110-140 BPM |
| Laser Snake Battle | Halloween Snake Battle (170, audio), The Monster Mash Finale (138, audio) | Thrash, fast electronic, 130-180 BPM; every beat fires another colour |
| Burning Cabaret | Heels or No Entry (98), Pearls in the Ashtray (68) | Torch songs, swing, glam rock; the fire follows the kick and the spectrum, so slow songs give a low, smouldering fire |
| Cabaret Ballroom | Les Ondes Courtes (75, audio), Heels or No Entry (98), Pearls in the Ashtray (68) | Waltz, musette, noir jazz |
| HOA Morning After | Call Forty-Seven (92), I Second Peggy Babcock (100) | Deadpan indie, lo-fi, slow-burn post-rock |
| HOA Item Three | Permit for the Purple Light (96), I Second Peggy Babcock (100), Recycling Bin Rebellion (168) | Lounge, bossa nova, ska |
| House of Mirrors | Neon Exit Sign (100) | Dark synth-pop, glam, 90-120 BPM; one crossing of the ball per beat |
| Fire Wheel | The Roof Knows How to Wait (72), Whatever Lets Us Be (60, audio) | Dark cabaret, glam rock, any tempo |
| Laundry Room | The Laundromat Saints (66), Rinse Cycle (78), Glam-Sham-Poo Ultra Screech (128, audio) | Slow waltz, soft rock, anything with a thump |
| Studio Huddle | Static Between Stations (84), Slide Between Stations (84). The scene itself is dialogue and has no track | Tense synth bass, broadcast dream-pop |
| Long Way Up | Desert Rose Horizon, From the West, First Light, Salt Flats, Two of Three (56), Whatever Lets Us Be (60, audio) | Pedal steel and ambient; it also holds up without a beat |
| Night Highway | Quarter to Seventy-Five (65), Static Between Stations (84), Neon Nightfall (108), Passing Lane (click 140, band 48) | Synthwave, detuned soft rock |
| Snow on Glass | Snow on Glass (128) | Liquid drum and bass, cold wave, ambient |
| Neon Pachinko | Neon Nightfall (108), Seoul at Night (128) | City pop, electro house, future funk; needs a steady 4/4 for the reels |
| Night Basketball Court | Say Cheese (112), Hands Up (128) | Hip-hop, house, big-beat, 85-130 BPM; the ball needs a steady beat to land on it |
| Buzzer Beater | Say Cheese (112), Hands Up (128), Which Came First (144) | Phonk, Jersey club, hip-hop; needs a steady 4/4, since one shot takes one bar |
| Lace Waterfall, Live | Lace Waterfall (78), Open Gate (116), E X I (118), Moth Hour (132), Big City (126) | Melodic metal, twin-guitar rock |
| Through the Lace | Through the Lace (96), Lace Waterfall (78), Twilight Time (audio) | Pastoral rock, 12-string, organ, 70-120 BPM |
| Two Chairs, One Mirror | Two Chairs, One Mirror (72), Leave the Wedge (96), Whatever Lets Us Be (60, audio) | Torch-song waltz, cabaret duet, 60-110 BPM |
| Corridor Closing | Hallway Hum (124), Leave the Wedge (96), Nine Percent Battery | Plain four-on-the-floor techno, deadpan basement cabaret, 65-130 BPM |
| Lightning Strikes Twice | Lightning Strike, Hallway Hum (124), Halloween Snake Battle (170, audio) | Acid techno, storm-driven rock, 90-150 BPM |
| Daisy Bell | Daisy Bell (92 in three, audio), Les Ondes Courtes (75, audio), First Light | Waltz, music hall, pedal steel |
| Kick Line | Heels or No Entry (98), Glam-Sham-Poo Ultra Screech (128, audio), Say Cheese (112) | Cabaret, big band, glam rock, electro swing; needs a steady beat for the kicks |

Neon Pachinko and the basketball presets have no scene of their own in the show repository; their
pairings go by tempo and mood.
