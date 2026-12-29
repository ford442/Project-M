#!/usr/bin/env python3
"""Generates the WGSL twins of projectM's built-in GLSL shaders (docs/adr/0002-wgsl-shader-path.md).

    scripts/generate_builtin_wgsl.py            rewrites src/libprojectM/Renderer/Device/Wgpu/Shaders/
    scripts/generate_builtin_wgsl.py --check    fails if the committed twins are not what it would write

The GLSL files stay the only source: the GL and WebGL 2 builds compile them unchanged, and this
script translates each stage with naga (the version pinned below, `cargo install naga-cli --version
<pin> --locked`, or $PROJECTM_NAGA). The output is committed, so a build needs neither naga nor
Rust. Every twin is stored under a hash of the GLSL it came from (blanks and the version
prelude excluded), and the WebGPU device finds it by hashing the GLSL it is asked to
compile: a shader edited without regenerating has no twin, which fails to compile with a message
naming this script instead of drawing yesterday's shader.

What the translation changes:

  - Bindings. Fragment stage: uniform blocks in group 0 at their slot (UniformBlocks.hpp), textures
    in group 1, texture k at binding 2k and its sampler at 2k + 1. Vertex stage: the same in groups
    2 and 3, so a built-in vertex shader never collides with a preset's fragment shader, whose
    bindings WGSLGenerator numbers in groups 0 and 1. Variables are named after the GLSL: the block
    name, <sampler>_tex and <sampler>_smp.
  - Varyings. GLSL matches them by name, WGSL by location: see VARYING_LOCATIONS, which follows
    WGSLGenerator (TEXCOORDn at n, COLOR at 8).
  - Clip space. The vertex stage ends with y negated and z mapped from GL's [-w, w] to [0, w]: row 0
    of every texture is GL's bottom row, as docs/RENDER_DEVICE.md "The WebGPU backend" describes.
  - Points. WebGPU's are one pixel large, so a vertex shader that sets gl_PointSize gets a second
    entry point, vs_points, which places the corners of a square around the point: see
    PointsEntryPoint in Renderer/Device/Wgpu/WgslInterface.hpp.
  - pow(x, 2.0) is written x * x. For a negative x both languages leave pow() undefined; GL drivers
    fold the constant exponent into the product, WebGPU ones return NaN.
  - smoothstep() with constant edges low >= high (a falling edge to GL drivers) calls a function:
    Chromium 131's compiler rejects the builtin with them, and the whole module with it. Newer
    compilers accept it, so only the oldest browser a change is tested in shows this.
"""

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

NAGA_VERSION = "30.0.2"

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIB = ROOT / "src" / "libprojectM"
PRESET_SHADERS = LIB / "MilkdropPreset" / "Shaders"
SPRITE_SHADERS = LIB / "UserSprites" / "Shaders"
TRANSITION_SHADERS = LIB / "Renderer" / "TransitionShaders"
OUTPUT = LIB / "Renderer" / "Device" / "Wgpu" / "Shaders"

# UniformSlot in Renderer/UniformBlocks.hpp. Built-in programs only declare their own block.
DRAW_SLOT = 1

VARYING_LOCATIONS = {
    "frag_TEXCOORD0": 0,
    "frag_TEXCOORD1": 1,
    "frag_TEXCOORD2": 2,
    "fragment_texture": 0,
    "fragment_tex_coord": 0,
    "vTexCoord": 0,
    "frag_COLOR": 8,
    "fragment_color": 8,
    "line_ends": 0,
    "line_neighbors": 1,
    "line_color_from": 2,
    "line_color_to": 3,
}

# Fragment outputs that do not say layout(location = n) are output 0.
SAMPLER_TYPES = {"sampler2D": "texture2D", "sampler3D": "texture3D"}


class TranslationError(Exception):
    pass


def read(path):
    return path.read_text(encoding="utf-8")


def raw_string(path, name):
    """The contents of `NAME[] = R"(...)"` in a C++ file."""
    match = re.search(r"\b" + name + r'\[\]\s*=\s*R"\((.*?)\)"', read(path), re.S)
    if not match:
        raise TranslationError(f"{path.relative_to(ROOT)}: no raw string {name}")
    return match.group(1)


