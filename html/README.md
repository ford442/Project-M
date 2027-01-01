# projectM HTML Host Architecture

The HTML demo hosts are being migrated from copy-pasted standalone pages to thin shells backed by shared browser modules. Keep changes incremental: extract and share behavior first, then shrink individual hosts once parity is proven.

## Target Shape

### Core Shell

`projectm-core.html` is the reference minimal host. It should own only the visualization surface, WASM bootstrap, sizing, preset loading, and audio ingestion needed to run projectM in a browser.

Core behavior belongs in shared modules:

- `projectm-init.js`: script loading and reusable WASM/canvas bootstrap helpers.
- `projectm-presets.js`: API preset fetch, VFS writes, startup preset loading, and random preset loading.
- `projectm-preset-picker.js`: named, searchable picker for the curated `presets/custom` presets, with known-good/known-broken status badges. Reads `custom_presets_manifest.json` (regenerate with `scripts/generate_custom_preset_manifest.mjs`); loads the raw `.milk` from a resilient list of bases (override via `localStorage.customPresetBase`). Backs the "Random Custom" button and a right-click "🎛 Presets" browser in `projectm-core.html`.
- `projectm-preset-dev.js`: hot-reload dev panel (`?devPreset=1`), URL polling, inline `.milk` editor. See `docs/SIGNATURE_SERIES_WORKFLOW.md`.
- `projectm-preset-tweaker.js`: header param sliders (decay, zoom, warp, wave RGB) used by the dev panel.
- `projectm-external-pcm.js`: external MOD/FLAC `postMessage` PCM contract, origin allowlist, queued feeding, and preallocated transfer buffers.
- `projectm-audio-source-router.js`: exclusive single-active-source policy (element / external / worklet).
- `projectm-context.ts`: typed **embed context API** (`ProjectMContext`) — WASM bootstrap, resize/DPR, presets, audio modes, transparency. The class holds the state, the start/destroy sequence and the public methods; the work is split by responsibility: `context/options.ts` (configuration the constructor resolves), `context/session.ts` (lifecycle: the start gate and the teardown stack), `context/connect.ts` (event wiring around the engine, error reporting), `context/recovery.ts` (loss-replay), plus `context/boot.js` (glue, Module / render worker / engine creation), `context/audio.js` (audio router + source wiring), `context/presets.js` (preset loads, rhythm controls and events) and `context/render.js` (canvas sizing, resize, fps, snapshot, flash stats). Those keep no state and never read `import.meta.url`: the package build bundles into flat chunks, so the default WASM base is read in `projectm-context.ts` and passed down.
- `projectm-webgpu.ts`: the `GPUDevice` behind a canvas for the webgpu bundle: requests it before the engine is created, and replaces it when it is lost. `worker/webgpu.ts` is the render worker's copy. Which bundle to load for `gpu` / `?gpu=` is `context/gpu.js`; see `docs/EMSCRIPTEN.md` "The webgpu flavor".
- `projectm-render-transport.ts`: the stable main-thread and worker transport entry; `projectm-render-worker-textures.ts` handles worker-side texture transfer. The classic `projectm-render-worker.ts` loads its parts with `importScripts()`, including `worker/message-handlers.ts` for presets and calls and `worker/stats.ts` for telemetry. Their emitted JavaScript stays classic, including in the SDK asset closure.
- `projectm-perf.js`: perf HUD + `?benchmark=1` harness. The HUD is `projectm-perf-hud.js`, the stats keys and summaries `projectm-perf-stats.js`, the crossfade benchmark's transition pump `projectm-perf-crossfade.js`, and `?presetSwitchBench=1` `projectm-perf-preset-switch.js`.
- `projectm-commands.ts`: the one command registry (`SHELL_COMMANDS` + `createCommandRegistry()`): the panel buttons, keyboard shortcuts and the floating remote all run through `run(id, arg)`. The remote (`projectm-remote.html`, `projectm-remote.ts`, `projectm-remote-listener.ts`, `projectm-remote-protocol.ts`, types in `@projectm/types/remote`) pairs to one visualizer by `?target=<instance id>` and draws its controls from the registry; see `docs/HOST_LAYER.md` "Remote control protocol".
- `projectm-preset-sources.js`: where preset files are fetched from (local copies, then the CDN). The cache (`projectm-preset-cache.js`) and loader (`projectm-preset-library.js`) take a resolver and default to it; `pickWeightedRandom()` in the library is the one random picker.
- `projectm-element.js`: **`<project-m-visualizer>`** custom element + lifecycle events (`pm-ready`, `pm-preset-changed`, `pm-error`, `pm-fps`).
- `projectm-wasm-version.js`: canonical WASM bundle version + CDN URL helpers (keep in sync with deploy scripts).
- `projectm-transitions.js`: readiness polling before starting dual-FBO transitions.
- `projectm-song-loader.js`: host-side Start/Change Song routing — merges the
  `songs/`, `mp3_songs/`, and `mod_songs/` listings into one catalog and plays
  FLAC/MP3/WAV/OGG in-page through the shared worklet. Patches
  `BroadcastChannel` so the WASM glue's `'sng'` posts are intercepted before
  the legacy `./flac/` popup sees them, falling back to that popup only when
  in-page routing fails. MOD files stay on the Audio Player button.
