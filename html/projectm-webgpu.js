// GENERATED from projectm-webgpu.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createLogger } from './projectm-log.js';
const logger = createLogger('webgpu');
export const WEBGPU_DEVICE_KEY = /* @__PURE__ */ Symbol.for('projectm.webgpuDevice');
export const WEBGPU_LOST_EVENT = 'projectm-webgpu-lost';
export const WEBGPU_RESTORED_EVENT = 'projectm-webgpu-restored';
export const WEBGPU_OPTIONAL_FEATURES = ['float32-filterable', 'float32-blendable', 'timestamp-query'];
export const WEBGPU_RETRY_DELAYS_MS = [0, 250, 1e3, 5e3];
const ADAPTER_OPTIONS = [{}, { powerPreference: 'low-power' }, { powerPreference: 'high-performance' }];
function pageGpu() {
    const { navigator } = globalThis;
    return navigator?.gpu ?? null;
}
export async function findWebGpuAdapter(powerPreference = 0, gpu = pageGpu()) {
    if (!gpu) {
        return { reason: 'this browser has no WebGPU (navigator.gpu)' };
    }
    try {
        const adapter = await gpu.requestAdapter(ADAPTER_OPTIONS[powerPreference] ?? {});
        return adapter ? { adapter } : { reason: 'the browser has no WebGPU adapter for this machine' };
    } catch (error) {
        return { reason: `requestAdapter() failed: ${String(error)}` };
    }
}
export function requestEngineDevice(adapter) {
    const { maxTextureDimension2D } = adapter.limits;
    return adapter.requestDevice({
        requiredFeatures: WEBGPU_OPTIONAL_FEATURES.filter((name) => adapter.features.has(name)),
        ...(maxTextureDimension2D ? { requiredLimits: { maxTextureDimension2D } } : {}),
    });
}
export async function holdWebGpuDevice(canvas, { powerPreference = 0, gpu = pageGpu(), wait = sleep } = {}) {
    const slot = canvas;
    let disposed = false;
    let current = null;
    const acquire = async () => {
        const found = await findWebGpuAdapter(powerPreference, gpu);
        if ('reason' in found) {
            throw new Error(found.reason);
        }
        return requestEngineDevice(found.adapter);
    };
    const adopt = (device) => {
        current = device;
        slot[WEBGPU_DEVICE_KEY] = device;
        device.addEventListener('uncapturederror', (event) => {
            logger.error('device error:', event.error?.message);
        });
        void device.lost.then((info) => {
            if (disposed || current !== device) return;
            current = null;
            slot[WEBGPU_DEVICE_KEY] = null;
            logger.warn(`device lost (${info.reason ?? 'unknown'}): ${info.message ?? ''}`);
            canvas.dispatchEvent(new Event(WEBGPU_LOST_EVENT));
            void replace();
        });
    };
    const replace = async () => {
        for (let attempt = 0; !disposed; attempt += 1) {
            await wait(WEBGPU_RETRY_DELAYS_MS[Math.min(attempt, WEBGPU_RETRY_DELAYS_MS.length - 1)] ?? 0);
            let device;
            try {
                device = await acquire();
            } catch (error) {
                logger.warn('no new device yet:', error);
                continue;
            }
            if (disposed) {
                device.destroy();
                return;
            }
            adopt(device);
            canvas.dispatchEvent(new Event(WEBGPU_RESTORED_EVENT));
            return;
        }
    };
    adopt(await acquire());
    return {
        dispose() {
            if (disposed) return;
            disposed = true;
            slot[WEBGPU_DEVICE_KEY] = null;
            current?.destroy();
            current = null;
        },
    };
}
function sleep(ms) {
    return new Promise((resolve) => {
        setTimeout(resolve, ms);
    });
}
