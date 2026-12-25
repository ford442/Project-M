#!/usr/bin/env python3
"""Whole-frame parity of the WebGPU device with the GL one (docs/RENDER_DEVICE.md "The WebGPU backend").

Renders every preset with projectm-render on both devices of one binary (configured with
ENABLE_GLES=ON ENABLE_WEBGPU=ON ENABLE_RENDER_TOOL=ON) and compares the frames at three times,
RGBA, channel by channel.

    scripts/check_wgpu_parity.py <projectm-render> [preset-dir...] [--known LEDGER]
        [--report FILE.json] [--report-only] [--filter SUBSTRING]

A preset is within tolerance when at most MAX_FRACTION of a frame's pixels differ by more than
PIXEL_DELTA in any channel. One rounding step more or less in a pixel is not an error, but a preset
that feeds its frame back carries it into the next one, hence the fraction; the report counts how
many presets have no such pixel at all. The exit status is 1 if a preset is not within tolerance
and not in the ledger, or is in the ledger but within tolerance: like wgsl_known_failures.txt it
only shrinks. Both devices log to the report; any engine warning on one of them only fails too.

Both devices run on the software rasterizer Mesa has for each API (llvmpipe and lavapipe), made to
follow the same rules, so what is left is what projectM does differently:
  - tests/webgpu/gl-raster-layer: GL's line rasterization and provoking vertex on Vulkan;
  - GALLIVM_PERF=no_aos_sampling: no 8-bit bilinear filtering shortcut in llvmpipe;
  - glsl_zero_init: shader variables start at zero, as they do in WGSL and WebGL;
  - PROJECTM_PER_PIXEL_EVAL=cpu: the WebGPU device has no GPU per-pixel path (ADR 0002, Phase E).

A preset with a shader that GLSL ES rejects and WGSL takes (`sample` as a name, a flat initializer of
a float4 array, a function without a return) shows projectM's fallback shader on GL. It cannot be
compared, and is counted as such.

Transitions are compared by WgpuDeviceParityTest: many of their shaders depend on how a compiler
rounds (see there), which no whole-frame tolerance can tell from an error.
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

PIXEL_DELTA = 1
MAX_FRACTION = 0.01

ROOT = Path(__file__).resolve().parent.parent
LAYER = ROOT / "tests/webgpu/gl-raster-layer"
AUDIO = ROOT / "tests/tools/data/beat-10s.flac"
DEFAULT_DIRS = [ROOT / "presets/tests", ROOT / "presets/tests/ext", ROOT / "presets/custom"]
WIDTH, HEIGHT = 256, 192
FPS = 30
FRAMES = (1, 8, 15)  # Counted from 1.


def lavapipe_icd() -> str:
    for folder in ("/usr/share/vulkan/icd.d", "/usr/local/share/vulkan/icd.d"):
        for path in sorted(Path(folder).glob("lvp_icd*.json")):
            return str(path)
    sys.exit("check_wgpu_parity: lavapipe not found (install mesa-vulkan-drivers, or set VK_DRIVER_FILES)")


def environment(layer_dir: Path) -> dict:
    env = dict(os.environ)
    if "VK_DRIVER_FILES" not in env:
        env["VK_DRIVER_FILES"] = lavapipe_icd()
    subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-fvisibility=hidden", "-o",
                    str(layer_dir / "libVkLayer_projectm_gl_raster.so"), str(LAYER / "gl_raster_layer.c")], check=True)
    (layer_dir / "VkLayer_projectm_gl_raster.json").write_text((LAYER / "VkLayer_projectm_gl_raster.json").read_text())
    env.update(VK_LAYER_PATH=str(layer_dir), VK_INSTANCE_LAYERS="VK_LAYER_PROJECTM_gl_raster",
               GALLIVM_PERF="no_aos_sampling", glsl_zero_init="true", LIBGL_ALWAYS_SOFTWARE="1", PROJECTM_PER_PIXEL_EVAL="cpu",
               LP_NUM_THREADS="1")
    return env


def render(tool: str, device: str, preset: Path, env: dict):
    """The frames at the three times, and what the engine logged."""
    command = [tool, "--device", device, "--preset", str(preset), "--audio", str(AUDIO),
               "--duration", str(max(FRAMES) / FPS + 0.01), "--width", str(WIDTH), "--height", str(HEIGHT),
               "--fps", str(FPS), "--seed", "1", "--texture-path", str(preset.parent), "--log", "--output", "-"]
    run = subprocess.run(command, env=env, capture_output=True, timeout=600)
    # Dawn prints its own adapter limits; everything of the engine's starts with "projectm".
    log = [line for line in run.stderr.decode(errors="replace").splitlines() if line.startswith("projectm")]
    if run.returncode != 0:
        return None, log or [f"exit status {run.returncode}"]
    frames = np.frombuffer(run.stdout, dtype=np.uint8).reshape(-1, HEIGHT, WIDTH, 4)
    return [frames[number - 1].astype(np.int16) for number in FRAMES], log


def shader_errors(log: list) -> int:
    return sum("[error] [Shader] Error compiling" in line for line in log)


def compare(tool: str, preset: Path, env: dict) -> dict:
    name = str(preset.relative_to(ROOT)) if preset.is_relative_to(ROOT) else str(preset)
    result = {"id": name}
    gl, gl_log = render(tool, "gl", preset, env)
    wgpu, wgpu_log = render(tool, "wgpu", preset, env)
    result["log"] = [line for line in wgpu_log if line not in gl_log]
    result["fallback"] = shader_errors(gl_log) > shader_errors(wgpu_log)
    if gl is None or wgpu is None:
        result.update(ok=False, exact=False, error="; ".join(gl_log if gl is None else wgpu_log)[:400])
        return result
    result["frames"] = []
    for a, b in zip(gl, wgpu):
        delta = np.abs(a - b).max(axis=2)
        result["frames"].append({"max": int(delta.max()), "fraction": float((delta > PIXEL_DELTA).mean())})
    result["exact"] = all(frame["max"] <= PIXEL_DELTA for frame in result["frames"])
    result["ok"] = all(frame["fraction"] <= MAX_FRACTION for frame in result["frames"]) and not result["log"]
    result["exact"] = result["exact"] and not result["log"]
    return result


def main() -> int:
    parser = argparse.ArgumentParser(usage=__doc__)
    parser.add_argument("tool")
    parser.add_argument("dirs", nargs="*", type=Path)
    parser.add_argument("--known", type=Path)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--report-only", action="store_true")
    parser.add_argument("--filter", default="")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    args = parser.parse_args()

    work = []
    for folder in args.dirs or DEFAULT_DIRS:
        work += [preset for preset in sorted(folder.resolve().glob("*.milk")) if args.filter in str(preset)]
    if not work:
        sys.exit("check_wgpu_parity: no presets")

    with tempfile.TemporaryDirectory() as layer_dir:
        env = environment(Path(layer_dir))
        with ThreadPoolExecutor(args.jobs) as pool:
            results = list(pool.map(lambda preset: compare(args.tool, preset, env), work))

    known = set()
    if args.known:
        for line in args.known.read_text().splitlines():
            if line.split("#")[0].strip():
                known.add(line.split("#")[0].strip())
    if args.report:
        args.report.write_text(json.dumps({"pixelDelta": PIXEL_DELTA, "maxFraction": MAX_FRACTION, "results": results}, indent=1))

    failed = 0
    for result in results:
        if result["fallback"]:
            print(f"NOT COMPARED {result['id']}: GL rejects one of its shaders")
            continue
        if result["ok"] == (result["id"] in known):
            failed += 1
            print(f"{'STALE LEDGER LINE' if result['ok'] else 'DIFFERENT'} {result['id']}")
        if not result["ok"]:
            for frame in result.get("frames", []):
                print(f"    max {frame['max']}, {100 * frame['fraction']:.2f}% of the pixels over {PIXEL_DELTA}")
            for line in [result.get("error", "")] + result["log"][:3]:
                if line:
                    print(f"    {line}")
    ran = {result["id"] for result in results}
    skipped = sum(result["fallback"] for result in results)
    results = [result for result in results if not result["fallback"]]
    print(f"{len(results)} presets at three frame times ({skipped} not compared): {sum(r['exact'] for r in results)} within {PIXEL_DELTA}/255 in every pixel, "
          f"{sum(r['ok'] for r in results)} within tolerance, {len(known & ran)} in the ledger, {failed} unexpected")
    return 1 if failed and not args.report_only else 0


if __name__ == "__main__":
    sys.exit(main())
