// Live-texture transfer for the worker transport.
import { createLiveTextures, pixelsOf, sourceSize } from './projectm-live-texture.js';
import type { ProjectMLiveTextureSource } from '@projectm/types/context';
import type { RenderWorkerHandle } from '@projectm/types/render-worker';

export type CreateImageBitmapFn = (source: ImageBitmapSource, options?: ImageBitmapOptions) => Promise<ImageBitmap>;

/** The page's createImageBitmap(), or null where there is none (Node). */
export function defaultCreateImageBitmap(): CreateImageBitmapFn | null {
    return typeof globalThis.createImageBitmap === 'function'
        ? (globalThis.createImageBitmap.bind(globalThis) as CreateImageBitmapFn)
        : null;
}

/**
 * Resize in the browser when supported; older browsers can return the original
 * size for the worker to scale. Plain pixels must first become ImageData.
 */
async function scaledBitmap(
    create: CreateImageBitmapFn,
    source: ProjectMLiveTextureSource,
    size: { width: number; height: number }
): Promise<ImageBitmap> {
    const data = (source as { data?: unknown }).data;
    const natural = sourceSize(source);
    const isImageData = typeof ImageData === 'function' && source instanceof ImageData;
    const bitmapSource =
        !isImageData && (data instanceof Uint8Array || data instanceof Uint8ClampedArray) && natural
            ? new ImageData(new Uint8ClampedArray(data), natural.width, natural.height)
            : (source as ImageBitmapSource);
    try {
        return await create(bitmapSource, { resizeWidth: size.width, resizeHeight: size.height, resizeQuality: 'low' });
    } catch (error) {
        if (!(error instanceof TypeError)) {
            throw error;
        }
        return create(bitmapSource);
    }
}

export function createWorkerLiveTextures(handle: RenderWorkerHandle, createImageBitmap: CreateImageBitmapFn | null) {
    const ccallNumber = async (symbol: string, argTypes: Array<'number' | 'string'>, args: unknown[]) =>
        Number(await handle.ccall(symbol, 'number', argTypes, args));

    return createLiveTextures({
        registerSlot: async (name, width, height) =>
            !!(await ccallNumber('texture_slot_register', ['string', 'number', 'number'], [name, width, height])),
        unregisterSlot: async (name) => !!(await ccallNumber('texture_slot_unregister', ['string'], [name])),
        async writeFrame(name, size, source) {
            const pixels = pixelsOf(source, size);
            if (pixels) {
                // The caller retains its buffer; transfer a copy.
                const copy = new Uint8Array(pixels);
                handle.postTextureFrame(name, size.width, size.height, { pixels: copy.buffer });
                return true;
            }
            if (!createImageBitmap) {
                throw new Error(
                    'updateTexture(): this browser has no createImageBitmap() to hand frames to the render worker'
                );
            }
            const bitmap = await scaledBitmap(createImageBitmap, source, size);
            handle.postTextureFrame(name, size.width, size.height, { bitmap });
            return true;
        },
    });
}
