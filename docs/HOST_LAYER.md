# The browser host layer

`html/` holds the browser host: the ES modules that boot the WASM engine, size
its canvas, feed it audio and build the page chrome. `packages/web/` is the
publishable embed SDK built from it. This page records the rules for who owns
which state, and the TypeScript strategy. Testing and gates are in `AGENTS.md`
("Browser host-layer tests").

## One owner per piece of state

Bugs #310 and #311 had the same cause: several pieces of code owned the same
state. Each piece now has exactly one owner:

| State | Owner | Everyone else |
|-------|-------|---------------|
| Canvas backing store + CSS box | `ProjectMContext.resize()` → `syncCanvasSize()` (`html/context/render.js`) | The app shell lays out `#contain1` and calls `resize()` only when aspect correction changes. Nothing else assigns `canvas.width`. |
| Container / DPR observation | `followContainerSize()`: one `ResizeObserver` on `device-pixel-content-box` (content box fallback) + `watchDevicePixelRatio()` | Nothing else observes `#contain1`. The shell listens for window resizes only to re-run the bezel layout. |
| Governor render scale | `ProjectMContext` (subscribes to `pmOnGovernorRenderScaleChange`) | `setupFpsGovernor()` reports the scale, it does not resize. |
| External audio players | `createAudioPlayerController()` (`html/projectm-audio-player.js`) | Every page uses it. It owns every window and frame it opens, including the song loader's MOD and bridged-FLAC windows (`installSongLoaderInterceptor({ audioPlayer })` registers it; `controller.own(release)` is where the loader's BroadcastChannel and timers are released). Disposing it closes them all. |
| Console output | `createLogger('<module>')` (`html/projectm-log.js`) | One prefix scheme, `[pm:<module>]`. No `console.*` and no hand-written `[projectM…]` prefix in `html/` (`tests/web/projectm-log.test.mjs`). The classic worker scripts and the AudioWorklet cannot import it and use the same literal prefix. |
| Directory-index parsing | `parseDirectoryListing()` (`html/projectm-directory-listing.js`) | Textures, songs and weeks presets all read an Apache table or nginx `<pre>` index through it; a malformed entry costs only itself. |
| IndexedDB transactions | `idbTransaction()` (`html/projectm-idb.js`) | The preset and shader caches. It settles from the transaction (`oncomplete`/`onerror`/`onabort`), never from a request, so a quota abort rejects instead of hanging. |
| Page globals | `claimGlobal()`, or the single owner named in `OWNED_GLOBALS` (`scripts/check_host_globals.sh`) | ESLint and `check_host_globals.sh` reject other writes to `window`/`globalThis`/`self`/`windowRef`. |

`syncCanvasSize()` assigns `width`/`height` only when they change, because each
assignment clears the drawing buffer.

Each `install*()`/`setup*()` returns a disposer, and the caller (usually the
app shell's `owned` list) keeps it. That includes page-once guards: disposing
clears the guard, so a dispose followed by a new boot installs again.

### Z-index scale

The pages define the chrome's stacking order once, as CSS custom properties on
`:root`:

| Property | Value | Used by |
|----------|-------|---------|
| `--pm-z-visualizer` | 3200 | bezel/glass layers |
| `--pm-z-player` | 3250 | player sections and the controller's docked frame |
| `--pm-z-panel` | 3300 | the control panel |

Player chrome stays below the panel, so the audio button can always switch
players or close them.

## Remote control protocol

The shell's Remote button opens `projectm-remote.html`, a small window that
drives the visualizer that opened it. The two pages share nothing but a
`BroadcastChannel`, so the wire format is written down once, in
`packages/types/src/remote.ts` (`@projectm/types/remote`), the way the render
worker's is. The runtime half (channel name, version, validators, the command
allowlist, the URL) is `html/projectm-remote-protocol.ts`; the visualizer's half
is `html/projectm-remote-listener.ts`, the remote page's is
`html/projectm-remote.ts`.

- **One remote, one visualizer.** The shell picks an instance id when it boots
  and opens the remote at `projectm-remote.html?target=<id>`. Every message, both
  ways, carries `v` (the protocol version) and `target`; a page ignores any
  message with another version or another target, so a remote opened from one
  tab never drives the others. A remote opened without `?target=` says "Not
  paired" and posts nothing. The remote window has a fixed name, so opening it
  from a second tab re-pairs the one window to that tab. A reloaded remote keeps
  its `?target=` and reconnects; a reloaded visualizer is a new instance (the
  remote reports "Lost connection" and is reopened from its Remote button).
