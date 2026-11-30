// GENERATED from projectm-render-worker-textures.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createLiveTextures, pixelsOf, sourceSize } from './projectm-live-texture.js';
export function defaultCreateImageBitmap() {
    return typeof globalThis.createImageBitmap === 'function' ? globalThis.createImageBitmap.bind(globalThis) : null;
}
async function scaledBitmap(create, source, size) {
    const data = source.data;
    const natural = sourceSize(source);
    const isImageData = typeof ImageData === 'function' && source instanceof ImageData;
    const bitmapSource =
        !isImageData && (data instanceof Uint8Array || data instanceof Uint8ClampedArray) && natural
            ? new ImageData(new Uint8ClampedArray(data), natural.width, natural.height)
            : source;
    try {
        return await create(bitmapSource, { resizeWidth: size.width, resizeHeight: size.height, resizeQuality: 'low' });
    } catch (error) {
        if (!(error instanceof TypeError)) {
            throw error;
        }
        return create(bitmapSource);
    }
}
export function createWorkerLiveTextures(handle, createImageBitmap) {
    const ccallNumber = async (symbol, argTypes, args) => Number(await handle.ccall(symbol, 'number', argTypes, args));
    return createLiveTextures({
        registerSlot: async (name, width, height) =>
            !!(await ccallNumber('texture_slot_register', ['string', 'number', 'number'], [name, width, height])),
        unregisterSlot: async (name) => !!(await ccallNumber('texture_slot_unregister', ['string'], [name])),
        async writeFrame(name, size, source) {
            const pixels = pixelsOf(source, size);
            if (pixels) {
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