- `projectm-weeks-on-fire.js`: **Weeks on Fire** demo mode (`?mode=weeks_on_fire`) — points the texture/song/preset scanners at `./weeks_textures/`, `./weeks_songs/`, and `./weeks_presets/` on the host (e.g. `projectm.1ink.us`). `startWeeksOnFire()` seeds a random playlist (themed presets from `weeks_presets/wof/` and community ones from `weeks_presets/` in turn; Random picks half and half) through `transport.writePreset` (either render topology) and starts a random song through the song loader.
- `projectm-textures.js`: fetches the page's `#textureDir` listing into the engine's `/textures` VFS directory (`loadPageTextures`). This used to be XMLHttpRequest inside the WASM glue.
- `projectm-pcm-bridge.js`: the Web Audio capture bridge the in-repo FLAC/MOD player shells install (and `projectm-display-capture.js` reuses) to post PCM to the host. Lives at the html root so `tsconfig.json`'s `projectm-*.js` glob type-checks it.

### Panel Chrome

Panel controls, bezels, buttons, and embedded player sections are optional chrome layered over the core shell. They should be loaded from templates or small controller modules rather than pasted into every host.

Current shared panel behavior:

- `projectm-audio-player.js`: FLAC/MOD section cycling and popup player controls.

Preserve calibrated panel2 bezel artwork and hotspot positions when moving chrome into templates. Layout extraction should not retune artwork unless the change is explicitly about calibration.

### Extended Features

Full UI features such as GLTF, depth, image pipelines, and experimental render controls should be lazy-loaded modules. They should not become required dependencies for `projectm-core.html` or panel-only hosts.

- `projectm-experimental-bridge.js`: opt-in (`?experimental=1`) bridge from Depth Anything / glTF / `BroadcastChannel` hooks to preset textures and metadata. See `docs/EXPERIMENTAL_PRESET_HOOKS.md`.

Keep remote asset endpoints configurable. Existing pages read `localStorage.apiBase`; new modules should continue accepting explicit API bases or localStorage-derived values.

## Host Roles

Hosts fall into three tiers: the **core shell** and the **embed demo** are the
canonical, dogfooded surfaces; **panel hosts** layer calibrated chrome on top;
the former **legacy full hosts** are now redirect stubs onto the core shell.

### Gated hosts (public-API ratchet)

No first-party host under `html/` may call raw `Module._<sym>` /
`Module.ccall(...)` for public engine ops. Hosts boot through
**`ProjectMContext`** and/or `generated/projectm-wasm-api.js`; redirect stubs
make no `Module` calls at all. Enforced by
`scripts/check_core_host_public_api.sh` (CI: `.github/workflows/host_layer_gate.yml`)
against every first-party host under `html/`: `projectm-core.html`,
`embed-demo.html`, `embed-multi-iframe.html`, `projectm_panel2.1ink`,
`projectm_panel.1ink`, `projectm.1ink`, `projectm_new.1ink`, and the page
shell both full hosts boot (`projectm-app-shell.js`, `projectm-app-shell-ui.js`,
`projectm-bezel.js`).

