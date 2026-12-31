// projectm-app-shell.js
//
// The first-party page shell: what projectm-core.html and projectm_panel2.1ink
// do once their markup is up. Each page's whole script is
//
//   <script type="module">
//   import { boot } from './projectm-app-shell.js';
//   boot(document);
//   </script>
//
// with `<body data-pm-shell="core|panel2">` choosing a profile. The profiles
// are the two pages' real differences (which audio-player UI, which preset API
// policy, the bezel, the WASM version picker, the dev extras), not two copies
// of the same code: the knob, the layout, lock, the preset actions, the engine
// lifecycle and the init-error retry are one implementation.
//
// These used to be ~1,600 lines of inline script that neither tsc nor any test
// saw. Here they are checked by html/tsconfig.json and booted against a fake
// page by tests/web/projectm-app-shell.test.mjs.
//
// Ownership: boot() returns `{ dispose }`. Everything the page wires up before
// the engine exists hangs off the shell; everything that needs the engine is
// handed to ProjectMContext#own(), so it goes when the context does.

import { createAudioPlayerController } from './projectm-audio-player.js';
import { ensureAudioRunning } from './projectm-audio-bootstrap.js';
import { createAudioSourceRouter } from './projectm-audio-source-router.js';
import { setupShellUi } from './projectm-app-shell-ui.js';
import { createBezel } from './projectm-bezel.js';
import { ProjectMContext } from './projectm-context.js';
import { createDisposables } from './projectm-disposables.js';
import { defaultFeedPCMToModule, setupExternalAudioReceiver } from './projectm-external-pcm.js';
import { claimGlobal } from './projectm-globals.js';
import {
    buildWasmBundlePaths,
    PROJECTM_WASM_VERSION_STORAGE_KEY,
    resolveSelectedWasmVersion,
} from './projectm-init.js';
import { checkCrossOriginIsolation, setupInitErrorHandling } from './projectm-init-errors.js';
import { exposeAudioPlayerGlobals, patchBroadcastChannel } from './projectm-legacy-globals.js';
import { setupPresetPicker } from './projectm-preset-picker.js';
import { resolveLocationParams, setLocationQueryParam } from './projectm-params.js';
import { updatePresetDisplay } from './projectm-presets.js';
import { presetNameOf, presetSwitched } from './projectm-scene.js';
import { startTransitionWhenReady } from './projectm-transitions.js';
import { loadWasmBuildsManifest } from './projectm-wasm-manifest.js';
import { getSelectableWasmVersions } from './projectm-wasm-version.js';
import { acquireAudioGraph, ensureWorkletReady } from './projectm-worklet-playback.js';
import { applyWeeksOnFireDomConfig, isWeeksOnFireMode, wireFlacDecoderBridge } from './projectm-weeks-on-fire.js';
import {
    LOCK_STORAGE_KEY,
    readStorage,
    resolveShellProfile,
    TRANSPARENCY_STORAGE_KEY,
    TRANSPARENCY_THRESHOLD,
    writeStorage,
} from './app-shell/config.js';
import { setupShellDevPanels } from './app-shell/dev-tools.js';
import { buildContextOptions, wireLiveTexture, wireStartedContext } from './app-shell/engine.js';
import { createShellPresets } from './app-shell/presets.js';
import { setupRemoteListener } from './projectm-remote-listener.js';
import {
    buildRemoteUrl,
    createInstanceId,
    REMOTE_WINDOW_FEATURES,
    REMOTE_WINDOW_NAME,
} from './projectm-remote-protocol.js';
import { createCommandRegistry } from './projectm-commands.js';
import { createClipHandlers } from './app-shell/clips.js';
import { createPerformanceHandlers } from './app-shell/commands.js';
import { createMashupHandlers } from './app-shell/mashup.js';
import { createLogger } from './projectm-log.js';

const logger = createLogger('app-shell');

// The pure profile / URL-settings helpers live in app-shell/config.js.
export {
    resolveContextAttributes,
    resolvePresetAutoSwitchMs,
    resolveRenderConfig,
    resolveShellProfile,
    SHELL_PROFILES,
} from './app-shell/config.js';