- **Messages.** Remote → visualizer: `HELLO` (on load and every
  `REMOTE_HELLO_INTERVAL_MS`), `BYE` (on `pagehide`) and `CMD` `{ id, command }`.
  Visualizer → remote: `WELCOME` (the answer to every `HELLO`: the commands it
  offers and its state), `STATE` and `ACK` `{ id, command, status }` with status
  `done`, `needs-gesture`, `rejected` or `failed`.
- **Quiet when idle.** The visualizer has no timer for the remote. It posts
  nothing until a `HELLO`, treats the remote as attached for
  `REMOTE_STALE_MS` after the last message (or until `BYE`), and pushes `STATE`
  only when the state changes (a preset loads, the lock flips) and only to an
  attached remote. The `HELLO` is the only heartbeat; the remote shows "Lost
  connection" when nothing answers for as long.
- **State is not scraped.** The preset is the `pm:preset-loaded` event's
  `{ name, path }` (`html/projectm-presets.js`); the lock is the shell's own
  state. Nothing reads `#preset-name`.
- **One command registry.** `html/projectm-commands.ts` is the table of every
  shell command (`SHELL_COMMANDS`: `id`, `label`, `group`, `needsGesture`, a
  `remote` flag, a keyboard `shortcut`, and an optional `arg`) and
  `createCommandRegistry()`. The page binds a handler per id
  (`registry.bind()`), and everything runs through `registry.run(id, arg)`: the
  `data-pm-action` panel buttons (`registry.actions()`), the keyboard shortcuts
  (`registry.shortcutFor()`, read by `setupShellUi`) and the remote. A command a
  page does not bind (the Glass Layer without transparency, Next Preset without the
  preset library) does not exist there: not runnable, not offered. `run()` starts
  the handler synchronously (so a click prompt can satisfy a gesture) and always
  resolves to `{ status: 'done' | 'rejected' | 'failed', message? }`; a handler
  throws `CommandRefused(message)` to decline with a reason the person can read.
  `registry.onRan()` fires after every run, whoever started it, which is how the
  remote's state follows a lock flipped from the keyboard.
- **The remote draws what it is offered.** `WELCOME` carries the descriptors of the
  `remote` commands the page bound, so a command added to the table and bound
  shows up in the remote without editing `projectm-remote.html`, and one the table
  does not name is never runnable (`actions[name]` on a plain object used to make
  every shell action, and `toString`, callable). The control comes from `arg`:
  none is a button (a pressed one when it `toggles` a boolean of the state), a
  `number` is a slider, a `text` is a box with the command's label as its button.
  The visualizer checks the argument against the descriptor (a number is clamped
  into range, text is trimmed and bounded, a `choice` is one of its options)
  before a handler sees it. A `choice` is a list with a button; it may also be run
  without a value, and then the page asks. A slider
  sends at most one value every `REMOTE_SLIDER_INTERVAL_MS`, plus the last.
- **Performance controls.** `html/app-shell/commands.js` binds Next / Previous /
  Find Preset (the preset picker's list and `filterPresets()`; absent without the
  picker), the flash limiter (`setFlashLimit`), switching presets on bars
  (`setPresetSwitchPolicy`), and sliders `q1`..`q8` through `setEvalVar`, which is
  `projectm_eval_set` (`docs/LIVE_INPUT.md`). A slider overrides the preset's own
  value of that variable until "Release q1–q8" clears the ones the remote set (each
  by name: a bare clear would drop every host value). The state carries each
  slider's last value, the two toggles and the lock; a toggle or slider that the
  engine could not apply is reported `rejected` with the reason and not recorded.
- **Gestures.** `requestFullscreen()`, `AudioContext.resume()` and `window.open()`
  need a user gesture in the window that calls them, and a `BroadcastChannel`
  message carries none. A command with `needsGesture` is acknowledged
  `needs-gesture`; the visualizer shows a "Tap to go fullscreen" button
  (`data-pm-remote-prompt`, above the panel) that runs the command inside its own
  click, and the remote says "Waiting for a click on the visualizer…". An
  unclicked prompt goes after `REMOTE_PROMPT_TIMEOUT_MS`, when the remote closes,
  or when a newer request replaces it, and the remote is told `rejected`. A
  command never reports `done` before it has run.