### Page globals

Nothing under `html/` may publish a `window.pm*` global by plain assignment. With two
contexts on a page (or one that is destroyed and started again) the second write silently
replaces the first, and the first one's teardown then nulls the slot the second is using.
There are two kinds of `pm*` name, handled differently:

- **Engine callbacks** — names the WASM glue looks up by fixed ABI: `pmOnPerfFrame`,
  `pmSetPerfHudEnabled`, `pmOnGovernorTierChange`, `pmOnGovernorRenderScaleChange`,
  `pmOnGovernorBlurCapChange`, `pmOnTranspiledShaderStored`, `pmReportInitError`,
  `pmHideInitError`, `pmOnPresetSwitchFailed`, `pmOnRhythmEvent` (`WASM_CALLBACK_NAMES`). These cannot be opt-in: a
  page that never imports a shim must still hear the governor. `projectm-wasm-callbacks.js`
  installs each name once, fans it out to every `subscribeWasmCallback(name, listener)`
  subscriber, and removes it when the last one leaves.

  Since bundle 040 every one of them names the engine it came from: the host handle is the
  first argument (`pmOnGovernorRenderScaleChange(host, scale)`), or `host` on the object for
  `pmOnPerfFrame` and `pmOnRhythmEvent`. It is `create_host*()`'s handle, `0` for the default
  host a single-engine `init()` brings up, and `-1` for a create refused before any engine
  existed. The bus hands each listener one typed event (`WasmCallbackEventMap` in
  `packages/types/src/host.ts`, `host` on every one), and
  `subscribeWasmCallback(name, listener, hostObject, { engineHost })` delivers only that
  engine's events. No filter means every engine — right for page-wide listeners (the perf
  HUD, the shader-cache store, the init-error overlay). Bundles up to 039 call the same names
  without the handle; the bus tells the shapes apart by arity (each positional callback gains
  exactly one leading argument) and gives those calls `host: null`, which every listener
  hears, filtered or not.
- **Convenience API** — everything only host pages and the console call: `pmSetTargetFps`,
  `pmSetQualityGovernorEnabled`, `pmGetQualityTier`, `pmGetGovernorRenderScale`,
  `pmGetGovernorBlurCap`, `pmSetMeshQuality`, `pmGetFboFormat`, `pmReloadPresetText`,
  `pmPresetDevEnabled`, `pmExperimental`, the popup-player names (`cycleAudioPlayer`,
  `closeAudioPlayer`, `flacPlayer`, `modPlayer`, `openFlacPlayer`, `openModPlayer`), and the
  `BroadcastChannel('sng')` intercept. The setup functions (`setupFpsGovernor`,
  `setupMeshQuality`, `setupPresetDevTools`, `setupExperimentalBridge`, the audio-player
  controllers, `installSongLoaderInterceptor`) publish nothing; they return plain objects with a
  `dispose()`. A page that still has inline `onclick="cycleAudioPlayer()"` handlers or a
  console workflow built on these names imports `projectm-legacy-globals.js` and calls
  `exposeGovernorGlobals()`, `exposeAudioPlayerGlobals()`, `patchBroadcastChannel()`, … (or the
  aggregate `installLegacyGlobals({...})`). Every installer goes through `claimGlobal()`
  (`projectm-globals.js`), returns a disposer, and never overwrites a value it does not
  recognise. `projectm-core.html` and `projectm_panel2.1ink` opt in; embeds built on
  `ProjectMContext` / `<project-m-visualizer>` do not.

`scripts/check_host_globals.sh` fails on a new `window.pm*` / legacy-name /
`BroadcastChannel` assignment (or a `claimGlobal()` of a literal `pm*` name) in any
`html/projectm-*.js` or first-party host page outside those two modules. It runs in
`host_layer_gate.yml` and `web_host_tests.yml` (`npm run check:globals`), and
`tests/web/projectm-legacy-globals.test.mjs` runs it as part of `npm test`.
`projectm-render-worker.js` is the one explicit exception: a classic worker script cannot import
the ES-module bus, and its `self` is the worker's own scope, which holds exactly one engine.

