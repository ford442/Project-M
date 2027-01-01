# Weeks on Fire kiosk

`html/weeks-on-fire-kiosk.html` plays Weeks on Fire songs one after another with projectM visuals and no
controls: a canvas that fills the window and, for a few seconds at the start of each song, its title and artist.

| | URL |
|---|---|
| Production | `https://projectm.1ink.us/weeks-on-fire-kiosk.html` |
| Staging | `https://test.1ink.us/projectm.1ink.us/weeks-on-fire-kiosk.html` |

- The songs are everything playable in `weeks_songs/`, in random order, each once before any comes again.
- A song starts, with a soft cut, on a preset made for it: `SONG_PRESETS` in `html/projectm-weeks-kiosk.js`, which is the
  "Pairings" table of [`presets/weeks/wof/README.md`](../presets/weeks/wof/README.md) by song. A song that is not in the
  table gets a random one of those presets. Change both together.
- During the song the engine moves through eight more presets, from `weeks_presets/wof/` and the community corpus.
- `F` turns full screen on and off. A click or tap starts the sound, if the browser held it back, and goes full screen.

## URL parameters

| Parameter | Effect |
|---|---|
| `?song=/weeks_songs/name.flac` | The song to begin with. Same-site addresses only (see "Replay links" in [`HOST_LAYER.md`](HOST_LAYER.md)). |
| `?songTitle=0` | No title and artist. |
| `?flashLimit=1` | The flash limiter ([`FLASH_LIMITER.md`](FLASH_LIMITER.md)); worth having on a public screen. |

The render settings of the other pages (`?meshSize=`, `?gpu=`, ...) work too. The engine always runs on the main thread,
because the `weeks_textures/` files can only be given to an engine there.

## Linking and embedding

**A link always works**, and is what the Weeks on Fire site should use unless it is changed as below:

```html
<a href="https://projectm.1ink.us/weeks-on-fire-kiosk.html">Watch full screen</a>
```

**An `<iframe>` needs the page around it to be cross-origin isolated.** The engine uses shared memory, and browsers allow
that in a frame only when every page above it sends these headers too:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

```html
<iframe src="https://projectm.1ink.us/weeks-on-fire-kiosk.html"
        allow="autoplay; fullscreen; cross-origin-isolated"></iframe>
```

On 2026-12-31 `weeks-on-fire.1ink.us` sent neither header. Once it does, everything it loads from other sites has to
send CORS or `Cross-Origin-Resource-Policy` headers ([`DEPLOYMENT.md`](DEPLOYMENT.md#cross-origin-isolation-coopcoep)).
Without the headers the frame shows an "Open the visualizer" link that opens the kiosk in its own tab.

## What browsers do not allow

- **Sound** may start only after a click, tap or key press, unless the browser decides otherwise (Chrome does for sites the
  person often plays media on). Until then the visuals run behind a "Tap to play" button.
- **Full screen** always needs one. So a visit that starts playing by itself fills the window, and the first tap makes it
  full screen. It then stays so across songs until someone leaves it. iPhones have no full screen for pages.

On a screen that nobody touches, start Chrome with both allowed:

```bash
chrome --kiosk --autoplay-policy=no-user-gesture-required https://projectm.1ink.us/weeks-on-fire-kiosk.html
```

## What has to be on the site

`deploy.py --with-presets` uploads the page and `weeks_presets/`, `wof/` included; without that folder the page plays
community presets only. `weeks_songs/` and `weeks_textures/` are not in the repository and `deploy.py` does not upload them.
Titles come from `weeks_songs/index.json` when there is one, else from the file names:

```json
{ "schema": 1, "tracks": [{ "url": "daisy-bell.mp3", "title": "Daisy Bell", "artist": "Weeks on Fire" }] }
```

The list is read once, when the page opens.

## Tests

`tests/web/projectm-weeks-kiosk.test.mjs` covers the pairings, the song order and the embedded fallback.
`node tests/wasm-smoke/weeks_kiosk.mjs` runs the real page with a built bundle: the tap, full screen, a change of song, and
an iframe with and without isolation.
