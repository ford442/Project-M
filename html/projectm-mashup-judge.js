// GENERATED from projectm-mashup-judge.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
export const LIMITS = Object.freeze({
    /** Black: hardly any pixel is visibly lit in any frame, or no frame has any brightness to speak of. */
    litLevel: 32,
    litShare: 4e-3,
    blackMean: 3.5,
    /** White: nearly every pixel is near white, or the mean is, in every frame. */
    whiteLevel: 240,
    whiteShare: 0.9,
    whiteMean: 232,
    /** Flat: the brightness barely varies within a frame. */
    contrast: 3,
    /** Frozen: nothing changes between the frames looked at. */
    motion: 0.35,
    /**
     * Still fading: the mean brightness moved this far, one way, across the
     * frames; in a dim picture, a tenth of its brightness is already enough.
     */
    fade: 3,
    fadeShare: 0.1,
});
export function shrinkFrame(frame, maxWidth = 80, maxHeight = 60) {
    const width = Math.max(1, Math.min(frame.width, maxWidth));
    const height = Math.max(1, Math.min(frame.height, maxHeight));
    const data = new Uint8Array(width * height * 4);
    for (let y = 0; y < height; y += 1) {
        const row = Math.floor(((y + 0.5) * frame.height) / height) * frame.width;
        for (let x = 0; x < width; x += 1) {
            const from = (row + Math.floor(((x + 0.5) * frame.width) / width)) * 4;
            const to = (y * width + x) * 4;
            for (let c = 0; c < 4; c += 1) data[to + c] = frame.data[from + c] ?? 0;
        }
    }
    return { width, height, data };
}
function stats({ data }) {
    const pixels = data.length / 4;
    let sum = 0;
    let squares = 0;
    let lit = 0;
    let white = 0;
    for (let i = 0; i < data.length; i += 4) {
        const r = data[i] ?? 0;
        const g = data[i + 1] ?? 0;
        const b = data[i + 2] ?? 0;
        const luma = 0.299 * r + 0.587 * g + 0.114 * b;
        sum += luma;
        squares += luma * luma;
        if (Math.max(r, g, b) >= LIMITS.litLevel) lit += 1;
        if (Math.min(r, g, b) >= LIMITS.whiteLevel) white += 1;
    }
    const mean = sum / pixels;
    return {
        mean,
        deviation: Math.sqrt(Math.max(0, squares / pixels - mean * mean)),
        lit: lit / pixels,
        white: white / pixels,
    };
}
function difference(a, b) {
    const length = Math.min(a.data.length, b.data.length);
    let sum = 0;
    for (let i = 0; i < length; i += 4) {
        for (let c = 0; c < 3; c += 1) sum += Math.abs((a.data[i + c] ?? 0) - (b.data[i + c] ?? 0));
    }
    return length ? sum / ((length / 4) * 3) : 0;
}
export function isFading(frames) {
    const means = frames.map((frame) => stats(frame).mean);
    let down = true;
    let up = true;
    for (let i = 1; i < means.length; i += 1) {
        if (means[i] > means[i - 1] + 0.5) down = false;
        if (means[i] < means[i - 1] - 0.5) up = false;
    }
    const moved = Math.abs((means[means.length - 1] ?? 0) - (means[0] ?? 0));
    const enough = Math.min(LIMITS.fade, Math.max(1, LIMITS.fadeShare * Math.max(0, ...means)));
    return (down || up) && moved >= enough;
}
export function judgeFrames(frames) {
    const all = frames.map(stats);
    const brightness = Math.max(0, ...all.map((s) => s.mean));
    const contrast = Math.max(0, ...all.map((s) => s.deviation));
    const motion = Math.max(0, ...frames.slice(1).map((frame, i) => difference(frames[i], frame)));
    let fault = null;
    if (brightness < LIMITS.blackMean || all.every((s) => s.lit < LIMITS.litShare)) fault = 'black';
    else if (all.every((s) => s.white > LIMITS.whiteShare || s.mean > LIMITS.whiteMean)) fault = 'white';
    else if (contrast < LIMITS.contrast) fault = 'flat';
    else if (frames.length > 1 && motion < LIMITS.motion) fault = 'frozen';
    return { pass: fault === null, fault, brightness, contrast, motion };
}
