// GENERATED from message-handlers.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
function createWorkerMessageHandlers(postToHost) {
    function handlePreset(module, msg) {
        const fs = module.FS;
        if (!fs) {
            postToHost({ type: 'error', message: 'preset write failed: module has no FS' });
            return;
        }
        try {
            const dir = msg.vfsPath.slice(0, msg.vfsPath.lastIndexOf('/'));
            if (dir && fs.mkdirTree) fs.mkdirTree(dir);
        } catch (_) {}
        try {
            fs.writeFile(msg.vfsPath, msg.bytes);
        } catch (error) {
            postToHost({ type: 'error', message: `preset write failed for ${msg.vfsPath}: ${String(error)}` });
            return;
        }
        const symbol =
            msg.mode === 'add'
                ? 'add_preset_file'
                : msg.mode === 'load-hard'
                  ? 'load_preset_file_hard'
                  : 'load_preset_file';
        try {
            if (msg.seed !== void 0 && msg.mode !== 'add') module._set_next_preset_seed?.(msg.seed);
            module.ccall(symbol, null, ['string'], [msg.vfsPath]);
        } catch (error) {
            postToHost({ type: 'error', message: `${symbol} failed for ${msg.vfsPath}: ${String(error)}` });
        }
    }
    function handleCcall(module, msg) {
        let result;
        try {
            const argTypes = msg.argTypes || [];
            const args = msg.args || [];
            result = module.ccall(msg.name, msg.returnType || null, argTypes, args);
        } catch (error) {
            const message = `ccall ${msg.name} failed: ${String(error)}`;
            if (msg.requestId !== void 0) {
                postToHost({ type: 'ccall-rejected', requestId: msg.requestId, message });
            } else {
                postToHost({ type: 'error', message });
            }
            return;
        }
        if (msg.requestId !== void 0) {
            postToHost({ type: 'ccall-result', requestId: msg.requestId, result });
        }
    }
    return { handlePreset, handleCcall };
}
self.createWorkerMessageHandlers = createWorkerMessageHandlers;
