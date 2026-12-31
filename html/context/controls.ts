// context/controls.ts
//
// The engine controls of ProjectMContext that need nothing but the transport
// (or, on the main thread, the module bound to this context's host): preset
// navigation, mesh/fps, the flash limiter, sprites, frame capture and the audio
// source. Musical-time controls live in rhythm-controls.ts. ProjectMContext
// extends this class; lifecycle and every
// piece of private state stay in projectm-context.js.

import { DEFAULT_HOST, createHostApi, setPresetLocked, setTransparencyMode, switchPreset } from '../generated/projectm-wasm-api.js';
import { setMeshQuality } from '../projectm-mesh-quality.js';
import { setTargetFps } from '../projectm-fps-governor.js';
import { RHYTHM_EVENT_TYPES, RhythmEventRelay } from './presets.js';
import { RhythmControls } from './rhythm-controls.js';
import { createEngineBinder, meshGridFor, readFlashLimitStats } from './render.js';
import { createSpriteOn, destroySpriteOn, getSpriteVarOn, setSpriteVarOn } from './sprites.js';
import { clearEvalVarOn, liveInputTransport, setEvalVarOn } from './live-input.js';
import { ReplayRecord } from './replay.js';
import type {
    ProjectMAudioSourceActive,
    ProjectMCaptureFrameOptions,
    ProjectMContextCaps,
    ProjectMContextSnapshot,
    ProjectMLiveTextureSource,
    ProjectMMeshQuality,
    ProjectMRegisterTextureOptions,
    ProjectMUpdateTextureOptions,
} from '@projectm/types/context';
import type { AudioSourceRouter } from '../projectm-audio-source-router.js';
import type { HostApi, HostHandle, ProjectMModule } from '../generated/projectm-wasm-api.js';
import { createLogger } from '../projectm-log.js';

const logger = createLogger('context/controls');

// Module-private access to the class's private state, for projectm-context.js
// (assigned in the class's static block). Not part of the public API.
let engineOfImpl: (context: ProjectMContextControls) => ProjectMModule | null;
let rhythmOfImpl: (context: ProjectMContextControls) => RhythmEventRelay;
let setContextSnapshotImpl: (context: ProjectMContextControls, snapshot: ProjectMContextSnapshot | null, caps: ProjectMContextCaps | null) => void;
let replayOfImpl: (context: ProjectMContextControls) => ReplayRecord;

/**
 * This context's engine on the main thread: the module, bound to `hostHandle`
 * so every export called through it selects this context's host first. The
 * module itself for the single-engine default host; null in the worker
 * topology and before start().
 *
 */
export const engineOf = (context: ProjectMContextControls) => engineOfImpl(context);
export const rhythmOf = (context: ProjectMContextControls) => rhythmOfImpl(context);
/**
 * What this context set on its engine since start(), for replay after a
 * context loss (context/replay.js).
 *
 */
export const replayOf = (context: ProjectMContextControls) => replayOfImpl(context);
export const setContextSnapshot = (context: ProjectMContextControls, snapshot: ProjectMContextSnapshot | null, caps: ProjectMContextCaps | null = null) => setContextSnapshotImpl(context, snapshot, caps);

/**
 * Dispatches one of the context's per-instance events.
 *
 */
export function emitContextEvent(context: ProjectMContextControls, type: string, detail: unknown): void {
    const event = typeof CustomEvent === 'function'
        ? new CustomEvent(type, { detail })
        : Object.assign(new Event(type), { detail });
    context.events.dispatchEvent(event);
}

export class ProjectMContextControls extends RhythmControls {
    /**
     * Per-instance notifications, for hosts that want an event stream rather
     * than the `on*` options: `ready`, `error`, `audio-source`,
     * `preset-changed` and `destroy`, each a `CustomEvent` whose `detail`
     * matches the corresponding callback's argument, plus the musical-time
     * events `beat`, `bar` and `section` (detail: a `RhythmEvent`) while
     * someone listens to them through {@link ProjectMContextControls#on}. Unlike the
     * window-level `pm:*` events these belong to this context alone.
     *
     * @type {EventTarget}
     */
    events = new EventTarget();

    /** Beat/bar/section events, connected to the engine while anyone listens. */
    #rhythm = new RhythmEventRelay((type, detail) => emitContextEvent(this, type, detail), () => this.hostHandle);
    /** Settings a context-loss recovery plays back; see context/replay.js. */
    #replay = new ReplayRecord();

