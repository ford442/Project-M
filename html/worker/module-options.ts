// Classic worker part (the render worker and the export worker): the options an
// Emscripten module needs when a worker loads it.
function workerModuleOptions(scriptSrc: string): Record<string, unknown> {
    return {
        // The wrapper's main() calls init() the moment the module loads, and init()
        // needs the canvas registered under its selector, which cannot happen until
        // the module object exists. So boot it inert; the worker creates the engine.
        noInitialRun: true,
        // Where the pthread pool Workers load their copy of the glue from.
        //
        // Emscripten derives that URL from the running script's own location, which
        // inside a classic worker is html/, not the directory we importScripts()'d
        // the glue from. Every pool worker then re-loaded *this* script, none joined
        // the pool, and createModule() waited forever for a pool that could not fill.
        // The glue honours this override via src/wasm/pthread_script_url.pre.js.
        mainScriptUrlOrBlob: scriptSrc,
        // Smoke wrapper embeds projectm-v.030-thread.wasm; deploy renames to
        // projectm-v.<ver>-thread.*. Remap from the loaded script URL so pm/
        // does not 404 to the UTF-16 HTML ErrorDocument.
        locateFile(path: string, prefix = ''): string {
            const smoke = 'projectm-v.030-thread';
            const match = /projectm-v\.[0-9a-z]+-thread/.exec(scriptSrc || '');
            const target = match ? match[0] : null;
            let remapped = path;
            if (target && target !== smoke && typeof path === 'string' && path.includes(smoke)) {
                remapped = path.split(smoke).join(target);
            }
            // The sibling .wasm/.ww.js live next to the *glue* we importScripts()'d,
            // not next to this worker script. Emscripten's `prefix` is the latter —
            // the worker's own directory — so using it fetches
            // html/projectm-v.0NN-thread.wasm, gets the 404 body, and fails with
            // "expected magic word". Resolve against the glue URL instead.
            if (scriptSrc) {
                try {
                    return new URL(remapped, scriptSrc).href;
                } catch (_) {
                    // Not a resolvable URL (a bare filename in a test); fall
                    // through to Emscripten's own prefix.
                }
            }
            return `${prefix || ''}${remapped}`;
        },
    };
}

self.workerModuleOptions = workerModuleOptions;
