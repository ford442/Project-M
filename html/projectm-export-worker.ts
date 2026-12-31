// The video export's worker (projectm-export.ts starts it): loads the engine's
// glue and hands the module to projectm-export-run.js, which does the work.
//
// A classic script, because the Emscripten glue is one (importScripts()). It is
// type-checked in one program with the render worker, whose declarations it can
// see but not call: everything of its own is inside the function below.

importScripts('./worker/module-options.js');

(() => {
    type Job = import('@projectm/types/export').ExportJob;
    type Request = import('@projectm/types/export').ExportWorkerRequest;
    type Message = import('@projectm/types/export').ExportWorkerMessage;
    /** html/projectm-export-run.js, an ES module of the page's program. */
    interface ExportRun {
        renderExport(options: {
            module: unknown;
            canvas: OffscreenCanvas;
            job: Job;
            signal: AbortSignal;
            onFrame: (frame: number) => void;
        }): Promise<{ blob: Blob | null; hasAudio: boolean; frameHashes: string[] | null }>;
    }

    const post = (message: Message): void => self.postMessage(message);
    const cancelled = new AbortController();

    async function run(job: Job): Promise<void> {
        const canvas = new OffscreenCanvas(job.width, job.height);
        importScripts(job.scriptSrc);
        const { createModule } = self as unknown as {
            createModule?: (options: Record<string, unknown>) => Promise<Record<string, unknown>>;
        };
        if (typeof createModule !== 'function') throw new Error(`no createModule() in ${job.scriptSrc}`);
        const [module, { renderExport }] = await Promise.all([
            createModule({ canvas, ...self.workerModuleOptions(job.scriptSrc) }),
            import(job.runUrl) as Promise<ExportRun>,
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

    self.onmessage = ({ data }: MessageEvent<Request>) => {
        if (data.type === 'cancel') {
            cancelled.abort();
            return;
        }
        run(data.job).catch((error: unknown) => {
            const message = error instanceof Error ? error.message : String(error);
            post({ type: 'failed', message, cancelled: cancelled.signal.aborted });
        });
    };
})();