    /** What the engine negotiated with WebGL; see {@link ProjectMContextControls#contextSnapshot}. */
    #contextSnapshot: ProjectMContextSnapshot | null = null;
    /** The same negotiation as one capability set; see {@link ProjectMContextControls#contextCaps}. */
    #contextCaps: ProjectMContextCaps | null = null;
    /** setTransparent(true) on an opaque canvas has been reported. */
    #warnedOpaqueTransparency = false;
    module: ProjectMModule | null = null;
    /** A generated preset (mashup()) is on screen: setFlashLimit() cannot turn the limiter off. */
    flashLimitForced = false;
    /**
     * Opaque per-instance host handle from create_host() when this context
     * shares a Module with others (#168 Phase B). 0 means the process
     * default host (single-instance / legacy path), where no set_active_host
     * is needed because there is only one engine.
     * @type {import('../generated/projectm-wasm-api.js').HostHandle}
     */
    hostHandle: HostHandle = DEFAULT_HOST;
    audioRouter: AudioSourceRouter | null = null;
    secondaryCanvas: HTMLCanvasElement | null = null;

    #bindEngine = createEngineBinder();

    /** See {@link engineOf}. */
    get #engine() {
        return this.#bindEngine(this.module, this.hostHandle);
    }

    #hostApi: { module: ProjectMModule; host: number; api: HostApi } | null = null;

    /**
     * Every engine call of this context's host, as methods named after the
     * export: `context.call.setMesh(48, 32)`, `context.call.getLastError()`
     * (generated from cmake/WasmApiManifest.cmake, see `HostApi`). Each call
     * names this context's host (ABI v2, #352), so it lands on this engine
     * whatever other contexts sharing the Module do in between.
     *
     * Null in the worker topology, where the engine is not on this thread (the
     * context's own methods reach it there), and before start(). A low-level
     * escape hatch: prefer the context's methods, which also keep its own
     * state (locks, sizes, listeners) in step.
     *
     * @returns {HostApi | null}
     */
    get call() {
        const module = this.#engine ? this.module : null;
        if (!module) {
            return null;
        }
        const cached = this.#hostApi;
        if (cached && cached.module === module && cached.host === this.hostHandle) {
            return cached.api;
        }
        const api = createHostApi(module, this.hostHandle);
        this.#hostApi = { module, host: this.hostHandle, api };
        return api;
    }

    static {
        engineOfImpl = (context) => context.#engine;
        rhythmOfImpl = (context) => context.#rhythm;
        replayOfImpl = (context) => context.#replay;
        setContextSnapshotImpl = (context, snapshot, caps) => {
            context.#contextSnapshot = snapshot;
            context.#contextCaps = caps;
        };
    }

    /**
     * Add a preset to the playlist without switching to it.
     *
     * @param {string} vfsPath
     * @param {Uint8Array} bytes
     */
    addPreset(vfsPath: string, bytes: Uint8Array) {
        this.transport?.writePreset(vfsPath, bytes, 'add');
    }

    /**
     * @param {number} threshold RGB cutoff below which pixels go transparent.
     */
    setTransparencyThreshold(threshold: number) {
        this.transport?.callVoid('setTransparencyThreshold', threshold);
    }

    nextPreset() {
        if (this.transport) {
            this.transport.callVoid('switchPreset');
            return;
        }
        const engine = this.#engine;
        if (engine) {
            switchPreset(engine);
        }
    }

    /** @param {boolean} locked */
    setLocked(locked: boolean) {
        this.#replay.recordLocked(locked);
        if (this.transport) {
            this.transport.callVoid('setPresetLocked', locked);
            return;
        }
        const engine = this.#engine;
        if (engine) {
            setPresetLocked(engine, locked);
        }
    }

    /**
     * @param {ProjectMMeshQuality} quality
     * @returns {string | undefined}
     */
    setMeshQuality(quality: ProjectMMeshQuality) {
        this.#replay.recordMeshQuality(quality);
        const engine = this.#engine;
        if (engine) {
            // 'auto' resolves against the device, which needs the module's own
            // view of it; only the resolved grid crosses to the worker.
            return setMeshQuality(engine, quality);
        }
        if (!this.transport) {
            return;
        }
        this.transport.callVoid('setMesh', ...meshGridFor(quality));
        return quality;
    }

    /**
     * @param {number} fps
     * @returns {number | undefined}
     */
    setTargetFps(fps: number) {
        const engine = this.#engine;
        if (engine) {
            return setTargetFps(engine, fps);
        }
        if (!this.transport) {
            return;
        }
        this.transport.callVoid('setTargetFps', fps);
        return fps;
    }

    /**
     * Turns this engine's temporal flash limiter on or off. When a frame's mean
     * luminance would change faster than `threshold` allows, the frame is
     * blended toward the one shown before; see docs/FLASH_LIMITER.md. Off by
     * default (and then frames reach the canvas exactly as without it). A no-op
     * before start() — pass the `flashLimit` option to have it on from the first
     * frame — and on a bundle that predates the limiter.
     *
     * @param {boolean} enabled
     * @param {number} [threshold] 0.005..1; omitted keeps the current one (default 0.06).
     */
    setFlashLimit(enabled: boolean, threshold?: number) {
        if (this.transport) {
            this.#replay.recordFlashLimit(!!enabled, threshold);
        }
        this.transport?.setFlashLimit(!!enabled || this.flashLimitForced, threshold);
    }

    /**
     * The flash limiter's state for this engine, or null before start() or on a
     * bundle without it. Reading the clamp count waits for the GPU to finish the
     * frames since the last read: poll it for a display, not per frame.
     *
     * @returns {Promise<ProjectMFlashLimitStats | null>}
     */
    getFlashLimitStats() {
        return readFlashLimitStats(this.transport);
    }

    /**
     * Adds a user sprite to this engine: an image drawn over every preset, positioned
     * and colored by its own expression code (projectM-4/user_sprites.h). `code` is
     * Milkdrop sprite code, one `key=value` per line:
     *
     * ```
     * img=pm_depth_map          texture base name (from /textures/, no extension)
     * init_1=x=0.5; y=0.5;      runs once
     * code_1=a=0.5+0.4*bass;    runs every frame
     * ```
     *
     * Sprite variables: x, y, sx, sy, rot, flipx, flipy, repeatx, repeaty,
     * blendmode (0..4), r, g, b, a, burn, done, plus read-only time, frame, fps,
     * progress, bass/mid/treb and their _att forms. Sprites survive preset
     * switches; at the limit (16) the oldest is replaced.
     *
     * @param {string} code
     * @param {{ type?: string }} [options] `type` defaults to `'milkdrop'`, the only one libprojectM knows.
     * @returns {Promise<number>} The sprite id, for the other sprite methods. Rejects
     *   before start(), on a bundle without the sprite exports, and when the engine
     *   refuses the sprite (code that does not compile, an unknown type).
     */
    async createSprite(code: string, { type = 'milkdrop' }: { type?: string } = {}) {
        const engineId = await createSpriteOn(this.transport, String(code), type);
        return this.#replay.recordSprite(engineId, String(code), type);
    }

    /**
     * Removes a sprite created with {@link createSprite}. An id that no longer
     * exists is ignored.
     *
     * @param {number} id
     * @returns {Promise<void>}
     */
    destroySprite(id: number) {
        const engineId = this.#replay.spriteId(id);
        this.#replay.recordSpriteDestroyed(id);
        return destroySpriteOn(this.transport, engineId);
    }

    /**
     * Reads one of a sprite's expression variables (0 for an unknown sprite or name).
     *
     * @param {number} id
     * @param {string} name
     * @returns {Promise<number>}
     */
    getSpriteVar(id: number, name: string) {
        return getSpriteVarOn(this.transport, this.#replay.spriteId(id), name);
    }

    /**
     * Sets one of a sprite's expression variables. The sprite's per-frame code runs
     * after this, so a variable that code assigns every frame is overwritten; drive
     * the sprite through a variable of your own that its code reads instead
     * (`code_1=x=px;`, then set `px`).
     *
     * @param {number} id
     * @param {string} name
     * @param {number} value
     * @returns {Promise<void>}
     */
    setSpriteVar(id: number, name: string, value: number) {
        const engineId = this.#replay.spriteId(id);
        return setSpriteVarOn(this.transport, engineId, name, Number(value)).then((result) => {
            this.#replay.recordSpriteVar(id, name, Number(value));
            return result;
        });
    }

    /**
     * Reads back the next frame this context's engine presents: the canvas's
     * RGBA8 pixels, top row first, as a copy the caller owns. Works in both
     * topologies and without `preserveDrawingBuffer` — the engine takes the
     * frame inside the render that drew it. With `presentMode: 'manual'` the
     * read does not stall the next live frame. For offline export, pause the
     * render loop and pass `renderFrame: true`: each call is then exactly one
     * rendered, committed and captured frame.
     *
     * Each context reads its own engine into its own buffer, so contexts on one
     * shared Module can capture at the same time.
     *
     * @param {ProjectMCaptureFrameOptions} [options]
     * @returns {Promise<ProjectMCapturedFrame>}
     */
    captureFrame(options: ProjectMCaptureFrameOptions = {}) {
        if (!this.transport) {
            return Promise.reject(new Error('captureFrame(): the context has not started'));
        }
        return this.transport.captureFrame(options);
    }

    /**
     * Creates a live texture presets sample by name (`sampler_<name>` in a warp
     * or composite shader, `texsize_<name>` for its size), or resizes one. It
     * starts black; feed it with {@link updateTexture}. Register it before
     * loading the presets that sample it: a preset loaded while the name was
     * unknown keeps the black placeholder it got until it is loaded again.
     * Resizing keeps the texture, so running presets follow.
     *
     * @param {string} name 1-64 letters, digits or underscores (case-insensitive).
     * @param {number} width 1..8192
     * @param {number} height 1..8192
     * @param {ProjectMRegisterTextureOptions} [options] `followSource: true` sizes
     *   the texture from each frame instead (so a 1x1 placeholder can be
     *   registered early).
     * @returns {Promise<boolean>} false for a name or size the engine refuses.
     */
    registerTexture(name: string, width: number, height: number, options: ProjectMRegisterTextureOptions = {}) {
        try {
            return liveInputTransport(this.transport, 'registerTexture', 'textureSlotRegister').registerTexture(
                name,
                width,
                height,
                options
            );
        } catch (error) {
            return Promise.reject(error);
        }
    }

    /**
     * Uploads a frame into a live texture: a `<video>` (a camera stream or a
     * file), a canvas, an image, an `ImageBitmap`/`VideoFrame`, or RGBA8 pixels.
     * The frame is scaled to the texture's size; a texture not registered yet is
     * registered at the frame's size (capped at `maxSize`) and follows it. Call it
     * once per new source frame (requestVideoFrameCallback for a video): a frame
     * that arrives while the previous one is still on its way is dropped, never
     * queued. Works the same in both render topologies — in the worker topology
     * the frame crosses as a transferred ImageBitmap.
     *
     * @param {string} name
     * @param {ProjectMLiveTextureSource} source
     * @param {ProjectMUpdateTextureOptions} [options]
     * @returns {Promise<boolean>} true if the frame was handed to the engine.
     */
    updateTexture(name: string, source: ProjectMLiveTextureSource, options: ProjectMUpdateTextureOptions = {}) {
        try {
            return liveInputTransport(this.transport, 'updateTexture', 'textureSlotRegister').updateTexture(
                name,
                source,
                options
            );
        } catch (error) {
            return Promise.reject(error);
        }
    }

    /**
     * Removes a live texture. Presets sampling it keep its last frame until they
     * are loaded again.
     *
     * @param {string} name
     * @returns {Promise<boolean>} true if it existed.
     */
    unregisterTexture(name: string) {
        try {
            return liveInputTransport(this.transport, 'unregisterTexture', 'textureSlotRegister').unregisterTexture(name);
        } catch (error) {
            return Promise.reject(error);
        }
    }

    /**
     * Sets a per-frame variable for every preset, from the next frame on and
     * across preset switches, until {@link clearEvalVar}: what a MIDI knob or an
     * OSC fader drives. The value is loaded over the preset's own starting value
     * before its per-frame code runs, so code that reads the variable sees it and
     * code that assigns it still wins; q1..q32 reach the shaders as the per-frame
     * code leaves them.
     *
     * @param {string} name q1..q32, or a writable per-frame variable (zoom, rot,
     *   warp, decay, wave_r, echo_zoom, gamma, ...). Read-only inputs (time, bass,
     *   fps, pm_*) are refused.
     * @param {number} value
     * @returns {Promise<boolean>} false for a refused name or a non-finite value.
     */
    async setEvalVar(name: string, value: number) {
        const ok = await setEvalVarOn(this.transport, name, Number(value));
        if (ok) {
            this.#replay.recordEvalVar(name, Number(value));
        }
        return ok;
    }

    /**
     * Removes a {@link setEvalVar} value, so the variable starts from the
     * preset's own value again; no name clears them all.
     *
     * @param {string} [name]
     * @returns {Promise<boolean>} true if a value was removed.
     */
    async clearEvalVar(name = '') {
        const removed = await clearEvalVarOn(this.transport, name);
        this.#replay.recordEvalClear(typeof name === 'string' ? name : '');
        return removed;
    }

    /**
     * Which topology this context ended up on: 'worker' when rendering is off
     * the main thread, 'main' when it is not. Hosts should need this only for
     * reporting — every engine op works the same either way.
     *
     * @returns {import('@projectm/types/transport').RenderTopology | null}
     */
    getRenderTopology() {
        return this.transport?.topology ?? null;
    }

    /**
     * Hand PCM straight to the engine, wherever it is.
     *
     * @param {Float32Array} buffer Interleaved samples.
     * @param {number} [channels]
     */
    feedPcm(buffer: Float32Array, channels = 2) {
        this.transport?.feedPcm(buffer, channels);
    }

    /**
     * @returns {ProjectMAudioSourceStatus | null}
     */
    getAudioSourceStatus() {
        return this.audioRouter?.getStatus() ?? null;
    }

    /**
     * @param {import('../projectm-audio-source-router.js').ProjectMAudioSourceActive} source
     */
    setAudioSource(source: ProjectMAudioSourceActive) {
        this.audioRouter?.setActiveSource(source);
    }

    /**
     * Turns transparency mode on or off. The canvas must have an alpha channel
     * for it to show (`contextAlpha`, which defaults to the `transparent` option
     * at start()); on an opaque one the cut-out pixels are drawn black.
     *
     * @param {boolean} enabled
     */
    setTransparent(enabled: boolean) {
        const engine = this.#engine;
        if (this.transport) {
            this.transport.callVoid('setTransparencyMode', enabled);
        } else if (engine) {
            setTransparencyMode(engine, enabled);
        } else {
            return;
        }
        if (enabled && this.#contextSnapshot?.attributes?.contextAlpha === false && !this.#warnedOpaqueTransparency) {
            this.#warnedOpaqueTransparency = true;
            logger.warn('transparency mode is on, but this canvas was created without an alpha channel, '
                + 'so nothing shows through; start the context with contextAlpha: true (or transparent: true)');
        }
        if (this.secondaryCanvas) {
            this.secondaryCanvas.style.display = enabled ? 'none' : 'block';
        }
    }

    /**
     * Subscribes to one of this context's events and returns the unsubscribe
     * function. Besides the lifecycle events of {@link ProjectMContextControls#events}
     * this delivers the music's structure as it plays:
     *
     *  - `beat`: on every beat, *on* it rather than after it (the beat clock
     *    predicts it), while the tempo is known.
     *  - `bar`: on every downbeat.
     *  - `section`: when a new part of the song starts.
     *
     * Each listener gets a `RhythmEvent` (bpm, beatIndex, barPhase,
     * sectionIndex, confidence). The engine only reports while at least one
     * beat/bar/section listener is subscribed, and only frames that carry an
     * event — never every frame. Works the same in both render topologies, and
     * may be called before start(): the subscription connects once the engine
     * is up.
     *
     * @param {string} type
     * @param {(detail: any) => void} listener
     * @returns {() => void}
     */
    on(type: string, listener: (detail: any) => void) {
        const handler = (event: Event) => listener((event as CustomEvent).detail);
        this.events.addEventListener(type, handler);
        const rhythm = RHYTHM_EVENT_TYPES.includes(type);
        if (rhythm) {
            this.#rhythm.count(1, this.transport);
        }
        let subscribed = true;
        return () => {
            if (!subscribed) {
                return;
            }
            subscribed = false;
            this.events.removeEventListener(type, handler);
            if (rhythm) {
                this.#rhythm.count(-1, this.transport);
            }
        };
    }

    /**
     * What the engine negotiated with WebGL for this context: float color
     * buffers, float blending, `WEBGL_lose_context`, the dual-FBO format it
     * ended up with, the attributes the context really has (`attributes`) and
     * where those differ from the options it was started with (`mismatches`,
     * also logged as a warning). Read-only and frozen; it reports what `create_host_with_config()`
     * already settled and requests nothing. Null until `start()` has resolved,
     * and on a bundle that predates `get_context_snapshot()`. Read once at start,
     * and again after a successful context-loss recovery, which builds a new
     * context. Same in both topologies: in the worker topology it is the
     * worker's context that is described.
     *
     * @returns {ProjectMContextSnapshot | null}
     */
    get contextSnapshot() {
        return this.#contextSnapshot;
    }

    /**
     * Everything the engine negotiated with WebGL, as one capability set: the
     * extensions it enabled, whether the GPU timer is offered, float render
     * target support, MAX_TEXTURE_SIZE / MAX_RENDERBUFFER_SIZE / MAX_SAMPLES and
     * the attributes the context really has. Read from the engine when the
     * context is created (no second context is probed), at the same moments as
     * {@link contextSnapshot}, and null at the same times. The canvas sizing
     * reads `maxRenderbufferSize` from it. Fields the bundle cannot report are
     * null.
     *
     * @returns {ProjectMContextCaps | null}
     */
    get contextCaps() {
        return this.#contextCaps;
    }
}