### Context lifecycle

`ProjectMContext` is built to be destroyed and started again, and to share a page with
other contexts. The contracts, all covered by `tests/web/context-lifecycle.test.mjs` and
`tests/web/element-lifecycle.test.mjs` (a fake browser in `tests/web/helpers/lifecycle-env.mjs`
that records what a context leaves behind):

- **`start()` is idempotent under concurrency.** Overlapping calls share one boot (the same
  promise); once ready it resolves immediately. A start that fails releases everything it had
  acquired — Module, render worker, WebGL context, listeners, hooks — reports the failure to
  `onError` **once**, and leaves the context startable again.
- **`destroy()` aborts a boot in flight.** The pending `start()` rejects with an `AbortError`
  (no `onError`: nothing failed). An `AbortSignal` is threaded through script resolution and
  loading, the render-worker spawn and preset fetches; a Module factory or worker that cannot
  be cancelled is torn down as soon as it arrives. Every resource registers its undo step the
  moment it is acquired, so one teardown serves both a finished context and a half-booted one.
- **Nothing process-wide is written by plain assignment.** Each slot a context uses is claimed
  and released, so destroying one context leaves another's intact:

  | Slot | Scoping |
  |---|---|
  | `window.Module` | `claimGlobal` — newest live context wins; released with it |
  | `projectMWritePcmRing` (worklet → ring) | `claimGlobal` |
  | external-PCM transport | claim stack (`setExternalPcmTransport` returns a release) |
  | external-PCM receiver | stack — the **newest open receiver is live**; closing it re-exposes the previous one. Only the live one feeds, so a page-level receiver and a context started beside it never double-feed |
  | engine callbacks (`pmOnGovernor*`, …) | `projectm-wasm-callbacks.js` fan-out |
  | audio-source router registry | list — `destroy()` removes only that router |
  | worklet `BroadcastChannel('file')` safety net | ref-counted; closed with the last holder |
  | audio-unlock, context-loss, resize, preset listeners | disposers, removed on teardown |

- **A router you inject is yours.** `options.audioRouter` is detached from on `destroy()` (its
  module, transport and status callback are restored), not destroyed. A router the context
  created is destroyed with it.
- **`context.events`** is a per-instance `EventTarget` (`ready`, `error`, `audio-source`,
  `preset-changed`, `destroy`), unlike the window-level `pm:*` events.
- **`<project-m-visualizer>`** reports a boot failure as exactly one `pm-error` and no
  unhandled rejection, destroys a context that is still booting when the element is removed,
  and regenerates the canvases it made when it is re-attached (a canvas handed to the render
  worker cannot be reused). Canvases the page supplied are left alone.

Known limits, deliberately not papered over:

- Two contexts that each boot their *own* Module on one page both report as host `0` to the
  same global names, so the host filter cannot tell them apart; that is the iframe layout's
  job (`embed-multi-iframe.html`). Two engines in *one* Module (`embed-multi-same-module.html`)
  are scoped: governor tiers, init failures, perf frames and calls stay with their engine.
- Only one external-PCM receiver feeds at a time (the newest). Two contexts that both need the
  same external audio simultaneously would need a per-target broadcast.
- The `AudioContext` and worklet node are created by the WASM side and are process-global;
  `pm:preset-loaded` is still a window-level event, so two contexts see each other's loads.

### Core / canonical

- `projectm-core.html`: reference core shell. Markup + panel chrome only; boots via
  **`ProjectMContext`** (`projectm-context.js`) for init, resize, preset lock and
  transparency in **both** render topologies — the context picks between the
  main-thread and render-worker transports itself
  (`projectm-render-transport.js`), so this host no longer holds a second set of
  call sites for the worker handle. Public engine operations go through the
  generated WASM API (`generated/projectm-wasm-api.js`) or context methods —
  **no raw `Module._<sym>` / `Module.ccall(...)` public-API calls** (see Gated
  hosts). What remains main-thread-only here are the dev panels (perf HUD,
  preset dev tools, experimental bridge, FBO-format banner), which read engine
  state through a module object on this thread; in worker mode they stay
  unbuilt, and `?renderWorker=0` brings them back.
