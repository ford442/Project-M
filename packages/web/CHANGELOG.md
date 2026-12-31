# Changelog — @projectm/web

Changes to the npm embed SDK. Newest first; the version here is `version` in
`package.json`. The repo-wide log, keyed by WASM bundle version, is
[`CHANGELOG.md`](../../CHANGELOG.md) at the repository root; it also lists which
bundle each SDK version shipped with.

The entries for 0.3.0 and earlier were written after the fact, from `git log -- packages/web`:
the repo has no `web-v*` tags, so which of them reached npm is not recorded here.
Add an entry under "Unreleased" with the change that causes it.

## Unreleased

### Changed
- **The bundle targets ES2020, the same level as `html/`'s emitted `.js`.** It was ES2022 while the
  rest of the host layer was ES2020. The supported floor is Safari 16.4 / Chrome 91 / Firefox 89
  (see `docs/EMSCRIPTEN.md`, "Wasm feature floor"), and Firefox 89 and Chrome 91 predate ES2022's class
  static blocks, so the old target could ship syntax a supported browser cannot parse. Both builds now read
  `EMIT_TARGET` from `scripts/build_html_ts.mjs`. Expect slightly larger output where esbuild lowers class
  fields.
- **Console output is prefixed `[pm:<module>]` everywhere** (it was 22 ad-hoc prefixes such as `[projectM]`,
  `[projectMBridge]`, `[ProjectMContext]`). Filter the console on `pm:` or `pm:song-loader`.
- **Settings come from one registry (`html/projectm-params.ts`).** `?governor=`, `?meshQuality=` and the
  other URL parameters resolve once, the same way on the main thread and in the render worker. An empty or
  unparsable value is treated as absent and falls through to the stored setting, then the default. In the
  worker topology `meshQuality=auto` now means "low below 8 cores", as on the main thread (it was below 4).

### Added
- **`context.recordClip()` and `context.exportVideo()`** (#430): a live clip of the visualizer with its sound, and a
  frame-exact MP4 or WebM of a song at any size, both made in the browser. Types in `@projectm/types/clip` and
  `@projectm/types/export`. The new entry `@projectm/web/export` has `exportFormats()` and `decodeSong()`. The package now also
  ships `dist/projectm-export*.js` and `dist/worker/module-options.js`; the muxer (Mediabunny, MPL-2.0) is inside
  `projectm-export-run.js` and loads with the first export only.
- **Types for `@projectm/web/render-worker`.** The export now carries `types`: the render worker's wire
  protocol (`RenderWorkerHostMessage`, `RenderWorkerMessage`), for embedders that build their own host for
  the classic worker script. The module itself still exports nothing.
- **`@projectm/types/external-pcm`** (inlined into the declarations): `ExternalPcmMessage`, the one
  declaration of the `{ type: 'pcm' }` message that players post and the host receives.
- Tree-shaking is tested from a consumer: `tests/web/projectm-web-treeshake.test.mjs` bundles a fixture with
  esbuild and Vite and checks that `import '@projectm/web'` keeps the custom-element registration while
  `@projectm/web/context` and `@projectm/web/wasm-version` leave it out.

### Fixed
- The README's "Limitations (v0.1)" section described 0.1; it is now version-free and current.
- `package.json` still declares no `sideEffects` field, on purpose; the two comments in `scripts/build.mjs`
  that disagreed about it now say the same thing (a `sideEffects` field would let a bundler drop the bare
  import that registers `<project-m-visualizer>`, which the new test proves).

## 0.3.0 — 2026-10-29

The version was bumped in the commit that added generation-tagged host handles. Everything in
`packages/web/` between the 0.2.0 bump (2026-09-26) and it, from `git log`:

- Musical-time analysis: `RhythmAnalyzer`, the `pm_*` preset variables, the rhythm API and beat-aligned scheduling
  (2026-10-08).
- Per-host WebGL contract, per-engine events and the present pass (2026-10-16).
- One WASM build path, the host-layer lint gate, an honest context and colour contract (2026-10-23).
- User sprites from the SDK, the experimental `pm_depth` sampler, in-place texture reload (2026-10-24).
- WebGL context and logging: extension allow-list, Display-P3 tag, power-preference default for embeds (2026-10-29).
- Generation-tagged WASM host handles; validated sprite wrappers (2026-10-29).
- `packages/web` wrappers type-checked without a built `staging/`.

## 0.2.0 — 2026-09-26

Bumped by the merge of #267. The repo does not record a separate list of what 0.2.0 contained.

## 0.1.0 — 2026-07-18

- First release: the `ProjectMContext` API and the `<project-m-visualizer>` custom element wrapping the
  `html/` module graph; React, Svelte and Vue wrappers; the pinned-WASM `projectm-fetch-wasm` bin.
