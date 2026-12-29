# Complete Guide to Creating .milk Preset Files for AI Agents

This guide provides everything needed to programmatically generate, understand, and modify projectM .milk preset files.

## Table of Contents

1. [File Format Basics](#file-format-basics)
2. [Core Parameters](#core-parameters)
3. [Expression Code System](#expression-code-system)
4. [Per-Frame Equations](#per-frame-equations)
5. [Per-Pixel/Vertex Equations](#per-pixelvertex-equations)
6. [Custom Waves](#custom-waves)
7. [Custom Shapes](#custom-shapes)
8. [Shader System (Warp & Composite)](#shader-system-warp--composite)
9. [Code Generation Patterns](#code-generation-patterns)
10. [Example Presets](#example-presets)
11. [Musical Time (`pm_*` variables)](#musical-time-pm_-variables)
12. [The `[pm_ext]` section (Milkdrop+ extensions)](#the-pm_ext-section-milkdrop-extensions)

---

## File Format Basics

### Parsing Rules

The .milk file format is a simple INI-like structure:

- **Line splitting:** Lines are split on the first space or `=` character
- **Key normalization:** Keys are lowercased; values retain their case
- **Duplicate handling:** Only the first occurrence of a key is kept; duplicates are silently ignored
- **Comments:** Lines with no delimiter (space or `=`) and `[section]` headers are ignored, except
  `[pm_ext]`: its keys go to a map of their own (see [The `[pm_ext]` section](#the-pm_ext-section-milkdrop-extensions))
- **File size limit:** Maximum 1 MB (0x100000 bytes)
- **Null byte handling:** A null byte (`\0`) causes entire parse to fail
- **Code line markers:** Lines beginning with backtick (`` ` ``) have the backtick stripped (used for shader lines)

### Code Assembly

Numbered code keys are assembled by index:

- `per_frame_1`, `per_frame_2`, `per_frame_3`, ... are concatenated into one code string
- **Gap detection:** If a number is missing, parsing stops (e.g., missing `per_frame_3` stops at `per_frame_2`)
- This applies to: `per_frame_*`, `per_frame_init_*`, `per_pixel_*`, `warp_*`, `comp_*`, and wave/shape code

### Basic Structure

```
[preset00]
MILKDROP_PRESET_VERSION=200
fGammaAdj=2.0
fDecay=0.98

per_frame_1=zoom=0.95+0.05*sin(time);
per_frame_2=rot=rot+0.001;

per_pixel_1=zoom=zoom*(1.0-rad*0.1);
```

---

## Core Parameters

### General Post-Processing

| Key | Default | Type | Purpose |
|-----|---------|------|---------|
| `fDecay` | 0.98 | float | Screen decay/persistence |
| `fGammaAdj` | 2.0 | float | Gamma correction |
| `fVideoEchoZoom` | 2.0 | float | Echo effect zoom |
| `fVideoEchoAlpha` | 0.0 | float | Echo effect opacity |
| `nVideoEchoOrientation` | 0 | int | Echo orientation (0-1) |
| `bRedBlueStereo` | false | bool | Stereo 3D mode |
| `bBrighten` | false | bool | Post-process brighten |
| `bDarken` | false | bool | Post-process darken |
| `bSolarize` | false | bool | Solarize effect |
| `bInvert` | false | bool | Color inversion |
| `fShader` | 0.0 | float | Shader blend factor |

### Motion & Transformation

| Key | Default | Purpose |
|-----|---------|---------|
| `zoom` | 1.0 | Overall zoom level |
| `rot` | 0.0 | Rotation amount |
| `cx`, `cy` | 0.5 | Rotation center point |
| `dx`, `dy` | 0.0 | Translation push |
| `sx`, `sy` | 1.0 | Stretch X/Y |
| `warp` | 1.0 | Warp/distortion amount |
| `bTexWrap` | true | Enable texture wrapping |
| `fWarpAnimSpeed` | 1.0 | Warp animation speed |
| `fWarpScale` | 1.0 | Warp effect scale |
| `fZoomExponent` | 1.0 | Zoom exponent (non-linear) |
| `bDarkenCenter` | false | Darken center of screen |

### Built-in Waveform

| Key | Default | Purpose |
|-----|---------|---------|
| `nWaveMode` | 0 | Wave display mode (0-7+) |
| `fWaveAlpha` | 0.8 | Wave opacity |
| `fWaveScale` | 1.0 | Wave size |
| `fWaveSmoothing` | 0.75 | Wave smoothing (0-1) |
| `fWaveParam` | 0.0 | Wave-mode-specific parameter |
| `bAdditiveWaves` | false | Additive wave blending |
| `bWaveDots` | false | Draw as dots instead of line |
| `bWaveThick` | false | Draw with lines about 2.4 times as thick |
| `bModWaveAlphaByVolume` | false | Modulate alpha by volume |
| `bMaximizeWaveColor` | true | Maximize wave brightness |
| `wave_r`, `wave_g`, `wave_b` | 1.0 | Wave color (RGB) |
| `wave_x`, `wave_y` | 0.5 | Wave position (centered) |
| `fModWaveAlphaStart` | 0.75 | Volume modulation start |
| `fModWaveAlphaEnd` | 0.95 | Volume modulation end |

### Blur Textures

| Key | Default | Purpose |
|-----|---------|---------|
| `b1n` | 0.0 | Blur1 minimum |
| `b1x` | 1.0 | Blur1 maximum |
| `b2n` | 0.0 | Blur2 minimum |
| `b2x` | 1.0 | Blur2 maximum |
| `b3n` | 0.0 | Blur3 minimum |
| `b3x` | 1.0 | Blur3 maximum |
| `b1ed` | 0.25 | Blur1 edge darkening |

### Borders (Outer & Inner)

**Outer Border (`ob_*`):**
| Key | Default |
|-----|---------|
| `ob_size` | 0.01 |
| `ob_r`, `ob_g`, `ob_b`, `ob_a` | 0.0 |

**Inner Border (`ib_*`):**
| Key | Default |
|-----|---------|
| `ib_size` | 0.01 |
| `ib_r`, `ib_g`, `ib_b` | 0.25 |
| `ib_a` | 0.0 |

### Motion Vectors

| Key | Default | Purpose |
|-----|---------|---------|
| `nMotionVectorsX` | 12.0 | Grid width |
| `nMotionVectorsY` | 9.0 | Grid height |
| `mv_dx`, `mv_dy` | 0.0 | Offset |
| `mv_l` | 0.9 | Length decay |
| `mv_r`, `mv_g`, `mv_b`, `mv_a` | varies | Color & visibility |

### Version Tags

| Key | Purpose |
|-----|---------|
| `MILKDROP_PRESET_VERSION` | 100=MD1.x, 200=MD2.0, 201+=MD2.x (required) |
| `PSVERSION` | Shader version for MD2.0 |
| `PSVERSION_WARP` | Warp shader version (MD2.x) |
| `PSVERSION_COMP` | Composite shader version (MD2.x) |

---

## Expression Code System

### Available Contexts

Expression code runs in these contexts (in order per frame):

1. **per_frame_init** — Runs once on preset load; sets up initial state
2. **per_frame** — Runs at start of each frame before rendering
3. **per_pixel** — Runs per warp mesh vertex (can modulate per-vertex transforms)
4. **Custom wave init/per_frame/per_point** — Per-waveform custom code
5. **Custom shape init/per_frame** — Per-shape custom code
6. **Shaders (warp/composite)** — HLSL code for GPU effects

### Code Assembly

All code keys numbered sequentially with **no gaps**:

```
per_frame_1=zoom=1.0;
per_frame_2=rot=time*0.1;
per_frame_3=cx=0.5+0.1*sin(time);
```

If `per_frame_2` is missing, parsing stops after `per_frame_1`.

**Semicolons between lines are optional in equation code** (`per_frame_init_*`, `per_frame_*`,
`per_pixel_*`, wave `init`/`per_frame`/`per_point`, shape `init`/`per_frame`, sprite `init_`/`code_`),
as in Milkdrop: the end of an equation line separates statements. The loader
(`PresetFileParser::GetEquationCode()`) inserts a `;` right after the last code character of a line
unless that line

- already ends in `;`,
- is blank or only a comment (`//`, `\\`, or inside `/* ... */`),
- ends in an operator, `,` or an opening bracket (`x = a +`),
- is inside an unclosed `(` or `[` (an `if(...)` argument list over several lines), or
- is followed by a line whose first code character continues the expression (`)`, `,`, `+`, `*`, `/`,
  `=`, `&`, `|`, `<`, `>`, `?`, `:`, ... but not `-` or `!`, which also start statements).

So both of these compile:

```
per_frame_1=q1=time*0.6
per_frame_2=q2=bass_att
per_frame_3=zoom = zoom + 0.02*(bass_att
per_frame_4=   - 1)
```

A line that continues a statement and starts with `-` outside brackets (`x = a` then `- b`) is read as
two statements: end the first line with the operator instead. Line numbers and columns are
unchanged by the insertion, so a compile error (`[PerFrameContext] ... (L3 C5)`) still names the
author's line. Shader code (`warp_*`, `comp_*`, extra passes) is never changed.

### Variable Communication via Q Variables

The primary inter-context channel: **32 Q variables** (`q1` through `q32`)

- **Set in:** per_frame_init and per_frame
- **Read in:** per_pixel, custom waves, custom shapes, shaders
- **Scope:** Copied from per_frame into other contexts each frame

Example:

```
per_frame_init=SPEED=1.0;
per_frame_1=q1=sin(time*SPEED);
          =q2=cos(time*SPEED);
per_pixel_1=zoom=1.0+q1*0.1;
            zoom=zoom+q2*rad*0.05;
```

### Global Persistent State

**Registers (reg00–reg99):** 100 double-precision values shared across all contexts, persist across frames:

```
per_frame_init=reg00=0;
per_frame_1=reg00=reg00+1;
```

**Megabuffer:** Global memory via `gmegabuf` / `megabuf(index)`:

```
per_pixel_1=gmegabuf[x*100+y] = rad;
```

### Wave/Shape Local State

**T variables (t1–t8):** Local to each custom wave/shape, persist across init → per_frame → per_point:

```
wave_0_init_1=t1=0;
              t2=1;
wave_0_per_frame_1=t1=t1+0.01;
wave_0_per_point_1=x=0.5+t1*sin(sample*2*pi);
```

---

## Per-Frame Equations

### Execution Timing

Runs once per frame **before** per-pixel, waveforms, and shapes. Updates preset-level state.

### Available Variables

All common time/audio variables plus preset parameters:

| Variable | Type | Purpose |
|----------|------|---------|
| `time` | float | Elapsed time in seconds |
| `fps` | float | Current frames per second |
| `frame` | int | Frame counter (increments each frame) |
| `progress` | float | Preset blend progress (0-1 when transitioning) |
| `bass`, `mid`, `treb` | float | Current beat detection levels |
| `bass_att`, `mid_att`, `treb_att` | float | Attenuated (smoothed) beat levels |
| `decay` | float | Decay amount (writable) |
| `gamma` | float | Gamma adjustment |
| `zoom`, `rot`, `warp` | float | Transform parameters (writable) |
| `cx`, `cy` | float | Rotation center (writable) |
| `dx`, `dy` | float | Translation push (writable) |
| `sx`, `sy` | float | Stretch amounts (writable) |
| `wave_*` | float | Wave color/position/mode (writable) |
| `ob_*`, `ib_*` | float | Border parameters (writable) |
| `mv_*` | float | Motion vector parameters (writable) |
| `blur*_min`, `blur*_max` | float | Blur ranges (writable) |
| `q1` through `q32` | float | Communication with other contexts (writable) |
| `pm_*` | float | projectM musical time: tempo, beat/bar phase, onsets, sections (read-only). See [Musical Time](#musical-time-pm_-variables) |

### Example: Breathing Zoom

```
per_frame_init=MIN=0.9; MAX=1.1;
per_frame_1=zoom=MIN+0.5*(MAX-MIN)*(1.0+sin(time*2.0))/2.0;
```

### Example: Reactive Colors to Bass

```
per_frame_1=q1=clamp(bass,0,1);
            wave_r=1.0;
            wave_g=1.0-q1*0.5;
            wave_b=q1*0.7;
```

### Example: Rotating Warp Center

```
per_frame_init=ROT_SPEED=0.5;
per_frame_1=cx=0.5+0.2*cos(time*ROT_SPEED);
            cy=0.5+0.2*sin(time*ROT_SPEED);
```

---

## Per-Pixel/Vertex Equations

### Purpose

Runs once per warp mesh vertex. Allows per-location transformations to create mesh distortion effects.

### Key Difference from Per-Frame

- Variables are applied **per vertex** instead of globally
- Access to `x`, `y`, `rad`, `ang` (vertex position in 0-1 normalized space)
- Most transform variables are **writable** to override per-vertex

### Available Variables

All per-frame variables PLUS:

| Variable | Type | Purpose |
|----------|------|---------|
| `x`, `y` | float | Vertex position (0-1) |
| `rad` | float | Radial distance from center |
| `ang` | float | Angle in radians (0-2π) |
| `zoom` | float | Writable: per-vertex zoom |
| `zoomexp` | float | Writable: zoom exponent |
| `rot` | float | Writable: per-vertex rotation |
| `warp` | float | Writable: per-vertex warp |
| `cx`, `cy`, `dx`, `dy`, `sx`, `sy` | float | All writable per-vertex |
| `meshx`, `meshy` | int | Mesh grid dimensions |
| `pixelsx`, `pixelsy` | int | Viewport dimensions |
| `aspectx`, `aspecty` | float | Aspect ratio scaling |

**Note:** `aspectx`/`aspecty` in per-pixel context is the actual aspect ratio (unlike per-frame where they're inverted).

### Example: Radial Zoom (Tunnel Effect)

```
per_pixel_1=zoom=1.0-rad*0.3;
```

### Example: Circular Warp

```
per_pixel_1=warp=0.5+0.5*sin(rad*10);
```

### Example: Distance-Based Rotation

```
per_pixel_1=rot=rot+ang;
```

### Example: Vignette Darkness

```
per_pixel_1=decay=decay*(1.0-rad*0.5);
```

---

## Custom Waves

### Overview

4 custom waveforms (indices 0–3) render audio as animated lines or dots. Each has:
- Static parameters loaded from preset
- Per-frame code (runs once per frame)
- Per-point code (runs per sample point)

### Static Parameters

Loaded from `wavecode_N_*` keys (N = 0–3):

| Key | Default | Type | Purpose |
|-----|---------|------|---------|
| `wavecode_N_enabled` | false | bool | Enable this waveform |
| `wavecode_N_samples` | 512 | int | Number of sample points to render |
| `wavecode_N_sep` | 0 | float | Stereo channel separation |
| `wavecode_N_bSpectrum` | false | bool | Use FFT spectrum vs PCM waveform |
| `wavecode_N_bUseDots` | false | bool | Draw as dots instead of line |
| `wavecode_N_bDrawThick` | false | bool | Draw lines about 1.7 times as thick, or dots twice as large |
| `wavecode_N_bAdditive` | false | bool | Additive blend mode |
| `wavecode_N_scaling` | 1.0 | float | Scale amplitude |
| `wavecode_N_smoothing` | 0.5 | float | Smoothing (0-1) |
| `wavecode_N_r`, `_g`, `_b`, `_a` | 1.0 | float | Base color (RGBA) |

### Per-Frame Code

Keys: `wave_N_per_frame_1`, `wave_N_per_frame_2`, ...

Runs once per frame **before** per-point code. Can modify wave parameters and T variables.

**Available variables:**

| Variable | Type | Purpose |
|----------|------|---------|
| `time`, `fps`, `frame`, `progress` | float/int | Timing info |
| `q1` through `q32` | float | From preset per_frame |
| `t1` through `t8` | float | Local T variables (writable, persist to per_point) |
| `bass`, `mid`, `treb`, `bass_att`, `mid_att`, `treb_att` | float | Audio data |
| `r`, `g`, `b`, `a` | float | Wave color (writable, affects all points) |
| `samples` | int | Number of points to render (writable) |

### Per-Point Code

Keys: `wave_N_per_point_1`, `wave_N_per_point_2`, ...

Runs once per sample point. Computes rendering position and color for each point.

**Available variables:**

| Variable | Type | Purpose |
|----------|------|---------|
| `sample` | float | Normalized sample index (0-1) |
| `value1` | float | Left channel audio value |
| `value2` | float | Right channel audio value |
| `x` | float | Output X position (writable; default: 0.5 + value1) |
| `y` | float | Output Y position (writable; default: 0.5 + value2) |
| `r`, `g`, `b`, `a` | float | Output point color (writable, inherits from per_frame) |
| `t1` through `t8` | float | Local T variables (readable) |
| `bass`, `mid`, `treb`, `bass_att`, `mid_att`, `treb_att` | float | Audio (read-only) |
| `time`, `fps`, `frame`, `progress` | float/int | Timing (read-only) |
| `q1` through `q32` | float | From preset (read-only) |

### Example: Spectrum Analyzer

```
wavecode_0_enabled=1
wavecode_0_bSpectrum=1
wavecode_0_samples=256
wavecode_0_r=1.0
wavecode_0_g=0.0
wavecode_0_b=1.0
wavecode_0_bAdditive=1

wave_0_per_frame_1=a=0.5+0.4*mid;

wave_0_per_point_1=x=sample;
                  =y=0.5+value1*0.3;
                  =r=sample;
                  =b=1.0-sample;
```

### Example: Circular Waveform

```
wavecode_1_enabled=1
wavecode_1_scaling=0.4
wavecode_1_bAdditive=1

wave_1_per_frame_1=t1=time*0.3;

wave_1_per_point_1=ang=sample*2*pi+t1;
                  =r=cos(ang)*0.5+0.5;
                  =g=sin(ang)*0.5+0.5;
                  =x=0.5+0.3*cos(ang)*value1;
                  =y=0.5+0.3*sin(ang)*value1;
```

---

## Custom Shapes

### Overview

4 custom shapes (indices 0–3). Each shape is a polygon that can be animated and textured.

### Static Parameters

Loaded from `shapecode_N_*` keys (N = 0–3):

| Key | Default | Type | Purpose |
|-----|---------|------|---------|
| `shapecode_N_enabled` | false | bool | Enable shape |
| `shapecode_N_sides` | 4 | int | Number of sides (3-100) |
| `shapecode_N_additive` | false | bool | Additive blending |
| `shapecode_N_thickOutline` | false | bool | Border about 1.7 times as thick |
| `shapecode_N_textured` | false | bool | Apply texture |
| `shapecode_N_num_inst` | 1 | int | Number of instances |
| `shapecode_N_x`, `_y` | 0.5 | float | Center position |
| `shapecode_N_rad` | 0.1 | float | Radius (1.0 = screen size) |
| `shapecode_N_ang` | 0.0 | float | Rotation angle |
| `shapecode_N_tex_ang` | 0.0 | float | Texture rotation |
| `shapecode_N_tex_zoom` | 1.0 | float | Texture zoom |
| `shapecode_N_r`, `_g`, `_b`, `_a` | varies | float | Center fill color (RGBA) |
| `shapecode_N_r2`, `_g2`, `_b2`, `_a2` | varies | float | Edge fill color (RGBA) |
| `shapecode_N_border_r`, `_g`, `_b`, `_a` | 1.0 | float | Border color |
| `shapecode_N_image` | "" | string | Texture filename (optional) |

### Per-Frame Code

Keys: `shape_N_per_frame_1`, `shape_N_per_frame_2`, ...

Runs once per frame. Modulates shape appearance.

**Available variables:**

| Variable | Type | Purpose |
|----------|------|---------|
| `time`, `fps`, `frame`, `progress` | float/int | Timing |
| `q1` through `q32` | float | From preset per_frame |
| `t1` through `t8` | float | Local T variables (writable) |
| `bass`, `mid`, `treb`, `bass_att`, `mid_att`, `treb_att` | float | Audio |
| `x`, `y` | float | Position (writable) |
| `rad`, `ang` | float | Radius and angle (writable) |
| `tex_ang`, `tex_zoom` | float | Texture transform (writable) |
| `sides` | int | Number of sides (writable) |
| `textured` | bool | Texture flag (writable) |
| `additive` | bool | Additive flag (writable) |
| `thick` | bool | Thick outline flag (writable) |
| `num_inst`, `instance` | int | Total instances and current index |
| `r`, `g`, `b`, `a` | float | Center fill color (writable) |
| `r2`, `g2`, `b2`, `a2` | float | Edge fill color (writable) |
| `border_r`, `border_g`, `border_b`, `border_a` | float | Border color (writable) |

### Example: Pulsing Star

```
shapecode_0_enabled=1
shapecode_0_sides=5
shapecode_0_r=1.0
shapecode_0_g=1.0
shapecode_0_b=0.0
shapecode_0_a=0.8

shape_0_per_frame_1=rad=0.2+0.1*sin(time*2);
                   =ang=time;
                   =r=1.0-bass*0.3;
```

### Example: Multiple Rotating Shapes

```
shapecode_1_enabled=1
shapecode_1_sides=6
shapecode_1_num_inst=3
shapecode_1_rad=0.15

shape_1_per_frame_1=ANG_SPEED=1.0;
                   =instance_offset=instance*2*pi/num_inst;
                   =ang=time*ANG_SPEED+instance_offset;
                   =x=0.5+0.25*cos(ang);
                   =y=0.5+0.25*sin(ang);
                   =r=0.3+0.7*sin(time+instance);
```

---

## Shader System (Warp & Composite)

### Overview

Two optional HLSL shader stages:
1. **Warp:** Distorts the rendered frame (outputs modified UV coordinates)
2. **Composite:** Post-processes the final image

### File Format

Shaders are provided as **backtick-prefixed lines** in the .milk file:

```
`code line 1
`code line 2
`code line 3
```

The backticks are stripped during parsing; the resulting text is assembled sequentially.

### Code Assembly

- **Warp shader:** `warp_1`, `warp_2`, ... (concatenated)
- **Composite shader:** `comp_1`, `comp_2`, ... (concatenated)

Each line should be prefixed with backtick in the .milk file:

```
warp_1=`float rad = length(uv - 0.5);
warp_2=`float ang = atan(uv.y - 0.5, uv.x - 0.5);
warp_3=`ret = tex2D(sampler_main, uv + rad * 0.1 * sin(ang)).xyz;
```

### Shader Preprocessing

The engine wraps your code in a function signature:

**Warp:**
```hlsl
void PS(float4 _vDiffuse : COLOR,
        float4 _uv : TEXCOORD0,          // xy = current UV, zw = original UV
        float2 _rad_ang : TEXCOORD1,
        out float4 _return_value : COLOR0,
        out float4 _mv_tex_coords : COLOR1)
{
    float3 ret = 0;
    _mv_tex_coords.xy = _uv.xy;           // <-- warp-specific

    // Your code here

    _return_value = float4(ret.xyz, 1.0);
}
```

**Composite:**
```hlsl
void PS(float4 _vDiffuse : COLOR,
        float2 _uv : TEXCOORD0,
        float2 _rad_ang : TEXCOORD1,
        out float4 _return_value : COLOR)
{
    float3 ret = 0;

    // Your code here

    _return_value = float4(ret.xyz, 1.0);
}
```

### Built-in Aliases

These are automatically #define'd:

| Alias | Maps To | Purpose |
|-------|---------|---------|
| `uv` | `_uv.xy` | Current/target UV coordinates |
| `uv_orig` | `_uv.zw` (warp) or `_uv.xy` (comp) | Original UV (for reference) |
| `rad` | `_rad_ang.x` | Radial distance from center |
| `ang` | `_rad_ang.y` | Angle from center |
| `hue_shader` | `_vDiffuse.xyz` | Input hue (composite only) |

### Uniform Constants

Available as float4 vectors in shader code:

| Uniform | Contents | Purpose |
|---------|----------|---------|
| `rand_frame` | 4 random floats | Change every frame |
| `rand_preset` | 4 random floats | Constant for preset lifetime |
| `_c0` | `(aspectX, aspectY, 1/aspectX, 1/aspectY)` | Aspect ratios |
| `_c2` | `(time, fps, frame, progress)` | Timing |
| `_c3` | `(bass, mid, treb, vol)` | Current audio |
| `_c4` | `(bass_att, mid_att, treb_att, vol_att)` | Smoothed audio |
| `_c5` | `(blur1Max-Min, blur1Min, blur2Max-Min, blur2Min)` | Blur ranges |
| `_c7` | `(viewportW, viewportH, 1/W, 1/H)` | Viewport dimensions |
| `_c8`, `_c9` | 4 fast cos/sin oscillators | Fast animation (varies with time) |
| `_c10`, `_c11` | 4 slow cos/sin oscillators | Slow animation |
| `_qa` through `_qh` | q1–q32 packed as float4 | Preset Q variables |
| `rot_s1`–`rot_s4` | Rotation matrices (slow) | Stable 3D rotation |
| `rot_d1`–`rot_d4` | Rotation matrices (medium) | Medium speed 3D |
| `rot_f1`–`rot_f4` | Rotation matrices (fast) | Fast 3D rotation |
| `rot_vf1`–`rot_vf4` | Rotation matrices (very fast) | Very fast 3D |
| `rot_rand1`–`rot_rand4` | Random rotation matrices | Per-frame random |

### Texture Samplers

Built-in and user textures:

| Sampler | Purpose |
|---------|---------|
| `sampler_main` | Current frame render |
| `sampler_blur1`, `sampler_blur2`, `sampler_blur3` | Blur passes |
| `sampler_fw_noise_lq` | Low-quality noise texture |
| `sampler_fw_noisevol_lq` | Noise with volume modulation |
| `sampler_randXX` (00–15) | Random texture slots (persistent per preset) |
| `sampler_<custom_name>` | User texture (loaded by filename) |

Texture dimensions via `texsize_<name>` float4: `(width, height, 1/width, 1/height)`

### Example: Simple Warp (Radial Distortion)

```
warp_1=`float d = length(uv - 0.5) * 0.5;
warp_2=`float a = atan(uv.y - 0.5, uv.x - 0.5);
warp_3=`uv += d * sin(a + _c2.x) * 0.1;
warp_4=`ret = tex2D(sampler_main, uv).xyz;
```

### Example: Composite with Bass Reaction

```
comp_1=`float bass = _c3.x;
comp_2=`float glow = bass * 0.3;
comp_3=`ret = hue_shader * (1.0 + glow);
comp_4=`ret = clamp(ret, 0.0, 1.0);
```

### Example: Kaleidoscope via Polar Mapping

```
warp_1=`float2 c = uv - 0.5;
warp_2=`float r = length(c);
warp_3=`float a = atan(c.y, c.x);
warp_4=`a = fmod(a * 6.0, 6.283185307);
warp_5=`float2 new_uv = 0.5 + r * float2(cos(a), sin(a));
warp_6=`ret = tex2D(sampler_main, new_uv).xyz;
```

---

## Code Generation Patterns

### Pattern 1: Simple Animation Loop

```python
def generate_breathing_effect():
    return {
        'fDecay': 0.98,
        'per_frame_1': 'zoom = 0.9 + 0.1 * sin(time * 2);',
        'per_frame_2': 'rot = time * 0.5;',
    }
```

### Pattern 2: Audio-Reactive Variables

```python
def generate_bass_reactive():
    return {
        'per_frame_init': 'MIN_ZOOM = 0.8; MAX_ZOOM = 1.2; BASS_SENS = 0.5;',
        'per_frame_1': 'q1 = clamp(bass, 0, 1);',
        'per_frame_2': 'zoom = MIN_ZOOM + (MAX_ZOOM - MIN_ZOOM) * q1 * BASS_SENS;',
    }
```

### Pattern 3: Numbered Code Assembly

```python
def add_per_frame_code(lines):
    """Converts list of code lines to numbered keys"""
    result = {}
    for i, line in enumerate(lines, 1):
        result[f'per_frame_{i}'] = line
    return result

# Usage:
code_lines = [
    'zoom = 1.0 + 0.1 * sin(time);',
    'rot = rot + 0.01;',
    'wave_r = 1.0 - mid * 0.5;',
]
preset = add_per_frame_code(code_lines)
```

### Pattern 4: Custom Wave Generation

```python
def generate_spectrum_wave():
    return {
        'wavecode_0_enabled': 1,
        'wavecode_0_bSpectrum': 1,
        'wavecode_0_samples': 512,
        'wavecode_0_bAdditive': 1,
        'wavecode_0_r': 1.0,
        'wavecode_0_g': 0.0,
        'wavecode_0_b': 1.0,
        'wavecode_0_a': 0.7,
        'wave_0_per_frame_1': 'a = 0.5 + 0.4 * bass;',
        'wave_0_per_point_1': 'x = sample;',
        'wave_0_per_point_2': 'y = 0.5 + value1 * 0.3;',
    }
```

### Pattern 5: Multi-Instance Shapes

```python
def generate_rotating_shapes(num_shapes=3):
    result = {
        'shapecode_0_enabled': 1,
        'shapecode_0_sides': 6,
        'shapecode_0_num_inst': num_shapes,
        'shapecode_0_rad': 0.15,
        'shapecode_0_r': 1.0,
        'shapecode_0_g': 0.5,
    }

    frame_code = [
        f'ANG_SPEED = 1.0;',
        f'inst_ang = time * ANG_SPEED + instance * 2 * pi / {num_shapes};',
        f'x = 0.5 + 0.25 * cos(inst_ang);',
        f'y = 0.5 + 0.25 * sin(inst_ang);',
    ]

    for i, line in enumerate(frame_code, 1):
        result[f'shape_0_per_frame_{i}'] = line

    return result
```

### Pattern 6: Building a Complete Preset

```python
def build_complete_preset(name, params, per_frame_code, custom_wave=None):
    """Assemble all components into a .milk-compatible dict"""

    preset = {
        'MILKDROP_PRESET_VERSION': 200,
    }

    # Add basic parameters
    preset.update(params)

    # Add per_frame code (ensure no gaps)
    for i, line in enumerate(per_frame_code, 1):
        preset[f'per_frame_{i}'] = line

    # Add optional custom wave
    if custom_wave:
        preset.update(custom_wave)

    return preset

# Usage:
my_preset = build_complete_preset(
    name='MyPreset',
    params={
        'fDecay': 0.96,
        'fGammaAdj': 2.2,
        'zoom': 1.0,
    },
    per_frame_code=[
        'zoom = zoom * 0.99;',
        'rot = rot + mid * 0.01;',
    ],
)
```

---

## Example Presets

### Minimal Preset

```ini
[preset00]
MILKDROP_PRESET_VERSION=200
fDecay=0.98
fGammaAdj=2.0
zoom=1.0
```

### Breathing Zoom with Wave

```ini
[preset00]
MILKDROP_PRESET_VERSION=200
fDecay=0.98
fGammaAdj=2.0

per_frame_init=MIN=0.8; MAX=1.2;
per_frame_1=zoom = MIN + 0.5 * (MAX - MIN) * (1.0 + sin(time)) / 2.0;

wavecode_0_enabled=1
wavecode_0_bSpectrum=0
wavecode_0_samples=256
wavecode_0_r=1.0
wavecode_0_g=0.5
wavecode_0_b=1.0

wave_0_per_frame_1=a = 0.3 + 0.5 * bass;
wave_0_per_point_1=x = sample;
wave_0_per_point_2=y = 0.5 + value1 * 0.2;
```

### Bass-Reactive Shape

```ini
[preset00]
MILKDROP_PRESET_VERSION=200
fDecay=0.95

per_frame_1=q1 = clamp(bass, 0, 1);
per_frame_2=q2 = clamp(mid, 0, 1);

shapecode_0_enabled=1
shapecode_0_sides=5
shapecode_0_x=0.5
shapecode_0_y=0.5
shapecode_0_r=1.0
shapecode_0_g=0.0
shapecode_0_b=0.0
shapecode_0_a=0.8

shape_0_per_frame_1=rad = 0.1 + q1 * 0.2;
shape_0_per_frame_2=ang = time + q2 * pi;
shape_0_per_frame_3=r = q1;
shape_0_per_frame_4=g = q2 * 0.5;
```

### Warp Shader Example

```ini
[preset00]
MILKDROP_PRESET_VERSION=200
fDecay=0.97
PSVERSION_WARP=3

per_frame_1=q1 = sin(time * 0.5);

warp_1=`float d = length(uv - 0.5);
warp_2=`float a = atan(uv.y - 0.5, uv.x - 0.5);
warp_3=`uv += 0.1 * sin(a * 3.0 + _c2.x) * d;
warp_4=`ret = tex2D(sampler_main, uv).xyz;
```

---

## Reference Resources

- **Test presets:** `presets/tests/` (repo root) — Real-world examples
  - `001-line.milk` — Minimal structure
  - `101-per_frame.milk` — Per-frame equations
  - `110-per_pixel.milk` — Per-pixel warp
  - `250-wavecode.milk` — Custom waves
  - `260-compshader-noise_lq.milk` — Composite shaders
  - `300-beatdetect-bassmidtreb.milk` — Audio reactivity

- **Source code:**
  - Parser: `src/libprojectM/MilkdropPreset/PresetFileParser.cpp`
  - Execution: `src/libprojectM/MilkdropPreset/` (per-frame, per-pixel, wave, shape contexts)
  - Shaders: `src/libprojectM/MilkdropPreset/MilkdropShader.cpp` (preset warp/composite shader preprocessing and HLSL-to-GLSL transpile via `ShaderTranspiler.cpp`) and `src/libprojectM/MilkdropPreset/Shaders/` (the built-in GLSL warp/composite/blur shaders)

---

## Key Takeaways for AI Agents

1. **Code is numbered sequentially** — Use `per_frame_1`, `per_frame_2`, etc. with no gaps
2. **Q variables are the bridge** — Set in per_frame, read in per_pixel/waves/shapes
3. **T variables are local** — Each wave/shape has its own `t1`–`t8`, persistent across init/per_frame/per_point
4. **Shaders need backticks** — In .milk files, shader lines start with backtick; the parser strips them
5. **Audio data is immediate** — `bass`, `mid`, `treb`, `bass_att`, etc. are available in every context
6. **Warp modulates per-vertex** — `per_pixel` code runs once per mesh vertex, allowing per-location transforms
7. **Custom waves use FFT or PCM** — Set `wavecode_N_bSpectrum` to choose spectrum (FFT) vs waveform (PCM)
8. **Shapes are instanced** — Set `num_inst` to draw multiple copies; loop with `instance` index

---

## Musical Time (`pm_*` variables)

A projectM extension. Classic Milkdrop only knows loudness relative to a running average:
`bass`/`mid`/`treb` and their `_att` versions, with presets thresholding `bass_att` to fake
a beat and reacting a frame or more *after* it. projectM also tracks the tempo and where
the beat **is going to be** (see [`AUDIO_PIPELINE.md`](AUDIO_PIPELINE.md#rhythm-analysis)),
so a zoom pulse or a hue step can land *on* the beat.

| Variable | Range | Meaning |
|----------|-------|---------|
| `pm_bpm` | 0, 60-200 | Tempo. **0 while the tracker is not confident** (`pm_rhythm_conf` < 0.35) |
| `pm_beat_phase` | 0..1 | Sawtooth over each beat; **0 = the beat**, predicted, not detected |
| `pm_beat_pulse` | 0..1 | 1 on the beat frame, decays exponentially over ~100 ms. 0 while not confident |
| `pm_beat_index` | 0, 1, 2, ... | Beat counter, +1 every time `pm_beat_phase` wraps |
| `pm_bar_phase` | 0..1 | Sawtooth over a four-beat bar; 0 = downbeat |
| `pm_onset` | 0..1 | Onset strength (spectral flux), all bands, normalized to recent peaks |
| `pm_onset_lo`, `pm_onset_mid`, `pm_onset_hi` | 0..1 | Same, per band: ~40-200 Hz (kick), ~200 Hz-2 kHz, ~2-11 kHz (hats) |
| `pm_centroid` | 0..1 | Spectral centroid as a fraction of the Nyquist frequency ("brightness") |
| `pm_flatness` | 0..1 | Spectral flatness: 0 = tonal, towards 1 = noise-like |
| `pm_rms` | 0..1 | RMS level of the latest audio, full scale = 1 |
| `pm_section` | 0, 1, 2, ... | Section index, +1 on every detected change of song section |
| `pm_section_change` | 0 or 1 | 1 only on the frame a new section is detected |
| `pm_rhythm_conf` | 0..1 | Tracker confidence; 1 while the host supplied the tempo |

**Where they are available:** per-frame, per-pixel (CPU and GPU path), custom shape and
custom wave per-frame and per-point code, and warp/composite shaders (as `#define`s over
the `_c14`..`_c17` uniforms, like `bass` over `_c3`).

**Rules:**

- **Read-only.** Every name has the `pm_` prefix because more than a hundred presets
  already use `beat` as a local variable; nothing un-prefixed was added. A preset that
  *assigns* a `pm_*` name gets a plain local that replaces the engine's value for the rest
  of that frame (in per-pixel code and shaders too). `scripts/audit_presets.mjs` warns
  about that (`assigns-rhythm-variable`) and about misspelled names
  (`unknown-rhythm-variable`), which silently read 0.
- **GPU-eligible.** They are frame constants, so per-pixel code reading them stays on the
  GPU path (as `u_pp_pm_*` uniforms, see [`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md)).
- **No cost to other presets.** A preset that does not mention `pm_*` renders bit-identically.
- **The clock runs even when unsure.** `pm_beat_phase`, `pm_bar_phase` and `pm_beat_index`
  keep running at the last tempo (120 BPM before the first estimate), so motion built on
  them never stalls. Gate effects that should only fire on real beats with
  `pm_beat_pulse` (0 while unsure) or `pm_rhythm_conf`.
- **Warm-up.** A tempo is known after ~2-4 s of rhythmic audio (slower songs take longer:
  four beats at 60 BPM are four seconds).

### Example: zoom pulse on the beat

The pulse decays from 1 at the beat; `pow(1 - phase, 4)` is a smoother alternative that
also works while the tracker is unsure.

```
per_frame_1=zoom = 1.0 + 0.06*pm_beat_pulse;
per_frame_2=rot = 0.02*sin(6.2832*pm_bar_phase);
```

### Example: hue rotation locked to the bar, in a shader

```
comp_1=`shader_body
comp_2=`{
comp_3=`    float3 c = tex2D(sampler_main, uv).xyz;
comp_4=`    float a = 6.2832 * pm_bar_phase;
comp_5=`    float3 k = float3(cos(a), cos(a + 2.094), cos(a + 4.189)) * 0.5 + 0.5;
comp_6=`    ret = c * lerp(float3(1,1,1), k, pm_rhythm_conf);
comp_7=`}
```

### Example: per-pixel ripple from the kick

```
per_pixel_1=zoom = zoom + 0.04*pm_onset_lo*sin(rad*20 - pm_beat_phase*6.2832);
```

### Example: something new every section

```
per_frame_1=q8 = pm_section % 4;
```

`q8` then selects one of four looks in the shaders; it changes exactly when the music does.

---

## The `[pm_ext]` section (Milkdrop+ extensions)

A projectM extension (#398). Everything Milkdrop cannot do goes into one section at the end of
the file, after the preset's own keys:

```
[preset00]
...the preset as Milkdrop reads it...

[pm_ext]
pm_ext_version=1
audio_tex=1
```

**Why a section.** Milkdrop and the other players read every `key=value` line of the file into
one map, whatever section it is in. A key that only means something in projectM would collide with
a future Milkdrop key, and a typo in it would be silently ignored. projectM reads the lines after a
`[pm_ext]` header into a map of its own, so they never shadow a preset key, and checks them. Any
other header (`[preset00]` too) goes back to the preset's keys, as before.

**Degrading.** A preset with a `[pm_ext]` section must still be a complete preset without it:
that is what Milkdrop, and older projectM builds show.
Write the base preset first, then add the extension on top.

### Rules

- **Version.** `pm_ext_version=1` is required. Without it, or with a value that is not a number
  from 1 on, the whole section is ignored (with a warning). A *newer* version than this build
  reads still uses the keys it knows: versions only add keys, they never change what a key means.
- **Never a load failure.** An unknown key or block, an index out of range, a value out of range
  or a misspelled option is a `[pm_ext]` warning in the log (at most 32 per preset, then one
  "... and N more" line), and the preset loads without that part.
- **Keys outside the section** (`audio_tex=1` among the preset's own keys) are not read; the
  log says so.
- **Comments.** Lines starting with `//` or `;` are comments. A value may be followed by a comment
  (`particles_0_emitter=ring // the default is point`): options are read up to the first blank.
- **Indices** are written as plain numbers: `particles_0_`, not `particles_00_` (which is an
  unknown key).
- **Code** uses the usual numbered lines (`..._1`, `..._2`, ... up to the first gap). Shader lines
  start with a backtick, equation lines do not need one.
- **Clamps.** Every count and size is clamped when the preset is read (table below), so a
  renderer can size buffers and loops from them. `tests/fuzz/fuzz_preset_ext` checks that they
  hold for any input ([`FUZZING.md`](FUZZING.md)).

| Key | Values | Rendered by this build |
|-----|--------|------------------------|
| `pm_ext_version` | `1` | - |
| `audio_tex` | `0`/`1`: `sampler_pm_fft`, `sampler_pm_wave`, `sampler_pm_history` | **yes** (phase 1) |
| `feedback_count` | 1-4 (clamped): feedback buffers, Milkdrop's own included; the warp shader writes `ret1`..`ret3`, every shader reads `sampler_pm_fb1`..`sampler_pm_fb3` | **yes** (phase 5) |
| `particles_N_count` | N = 0-3; 1-1048576 (clamped) sprites; required for the block | **yes** (phase 2) |
| `particles_N_emitter` | `point` (default), `ring`, `screen` | **yes** |
| `particles_N_life` | seconds, 0.01-60 (clamped), default 2 | **yes** |
| `particles_N_blend` | `additive` (default), `alpha` | **yes** |
| `particles_N_layer` | `feedback` (default: drawn into the feedback image like waves, so it leaves trails), `overlay` (over the composite output) | **yes** |
| `particles_N_texture` | a texture name, 1-64 of `A-Z a-z 0-9 _` | **yes** |
| `particles_N_init_1..` | equations, run when a particle is born | **yes** |
| `particles_N_per_particle_1..` | equations, run every frame per particle | **yes** |
| `mesh_N_file` | N = 0-3; a `.glb`/`.gltf` base name (no directory, no `..`, 1-128 of `A-Z a-z 0-9 _ - .`, not starting with `.`), looked up in the texture and preset directories; required for the block | **yes** (phase 3) |
| `mesh_N_material` | `flat` (default), `shader` (needs `mesh_N_shader_1..`; flat without it) | **yes** |
| `mesh_N_per_frame_1..` | equations: `rx`, `ry`, `rz`, `tx`, `ty`, `tz`, `scale` | **yes** |
| `mesh_N_shader_1..` | HLSL pixel shader | **yes** |
| `raymarch_shader_1..` | HLSL: a full-screen raymarch/SDF pass; required for the block | **yes** (phase 4) |
| `raymarch_layer` | `warp` (default: blended in before the warp, so it feeds back), `composite` | **yes** |
| `raymarch_steps` | 1-256 (clamped), default 64: the loop bound, `RAYMARCH_STEPS` in the shader | **yes** |

A block that cannot be rendered (a mesh file that is missing, equations or a shader that do not compile)
is a `[pm_ext]` warning in the log, and the preset renders without it. `docs/schemas/pm_ext.schema.json` describes the
same keys as a JSON object (key -> value as text), for editors such as Preset Studio.

### Audio textures (`audio_tex=1`)

The spectrum and the waveform as textures, for shaders that want more than
`bass`/`mid`/`treb`: spectrum bars, oscilloscopes, spectrograms, per-frequency displacement.

| Sampler | Size | Rows | Values |
|---------|------|------|--------|
| `sampler_pm_fft` | 512 x 2 | row 0 (v = 0.25): this frame's spectrum; row 1 (v = 0.75): the same, smoothed | 0..1 |
| `sampler_pm_wave` | 512 x 2 | row 0 (v = 0.25): the left channel; row 1 (v = 0.75): the right | about -1..1 |
| `sampler_pm_history` | 512 x 128 | row 0 (v = 0.5/128): this frame's spectrum; row N: the one N frames ago | 0..1 |

- **Spectrum level.** 0 is 80 dB below a full-scale sine or quieter, 1 is 10 dB below it or louder,
  linear in decibels in between (a sine at -45 dB reads 0.5). The DC offset is removed first.
- **Frequency axis (u).** Logarithmic: texel `x` (0-511) covers the FFT bins from `512^(x/512)` to
  `512^((x+1)/512)`, where bin `k` is `k/1024` of the sample rate. At 44.1 kHz u = 0 is 43 Hz,
  u = 0.5 about 1 kHz and u = 1 the Nyquist frequency (22 kHz). A frequency `f` is at
  `u = log(f * 1024 / samplerate) / log(512)`. Each texel holds the loudest bin it covers, so
  narrow peaks do not vanish between texels.
- **Smoothing (row 1 of `pm_fft`).** Exponential, by time rather than by frame: 0.8 of the old value
  per 1/60 s, so it looks the same at any frame rate.
- **History.** Newest first: one row per rendered frame, about 2 s at 60 fps.
- **Waveform.** The latest 480 samples of each channel, stretched over 512 texels.
- **Sampling.** `R16F`: read `.x`. Unprefixed names (`sampler_pm_fft`) filter bilinearly and clamp at
  the edges; a Milkdrop filter/wrap prefix picks other modes, as for any texture (`sampler_pw_pm_fft`:
  point filtering, wrapped). `texsize_pm_fft`, `texsize_pm_wave` and `texsize_pm_history` hold
  `(width, height, 1/width, 1/height)`.
- **Cost.** The textures belong to the engine, not the preset: they are computed and uploaded only
  while a loaded shader samples one, once per frame however many presets (a transition) use them.
  A texture that comes back after a frame without it starts over (empty history, smoothing restarted).
- **Without `audio_tex=1`** nothing changes: `sampler_pm_fft` is the texture `fft` with the
  Milkdrop prefix `pm`, as it always was, so existing presets render bit-identically. A player
  without the extension sees an unknown texture, which Milkdrop and projectM sample as black.

### Example: spectrum bars

```
comp_1=`shader_body
comp_2=`{
comp_3=`    float level = tex2D(sampler_pm_fft, float2(uv.x, 0.75)).x;
comp_4=`    ret = tex2D(sampler_main, uv).xyz * 0.9 + step(1 - uv.y, level) * float3(0.2, 0.8, 1.0);
comp_5=`}

[pm_ext]
pm_ext_version=1
audio_tex=1
```

### Example: kick-driven ripple from the bass end of the history

With the same `[pm_ext]` section:

```
warp_1=`shader_body
warp_2=`{
warp_3=`    float r = length(uv - 0.5);
warp_4=`    float kick = tex2D(sampler_pm_history, float2(0.05, r)).x;
warp_5=`    ret = tex2D(sampler_main, uv + (uv - 0.5) * kick * 0.02).xyz * 0.98;
warp_6=`}
```

Each ring of the ripple is an older frame's bass, so beats travel outwards.

### Feedback buffers (`feedback_count=2` to `4`)

Milkdrop has one image that feeds back into the next frame. `feedback_count=N` adds N - 1 more, so
a preset can keep state next to its picture: a reaction-diffusion field, a velocity or height map, a
second image that decays at its own rate.

**Writing.** The preset's warp shader (`warp_1..`) gets `ret1` to `ret(N-1)` next to `ret`. Each is
a `float3` that starts at 0, exactly like `ret`, and is written once per pixel, clamped to 0..1 and
stored at 8 bits per channel, like the main image. What the shader does not set is black: to keep a buffer, read
it and write it back.

**Reading.** Every shader of the preset (warp, composite, their extra passes and the other
`[pm_ext]` shaders) can sample `sampler_pm_fb1` to `sampler_pm_fb(N-1)`:

- They hold what the warp shader wrote **in the previous frame**, in every shader of the frame. The
  composite shader sees the same images as the warp shader, not the ones the warp has just written.
- They have the orientation and size of `sampler_main`, so the same `uv` addresses the same place.
- Unprefixed names filter bilinearly and wrap, like `sampler_main`; Milkdrop's prefixes pick other
  modes (`sampler_pc_pm_fb1`: point filtering, clamped).
- `texsize_pm_fb1`.. hold `(width, height, 1/width, 1/height)`.
- The first frame after a load or a resize reads black.

**What does not reach them.** Waves, shapes, borders, motion vectors and the raymarch, particle and
mesh layers are drawn into the main image only.

**Degrading.** Without the extension `ret1` is not declared, and a warp shader that sets it does not
compile. `PM_FEEDBACK_COUNT` is defined (as the number of buffers) only where the extension works, so
put the writes behind it. Reading needs no guard: an unknown `sampler_pm_fb1` is a black texture.

**Limits.**

- Without a warp shader nothing can write the buffers: they stay black, and the log says so.
- Only the warp shader itself writes them. An extra warp pass (`warp_pass1_`...) can read them.
- A buffer number the preset did not ask for is not an extension: with `feedback_count=2`,
  `sampler_pm_fb2` is an ordinary texture name, and a shader that sets `ret2` does not compile.
- **`feedback_count=4` has no motion vectors.** They need the warp's coordinates in a render target
  of their own, and WebGL 2 guarantees four. With 4 the three buffers and the main image use all of them.
- Each buffer costs two full-resolution images (the one being written and the previous frame's) and
  a copy per frame: at 1920x1080 about 16 MB each. Under load the adaptive quality governor can drop
  to `feedback_count=1` ([`PERFORMANCE.md`](PERFORMANCE.md)): `sampler_pm_fb1`.. read black until it
  recovers, and the buffers then start from black again. Write shaders that recover from black.

### Example: a trail that decays on its own

```
warp_1=`shader_body
warp_2=`{
warp_3=`    ret = tex2D(sampler_main, uv).xyz * 0.9;
warp_4=`#ifdef PM_FEEDBACK_COUNT
warp_5=`    ret1 = max(tex2D(sampler_pm_fb1, uv_orig + float2(0, 0.004)).xyz * 0.99, ret - 0.2);
warp_6=`#endif
warp_7=`}
comp_1=`shader_body
comp_2=`{
comp_3=`    ret = tex2D(sampler_main, uv).xyz + tex2D(sampler_pm_fb1, uv).xyz * float3(0.2, 0.5, 1.0);
comp_4=`}

[pm_ext]
pm_ext_version=1
feedback_count=2
```

### Raymarch pass (`raymarch_shader_1..`)

A pixel shader over the whole screen that runs besides the warp and composite shaders, for a
raymarched scene (signed distance fields) or any other image that should not be part of either. It is
written like a composite shader, `shader_body` and helper functions before it included, and sees the
same inputs: `uv`, `rad`, `ang`, `time`, `bass`, `q1`..`q32`, `rot_*`, `aspect`, `sampler_*`, `GetBlur1()`
and so on, plus

- `RAYMARCH_STEPS`: the preset's `raymarch_steps` as a constant, for the loop bound;
- `ret`: the colour, clamped to 0..1, as in the other shaders;
- `ret_alpha`: how much of the picture the colour covers, 0..1. It starts at 1, so a shader that
  never sets it replaces the picture. Set it to 0 where the ray misses.

`raymarch_layer` says what it is blended into:

| | `warp` (default) | `composite` |
|---|---|---|
| Blended into | the previous frame, just before the warp | the image the composite reads, after waves and shapes |
| The next frame sees it | yes: the warp moves it and `decay` fades it, so motion leaves trails | no |
| `sampler_main` in the shader | the previous frame | this frame, without the pass |
| Blur textures | the previous frame's | this frame's, without the pass |

**Resolution.** The pass draws into a target of its own and is scaled up bilinearly, so a host can render it at
less than the window's size (`projectm_set_raymarch_resolution_scale()`; the browser's quality governor uses
1/2 and 1/4). Work in `uv`, not in pixels: `texsize` is still the window's size. Cost and step counts
are in [`PERFORMANCE.md`](PERFORMANCE.md) "Raymarch budget".

A raymarch shader that does not compile is a warning in the log, and the preset renders without the pass.
Milkdrop and other players show the preset without it too.

### Example: a sphere that leaves a trail

```
[pm_ext]
pm_ext_version=1
raymarch_layer=warp
raymarch_steps=48
raymarch_shader_1=`float map(float3 p) { return length(p) - 0.6 - 0.2 * bass_att; }
raymarch_shader_2=`shader_body
raymarch_shader_3=`{
raymarch_shader_4=`    float3 dir = normalize(float3((uv - 0.5) * float2(2, -2) * aspect.xy, 1.5));
raymarch_shader_5=`    float3 p = float3(0, 0, -2.5);
raymarch_shader_6=`    float d = 1;
raymarch_shader_7=`    for (int i = 0; i < RAYMARCH_STEPS; i++)
raymarch_shader_8=`    {
raymarch_shader_9=`        d = map(p);
raymarch_shader_10=`        if (d < 0.002 || p.z > 3) break;
raymarch_shader_11=`        p += dir * d;
raymarch_shader_12=`    }
raymarch_shader_13=`    ret = 0.5 + 0.5 * normalize(p);
raymarch_shader_14=`    ret_alpha = d < 0.01 ? 1 : 0;
raymarch_shader_15=`}
```

### Particles (`particles_N_...`)

Up to four systems of sprites, each with its own equations. A particle is born at the emitter, lives
`particles_N_life` seconds and is born again at once. Births are spread evenly: after a load the
system fills up over the first life, then `count / life` particles are born per second.

**Equations.** `init_` runs once when a particle is born, before its first frame; `per_particle_` runs
for every particle in every frame, that first one included. Nothing moves by itself: write the motion.

| Variable | | Start value |
|---|---|---|
| `x`, `y` | position. The centre is 0.5, 0.5 and `y` grows upwards, as for custom waves and shapes; on both axes 1 is the canvas's longer side | the emitter |
| `vx`, `vy` | two numbers of the particle's own, meant for a velocity | 0 |
| `r`, `g`, `b`, `a` | colour and opacity | 1 |
| `size` | the sprite's width and height in the unit of `x`, drawn at least 2 pixels large | 0.01 |

Those nine are what a particle keeps from frame to frame, and what is drawn. The rest is read-only: it
can be changed, but starts over in the next program.

- `id` (0 to `count` - 1), `count`, `angle` (0..2 pi, random, the same for the particle's whole life), `age` and
  `life` in seconds, and `dt`, the seconds since the last frame (at most 0.1).
- What per-pixel equations read: `time`, `frame`, `fps`, `progress`, `bass`/`mid`/`treb` and `_att`, `pm_*`, and
  `q1` to `q32` as the per-frame code left them.

**Emitters.** `point`: the centre. `ring`: a circle of radius 0.25 around it, at `angle`. `screen`: anywhere
on the canvas. To emit from elsewhere set `x` and `y` in `init_`.

**`rand(n)`** gives a number from 0 to `n` like everywhere else, but not from the preset's random
stream: it is a hash of the engine's seed, the particle, which of its lives this is, and which `rand()`
call in the code it is. So it is the same number in every frame of the particle's life (use `time` or
`age` for a flicker), it does not change what the base preset draws, and offline renders with a
fixed seed repeat exactly. A program may have at most 32 `rand()` calls.

**On the GPU.** The equations are compiled to GLSL ([`GPU_PERPIXEL_EVAL.md`](GPU_PERPIXEL_EVAL.md)) and run in a
pass over float textures that hold the particles, which is what makes counts beyond a few thousand
practical. That is only possible when the particles are independent: code that uses `megabuf`, `gmegabuf` or
`reg00`..`reg99`, or a variable that carries a value from one particle to the next, is refused with a warning, and
the block is not rendered.
Where the GPU cannot run them (no float render targets, the WebGPU device, `perPixelEval=cpu`, a build
with a system projectM-Eval) the evaluator runs the same equations on the CPU for at most **4096**
particles per system, which the log says; the picture is the same but for the count. The perf HUD shows the number
of particles and where they run.

**Drawing.** A sprite is a soft round dot, or `particles_N_texture` (looked up like a shape's image)
multiplied by the particle's colour. `additive` adds colour times opacity, `alpha` covers. With
`layer=feedback` the particles are drawn on top of the waves and shapes into the image that feeds back, so the
warp moves them on and they leave trails; with `overlay` they are drawn over the finished composite and leave none. The cost of drawing
is the area covered: many large sprites are slow on any GPU.

### Example: sparks that rise and cool down

```
[pm_ext]
pm_ext_version=1
particles_0_count=20000
particles_0_life=2.5
particles_0_layer=overlay
particles_0_init_1=x = 0.3 + 0.4 * rand(1000) / 1000; y = 0.3;
particles_0_init_2=vx = 0.1 * cos(angle); vy = 0.15 + 0.2 * bass_att * rand(100) / 100;
particles_0_init_3=size = 0.003 + 0.004 * rand(100) / 100;
particles_0_per_particle_1=x = x + vx * dt; y = y + vy * dt; vy = vy - 0.08 * dt;
particles_0_per_particle_2=g = 1 - 0.7 * age / life; b = 0.6 - age; a = 1 - age / life;
```

### Mesh layers (`mesh_N_...`)

Up to four 3D models from glTF files. They are drawn over the warped image and under the waves, shapes
and particles, into the image that feeds back, so a turning mesh leaves trails. They share a depth buffer:
nearer parts hide farther ones, whichever block they are in.

**The file.** `mesh_N_file` is a `.glb`, or a `.gltf` with its buffers embedded as data URIs. It is looked
up in the texture directories first (subdirectories too, any case), then next to the preset. In the browser
the page fetches it with the textures, so it goes into the site's `textures/` directory. Every
mesh the default scene places is read, with its positions, normals, first texture coordinates and
base colour; faces without normals are flat. The whole is centred and scaled into a sphere of radius 1, so units and
origin do not matter.

Not read: image textures, vertex colours, skins, morph targets, animations, points and lines. Not accepted:
files that need another file, sparse accessors, Draco and meshopt compression, more than 16 MiB, 65,536 vertices or
131,072 triangles. A file that is refused is a warning that says why.

**Placement.** `mesh_N_per_frame_` runs once a frame and sets:

| Variable | Meaning | Starts each frame at |
|---|---|---|
| `ry` | turn around the mesh's own vertical axis, in radians; applied first. Positive brings the front to the right | 0 |
| `rx` | tip the top towards the viewer; applied second | 0 |
| `rz` | roll counter-clockwise; applied last | 0 |
| `tx`, `ty` | right and up. 1 is about the edge of the picture's shorter side | 0 |
| `tz` | towards the viewer, who is at 3 | 0 |
| `scale` | 1 just fills the shorter side. 0 draws nothing | 1 |

It reads `time`, `frame`, `fps`, `progress`, the audio variables (`bass`..`treb_att`, `vol`, the `pm_*` rhythm ones)
and `q1`..`q32` as the preset's per-frame code left them. Variables of its own keep their value from frame to
frame (`angle = angle + 0.02 * bass_att; ry = angle;`), and it changes none of the preset's.

**Material.** `flat` is the file's base colour under a light from the upper left. `shader` runs
`mesh_N_shader_1..`, HLSL like a composite shader (the same samplers, `q` variables, `time`, `GetBlur1()`), with:

- `uv`: the mesh's texture coordinate; `normal`: the surface's direction, unit length, `x` right, `y` up, `z` towards
  the viewer; `mesh_color`: the base colour;
- `uv_orig`: the pixel's place on the picture, and `rad`, `ang` for it. `tex2D(sampler_main, uv_orig)` is the previous frame
  behind the mesh.

`ret` is the colour, and the mesh is opaque. A shader that does not compile is a warning, and `flat` is used.

### Example: a glass crystal

```
[pm_ext]
pm_ext_version=1
mesh_0_file=crystal.glb
mesh_0_material=shader
mesh_0_per_frame_1=angle = angle + 0.01 + 0.03 * bass_att;
mesh_0_per_frame_2=ry = angle; rx = 0.4; scale = 0.5 + 0.05 * bass_att;
mesh_0_shader_1=`shader_body
mesh_0_shader_2=`{
mesh_0_shader_3=`    float3 behind = GetPixel(frac(uv_orig + normal.xy * float2(0.2, -0.2)));
mesh_0_shader_4=`    ret = behind * 0.8 + pow(saturate(normal.z), 4) * float3(0.1, 0.2, 0.3);
mesh_0_shader_5=`}
```

`presets/tests/ext/` holds a minimal preset for each texture and for each block.