- `projectm-benchmark.html`: measures the device it is opened on (`projectm-benchmark.js`, bookkeeping in
  `projectm-benchmark-suite.js`): a fixed preset set on WebGL 2 and WebGPU at three canvas sizes, a
  `projectm.frame-budget/1` record to copy or download, and "Optimise for this device". See
  `docs/GRAPHICS_BENCHMARK_HARNESS.md` "The benchmark page".
- `weeks-on-fire-kiosk.html` + `projectm-weeks-kiosk.js`: full-screen Weeks on Fire
  player without controls, to link or embed from the Weeks on Fire site. Songs from
  `weeks_songs/` one after another, each on a preset paired with it. See `docs/WEEKS_KIOSK.md`.
- `embed-demo.html`: minimal third-party embed demo using
  `<project-m-visualizer>` (see `packages/web/README.md`). The custom element
  and `ProjectMContext` (`projectm-context.js`) are the intended init path for
  new hosts.

### Panel hosts

- `projectm_panel2.1ink`: production bezel host with embedded MOD/FLAC iframe
  sections, a tab/system-audio capture popup on the audio-player cycle, and
  current bezel calibration. Served as `1ink.1ink`. Supports `?mode=weeks_on_fire` like
  `projectm-core.html`. Boots via **`ProjectMContext`** + generated WASM API
  (gated; see above). Still owns bezel chrome, external PCM, Weeks-on-Fire mode,
  and the WASM version picker (`?wasm=`), which lists the builds in
  `pm/builds.json` (`projectm-wasm-manifest.js`; see
  `docs/adr/0001-wasm-and-media-hosting.md`). `globalThis.projectMContext` is its
  context, for the console and `scripts/test_flac_player_modes_playwright.mjs`
  (`Module` is null when the engine runs in the render worker).
- `projectm_panel.1ink`: **redirect stub** → `projectm_panel2.1ink`, preserving
  the query string and hash. Previous inline content is available via git
  history.

### Legacy full hosts (redirect stubs)

`projectm.1ink` and `projectm_new.1ink` are **redirect stubs** →
`projectm-core.html?experimental=1`. Their unique experimental UI (Depth
Anything / glTF hooks) was ported to the opt-in
`projectm-experimental-bridge.js` (see `docs/EXPERIMENTAL_PRESET_HOOKS.md`);
other inline chrome (build picker, APNG export, bezel/frame overlays) was not
ported and is only available via git history. The Tailwind-CDN UI mockup
that used to sit here as `projectm_test.1ink` (no module load, every button a
`console.log` stub) is not deployed any more; it lives at
`docs/mockups/projectm_test.1ink`.

## `.1ink` Deprecation Path

Do not delete the `.1ink` hosts in one sweep. First, move shared behavior into modules and have each host import it. Next, replace repeated chrome with templates or dynamic imports. Once a host is thin enough, turn old `.1ink` names into redirect stubs or build-time composed outputs that point at the canonical shell.

`projectm_panel.1ink`, `projectm.1ink`, and `projectm_new.1ink` have completed
this path and are now redirect stubs. Tracked `.bak` files should not be
reintroduced. Use git history for previous versions.

## TypeScript (Epic #163)

Two kinds of module, one rule (docs/HOST_LAYER.md "TypeScript strategy"):
**anything with a wire protocol or a union-typed state machine is `.ts`; the
leaf modules stay JSDoc-typed `.js`.**

### TypeScript modules