- **Testing.** `tests/web/projectm-commands.test.mjs` covers the registry and the
  performance handlers; `tests/web/projectm-remote.test.mjs` runs both pages against an
  in-memory channel (pairing, a foreign target, the allowlist, the gesture
  prompt, reconnect, a lost visualizer, dispose), and its last tests check that
  every message type in the union is posted by one side and handled by the other.
  `tests/web/deploy-pages.test.mjs` checks that every page a module opens is in
  `DEPLOY_HTML_GLOBS`.

BroadcastChannel is same-browser only. A remote on another device would need a
signaling service, which is a hosting decision (`docs/adr/0001-wasm-and-media-hosting.md`)
and is not part of this protocol.

## Recording a clip

*Record Clip* (`R`) and *Save Image* (`S`) are commands of the registry, so the
capture bar, the keyboard and the remote all run the same two handlers
(`html/app-shell/clips.js`). Everything stays in the browser: the result is a
`Blob` the person downloads or hands to the system share sheet.

- **On demand.** `projectm-recorder.ts`, `projectm-clip-audio.ts` and
  `app-shell/clips-ui.js` are imported the first time somebody records. Only
  `app-shell/clips.js` is part of the page's start.
- **The picture is a copy.** Each frame of the engine's canvas is drawn onto a
  plain canvas of fixed size (even sides, 1920 at most), and that canvas's
  `captureStream()` goes into the `MediaRecorder`. Chromium can capture the
  engine's canvas itself, the render worker's placeholder included, but that
  canvas changes size with the quality governor, the window and fullscreen, and
  an H.264 MP4 cannot. The copy also covers odd sizes and the Glass Layer
  (recorded over black).
- **The sound** is tapped from the worklet node, or from the chunks an external
  player posts (`addExternalPcmTap()`), through a
  `MediaStreamAudioDestinationNode`. A media element from another site without
  CORS plays but gives Web Audio only silence; `clipAudioSource()` reports
  `'blocked'` and the page offers a clip without sound.
- **The format** is the first of `CLIP_MIME_TYPES` the browser can write: MP4 with
  H.264 and AAC, else WebM.
- **Length** is 15, 30 or 60 seconds, or until stopped (`MAX_CLIP_SECONDS` at most,
  because the file is held in memory). Running the command again stops it.
- **Testing.** `tests/wasm-smoke/record_clip.mjs` records a song whose noise bursts
  turn the picture white, in Chromium, with the engine in the worker and on the
  main thread, resizes the canvas half way, and reads the file back: the flashes
  must be within 50 ms of the bursts. Firefox and Safari are not covered by CI.

## Exporting a video

*Export Video* renders a song to a file one frame at a time, so the file has every
frame whatever the machine can draw live. It is a command like the two above, and
`context.exportVideo()` in the SDK.