def concatenated_string(path, name):
    """The contents of `name = "..." "...";` in a C++ file."""
    match = re.search(r"\b" + name + r'\s*=\s*((?:\s*"(?:[^"\\]|\\.)*")+)\s*;', read(path))
    if not match:
        raise TranslationError(f"{path.relative_to(ROOT)}: no string {name}")
    pieces = re.findall(r'"((?:[^"\\]|\\.)*)"', match.group(1))
    return "".join(pieces).replace("\\n", "\n").replace('\\"', '"')


def shader_list():
    """(name, stage, GLSL without the version prelude) of every built-in shader, assembled the way
    the engine assembles it."""
    copy_texture = LIB / "Renderer" / "CopyTexture.cpp"
    flash_limiter = LIB / "Renderer" / "FlashLimiter.cpp"
    lowering = LIB / "MilkdropPreset" / "PerPixelGlslLowering.cpp"
    compositor = ROOT / "src" / "wasm" / "WasmCompositorShader.hpp"

    shaders = [
        ("CopyTextureVertex", "vert", raw_string(copy_texture, "CopyTextureVertexShader")),
        ("CopyTextureFragment", "frag", raw_string(copy_texture, "CopyTextureFragmentShader")),
        ("FlashLimiterVertex", "vert", raw_string(flash_limiter, "FullscreenVertexShader")),
    ]
    common = raw_string(flash_limiter, "CommonFunctions")
    for name in ("Downsample", "State", "Mix"):
        shaders.append((f"FlashLimiter{name}Fragment", "frag", common + raw_string(flash_limiter, f"{name}FragmentShader")))

    # PerPixelGlslLowering::ComposeWarpVertexShader() for the CPU per-pixel path, the only one the
    # WebGPU device runs.
    warp_vertex = read(PRESET_SHADERS / "PresetWarpVertexShaderGlsl330.vert")
    warp_vertex = warp_vertex.replace("//PRJM_PER_PIXEL_DECLARATIONS", concatenated_string(lowering, "kCpuDeclarations"), 1)
    warp_vertex = warp_vertex.replace("//PRJM_PER_PIXEL_SETUP", "", 1)
    shaders.append(("PresetWarpVertex", "vert", warp_vertex))

    for directory, name, stage in (
        (PRESET_SHADERS, "PresetWarpFragmentShader", "frag"),
        (PRESET_SHADERS, "PresetCompVertexShader", "vert"),
        (PRESET_SHADERS, "PresetMotionVectorsVertexShader", "vert"),
        (PRESET_SHADERS, "BlurVertexShader", "vert"),
        (PRESET_SHADERS, "Blur1FragmentShader", "frag"),
        (PRESET_SHADERS, "Blur2FragmentShader", "frag"),
        (PRESET_SHADERS, "TexturedDrawVertexShader", "vert"),
        (PRESET_SHADERS, "TexturedDrawFragmentShader", "frag"),
        (PRESET_SHADERS, "UntexturedDrawVertexShader", "vert"),
        (PRESET_SHADERS, "UntexturedDrawFragmentShader", "frag"),
        (SPRITE_SHADERS, "MilkdropSpriteVertex", "vert"),
        (SPRITE_SHADERS, "MilkdropSpriteFragment", "frag"),
        (TRANSITION_SHADERS, "TransitionVertexShader", "vert"),
    ):
        shaders.append((name.replace("Shader", ""), stage, read(directory / f"{name}Glsl330.{stage}")))

    # MilkdropShader::TranspileHLSLShader(): the composite mesh of an extra pass, upside down.
    clip_space = "gl_Position = position;"
    comp_vertex = read(PRESET_SHADERS / "PresetCompVertexShaderGlsl330.vert")
    assert clip_space in comp_vertex
    comp_vertex = comp_vertex.replace(clip_space, "gl_Position = vec4(position.x, -position.y, position.zw);", 1)
    shaders.append(("PresetCompExtraPassVertex", "vert", comp_vertex))

    # TransitionShaderManager::CompileTransitionShader(): header, body, main.
    header = read(TRANSITION_SHADERS / "TransitionShaderHeaderGlsl330.frag")
    main = read(TRANSITION_SHADERS / "TransitionShaderMainGlsl330.frag")
    for path in sorted(TRANSITION_SHADERS.glob("TransitionShaderBuiltIn*Glsl330.frag")):
        name = path.stem.replace("TransitionShaderBuiltIn", "Transition").replace("Glsl330", "")
        shaders.append((name + "Fragment", "frag", header + "\n" + read(path) + "\n" + main))

    # ParticleSystem::DrawShader() for the CPU path, the only one the WebGPU device runs.
    particles = LIB / "MilkdropPreset" / "ParticleSystem.cpp"
    shaders.append(("ParticleVertex", "vert", raw_string(particles, "ParticleVertexCommon") + raw_string(particles, "ParticleBufferVertexMain")))
    shaders.append(("ParticleDotFragment", "frag", raw_string(particles, "ParticleDotFragmentShader")))
    shaders.append(("ParticleSpriteFragment", "frag", raw_string(particles, "ParticleSpriteFragmentShader")))

    meshes = LIB / "MilkdropPreset" / "MeshLayers.cpp"
    shaders.append(("MeshVertex", "vert", raw_string(meshes, "MeshVertexShader")))
    shaders.append(("MeshFlatFragment", "frag", raw_string(meshes, "MeshFlatFragmentShader")))

    # LineRenderer::CompileShader(): a vertex shader's own part follows the shared one.
    lines = LIB / "Renderer" / "LineRenderer.cpp"
    line_block = raw_string(lines, "LineUniformBlock")
    line_vertex = line_block + raw_string(lines, "LineVertexCommon")
    shaders.append(("LineVertex", "vert", line_vertex + raw_string(lines, "LineVertexMain")))
    motion_vectors = LIB / "MilkdropPreset" / "MotionVectors.cpp"
    shaders.append(("LineMotionVectorVertex", "vert", line_vertex + raw_string(motion_vectors, "MotionVectorVertexMain")))
    shaders.append(("LineFragment", "frag", line_block + raw_string(lines, "LineFragmentMain")))

    shaders.append(("CompositorVertex", "vert", raw_string(compositor, "kCompositorVertexShader")))
    shaders.append(("CompositorFragment", "frag", raw_string(compositor, "kCompositorFragmentShader")))
    return shaders


