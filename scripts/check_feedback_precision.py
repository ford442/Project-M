#!/usr/bin/env python3
"""Renders presets with 8-bit and with 16-bit float feedback and compares their brightness.

    scripts/check_feedback_precision.py <projectm-render> [preset-dir-or-file...]

A preset may look smoother with float feedback, not different. This renders each preset twice with
projectm-render (--feedback 8 and 16, same seed and audio) and fails if the mean brightness of the
second half of the frames differs by more than --limit levels of 255. A preset that depends on
rounding to 1/255 gets the header comment "// feedback: 8bit" (docs/PRESET_METADATA.md), renders with
8 bits either way and so passes.

Default directories: presets/custom and presets/weeks. The whole set takes a while; --every N checks
every Nth preset.
"""

import argparse
import concurrent.futures
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
AUDIO = ROOT / "tests" / "tools" / "data" / "beat-10s.flac"
FPS = 30

# Rec. 601 luma weights over 256, so that every pixel counts by how bright it looks.
WEIGHTS = (77, 150, 29)


def mean_brightness(args, preset, bits):
    """The mean luma, 0 to 255, of the second half of the frames; None if the render failed."""
    command = [args.tool, "--preset", str(preset), "--audio", str(AUDIO), "--duration", str(args.seconds),
               "--width", str(args.size[0]), "--height", str(args.size[1]), "--fps", str(FPS), "--seed", "1",
               "--texture-path", str(preset.parent), "--feedback", str(bits), "--device", args.device, "--output", "-"]
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False)
    frame = args.size[0] * args.size[1] * 4
    frames = len(result.stdout) // frame
    if result.returncode != 0 or frames < 2:
        return None
    tail = result.stdout[(frames // 2) * frame:]
    total = sum(weight * sum(tail[channel::4]) for channel, weight in enumerate(WEIGHTS))
    return total / 256 / (len(tail) / 4)


def compare(args, preset):
    return preset, mean_brightness(args, preset, 8), mean_brightness(args, preset, 16)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("tool", help="the projectm-render binary")
    parser.add_argument("presets", nargs="*", type=pathlib.Path)
    parser.add_argument("--limit", type=float, default=20.0, help="largest accepted brightness difference (default 20)")
    parser.add_argument("--seconds", type=float, default=2.0)
    parser.add_argument("--size", default="160x120", type=lambda text: tuple(int(n) for n in text.split("x")))
    parser.add_argument("--device", default="gl")
    parser.add_argument("--every", type=int, default=1)
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    args = parser.parse_args()

    presets = []
    for path in args.presets or [ROOT / "presets" / "custom", ROOT / "presets" / "weeks"]:
        presets += [path] if path.is_file() else sorted(path.rglob("*.milk"))
    presets = presets[::args.every]

    failed, shifted, done = 0, [], []
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for preset, byte, floating in pool.map(lambda preset: compare(args, preset), presets):
            if byte is None or floating is None:
                failed += 1
                print(f"FAILED    {preset}")
                continue
            done.append(abs(floating - byte))
            if abs(floating - byte) > args.limit:
                shifted.append(preset)
                print(f"SHIFTED   {byte:6.1f} -> {floating:6.1f}  {preset}")
    done.sort()
    print(f"{len(done)} presets compared, {len(shifted)} shifted by more than {args.limit:g}, {failed} failed to render")
    if done:
        print(f"difference: median {done[len(done) // 2]:.2f}, 95th percentile {done[len(done) * 95 // 100]:.2f}, largest {done[-1]:.2f}")
    return 1 if shifted or failed or not done else 0


if __name__ == "__main__":
    sys.exit(main())
