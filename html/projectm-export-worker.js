// GENERATED from projectm-export-worker.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
importScripts('./worker/module-options.js');
(() => {
    const post = (message) => self.postMessage(message);
    const cancelled = new AbortController();
    async function run(job) {
        const canvas = new OffscreenCanvas(job.width, job.height);
        importScripts(job.scriptSrc);
        const { createModule } = self;
        if (typeof createModule !== 'function') throw new Error(`no createModule() in ${job.scriptSrc}`);
        const [module, { renderExport }] = await Promise.all([
            createModule({ canvas, ...self.workerModuleOptions(job.scriptSrc) }),
            import(job.runUrl),
        ]);
        const result = await renderExport({
            module,
            canvas,
            job,
            signal: cancelled.signal,
            onFrame: (frame) => post({ type: 'progress', frame }),
        });
        post({ type: 'done', ...result });
    }
    self.onmessage = ({ data }) => {
        if (data.type === 'cancel') {
            cancelled.abort();
            return;
        }
        run(data.job).catch((error) => {
            const message = error instanceof Error ? error.message : String(error);
            post({ type: 'failed', message, cancelled: cancelled.signal.aborted });
        });
    };
})();