def source_hash(glsl):
    """BuiltinShaders.cpp's HashGlsl(): FNV-1a over the code, leaving out the prelude's lines and
    all blanks. Comments count: telling them apart is not worth a tokenizer on both sides."""
    value = 0xCBF29CE484222325
    for line in glsl.split("\n"):
        stripped = line.strip(" \t\r")
        if stripped.startswith("#version") or stripped.startswith("precision "):
            continue
        for byte in stripped.encode("utf-8"):
            if byte in b" \t\r":
                continue
            value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def strip_comments(glsl):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", glsl, flags=re.S)


def to_vulkan_glsl(name, stage, glsl):
    """GLSL 3.30 to the GLSL 4.50 dialect naga reads: explicit bindings and locations."""
    uniform_group, texture_group = (0, 1) if stage == "frag" else (2, 3)
    code = strip_comments(glsl)
    code = re.sub(r"^\s*(#version|precision )[^\n]*$", "", code, flags=re.M)

    samplers = []

    def sampler(match):
        kind, sampler_name = match.group(1), match.group(2)
        binding = 2 * len(samplers)
        samplers.append(sampler_name)
        return (
            f"layout(set = {texture_group}, binding = {binding}) uniform {SAMPLER_TYPES[kind]} {sampler_name}_tex;\n"
            f"layout(set = {texture_group}, binding = {binding + 1}) uniform sampler {sampler_name}_smp;\n"
            f"#define {sampler_name} {kind}({sampler_name}_tex, {sampler_name}_smp)"
        )

    code = re.sub(r"\bpow\(([^(),]+),\s*2\.0\)", r"((\1) * (\1))", code)

    code = re.sub(r"\buniform\s+(sampler[23]D)\s+(\w+)\s*;", sampler, code)
    code = re.sub(r"\blayout\(std140\)\s+uniform\b", f"layout(std140, set = {uniform_group}, binding = {DRAW_SLOT}) uniform", code)
    blocks = re.findall(r"\blayout\(std140,[^)]*\)\s+uniform\s+(\w+)", code)
    if len(blocks) > 1:
        raise TranslationError(f"{name}: more than one uniform block ({', '.join(blocks)})")

    direction = "in" if stage == "frag" else "out"

    def varying(match):
        variable = match.group(3)
        if variable not in VARYING_LOCATIONS:
            raise TranslationError(f"{name}: varying {variable} has no location; add it to VARYING_LOCATIONS")
        return f"layout(location = {VARYING_LOCATIONS[variable]}) {match.group(1) or ''}{direction} {match.group(2)} {variable};"

    code = re.sub(rf"^\s*(flat\s+)?{direction}\s+(\w+)\s+(\w+)\s*;", varying, code, flags=re.M)
    if stage == "frag":
        code = re.sub(r"^\s*out\s+(vec4)\s+(\w+)\s*;", r"layout(location = 0) out \1 \2;", code, flags=re.M)
    else:
        code = explicit_lod(code.replace("gl_VertexID", "gl_VertexIndex"))
        code, sizes = re.subn(r"\bgl_PointSize\s*=", "prjm_point_size =", code)
        if sizes > 0:
            code = "float prjm_point_size;\n" + code
        code, mains = re.subn(r"\bvoid\s+main\s*\(\s*\)", "void prjm_main()", code)
        if mains != 1:
            raise TranslationError(f"{name}: {mains} main() functions")
        code += (
            "\nvoid main() {\n"
            "    prjm_main();\n"
            "    gl_Position.y = -gl_Position.y;\n"
            "    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
            "}\n"
        )
    return "#version 450\n" + code, blocks


