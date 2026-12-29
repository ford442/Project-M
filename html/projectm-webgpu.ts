// projectm-webgpu.ts
//
// The page's side of the webgpu bundle: the GPUDevice its engine draws with.
//
// The engine cannot ask for a device itself. requestAdapter() and
// requestDevice() resolve on the event loop, and the bundle is built without
// ASYNCIFY and JSPI, so create_host_with_config() has to find a device that is
// already there. The page requests it first and leaves it on the canvas under
// WEBGPU_DEVICE_KEY; the engine takes it from the canvas it is told to draw into
// (src/libprojectM/Renderer/Device/Wgpu/WgpuCanvas.cpp). One canvas, one device:
// two engines never share one, so losing one does not take the other down.
//
// holdWebGpuDevice() owns that device for as long as an engine uses it. A lost
// device never comes back, unlike a WebGL context, so the holder takes it off the
// canvas, requests another and says so with two events on the canvas, which
// projectm-context-loss.js treats like "webglcontextlost" and
// "webglcontextrestored".
//
// The render worker does the same in its own scope (html/worker/webgpu.ts): a
// GPUDevice cannot cross postMessage, and a classic worker cannot import this.
// tests/web/projectm-webgpu.test.mjs keeps the names the two use equal.
//
// The WebGPU interfaces are declared here as far as they are used, because
// TypeScript's DOM library does not have them.

import { createLogger } from './projectm-log.js';

const logger = createLogger('webgpu');

/**
 * Where the engine looks for the canvas's GPUDevice (WgpuCanvas.cpp). Null while there is
 * none, but the property stays: this canvas can only give out 'webgpu' contexts.
 */
export const WEBGPU_DEVICE_KEY = Symbol.for('projectm.webgpuDevice');

/** On the canvas: its device was lost. The engine on it has to be torn down. */
export const WEBGPU_LOST_EVENT = 'projectm-webgpu-lost';

/** On the canvas: it has a new device. The engine can be rebuilt. */
export const WEBGPU_RESTORED_EVENT = 'projectm-webgpu-restored';

/**
 * Features the engine uses when they are there: filtering and blending RGBA32F targets
 * (`fboPrecision: 'high'`), and timestamp queries for the perf HUD's GPU columns, which cost
 * nothing while the HUD is off.
 */
export const WEBGPU_OPTIONAL_FEATURES = ['float32-filterable', 'float32-blendable', 'timestamp-query'] as const;

/** Waits between attempts at a new device after a loss; the last one repeats. */
export const WEBGPU_RETRY_DELAYS_MS = [0, 250, 1000, 5000] as const;

export interface GpuDeviceLike extends EventTarget {
    readonly lost: Promise<{ readonly reason?: string; readonly message?: string }>;
    destroy(): void;
}

export interface GpuAdapterLike {
    readonly features: { has(name: string): boolean };
    readonly limits: { readonly maxTextureDimension2D?: number };
    requestDevice(descriptor?: {
        requiredFeatures?: readonly string[];
        requiredLimits?: Record<string, number>;
    }): Promise<GpuDeviceLike>;
}

export interface GpuLike {
    requestAdapter(options?: { powerPreference?: 'low-power' | 'high-performance' }): Promise<GpuAdapterLike | null>;
}

/** `powerPreference` in the numbering of WasmContextConfig: 0 default, 1 low-power, 2 high-performance. */
const ADAPTER_OPTIONS = [{}, { powerPreference: 'low-power' }, { powerPreference: 'high-performance' }] as const;

/** `navigator.gpu`, or null where the browser (or an insecure page) has none. */
function pageGpu(): GpuLike | null {
    const { navigator } = globalThis as { navigator?: { gpu?: GpuLike } };
    return navigator?.gpu ?? null;
}

/**
 * An adapter, or the reason there is none. Never throws and logs nothing: that
 * is what `gpu: 'auto'` decides with, and a browser without WebGPU is not an error.
 */
export async function findWebGpuAdapter(
    powerPreference = 0,
    gpu: GpuLike | null = pageGpu()
): Promise<{ adapter: GpuAdapterLike } | { reason: string }> {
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

/**
 * A device from `adapter`, with the optional features and the largest textures
 * it has: the default limit is 8192, less than some canvases.
 */
export function requestEngineDevice(adapter: GpuAdapterLike): Promise<GpuDeviceLike> {
    const { maxTextureDimension2D } = adapter.limits;
    return adapter.requestDevice({
        requiredFeatures: WEBGPU_OPTIONAL_FEATURES.filter((name) => adapter.features.has(name)),
        ...(maxTextureDimension2D ? { requiredLimits: { maxTextureDimension2D } } : {}),
    });
}

/** The device behind one canvas; see {@link holdWebGpuDevice}. */
export interface WebGpuHold {
    /** Destroys the device. Release the engine first: what it holds lives on the device. */
    dispose(): void;
}

export interface HoldWebGpuDeviceOptions {
    /** 0 default, 1 low-power, 2 high-performance (WasmContextConfig.powerPreference). */
    powerPreference?: number;
    /** Defaults to `navigator.gpu`. */
    gpu?: GpuLike | null;
    /** Tests replace the timer. */
    wait?: (ms: number) => Promise<void>;
}

/**
 * Requests a device and leaves it on `canvas` for the engine about to be created
 * there. Rejects with the reason when there is none.
 *
 * Until dispose(), a lost device is replaced: {@link WEBGPU_LOST_EVENT} on the
 * canvas once the old one is off it, and {@link WEBGPU_RESTORED_EVENT} when it has
 * a new one, retrying for as long as the browser gives out none (a crashed GPU
 * process takes a while to come back).
 */
export async function holdWebGpuDevice(
    canvas: EventTarget,
    { powerPreference = 0, gpu = pageGpu(), wait = sleep }: HoldWebGpuDeviceOptions = {}
): Promise<WebGpuHold> {
    const slot = canvas as { [WEBGPU_DEVICE_KEY]?: GpuDeviceLike | null };
    let disposed = false;
    let current: GpuDeviceLike | null = null;

    const acquire = async (): Promise<GpuDeviceLike> => {
        const found = await findWebGpuAdapter(powerPreference, gpu);
        if ('reason' in found) {
            throw new Error(found.reason);
        }
        return requestEngineDevice(found.adapter);
    };

    const adopt = (device: GpuDeviceLike): void => {
        current = device;
        slot[WEBGPU_DEVICE_KEY] = device;
        // The engine cannot listen on a device it did not create. An error here is a bug in it,
        // and an invalid draw is otherwise only a black canvas.
        device.addEventListener('uncapturederror', (event) => {
            logger.error('device error:', (event as Event & { error?: { message?: string } }).error?.message);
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

    const replace = async (): Promise<void> => {
        for (let attempt = 0; !disposed; attempt += 1) {
            await wait(WEBGPU_RETRY_DELAYS_MS[Math.min(attempt, WEBGPU_RETRY_DELAYS_MS.length - 1)] ?? 0);
            let device: GpuDeviceLike;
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

function sleep(ms: number): Promise<void> {
    return new Promise((resolve) => {
        setTimeout(resolve, ms);
    });
}