`projectm-context.ts` and its split (`context/options.ts`, `context/session.ts`,
`context/connect.ts`, `context/recovery.ts`), `projectm-render-transport.ts`,
`projectm-render-worker.ts`, `projectm-render-worker-host.ts`, `projectm-webgpu.ts` and
`projectm-pcm-ring.ts`. Each is emitted, by itself (esbuild, ES2020, no bundling,
then Prettier), to the `.js` next to it, and **the `.js` is committed**: it is
what deploys, what `tests/web` imports and what `packages/web` vendors, so the
deployed file names, `new URL('./projectm-render-worker.js', import.meta.url)`,
the classic worker's `importScripts()` and every `.js` importer are unchanged.
Edit the `.ts`, then:

```bash
npm run build:html
```

`npm run check:html-build` (in `web_lint_gate.yml`) fails when a committed `.js`
is not its `.ts`'s current emit; the `.js` carries a `GENERATED` header and is
skipped by ESLint and Prettier. Which files are TypeScript modules is one rule in
`scripts/html-ts-modules.mjs`: an `html/**/*.ts` that is not a `.d.ts`.
`projectm-render-worker.ts` is a classic Worker script, so it has no `import`s
(only `import()` type aliases) and the build checks its emit has none either.

They are held to `tsconfig.strict.json` (the worker: `tsconfig.worker.json`):
`strict`, `exactOptionalPropertyTypes`, `noUncheckedIndexedAccess`,
`noImplicitReturns`. There is no `isolatedModules`, because `ProjectMError` is an
ambient const enum; ESLint's `consistent-type-imports` / `consistent-type-exports`
guard the per-file emit instead. TypeScript keeps `x.ts` and drops `x.js` when
both match a program's globs, so the emitted file is never type-checked or linted
(`tests/web/html-ts-build.test.mjs` asserts it).

### JSDoc modules

Everything else: `allowJs` + `checkJs` under `strict` (`tsconfig.json`,
`tsconfig.worklet.json`). They import the shared types by name,
`@typedef {import('@projectm/types/context').ProjectMContextOptions}`, and the
TypeScript modules' types through the `.js` specifier, which resolves to the
`.ts`. Prefer typing a module's own logic over widening shared ambient types
(`ProjectMModuleLike` in `@projectm/types/host`) to make an error disappear.

### Coverage

**Every `.js` file that deploys is in the `include` of one of the programs** —
`html/projectm-*.{ts,js}`, `html/context/*.{ts,js}`, `html/worklets/*.js` and
the first-party `html/flac-player/*.js` (its vendored bundle excepted) — and the
pages' inline scripts are at most ten-line `boot(document)` calls into those
modules (`tests/web/page-modules.test.mjs` enforces it). Add new modules to a
program in the same commit that creates them: being *reachable* from a checked
module is not the same as being listed.

| tsconfig | lib | Covers |
|---|---|---|
| `tsconfig.json` | `DOM` | every module that runs on the main thread |
| `tsconfig.strict.json` | `DOM` | the TypeScript modules, with the strict settings above |
| `tsconfig.worker.json` | `WebWorker` | `projectm-render-worker.ts` and `worker/*.js` (strict settings) |
| `tsconfig.worklet.json` | `ES2022` + `@types/audioworklet` | `worklets/*.js` (the AudioWorklet processor) |

`npm run typecheck` runs all four, so `scripts/check_html_types.sh` and
`web_lint_gate.yml` gate them. ESLint (`eslint.config.mjs`) lints exactly the
files these programs check, type-aware, so "linted" and "type-checked" are the
same set.

The worker and its main-thread bridge only meet across `postMessage`, so the
wire format lives in `@projectm/types/render-worker` — included by both programs.
Both sides post through a function typed with the union they send
(`post()` in the bridge, `postToHost()` in the worker) and dispatch on the union
they receive, so a field renamed on one side is a build error on the other.

### `@projectm/types`

The shared types are a workspace package, `packages/types` (private: the
`@projectm/web` build inlines it into its own declarations). html/ and
packages/web import it by name; the tsconfigs map `@projectm/types/*` to
`packages/types/src/*`.

- `host` — `ProjectMModuleLike` plus every host-owned `window` / `globalThis`
  global. The `Window` augmentation does not apply to `typeof globalThis`, so
  globals reached as `globalThis.foo` need a matching `var` declaration.
