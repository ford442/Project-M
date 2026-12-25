// context/gpu.js
//
// Which bundle a context boots: the WebGL 2 one, or the WebGPU build of the same
// version when `gpu` (the option, else the page's ?gpu=) asks for it and the
// browser and the deploy both have it. Everything else about WebGPU on the page,
// i.e. the device, is projectm-webgpu.ts; nothing here keeps state.
//
// Falling back is never an error: it is logged (a warning only when the page
// named WebGPU rather than `auto`) and told to `onGpuFallback`.

import { buildWebGpuBundlePaths } from '../projectm-init.js';
import { PARAM_DEFS, resolveLocationParams } from '../projectm-params.js';
import { replaceTransferredCanvas } from '../projectm-render-worker-host.js';
import { WEBGPU_DEVICE_KEY, findWebGpuAdapter } from '../projectm-webgpu.js';
import { createLogger } from '../projectm-log.js';

const logger = createLogger('context/gpu');

/**
 * @typedef {import('@projectm/types/context').ProjectMGpu} ProjectMGpu
 * @typedef {import('@projectm/types/context').ProjectMResolvedContextOptions} ProjectMResolvedContextOptions
 * @typedef {import('@projectm/types/render-worker').WasmContextConfig} WasmContextConfig
 * @typedef {{ pmScript: string, rootScript: string, api?: string[] | null }} BundlePaths
 */

/**
 * The bundle to boot. `wasmScriptUrl` names its glue outright; without it the glue
 * is `versionPaths`' (or the default build's).
 *
 * @typedef {object} BundleChoice
 * @property {import('@projectm/types/context-fields').ContextBackend} backend
 * @property {string} [wasmScriptUrl]
 * @property {string} [wasmVersion]
 * @property {BundlePaths | null} versionPaths
 */

/**
 * @param {string | null | undefined} name
 * @returns {ProjectMGpu | null} Null for anything that is not a `gpu` value.
 */
export function parseGpu(name) {
    return PARAM_DEFS.gpu.values.find((value) => value === name?.toLowerCase()) ?? null;
}

/**
 * @param {ProjectMResolvedContextOptions} options
 * @returns {ProjectMGpu}
 */
export function requestedGpu(options) {
    return options.gpu ?? (options.windowRef ? resolveLocationParams(options.windowRef).gpu : 'webgl');
}

/**
 * @param {ProjectMResolvedContextOptions} options
 * @param {string} reason
 */
export function reportGpuFallback(options, reason) {
    logger[requestedGpu(options) === 'webgpu' ? 'warn' : 'info'](`drawing with WebGL 2: ${reason}`);
    options.onGpuFallback?.(reason);
}

/**
 * The WebGPU bundle for these options, or null (reported) when the context has
 * to draw with WebGL 2. The build manifest has to be loaded already.
 *
 * @param {ProjectMResolvedContextOptions} options
 * @param {string} baseUrl
 * @param {WasmContextConfig} config
 * @returns {Promise<BundleChoice | null>}
 */
export async function chooseWebGpuBundle(options, baseUrl, config) {
    const { wasmScriptUrl, webgpuWasmScriptUrl, wasmVersion } = options;
    if (options.explicitSwapControl || options.presentMode === 'manual') {
        reportGpuFallback(options, 'manual present needs a WebGL 2 bundle');
        return null;
    }
    const paths = wasmScriptUrl || webgpuWasmScriptUrl ? null : buildWebGpuBundlePaths(wasmVersion);
    const script = webgpuWasmScriptUrl ?? paths?.pmScript;
    if (!script) {
        reportGpuFallback(
            options,
            wasmScriptUrl ? 'wasmScriptUrl is a WebGL 2 bundle and webgpuWasmScriptUrl is not set' : 'this version has no WebGPU build'
        );
        return null;
    }
    // Asked on this thread even when the worker will render: it has to be known before
    // the canvas is transferred, and a worker has WebGPU where its page has.
    const found = await findWebGpuAdapter(config.powerPreference);
    if ('reason' in found) {
        reportGpuFallback(options, found.reason);
        return null;
    }
    return { backend: 'webgpu', wasmScriptUrl: new URL(script, baseUrl).href, versionPaths: paths };
}

/**
 * `canvas`, or a fresh copy of it when it already belongs to the other graphics
 * API: a canvas gives out one kind of context for life. Not for a canvas that is
 * about to be transferred, which must not have given out any.
 *
 * @param {HTMLCanvasElement} canvas
 * @param {import('@projectm/types/context-fields').ContextBackend} backend
 * @returns {HTMLCanvasElement}
 */
export function canvasForBackend(canvas, backend) {
    const usable =
        backend === 'webgpu'
            ? typeof canvas.getContext !== 'function' || canvas.getContext('webgpu') !== null
            : !(WEBGPU_DEVICE_KEY in canvas);
    return usable ? canvas : replaceTransferredCanvas(canvas);
}