def explicit_lod(code):
    """texture(s, uv) to textureLod(s, uv, 0.0): a vertex shader has no derivatives to choose one by."""
    pieces = []
    position = 0
    for match in re.finditer(r"\btexture\(", code):
        depth, end = 1, match.end()
        while depth > 0:
            depth += {"(": 1, ")": -1}.get(code[end], 0)
            end += 1
        pieces += [code[position:match.start()], "textureLod(", code[match.end():end - 1], ", 0.0)"]
        position = end
    return "".join(pieces) + code[position:]


def find_naga():
    naga = os.environ.get("PROJECTM_NAGA") or shutil.which("naga")
    if naga is None:
        candidate = pathlib.Path.home() / ".cargo" / "bin" / "naga"
        naga = str(candidate) if candidate.exists() else None
    if naga is None:
        sys.exit(f"naga not found: cargo install naga-cli --version {NAGA_VERSION} --locked, or set PROJECTM_NAGA")
    version = subprocess.run([naga, "--version"], capture_output=True, text=True, check=True).stdout.strip()
    if version.split()[-1] != NAGA_VERSION:
        sys.exit(f"{naga} is {version}; the committed twins come from {NAGA_VERSION}")
    return naga


def translate(naga, name, stage, glsl, directory):
    code, blocks = to_vulkan_glsl(name, stage, glsl)
    source = pathlib.Path(directory) / f"{name}.{stage}"
    target = pathlib.Path(directory) / f"{name}.wgsl"
    source.write_text(code, encoding="utf-8")
    command = [naga, "--input-kind", "glsl", "--shader-stage", stage, "--compact", "--entry-point", "main", str(source), str(target)]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0 or not target.exists():
        raise TranslationError(f"{name}: naga failed\n{result.stdout}{result.stderr}")
    wgsl = read(target)

    entry = "vs_main" if stage == "vert" else "fs_main"
    wgsl, entries = re.subn(r"(@(?:vertex|fragment)\s+fn )main\b", rf"\g<1>{entry}", wgsl)
    if entries != 1:
        raise TranslationError(f"{name}: {entries} entry points")
    if blocks:
        # An anonymous GLSL block is a variable called "global" in naga's output.
        wgsl, declarations = re.subn(r"var<uniform> global: \w+;", f"var<uniform> {blocks[0]}: {blocks[0]}_block;", wgsl)
        if declarations != 1:
            raise TranslationError(f"{name}: {declarations} uniform variables for block {blocks[0]}")
        wgsl = re.sub(r"\bstruct " + blocks[0] + r"\b", f"struct {blocks[0]}_block", wgsl)
        wgsl = re.sub(r"\bglobal\.", f"{blocks[0]}.", wgsl)
    # Milkdrop-style shaders sample inside branches. Every texture has one mip level, so implicit
    # derivatives choose nothing.
    wgsl = "diagnostic(off, derivative_uniformity);\n\n" + wgsl.strip() + "\n"
    wgsl = replace_falling_smoothsteps(wgsl)
    return add_points_entry(name, wgsl) if "var<private> prjm_point_size" in wgsl else wgsl