- `context` — `ProjectMContext` options, events and audio-source shapes.
- `element` — `<project-m-visualizer>`'s props and events, which the framework
  wrappers use instead of describing the element again.
- `preset` — preset manifest entries, filters, and the IndexedDB record shapes.
- `render-worker` — the render-worker message protocol.
- `transport` — `RenderTransport`, the one interface over both render topologies.
- `wasm-api` — generated (below).

### The generated WASM API

`generated/projectm-wasm-api.js` is the implementation and
`packages/types/src/wasm-api.d.ts` its exact types, both generated from
`cmake/WasmApiManifest.cmake` (`generated/projectm-wasm-api.d.ts` re-exports the
latter, so an importer of the `.js` gets them). The declarations brand host
handles (`HostHandle`: `create_host*()`'s result or `DEFAULT_HOST`, so a sprite id
where a host is expected is a type error), make `pm_get_last_error()` codes a
const enum (`ProjectMError`, also a frozen object in the `.js`), and give every
call its exact signature (`WasmApiCalls`), which `RenderTransport.call(name,
...args)` is checked against in both topologies. `scripts/check_wasm_api_dts.mjs`
(`npm run check:wasm-dts`) checks the manifest, the C++ exports, the `.d.ts` and
the `.js` agree, and with `--glue` that a linked bundle exports everything the
`.d.ts` declares. Never hand-edit any of them — an earlier revision added
`setHostAudioSourceRouter()` to the `.js` by hand and the next
`scripts/sync_wasm_link_common.sh` run deleted it, leaving an import of a
non-existent export that threw at ESM link time and took `projectm-context.js`
down with it. Host-side policy belongs in a hand-written module.

### Narrowing the module handle

Host modules hold `ProjectMModuleLike` (`Partial<ProjectMModule>`) because they
feature-detect before use, but the generated wrappers take a full
`ProjectMModule`. Bridge that with a readiness-checked type predicate rather
than widening the shared type or reaching for `any`:

```js
/**
 * @param {ProjectMModuleLike | null | undefined} m
 * @returns {m is ProjectMModule}
 */
function hasTransitionApi(m) {
    return !!(m && m._dual_fbo_begin_transition && m._transition_start);
}
```

One wrinkle worth knowing before you write the probe: manifest entries declared
`ccall` (e.g. `load_preset_file`, `shader_cache_begin_load`) get **no**
`_`-prefixed member on the generated `ProjectMModule` type, even though they are
in `EXPORTED_FUNCTIONS` and callable at runtime. Probing `m._load_preset_file`
is therefore a type error, not a real absence — test `m.ccall`, or a sibling
`direct` entry from the same manifest block.

Unit tests live under `tests/web/` and run via
`scripts/test_web_embed.sh` (CI: `build_linux.yml` → `web-embed` job). Coverage
includes PCM origin allowlist + channel trim, WASM script soft-404 fallback,
preset URL fetch/VFS mocks, COI init-error shapes, context canvas/destroy
behavior, exclusive audio-source policy, and dual-FBO transition readiness
ordering.

## Review Checklist

Every HTML-facing PR should state which hosts are affected and which shared modules changed. At minimum, check:

- Does the change affect `projectm-core.html`, panel hosts, full hosts, or the test harness?
- Does Random Preset still go through `projectm-presets.js`?
- Does the custom preset picker still load through `projectm-preset-picker.js`, and is `custom_presets_manifest.json` regenerated if `presets/custom/` or the capture baseline changed?
- Does external PCM still go through `projectm-external-pcm.js`?
- Did the change add a `window.pm*` write? Engine callbacks go through `subscribeWasmCallback()`; convenience names belong in `projectm-legacy-globals.js` (`scripts/check_host_globals.sh` enforces it).
- Does FLAC/MOD UI still go through `projectm-audio-player.js`?
- If layout changed, was panel2 bezel calibration preserved or intentionally updated?
- Does `projectm-core.html` still pass `scripts/check_core_host_public_api.sh` (no new raw `Module._`/`Module.ccall` public-API calls)?
