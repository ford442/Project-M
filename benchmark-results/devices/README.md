# Device records

Records from `html/projectm-benchmark.html`, one per real device:
`<class>-<vendor>-<yyyy-mm-dd>.json`. The method is in
[`docs/GRAPHICS_BENCHMARK_HARNESS.md`](../../docs/GRAPHICS_BENCHMARK_HARNESS.md#the-benchmark-page).

**There are none yet.** The page shipped without them: they can only be made on a machine with a
GPU, and nothing in CI has one. Wanted first: one integrated GPU and one discrete or Apple GPU,
full run (not "Quick run"), browser window in front, device plugged in.

Rules:

- No `softwareGl: true` records. They describe a rasterizer, not a device.
- Commit the file as downloaded. It holds no user agent and no renderer string.
- Compare with `node scripts/compare_frame_budget.mjs <a.json> [<b.json>]`.

What the records are needed for (#429, Phases 4 and 5):

1. Is WebGPU slower than WebGL 2 today, and on which presets? (Per-pixel equations and particles
   run on the CPU there.)
2. Do the governor's tiers (mesh 80x60 / 64x48 / 48x36, scale 1 / 0.75 / 0.5) match where devices
   start dropping frames?
3. Does the blur stage (`gpuStagesMs.blur`) cost enough to be worth a compute path?
4. What does 16-bit feedback cost at 4K?
