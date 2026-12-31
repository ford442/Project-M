// Classic worker part: preset writes and proxied ccall requests.
function createWorkerMessageHandlers(postToHost: (message: RenderWorkerMessage) => void) {
    function handlePreset(module: WorkerModule, msg: RenderWorkerPresetMessage): void {
        const fs = module.FS;
        if (!fs) {
            postToHost({ type: 'error', message: 'preset write failed: module has no FS' });
            return;
        }
        try {
            // A bundle without preloaded presets may not have /presets yet.
            const dir = msg.vfsPath.slice(0, msg.vfsPath.lastIndexOf('/'));
            if (dir && fs.mkdirTree) fs.mkdirTree(dir);
        } catch (_) {
            // Already there, or the FS has no mkdirTree; the write below reports it.
        }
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
            if (msg.seed !== undefined && msg.mode !== 'add') module._set_next_preset_seed?.(msg.seed);
            module.ccall(symbol, null, ['string'], [msg.vfsPath]);
        } catch (error) {
            postToHost({ type: 'error', message: `${symbol} failed for ${msg.vfsPath}: ${String(error)}` });
        }
    }

    function handleCcall(module: WorkerModule, msg: RenderWorkerCcallMessage): void {
        let result: unknown;
        try {
            // ccall only reads the sender's readonly arrays.
            const argTypes = (msg.argTypes || []) as string[];
            const args = (msg.args || []) as unknown[];
            result = module.ccall(msg.name, msg.returnType || null, argTypes, args);
        } catch (error) {
            const message = `ccall ${msg.name} failed: ${String(error)}`;
            if (msg.requestId !== undefined) {
                postToHost({ type: 'ccall-rejected', requestId: msg.requestId, message });
            } else {
                postToHost({ type: 'error', message });
            }
            return;
        }
        if (msg.requestId !== undefined) {
            postToHost({ type: 'ccall-result', requestId: msg.requestId, result });
        }
    }

    return { handlePreset, handleCcall };
}

self.createWorkerMessageHandlers = createWorkerMessageHandlers;
