// GENERATED from module-options.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
function workerModuleOptions(scriptSrc) {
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
        locateFile(path, prefix = '') {
            const smoke = 'projectm-v.030-thread';
            const match = /projectm-v\.[0-9a-z]+-thread/.exec(scriptSrc || '');
            const target = match ? match[0] : null;
            let remapped = path;
            if (target && target !== smoke && typeof path === 'string' && path.includes(smoke)) {
                remapped = path.split(smoke).join(target);
            }
            if (scriptSrc) {
                try {
                    return new URL(remapped, scriptSrc).href;
                } catch (_) {}
            }
            return `${prefix || ''}${remapped}`;
        },
    };
}
self.workerModuleOptions = workerModuleOptions;
