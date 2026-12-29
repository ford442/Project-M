// GENERATED from webgpu.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
function createWorkerWebGpu(deps) {
    const DEVICE_KEY = /* @__PURE__ */ Symbol.for('projectm.webgpuDevice');
    const OPTIONAL_FEATURES = ['float32-filterable', 'float32-blendable', 'timestamp-query'];
    const RETRY_DELAYS_MS = [0, 250, 1e3, 5e3];
    const ADAPTER_OPTIONS = [{}, { powerPreference: 'low-power' }, { powerPreference: 'high-performance' }];
    let released = false;
    let current = null;
    let slot = null;
    const acquire = async (powerPreference) => {
        const { gpu } = self.navigator;
        if (!gpu) throw new Error('this worker has no WebGPU (navigator.gpu)');
        const adapter = await gpu.requestAdapter(ADAPTER_OPTIONS[powerPreference] ?? {});
        if (!adapter) throw new Error('the browser has no WebGPU adapter for this machine');
        const { maxTextureDimension2D } = adapter.limits;
        return adapter.requestDevice({
            requiredFeatures: OPTIONAL_FEATURES.filter((name) => adapter.features.has(name)),
            ...(maxTextureDimension2D ? { requiredLimits: { maxTextureDimension2D } } : {}),
        });
    };
    const adopt = (device, powerPreference) => {
        current = device;
        if (slot) slot[DEVICE_KEY] = device;
        device.addEventListener('uncapturederror', (event) => {
            const { error } = event;
            deps.onError(`WebGPU device error: ${error?.message ?? 'unknown'}`);
        });
        void device.lost.then(() => {
            if (released || current !== device) return;
            current = null;
            if (slot) slot[DEVICE_KEY] = null;
            deps.onLost();
            void replace(powerPreference);
        });
    };
    const replace = async (powerPreference) => {
        for (let attempt = 0; !released; attempt += 1) {
            const delay = RETRY_DELAYS_MS[Math.min(attempt, RETRY_DELAYS_MS.length - 1)] ?? 0;
            await new Promise((resolve) => setTimeout(resolve, delay));
            let device;
            try {
                device = await acquire(powerPreference);
            } catch (_) {
                continue;
            }
            if (released) {
                device.destroy();
                return;
            }
            adopt(device, powerPreference);
            deps.onRestored();
            return;
        }
    };
    return {
        /** Rejects with the reason when there is no device. */
        async holdDevice(canvas, powerPreference) {
            const device = await acquire(powerPreference);
            if (released) {
                device.destroy();
                throw new Error('the worker shut down');
            }
            slot = canvas;
            adopt(device, powerPreference);
        },
        /** Destroys the device; the engine on it is gone by then. */
        release() {
            released = true;
            if (slot) slot[DEVICE_KEY] = null;
            current?.destroy();
            current = null;
        },
    };
}
self.createWorkerWebGpu = createWorkerWebGpu;