/**
 * @typedef {import('@projectm/types/context').ProjectMContextOptions} ProjectMContextOptions
 * @typedef {import('./generated/projectm-wasm-api.js').ProjectMModule} ProjectMModule
 * @typedef {import('./projectm-app-shell-ui.js').ShellUi} ShellUi
 *
 * @typedef {import('./app-shell/config.js').ShellProfile} ShellProfile
 *
 * @typedef {object} BootOptions
 * @property {string} [profile] Overrides `<body data-pm-shell>`.
 * @property {Window & typeof globalThis} [windowRef]
 * @property {number} [initDelayMs] When the first init attempt runs (750 ms: after first paint).
 * @property {number} [extrasDelayMs] When the dev extras (player launchers, test-sender
 *   panel) are added: 1200 ms, after the rest of the UI has painted.
 * @property {Partial<ProjectMContextOptions>} [contextOptions] Merged over what the
 *   shell builds; tests pass a `sharedModule` here.
 * @property {string} [baseUrl] Where the WASM bundle and pm/builds.json are resolved
 *   from. Defaults to this module's URL (the deploy is flat).
 *
 * @typedef {object} AppShell
 * @property {ShellProfile} profile
 * @property {Record<string, () => void>} actions What `data-pm-action` buttons call: the registry's argument-less commands.
 * @property {import('./projectm-commands.js').CommandRegistry} commands The one registry the panel, the keyboard and the remote run through.
 * @property {() => ProjectMContext | null} context
 * @property {() => Promise<void>} init Runs (or re-runs, after a failure) the init attempt.
 * @property {Promise<void>} ready Settles after the first init attempt.
 * @property {() => void} dispose
 */

/**
 * @param {Document} documentRef
 * @param {BootOptions} [options]
 * @returns {AppShell}
 */
