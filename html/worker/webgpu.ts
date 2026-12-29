// Classic worker part: the GPUDevice of a webgpu bundle's engine.
//
// Mirrors holdWebGpuDevice() in html/projectm-webgpu.ts, which says why the page (here:
// this worker) has to put the device on the canvas; a classic script cannot import it.
// tests/web/projectm-webgpu.test.mjs runs the same cases against both.

type GpuLike = import('../projectm-webgpu.js').GpuLike;
type GpuDeviceLike = import('../projectm-webgpu.js').GpuDeviceLike;

function createWorkerWebGpu(deps: {
    onLost: () => void;
    onRestored: () => void;
    /** An error the device reported, which is a bug in the engine. A loss is not one. */
    onError: (message: string) => void;
}): {
    holdDevice: (canvas: OffscreenCanvas, powerPreference: number) => Promise<void>;
    release: () => void;
} {
    const DEVICE_KEY = Symbol.for('projectm.webgpuDevice');
    const OPTIONAL_FEATURES = ['float32-filterable', 'float32-blendable', 'timestamp-query'];
    const RETRY_DELAYS_MS = [0, 250, 1000, 5000];
    const ADAPTER_OPTIONS = [{}, { powerPreference: 'low-power' }, { powerPreference: 'high-performance' }] as const;

    let released = false;
    let current: GpuDeviceLike | null = null;
    let slot: { [DEVICE_KEY]?: GpuDeviceLike | null } | null = null;

    const acquire = async (powerPreference: number): Promise<GpuDeviceLike> => {
        const { gpu } = self.navigator as { gpu?: GpuLike };
        if (!gpu) throw new Error('this worker has no WebGPU (navigator.gpu)');
        const adapter = await gpu.requestAdapter(ADAPTER_OPTIONS[powerPreference] ?? {});
        if (!adapter) throw new Error('the browser has no WebGPU adapter for this machine');
        const { maxTextureDimension2D } = adapter.limits;
        return adapter.requestDevice({
            requiredFeatures: OPTIONAL_FEATURES.filter((name) => adapter.features.has(name)),
            ...(maxTextureDimension2D ? { requiredLimits: { maxTextureDimension2D } } : {}),
        });
    };

    const adopt = (device: GpuDeviceLike, powerPreference: number): void => {
        current = device;
        if (slot) slot[DEVICE_KEY] = device;
        device.addEventListener('uncapturederror', (event) => {
            const { error } = event as Event & { error?: { message?: string } };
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

    const replace = async (powerPreference: number): Promise<void> => {
        for (let attempt = 0; !released; attempt += 1) {
            const delay = RETRY_DELAYS_MS[Math.min(attempt, RETRY_DELAYS_MS.length - 1)] ?? 0;
            await new Promise((resolve) => setTimeout(resolve, delay));
            let device: GpuDeviceLike;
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
            slot = canvas as { [DEVICE_KEY]?: GpuDeviceLike | null };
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