def replace_falling_smoothsteps(wgsl):
    """Calls prjm_smoothstep() for every smoothstep() whose edges are literals with low >= high:
    as arguments of a function they are not constants, so WGSL takes them."""

    def call(match):
        if float(match.group(1)) < float(match.group(2)):
            return match.group(0)
        return f"prjm_smoothstep({match.group(1)}f, {match.group(2)}f, "

    number = r"(-?\d+(?:\.\d+)?(?:e[+-]?\d+)?)f"
    wgsl = re.sub(rf"\bsmoothstep\({number}, {number}, ", call, wgsl)
    if "prjm_smoothstep(" in wgsl:
        wgsl += (
            "\nfn prjm_smoothstep(low: f32, high: f32, x: f32) -> f32 {\n"
            "    let t = saturate((x - low) / (high - low));\n"
            "    return t * t * (3f - (2f * t));\n"
            "}\n"
        )
    return wgsl


def add_points_entry(name, wgsl):
    """vs_points: vs_main for one corner of the square that a point is."""
    entry = re.search(r"@vertex\s+fn vs_main\((.*?)\) -> VertexOutput \{\n(.*?)    return (VertexOutput\(.*?\));\n\}", wgsl, flags=re.S)
    if entry is None:
        raise TranslationError(f"{name}: no vertex entry point to expand points in")
    parameters, body, output = entry.groups()
    return (
        f"{wgsl}\n@vertex\n"
        f"fn vs_points({parameters}, @builtin(vertex_index) corner: u32, @location(15) pixel: vec2<f32>) -> VertexOutput {{\n"
        f"{body}"
        f"    var point = {output};\n"
        "    let side = vec2<f32>(f32(corner & 1u), f32(corner >> 1u)) * 2f - 1f;\n"
        "    let offset = side * prjm_point_size * pixel * point.gl_Position.w;\n"
        "    point.gl_Position.x += offset.x;\n"
        "    point.gl_Position.y += offset.y;\n"
        "    return point;\n"
        "}\n"
    )


def generate(naga):
    files = {}
    table = []
    hashes = {}
    with tempfile.TemporaryDirectory() as directory:
        for name, stage, glsl in shader_list():
            digest = source_hash(glsl)
            if digest in hashes:
                raise TranslationError(f"{name} and {hashes[digest]} have the same hash")
            hashes[digest] = name
            wgsl = translate(naga, name, stage, glsl, directory)
            files[f"{name}.wgsl"] = (
                f"// GENERATED by scripts/generate_builtin_wgsl.py from the GLSL built-in shader; do not edit.\n{wgsl}"
            )
            table.append(f"PRJM_BUILTIN_SHADER({name}, 0x{digest:016x}ULL)")
    files["BuiltinShaderTable.inc"] = (
        "// GENERATED by scripts/generate_builtin_wgsl.py; do not edit. PRJM_BUILTIN_SHADER(file stem, hash of the GLSL)\n"
        + "\n".join(table)
        + "\n"
    )
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--check", action="store_true", help="compare with the committed files instead of writing them")
    arguments = parser.parse_args()
    try:
        files = generate(find_naga())
    except TranslationError as error:
        sys.exit(f"generate_builtin_wgsl: {error}")

    existing = {path.name for path in OUTPUT.glob("*")} if OUTPUT.exists() else set()
    if arguments.check:
        stale = sorted(name for name, text in files.items() if name not in existing or read(OUTPUT / name) != text)
        stale += sorted(existing - set(files))
        if stale:
            print("The WGSL twins of the built-in shaders are out of date:")
            for name in stale:
                print(f"  {(OUTPUT / name).relative_to(ROOT)}")
            sys.exit("Run scripts/generate_builtin_wgsl.py and commit the result.")
        print(f"{len(files) - 1} WGSL twins are up to date.")
        return

    OUTPUT.mkdir(parents=True, exist_ok=True)
    for name in existing - set(files):
        (OUTPUT / name).unlink()
    for name, text in files.items():
        (OUTPUT / name).write_text(text, encoding="utf-8", newline="\n")
    print(f"Wrote {len(files) - 1} WGSL twins to {OUTPUT.relative_to(ROOT)}.")


if __name__ == "__main__":
    main()