- **A second engine.** `projectm-export.ts` (the page's half) starts
  `projectm-export-worker.ts`, a classic worker with its own engine on its own
  `OffscreenCanvas`. `projectm-export-run.ts` is the loop it runs. Meanwhile the live
  view keeps running at the quality governor's lowest tier, and gets its quality back
  when the export ends. One export at a time.
- **Frame by frame.** The engine runs on a virtual clock with a fixed seed, the
  governor off and the page's flash limiter. For frame *n* it hears exactly the
  samples from *n*/fps to (*n*+1)/fps, draws, and the canvas goes to the encoder with
  that time. The same samples go into the file's sound track. Two exports of the same
  thing on the same device draw the same pixels.
- **The song** is decoded once, to 48 kHz. The dialog takes the song that is playing,
  when the page can read it, or a file.
- **A timeline.** Several presets change every *n* bars of the rhythm analyser, or at
  120 BPM while it has no tempo yet. Each preset is ready before its first frame, so a
  slow compile never shows up in the file.
- **Formats** are what `VideoEncoder` and `AudioEncoder` say they can encode at that
  size: H.264, AV1 or VP9 in MP4, and VP9, AV1 or VP8 in WebM. Mediabunny writes the containers.
  `html/vendor/mediabunny.js` is a bundle of the parts used, made from the pinned
  devDependency by `scripts/build_mediabunny.mjs` (part of `npm run build:html`), and
  is loaded by the first export only.
- **Memory.** With `showSaveFilePicker()` (Chrome and Edge) the file goes to disk as it
  is made. Elsewhere it is kept in memory, so `exportVideo()` refuses a video whose
  size could pass 512 MiB (`MEMORY_FILE_BYTES`); `maxSecondsInMemory()` says how long
  that is, and a disk export has no limit. The decoded song is held as well, 23 MB a
  minute. **The limit for three minutes at 1080p60 is 1 GB** for the whole tab: measured in
  Chromium with software rendering, it grew steadily to about 790 MB (190 MB of it the idle page,
  336 MB the file) and was 250 MB after the result was let go.
- **Cancel** stops between two frames, ends the worker, which frees the engine and
  whatever was in memory, and removes the picked file if it was new.
- **Nothing is uploaded.** The only requests are for the site's own files, the preset
  library, and textures a preset samples.
- **Testing.** `tests/wasm-smoke/export_video.mjs` exports the same five seconds twice
  in Chromium and compares the frames before encoding, counts the frames in the file,
  checks that flashes and sounds are within 50 ms, cancels repeatedly while watching
  the renderer's memory, and fails on a request to another site. Firefox and Safari are
  not covered by CI. On a server, use [`projectm-render`](OFFLINE_RENDER.md).

## Replay links

The `copyLink` command copies an address that opens the scene on screen: the
preset, the random seed it started with, the song and where in it, and the visual
settings. It is the same scene, not the same pixels, because live frames are paced
by the machine that draws them, and the message after copying says so. For the same
pixels every time, render a file instead.

- **What is on screen** is the engine's word. It names every preset it switches to
  through `updatePresetDisplay(path)`: a main-thread engine calls the page's global,
  and the render worker relays it (`preset-switched`, `transport.onPresetSwitched()`).
  `projectm-scene.js` keeps what the loaders know about that path: the URL it was
  fetched from (`notePresetUrl()`, called next to every fetch) and the seed of the load.
- **The seed** goes with the load: `transport.writePreset(path, bytes, mode, seed)`, or
  `set_next_preset_seed()` right before `load_preset_file()`. The engine applies it when
  that preset is activated, not when it was asked for, and goes back to its free stream
  afterwards. A preset the engine's own playlist picked has no seed, and neither has its link.
  Nor has one a bundle without that export loaded (`seedFor()`).
- **The parameters** are `replay`, `seed`, `song`, `songAt`, `flashLimit` and `qvars` in the
  table below, plus the visual parameters the page was opened with (`mode` too: weeks presets
  sample weeks textures). `aa` and `transparent` are always there, because browsers remember
  them and whoever opens the link would get their own. Left out on purpose: a mesh quality that
  was not asked for, which each machine answers for itself, and a flash limiter that is off,
  which must not switch somebody else's off. `buildQuery()` writes them and refuses a value
  that `resolveParams()` would not read back.
- **Sites.** A link names, and a page opened with one reads, presets and songs only from the
  page's own site, the public preset library (`PRESET_LIBRARY_ORIGINS`) and the `presetApi`
  it carries: `linkableUrl()`, one rule for both sides. A preset without such an address (a
  file from the person's disk, a preset in the bundle) disables the button, whose tooltip says
  why. A song without one is left out, and the message says so.
- **Opening one** loads the preset instead of the startup presets, or falls back to them with a
  message, also when the engine cannot run it (`presetSwitchFailed()`). The song waits behind a *Play from m:ss* button: browsers do not start sound without
  a click.
- **On demand.** `app-shell/replay.js` is fetched by the first Copy Link, or by a page opened
  with `?replay=`.
- **Testing.** `tests/wasm-smoke/replay_link.mjs` copies a link on the real page and opens it
  again, with the engine in the worker and on the main thread. Its preset shows nothing but
  random values, so the colour has to match.

## URL parameters and settings

Every URL parameter (and the localStorage key that backs it) is declared once,
in `html/projectm-param-defs.ts` (`PARAM_DEFS`, imported through
`html/projectm-params.ts`): its key, type, default, storage
key, the topologies it applies to (`main` = the main-thread engine, `worker` =
the OffscreenCanvas render worker) and a doc line. The rules:

- `resolveParams(search, storage)` turns a query string into one frozen
  `ResolvedParams`. The app shell calls `resolveLocationParams()` once at boot
  and passes the result down: `buildContextOptions()` builds the context's
  options from it, and `ownDevTools()` hands the same object to the governor,
  mesh-quality, perf, preset-dev, experimental and audio-test setups. Nothing
  re-parses the URL, so the two topologies cannot disagree (the render worker
  has no `location` or localStorage of its own and is handed the resolved
  values).
- A key resolves URL first, then its localStorage key, then the default. A
  value that is empty or does not parse counts as absent, so `?governor=` does
  not switch the governor off its stored setting and `?meshQuality=bogus` falls
  through to the stored or automatic choice. `meshQuality=auto` resolves to
  `low` below 8 logical cores and `high` otherwise, in both topologies
  (`resolveMeshQuality()`).
- `resolveLocationParams()` is the only function in `html/` that reads
  `location.search`. ESLint bans `new URLSearchParams(...)` and
  `location.search` everywhere else under `html/` (`no-restricted-syntax`,
  next to the `window.*` rule), and `tests/web/params-registry.test.mjs` scans
  for the same plus any `params.get('key')` of an undeclared key. A classic
  script that cannot import the registry (`flac-player/preboot.js`,
  `projectm-redirect-stub.js`) carries an `eslint-disable` that says why.
- An entry point that used to take a `URLSearchParams` takes a `ParamsSource`
  now: the resolved object, a query string or a `URLSearchParams` (`paramsFrom()`
  resolves the last two against the page's localStorage). Left out, it uses the
  page's own.
- `gpu` and `xr` are reserved: parsed and in the table, read by nothing yet.

To add a parameter: add the entry to `PARAM_DEFS`, read it from the
`ResolvedParams` you were handed, run `npm run build:html` and
`npm run build:params-docs`. The table below is generated; `npm run
check:html-build` fails when it is stale.

<!-- params-table:start (generated by scripts/generate_params_docs.mjs; do not edit) -->
| Key | Type | Default | localStorage | Topology | Description |
|-----|------|---------|--------------|----------|-------------|
| `?profile` | `quality` / `balanced` / `battery` / `low-latency` | — | — | main + worker | Context profile (`quality`, `balanced`, `battery`, `low-latency`). Attributes the URL does not set come from the profile. |
| `?aa` | bool | `false` | `canvasAA` | main + worker | MSAA on the canvas. Explicit (URL or storage) values win over a profile. |
| `?capture` | bool | `false` | — | main + worker | Keep a readable back buffer (`preserveDrawingBuffer`) and skip non-deterministic network I/O. `window.__projectMCaptureMode` does the same. |
| `?fboPrecision` | `high` / `byte` / `half` | — | — | main + worker | Dual-FBO format. Unset: `half`, or the profile’s. |
| `?feedback` | `8` / `16` / `auto` | — | — | main + worker | Bits per channel of the presets’ feedback loop: `16` is half float (trails fade to black, no banding), for twice the memory. `auto` is the build’s default, 8. Unset: `auto`, or the profile’s. |
| `?lines` | `smooth` / `classic` | — | — | main + worker | How waves, shape outlines, motion vectors and dots are drawn: `smooth` is anti-aliased and as wide as the canvas asks for, `classic` is one pixel wide on every canvas (to compare with, for one release). Unset: `smooth`. |
| `?lineScale` | float ≥ 0.25, ≤ 8 | `1` | — | main + worker | Widens or thins smooth lines and dots. |
| `?depth` | bool | `false` | — | main + worker | Depth + stencil attachment on the canvas (off by default). |
| `?gpu` | `webgl` / `webgpu` / `auto` | `webgl` | `gpu` | main + worker | Graphics API, which picks the bundle: `webgl`, `webgpu`, or `auto` (WebGPU where the browser has an adapter). Without WebGPU, or without a WebGPU build of this version, both draw with WebGL 2. |
| `?hdr` | bool | `false` | — | main + worker | HDR output, with `gpu=webgpu` only: a 16-bit float Display P3 canvas whose highlights go above SDR white, where the display and the browser have it. |
| `?transparent` | bool | `false` | `projectm:transparencyMode` | main | Start with the glass layer transparent (core page). |
| `?targetFps` | int ≥ 1 | `60` | `targetFps` | main + worker | Frame-rate target for the adaptive governor. |
| `?governor` | bool | `true` | `qualityGovernor` | main + worker | Adaptive quality governor. An empty `?governor=` is ignored. |
| `?meshQuality` | `auto` / `low` / `high` | `auto` | `meshQuality` | main + worker | Per-pixel mesh (`low` 64×48, `high` 80×60). `auto` picks `low` below 8 logical cores; the resolved value is always `low` or `high`. |
| `?maxDpr` | float ≥ 0.25, ≤ 8 | `0` | `maxDpr` | main + worker | Caps the devicePixelRatio the canvas is sized with (the benchmark page’s “Optimise for this device” stores one). Unset: no cap. |
| `?renderWorker` | bool | `true` | `renderWorker` | main | Pick the topology: `1` renders in the OffscreenCanvas worker, `0` on the main thread. |
| `?blurPath` | `copy` / `direct` | — | — | main + worker | Render-path ablation: `copy` forces the blur copy path. |
| `?copyPath` | `shader` / `blit` | — | — | main + worker | Render-path ablation: `shader` forces the shader copy. |
| `?perPixelEval` | `cpu` / `gpu` | — | — | main + worker | Render-path ablation: `cpu` forces per-pixel equations onto the CPU. |
| `?switchOn` | `timer` / `bars` / `section` | `timer` | — | main + worker | What triggers a preset switch. |
| `?switchBars` | int ≥ 1 | `16` | — | main + worker | Bars between switches when `switchOn=bars`. |
| `?transitionBeats` | float ≥ 0.000001 | `0` | — | main + worker | Transition length in beats (0: the engine’s timed transition). |
| `?bpm` | float ≥ 0.000001 | `0` | — | main + worker | Tempo hint in BPM (0: detect). |
| `?switchPhrase` | int ≥ 2 | `0` | — | main + worker | Phrase length in bars for beat-aligned switches (0: off). |
| `?dropCut` | bool | `false` | — | main + worker | Hard-cut to the next preset on a detected drop. |
| `?rhythmLatency` | `auto` or number ≥ 0 | `auto` | — | main + worker | Beat-clock latency compensation: `auto` or milliseconds (0: none). |
| `?rhythmNudge` | float | `0` | `rhythmLatencyNudge` | main + worker | The “tap to align” nudge in milliseconds. |
| `?rhythmDebug` | bool | `false` | — | main + worker | Log bars and sections to the console. |
| `?presetDuration` | float ≥ 5 | `40` | — | main | Seconds between the shell’s timed preset switches (>= 5). |
| `?liveTex` | bool | `false` | — | main + worker | Feed a camera or video into a live texture. |
| `?liveTexName` | string `^[A-Za-z0-9_]{1,64}$` | `webcam` | — | main + worker | The live texture’s name (`sampler_<name>`). |
| `?liveTexSrc` | string | `camera` | — | main + worker | `camera`, or the URL of a video file. |
| `?liveTexSize` | int ≥ 1 | `0` | — | main + worker | Longest edge of the live texture in pixels (0: the module’s default). |
| `?wasm` | string | — | — | main + worker | WASM bundle version (`040`, ...). Normalised against the build manifest by `resolveSelectedWasmVersion()`; its own localStorage key is `projectm-wasm-version`. |
| `?mode` | string | — | — | main | `weeks_on_fire` points the page at the weeks corpora. |
| `?presetApi` | string | — | — | main | Preset API base URL. Beats `window.PROJECTM_PRESET_API_BASE` and the `apiBase` localStorage key. |
| `?localPresets` | bool | `false` | — | main | Local preset drop target and the preset dev panel. |
| `?replay` | string | — | — | main + worker | URL of the preset to start with instead of the startup presets, absolute or relative to the page. Only this site, the public preset library and `presetApi` are read. |
| `?seed` | int ≥ 0, ≤ 4294967295 | `0` | — | main + worker | The random seed `replay` starts from. |
| `?song` | string | — | — | main | URL of a song to offer with a play button (browsers do not start sound without a click). The same sites as `replay`. |
| `?songAt` | float ≥ 0, ≤ 86400 | `0` | — | main | Where in `song` to start, in seconds. |
| `?flashLimit` | bool | `false` | — | main + worker | Start with the flash limiter on (docs/FLASH_LIMITER.md). |
| `?qvars` | string `^[1-8]:(0\|1\|0\.\d{1,4})(,[1-8]:(0\|1\|0\.\d{1,4})){0,7}$` | — | — | main + worker | Performance sliders to start with: `1:0.5,3:0.25` sets q1 and q3. |
| `?debugSender` | bool (bare `?key` is on) | `false` | — | main | Show the PCM test-sender panel off localhost. |
| `?audioTest` | bool | `false` | — | main | Synthetic audio test panel. |
| `?experimental` | bool | `false` | — | main | The experimental bridge (docs/EXPERIMENTAL_PRESET_HOOKS.md). |
| `?depthModule` | string | — | — | main | URL of the depth-estimation module for the experimental bridge. |
| `?devPreset` | bool | `false` | — | main | Preset hot-reload panel. |
| `?devPresetUrl` | string | — | — | main | Poll URL prefilled in the preset hot-reload panel. |
| `?devPoll` | bool | `false` | — | main | Start polling `devPresetUrl` at once. |
| `?devPollMs` | int ≥ 500 | `2000` | — | main | Polling interval of the preset hot-reload panel (>= 500). |
| `?simulateInitFail` | bool | `false` | — | main + worker | Show the init-error overlay without a real failure. |
| `?projectm` | bool | `false` | — | main | Marks a player page as a projectM audio feeder. |
| `?pcmDebug` | bool | `false` | — | main | Log every external PCM chunk. |
| `?pcmhud` | bool | `false` | — | main | Show the PCM ingress HUD. |
| `?rev` | string | — | — | main | Cache-busting revision the FLAC player page forwards to its assets. |
| `?perfhud` | bool | `false` | — | main + worker | Show the performance HUD. |
| `?benchmark` | bool | `false` | — | main + worker | Run the frame-time benchmark (implies the HUD). |
| `?frames` | int ≥ 1 | `500` | — | main + worker | Frames the benchmark samples. |
| `?preset` | string | — | — | main | Preset file the benchmark loads. |
| `?crossfade` | bool | `false` | — | main | Benchmark preset crossfades (needs the main-thread topology). |
| `?crossfadeSec` | float ≥ 0.5 | `20` | — | main | Length of the crossfade benchmark in seconds (>= 0.5). |
| `?crossfadePresets` | string | — | — | main | Comma-separated presets the crossfade benchmark alternates between. |
| `?presetSwitchBench` | bool | `false` | — | main | Benchmark preset switching (needs the main-thread topology). |
| `?xr` (reserved) | bool | `false` | — | main | Reserved for WebXR (`xrCompatible`, #288). Parsed, not yet read. |
<!-- params-table:end -->

## Module size

No module in `html/` should be over 700 lines, the same rule `src/wasm/`
follows. To split a module, move cohesive parts into a subdirectory, as
`html/context/` does for `projectm-context.js`. Keep the original file as the
entry point, so import paths stay stable.

## `html/flac-player/` holds a webpack build of an external app

`html/flac-player/` is the output of the separate `flac_player` app (webpack), not source
maintained here. It ships **two** content-hashed bundles, and both are live:

- `bundle.<hash>.js` (today `1be0…`): the main bundle, the only script `boot.js` loads.
- `bundle.<hash>.js` (today `4f00…`): the **FLAC decoder Web Worker chunk**. Nothing in `html/`
  loads it by name (only comments mention the hash); the main bundle starts it with `new Worker(new URL(…))`, and webpack's
  chunk-name table (`__webpack_require__.u`) inside the main bundle holds its file name.
  `decode-guard.js` and `tests/web/flac-decode-claws.test.mjs` describe its message protocol.

So a file with no inbound reference is not an orphan here: grep the main bundle for the hash before
deleting one. Deleting the worker chunk makes every FLAC decode fail. When the external app is
rebuilt, replace **both** files together (the main bundle's table names the worker chunk it needs);
`deploy.py` uploads the whole directory (`html/flac-player/**/*`), so a stale chunk left behind is
the only way an old hash stays deployed.

## TypeScript strategy (decision record, 2026-11, amended)

**Decision: TypeScript where a type system pays for itself, JSDoc elsewhere.
Never a wholesale conversion.**

`html/` is deployed as unbundled static ES modules: pages load the files by
URL. The JSDoc modules are strict `checkJs`, with no `ts-ignore` and few `any`,
and for a leaf module (a panel, a loader, a HUD) that is all the checking there
is to have. It stopped being enough for the protocol core: the largest modules
(the context, the render worker and its bridge, the transport) had reached the
point where JSDoc generics and discriminated unions were painful, and the WASM
boundary was untyped at the ccall (#269's `func is not a function` was a call
that type-checked fine).

The rule:

- **Anything with a wire protocol or a union-typed state machine is `.ts`:**
  `projectm-context.ts` and its split (`context/options.ts`, `session.ts`,
  `connect.ts`, `recovery.ts`, `controls.ts`, `rhythm-controls.ts`),
  `projectm-render-transport.ts`, the render worker
  (`projectm-render-worker.ts`, `projectm-render-worker-host.ts`,
  `projectm-render-worker-textures.ts`, and the classic-script halves
  `worker/message-handlers.ts`, `worker/stats.ts` and `worker/webgpu.ts`), the holder of the
  WebGPU device (`projectm-webgpu.ts`), `projectm-pcm-ring.ts`,
  the external-PCM protocol (`projectm-pcm-bridge.ts`,
  `projectm-external-pcm.ts`, `projectm-pcm-test-sender.ts`, all against
  `@projectm/types/external-pcm`) and the settings registry
  (`projectm-params.ts` and its table, `projectm-param-defs.ts`), and the floating remote's protocol and both its pages
  (`projectm-remote-protocol.ts`, `projectm-remote-listener.ts`,
  `projectm-remote.ts`, against `@projectm/types/remote`) and the command
  registry they run through (`projectm-commands.ts`), and the clip recorder with
  its sound (`projectm-recorder.ts`, `projectm-clip-audio.ts`), and the video
  exporter (`projectm-export.ts`), its frame loop (`projectm-export-run.ts`) and its
  worker (`projectm-export-worker.ts`, with `worker/module-options.ts`, which it
  shares with the render worker).
  `tests/web/html-ts-build.test.mjs` fails when a `.ts`
  module is missing from this list. They are held to
  `tsconfig.strict.json` (`strict`, `exactOptionalPropertyTypes`,
  `noUncheckedIndexedAccess`) and emitted file by file to the committed `.js`
  next to them (`npm run build:html`, checked by `npm run check:html-build`), so
  deploy names and `import.meta.url` resolution do not change. See
  `html/README.md` "TypeScript modules".
- **The small leaf modules stay JSDoc-typed `.js`.**
- **Types shared by html/ and packages/web live in one workspace package,
  `@projectm/types`** (`packages/types/src`), imported by name; the
  `@projectm/web` build inlines it into its declarations.
- **The WASM boundary is typed by the generator:** `cmake/WasmApiManifest.cmake`
  emits `packages/types/src/wasm-api.d.ts` (`HostHandle`, `ProjectMError`,
  `WasmApiCalls`) alongside the `.js`, and `scripts/check_wasm_api_dts.mjs` keeps
  the manifest, the C++ exports, the `.d.ts`, the `.js` and a linked bundle in
  agreement.

A new module is `.ts` when it posts or receives messages, or holds a state
machine with more than two states; otherwise JSDoc. Converting one is its own
change: `git mv` the `.js` to `.ts`, type it, `npm run build:html`, and make sure
the emitted `.js` passes the same tests.

Ratchet, one step per change. Never take a step back:

1. ✅ `noUnusedLocals` in every program.
2. ✅ `noUncheckedIndexedAccess` + `exactOptionalPropertyTypes` in the
   TypeScript programs (`tsconfig.strict.json`, `tsconfig.worker.json`, which
   also covers `worker/*.js`).
3. `// @ts-check` in `tests/web/*.mjs`, one file at a time.
   `npm run typecheck` runs `tests/web/tsconfig.json` (also used by ESLint);
   the web host and web lint CI gates both invoke it.
   Opted-in tests can type the Node APIs they use locally, without introducing
   Node globals into the browser programs or declarations into other tests.
4. `noUncheckedIndexedAccess` in `tsconfig.json` (the JSDoc modules).
5. An ESLint rule that bans new `any`.

Agents: do not propose a big-bang `.ts` migration of `html/`. Convert a module
when it meets the rule above, or take the next ratchet step.
