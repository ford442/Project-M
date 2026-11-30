// GENERATED from stats.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
function createWorkerStats(deps) {
    let lastFrameTime = 0;
    let lastFps = 0;
    return () => {
        deps.flushPerfFrames();
        const engine = deps.getEngine();
        if (!engine) return;
        const now = performance.now();
        if (lastFrameTime) {
            const delta = now - lastFrameTime;
            if (delta > 0) {
                lastFps = 1e3 / delta;
            }
        }
        lastFrameTime = now;
        const pcmRing = deps.readPcmRingCounters();
        deps.postToHost({
            type: 'stats',
            fps: lastFps,
            fboFormat: engine._dual_fbo_get_format ? engine._dual_fbo_get_format() : -1,
            qualityTier: engine._get_quality_tier ? engine._get_quality_tier() : -1,
            renderScale: deps.getRenderScale(),
            renderPathOverrides: engine._get_render_path_overrides ? engine._get_render_path_overrides() : -1,
            ...(pcmRing ? { pcmRing } : {}),
        });
    };
}
self.createWorkerStats = createWorkerStats;