export function boot(documentRef, options = {}) {
    const windowRef =
        options.windowRef ?? /** @type {Window & typeof globalThis} */ (documentRef.defaultView ?? window);
    const profile = resolveShellProfile(documentRef, options.profile);
    const owned = createDisposables({ label: `shell:${profile.name}` });
    // The one resolution of the page's URL and storage settings; everything
    // below is handed values from it (docs/HOST_LAYER.md "URL parameters").
    const params = resolveLocationParams(windowRef);
    /** @type {Storage | null} */
    let storage = null;
    try {
        storage = windowRef.localStorage ?? null;
    } catch {
        storage = null;
    }
    const baseUrl = options.baseUrl ?? import.meta.url;
    const weeksOnFire = isWeeksOnFireMode(params);
    const extrasDelayMs = options.extrasDelayMs ?? 1200;

    const state = {
        bezel: true,
        locked: profile.persistLock && readStorage(storage, LOCK_STORAGE_KEY) === '1',
        transparent: profile.transparency && params.transparent,
        startupPresetsLoaded: false,
        // What the engine does not report back, kept for the remote (and the command handlers).
        flashLimit: params.flashLimit,
        switchOnBars: params.switchOn === 'bars',
        recording: false,
        /** @type {Record<string, number>} */
        qValues: {},
    };
    /** @type {ProjectMContext | null} */
    let pmContext = null;
    /** @type {Promise<void> | null} */
    let initInFlight = null;

    const getModule = () => /** @type {ProjectMModule | undefined} */ (pmContext?.module ?? undefined);

    // ---- the song loader: optional (a soft-404 HTML page fails the MIME check)
    import('./projectm-song-loader.js')
        .then((mod) => {
            if (owned.disposed) return;
            owned.add(mod.installSongLoaderInterceptor({ audioPlayer }));
            // The WASM glue posts its song URL on `new BroadcastChannel('sng')`
            // itself, so intercepting it means wrapping the global constructor:
            // an explicit, reversible opt-in (projectm-legacy-globals.js).
            owned.add(patchBroadcastChannel(mod.wrapSongChannel));
        })
        .catch((error) => {
            logger.warn(`song loader unavailable; Start/Change Song uses /flac/`, error);
        });

    wireFlacDecoderBridge(documentRef);
    if (weeksOnFire) {
        applyWeeksOnFireDomConfig(documentRef);
        documentRef.title = profile.weeksTitle;
    }

    // ---- WASM build selection (panel2): ?wasm= / localStorage / pm/builds.json
    const wasmManifestReady = profile.wasmPicker ? loadWasmBuildsManifest({ baseUrl }) : Promise.resolve(null);
    let selectedWasmVersion = profile.wasmPicker ? resolveSelectedWasmVersion({ params }) : undefined;

    // ---- audio
    const audioRouter = profile.audioRouter
        ? createAudioSourceRouter({
              autoSwitchOnFeed: true,
              onStatusChange: (status) => logger.debug(`audio source:`, status.activeSource),
          })
        : null;
    if (audioRouter) owned.add(() => audioRouter.destroy());
    // The page shell holds the audio graph for the page's life, so a context it
    // replaces (a retried init, a WASM build switch) does not close the song.
    owned.add(acquireAudioGraph());
    owned.add(
        setupExternalAudioReceiver(
            audioRouter
                ? {
                      preallocSize: 2048,
                      feedGate: () => audioRouter.externalFeedGate(),
                      // ProjectMContext registers its transport with the external-PCM
                      // module at start(), so this lands in the engine's PCM ring
                      // whether that ring is on this thread or in the worker.
                      onFeed: audioRouter.wrapExternalFeed(defaultFeedPCMToModule),
                  }
                : { preallocSize: 2048 }
        )
    );

    // One controller for every page: it picks section / docked frame / tab /
    // popup per source, from the URL and whether the page has the section.
    const audioPlayer = createAudioPlayerController({ documentRef });
    owned.add(() => audioPlayer.dispose());
    // song-loader's openModPlayer lookup (and console users) read these off window.
    owned.add(exposeAudioPlayerGlobals(audioPlayer));
    // The engine names every preset it switches to: a main-thread one through this
    // global, the render worker's through the transport (see attemptInit()).
    const onPresetSwitched = (/** @type {string} */ name, /** @type {object} */ options = {}) => {
        if (name.includes('/')) {
            presetSwitched(name);
            mashups.presetSwitched(name);
        }
        updatePresetDisplay(name, { label: presetNameOf(name), ...options });
        clips.refreshLinkButton();
    };
    owned.add(claimGlobal(windowRef, 'updatePresetDisplay', onPresetSwitched));

    // ---- presets
    const { randomRemote, loadStartupPresets, weeksPreset } = createShellPresets({
        profile,
        windowRef,
        storage,
        state,
        weeksOnFire,
        getContext: () => pmContext,
        getModule,
    });

    /**
     * An optional feature that fails to build is logged and left out: a broken
     * preset library must not take the engine down with it (on the old inline
     * page the same throw ended the whole module script).
     *
     * @template T
     * @param {string} label
     * @param {() => T} build
     * @returns {T | null}
     */
    const optional = (label, build) => {
        try {
            return build();
        } catch (error) {
            logger.warn(`${label} unavailable:`, error);
            return null;
        }
    };

    const presetPicker = profile.presetPicker
        ? optional('preset picker', () =>
              owned.add(
                  setupPresetPicker({
                      getModule: () => getModule() ?? null,
                      startTransitionWhenReady,
                      isLocked: () => state.locked,
                      onLockBlocked: () => ui.showStatus('Preset locked — tap lock to unlock', 'warn', 2200),
                      transitionDurationSec: 1.5,
                      preloadFeatured: true,
                  })
              )
          )
        : null;
    if (presetPicker) owned.add(claimGlobal(windowRef, 'presetPicker', presetPicker));

    // ---- actions
    /** @returns {boolean} true when the lock stopped the switch */
    function blockedByLock() {
        if (!state.locked) return false;
        ui.showStatus('Preset locked — tap lock to unlock', 'warn', 2200);
        return true;
    }

    /** @param {boolean} enabled */
    function applyTransparency(enabled) {
        state.transparent = enabled;
        ui.setTransparency(enabled);
        if (pmContext) {
            pmContext.setTransparent(enabled);
            pmContext.setTransparencyThreshold(TRANSPARENCY_THRESHOLD);
        }
        writeStorage(storage, TRANSPARENCY_STORAGE_KEY, enabled ? '1' : '0');
    }

    // Positions the container for the current mode. The canvas size follows
    // from that: ProjectMContext observes #contain1 and is the only thing that
    // sizes the canvases. Only an aspect-correction change needs a resize call
    // from here, since it does not change the container's size.
    function relayout() {
        ui.updateLayout();
        if (pmContext && pmContext.options.aspectCorrection !== state.bezel) {
            pmContext.options.aspectCorrection = state.bezel;
            pmContext.resize();
        }
    }

    // The floating remote pairs with this page by this id (docs/HOST_LAYER.md
    // "Remote control protocol"): openRemote passes it, and the listener answers
    // only messages that carry it.
    const remoteInstanceId = createInstanceId();
    /** @type {import('./projectm-remote-listener.js').RemoteListener | null} */
    let remoteListener = null;

    // Every command (panel button, keyboard shortcut, remote) runs through this
    // registry (projectm-commands.ts); the handlers below are the page's half.
    const commands = createCommandRegistry();

    /** @type {Record<string, import('./projectm-commands.js').CommandHandler | undefined>} */
    const handlers = {
        lockPreset() {
            state.locked = !state.locked;
            ui.setLocked(state.locked);
            if (profile.persistLock) writeStorage(storage, LOCK_STORAGE_KEY, state.locked ? '1' : '0');
            pmContext?.setLocked(state.locked);
        },
        randomPreset() {
            if (blockedByLock() || weeksPreset()) return;
            randomRemote();
        },
        // "Random Custom" draws from the curated library with quality weighting;
        // right-click opens the full picker. Without a picker it is Random.
        randomCustom() {
            if (blockedByLock() || weeksPreset()) return;
            if (!presetPicker) {
                randomRemote();
                return;
            }
            presetPicker.ready
                .then((presets) => {
                    if (presets && presets.length) presetPicker.pickRandom({ onlyOk: true });
                    else randomRemote();
                })
                .catch((error) => logger.warn(`preset library unavailable:`, error));
        },
        startChangeSong() {
            ensureAudioRunning()
                .then(() => ensureWorkletReady())
                .catch((error) => logger.warn(`audio/worklet unlock failed:`, error));
        },
        fullWindow() {
            state.bezel = !state.bezel;
            ui.setBezel(state.bezel);
            if (!state.bezel && documentRef.fullscreenElement) {
                documentRef.exitFullscreen().catch(() => {});
            }
            relayout();
        },
        toggleFullscreen() {
            state.bezel = false;
            relayout();
            const request = documentRef.fullscreenElement
                ? documentRef.exitFullscreen()
                : documentRef.documentElement.requestFullscreen();
            request.catch(() => {});
        },
        cycleAudioPlayer: () => audioPlayer.cycleAudioPlayer(),
        closeAudioPlayer: () => audioPlayer.closeAudioPlayer(),
        openFlacPlayer() {
            audioPlayer.openFlacPlayer?.();
        },
        openModPlayer() {
            audioPlayer.openModPlayer?.();
        },
        hidePanel: () => ui.hidePanel(),
        showPanel: () => ui.showPanel(),
        openRemote() {
            const url = buildRemoteUrl(windowRef.location.href, remoteInstanceId);
            windowRef.open(url, REMOTE_WINDOW_NAME, REMOTE_WINDOW_FEATURES);
        },
    };
    if (profile.transparency) handlers.toggleTransparencyMode = () => applyTransparency(!state.transparent);
    Object.assign(
        handlers,
        createPerformanceHandlers({
            state,
            getContext: () => pmContext,
            getPicker: () => presetPicker,
            blockedByLock,
            weeksOnFire,
            weeksPreset,
            switchBars: params.switchBars,
            flashLimitForced: () => mashups.isGenerated(),
            showStatus: (message, tone, ms) => ui.showStatus(message, tone, ms),
        })
    );
    const mashups = createMashupHandlers({
        state,
        getContext: () => pmContext,
        blockedByLock,
        fallback: () => {
            if (!weeksPreset()) randomRemote();
        },
        showStatus: (message, tone, ms) => ui.showStatus(message, tone, ms),
        onChange: () => {
            clips.refreshLinkButton();
            remoteListener?.notifyStateChanged();
        },
        documentRef,
        windowRef,
    });
    owned.add(() => mashups.dispose());
    Object.assign(handlers, mashups.handlers);
    const clips = createClipHandlers({
        state,
        params,
        getContext: () => pmContext,
        getPresetName: () => windowRef.currentPresetName,
        showStatus: (message, tone, ms) => ui.showStatus(message, tone, ms),
        onChange: () => remoteListener?.notifyStateChanged(),
        documentRef,
        windowRef,
        getMashupLink: () => mashups.linkText(),
    });
    owned.add(() => clips.dispose());
    clips.refreshLinkButton();
    Object.assign(handlers, clips.handlers);
    // Next / previous / find need the preset library; a page without one does not offer them.
    if (!presetPicker) {
        delete handlers.nextPreset;
        delete handlers.previousPreset;
        delete handlers.findPreset;
    }
    // Asking for another preset drops a mash-up that is still being tried.
    for (const id of ['randomPreset', 'randomCustom', 'previousPreset', 'nextPreset', 'findPreset']) {
        const handler = handlers[id];
        if (!handler) continue;
        handlers[id] = (arg) => {
            mashups.cancel();
            return handler(arg);
        };
    }
    commands.bind(handlers);
    /** What `data-pm-action` buttons call: the registry's commands that need no argument. */
    const actions = commands.actions();
    if (profile.transparency)
        owned.add(claimGlobal(windowRef, 'toggleTransparencyMode', actions.toggleTransparencyMode));

    // ---- the DOM
    const bezel = profile.bezel ? owned.add(createBezel(documentRef, { windowRef })) : null;
    const ui = owned.add(
        setupShellUi(documentRef, {
            windowRef,
            actions,
            shortcuts: (key) => commands.shortcutFor(key),
            chromeIds: profile.chromeIds,
            keyboard: profile.keyboard,
            isBezelMode: () => state.bezel,
            onBezelLayout: bezel ? () => bezel.draw() : undefined,
            onContextMenuCustom: presetPicker
                ? (event) => {
                      event.preventDefault();
                      presetPicker.toggle();
                  }
                : undefined,
        })
    );
    const customMilk = documentRef.getElementById('customMilkBtn');
    if (customMilk && presetPicker) customMilk.title = 'Random custom preset — right-click to browse by name';
    ui.setLocked(state.locked);
    if (state.transparent) ui.setTransparency(true);

    // ---- floating remote listener
    remoteListener = owned.add(
        setupRemoteListener({
            instanceId: remoteInstanceId,
            commands: { describe: () => commands.describe(), run: (id, arg) => commands.run(id, arg) },
            getState: () => ({
                locked: state.locked,
                flashLimit: state.flashLimit,
                switchOnBars: state.switchOnBars,
                recording: state.recording,
                values: { ...state.qValues },
            }),
            windowRef,
            documentRef,
        })
    );
    // Whoever ran a command (a key, the panel, a remote), a remote sees what it changed.
    owned.add(commands.onRan(() => remoteListener?.notifyStateChanged()));

    if (profile.wasmPicker) {
        const rerender = ui.setupWasmPicker({
            versions: () => [...getSelectableWasmVersions()],
            active: () => buildWasmBundlePaths(selectedWasmVersion).version,
            onChange: (version) => {
                writeStorage(storage, PROJECTM_WASM_VERSION_STORAGE_KEY, version);
                setLocationQueryParam(windowRef, 'wasm', version);
            },
        });
        wasmManifestReady
            .then((manifest) => {
                if (!manifest || owned.disposed) return;
                selectedWasmVersion = resolveSelectedWasmVersion({ params });
                rerender();
            })
            .catch(() => {});
    }

    if (profile.devTools) {
        setupShellDevPanels({
            ui,
            owned,
            windowRef,
            documentRef,
            params,
            storage,
            audioPlayer,
            extrasDelayMs,
            getContext: () => pmContext,
            getModule,
        });
    }

    // ---- the engine
    /** @type {import('./app-shell/engine.js').ShellEngineDeps} */
    const engineDeps = {
        profile,
        documentRef,
        windowRef,
        params,
        state,
        getUi: () => ui,
        audioRouter,
        baseUrl,
        getWasmVersion: () => selectedWasmVersion,
        overrides: options.contextOptions,
        weeksOnFire,
        randomRemote,
        getModule,
    };

    async function attemptInit() {
        if (initErrors.simulate) {
            // ?simulateInitFail=1: the first (automatic) attempt leaves the
            // overlay up; Retry clears the flag and really initializes.
            initErrors.simulate = false;
            return;
        }
        if (pmContext || owned.disposed) return;
        if (!checkCrossOriginIsolation()) return;

        relayout();
        await wasmManifestReady;
        if (owned.disposed) return;

        const context = new ProjectMContext(buildContextOptions(engineDeps));
        pmContext = context;
        try {
            await context.start();
        } catch (error) {
            // A failed start leaves nothing behind; Retry builds a new context.
            if (pmContext === context) pmContext = null;
            context.destroy();
            throw error;
        }
        if (owned.disposed || pmContext !== context) return;
        wireStartedContext(context, engineDeps);
        context.own(context.transport?.onPresetSwitched(onPresetSwitched) ?? (() => {}));
        ui.hideSplash();
        await wireLiveTexture(context, engineDeps).catch((error) => logger.warn(`?liveTex=1 could not start:`, error));
        if (owned.disposed || pmContext !== context) return;
        const isCurrent = () => !owned.disposed && pmContext === context;
        if (params.replay && (await clips.openLink(context, isCurrent))) return;
        if (params.mashup && isCurrent() && (await mashups.openLink(params.mashup))) return;
        if (isCurrent()) await loadStartupPresets();
    }

    function init() {
        initInFlight ??= attemptInit()
            .catch((error) => logger.error(`projectM initialization failed:`, error))
            .finally(() => {
                initInFlight = null;
            });
        return initInFlight;
    }

    // Shows a recovery overlay (#pm-init-error) when init fails; see
    // docs/EMSCRIPTEN.md#init-error-codes. ?simulateInitFail=1 previews it.
    const initErrors = owned.add(setupInitErrorHandling(() => void init()));
    owned.add(() => {
        pmContext?.destroy();
        pmContext = null;
    });

    // The bezel layout is sized from the window height, so window resizes
    // re-run it. Container resizes are ProjectMContext's (see relayout()).
    relayout();
    owned.add(() => windowRef.removeEventListener('resize', relayout));
    windowRef.addEventListener('resize', relayout);

    /** @type {() => void} */
    let settleReady = () => {};
    /** @type {Promise<void>} */
    const ready = new Promise((resolve) => {
        settleReady = resolve;
    });
    owned.add(() => settleReady());
    owned.setTimeout(() => {
        // projectm-wasm-default-redirect.js is about to reload with ?wasm=<default>.
        if (/** @type {{ __projectMWasmRedirectPending?: boolean }} */ (windowRef).__projectMWasmRedirectPending) {
            settleReady();
            return;
        }
        void init().then(settleReady);
    }, options.initDelayMs ?? 750);

    return {
        profile,
        actions,
        commands,
        context: () => pmContext,
        init,
        ready,
        dispose: () => owned.dispose(),
    };
}
