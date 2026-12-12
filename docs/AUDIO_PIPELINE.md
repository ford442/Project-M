# Audio pipeline (B3HD / WASM)

How audio reaches preset equations and shaders, how to verify reactivity, and known
limitations. Companion to issue [#115](https://github.com/ford442/Project-M/issues/115)
(Preset Modernization M2).

## End-to-end flow

```mermaid
flowchart LR
  subgraph ingress [JavaScript producers]
    WL[AudioWorklet\nhtml/worklets/projectm-audio-processor.js]
    ST[Media element\nMediaElementAudioSourceNode]
    EXT[External PCM\nprojectm-external-pcm.js]
    SYN[Synthetic test\nprojectm-synthetic-audio.js]
  end
  subgraph wasm [WASM / libprojectM]
    PCMRING[(PCM ring\n16384 stereo frames\nWasmPcmRing.cpp)]
    DRAIN[render_frame\npcm_ring_drain]
    ADD[projectm_pcm_add_float\nPCM::Add]
    RING[(576-sample ring\nper channel)]
    UPD[PCM::UpdateFrameAudioData]
    FFT[MilkdropFFT]
    LOUD[Loudness bass/mid/treb]
    ALIGN[WaveformAligner]
    FRAME[FrameAudioData]
    EQ[per_frame / per_pixel / shaders]
  end
  WL --> PCMRING
  ST --> WL
  EXT --> PCMRING
  SYN --> PCMRING
  PCMRING --> DRAIN
  DRAIN --> ADD
  ADD --> RING
  RING --> UPD
  UPD --> FFT --> LOUD
  UPD --> ALIGN
  FFT --> FRAME
  ALIGN --> FRAME
  LOUD --> FRAME
  FRAME --> EQ
```

Each rendered frame calls `PCM::UpdateFrameAudioData()` **once** (see
`ProjectM.cpp`). That step:

1. Copies the circular input buffer → aligned waveform (480 samples exposed to presets)
2. Runs FFT → 512-bin spectrum (left/right)
3. Aligns waveforms to previous frame (calmer motion)
4. Updates bass / mid / treb beat-detection values + attenuated variants

Preset code reads these via evaluator variables (`bass`, `bass_att`, `mid`, `treb`,
`value1`/`value2` spectrum samples, waveform arrays in custom waves, etc.).

A second step, `PCM::UpdateRhythmAnalysis()`, runs right after it with its own perf
bucket (`rhythm_analysis_ms` / `rhythmMs`) and adds musical time — tempo, beat and bar
phase, onsets, sections — as the `pm_*` preset variables. See
[Rhythm analysis](#rhythm-analysis) below.

## Constants (C++)

| Symbol | Value | Role |
|--------|-------|------|
| `AudioBufferSamples` | 576 | Internal PCM ring + FFT input window |
| `WaveformSamples` | 480 | Waveform data exposed per frame |
| `SpectrumSamples` | 512 | FFT output bins |

Defined in `src/libprojectM/Audio/AudioConstants.hpp`.

Beat bands split the spectrum into sixths (`Loudness::Band` in `Loudness.hpp`):

- **bass** — bins 0–85
- **mid** — bins 86–170
- **treb** — bins 171–255

Relative values (`bass`, `mid`, `treb`) revolve around **1.0**; spikes on transients,
quieter during silence. Attenuated variants (`bass_att`, …) change more slowly.

## Rhythm analysis

`Audio::RhythmAnalyzer` (`src/libprojectM/Audio/RhythmAnalyzer.*`, issue: musical time)
turns the audio into **where the beat is and where it is going**. It is in-tree and has no
dependency: the obvious MIR libraries are GPL/AGPL (aubio, BTrack: GPL-3; Essentia: AGPL-3)
and cannot be linked into LGPL libprojectM, so the algorithms were implemented from the
papers cited in the header, not from any code.

```mermaid
flowchart LR
  ADD[PCM::Add] --> RR[(mono ring\n16384 samples)]
  RR --> HOP[STFT 1024 / hop 441\nevery incoming sample]
  HOP --> FLUX[log spectral flux\nlow / mid / high]
  FLUX --> ENV[(onset envelope\n100 Hz grid)]
  ENV --> ACF[weighted autocorrelation\nT = 2.5 s]
  ACF --> COMB[4-tooth comb 60-200 BPM\n+ off-beat penalty + prior]
  COMB --> TEMPO[tempo]
  ENV --> PLL[beat clock\nphase-locked to onset edges]
  TEMPO --> PLL
  PLL --> OUT[pm_beat_phase / pm_bar_phase\npm_beat_pulse / pm_bpm]
  HOP --> SEC[12 log bands\n3 s vs 8 s novelty] --> OUT2[pm_section]
```

| Stage | Method |
|-------|--------|
| Ingest | `PCM::Add()` also writes a mono copy into a 16384-sample ring; `UpdateRhythmAnalysis()` hands the analyzer every sample since the last frame. Unlike the 576-sample frame window, no audio falls between two frames, so onset timing does not depend on the frame rate. |
| Time base | The sum of the frame durations. The samples of a frame are spread evenly over it, so the sample rate is never needed. |
| Onsets | 1024-sample Hann STFT every 441 samples (10 ms at 44.1 kHz), its own real FFT. Half-wave rectified flux of `log(1 + 0.4·|X|)`, averaged per bin in three bands (bins 1-4 ≈ 43-215 Hz, 5-46, 47-255). |
| Envelope | The hop onsets interpolated onto a fixed 100 Hz grid, running mean (1.5 s) removed. |
| Tempo | Exponentially weighted autocorrelation (time constant 2.5 s, lags to 4.1 s), normalized per lag for the weight it has had time to gather (no warm-up bias towards fast tempi). Four comb teeth (τ, 2τ, 3τ, 4τ) over 60-200 BPM in 0.5 BPM steps, minus half the correlation half a period off each tooth (so a click track at 174 BPM is not read as 87), times a log-Gaussian prior (130 BPM, one octave). Parabolic peak interpolation. Evaluated 4×/s; changes under 4 % are smoothed, larger ones must repeat three times (0.75 s). |
| Beat clock | Free-running phase at the tempo. Every 50 ms the rising edges of the envelope over the last 4 s (weighted by recency, 1.5 s) are folded onto the clock's own phase; 20 % of the histogram peak's offset is corrected. Because the clock is extrapolated backwards from now, a correction shows in the next measurement and the loop cannot oscillate. A correction never moves the clock back across zero, so every beat is counted once. 10 ms of detection latency are compensated. |
| Bars | Low-band accent averaged per beat position mod 4; the strongest position (≥ 1.2× the mean, 1.1× hysteresis) is the downbeat. Otherwise beat count mod 4. |
| Sections | 12 log-spaced band energies every 0.25 s; novelty = RMS distance between the last 3 s and the 8 s before. A change is an upward crossing of max(0.15, mean + 4σ) of the novelty, at most one per 8 s, only while audio is playing. |
| Confidence | Comb contrast (best minus mean) mapped through a smoothstep (0.02-0.15), gated by a 0.3 s RMS level (-50 to -36 dBFS), smoothed over 0.4 s. `pm_bpm` and beat/bar events need ≥ 0.35. |

**Measured** (`tests/libprojectM/RhythmAnalyzerTest.cpp`, synthetic kick/hi-hat tracks,
60 FPS): 90/120/128/174 BPM straight and with swing plus 5 ms jitter lock within 4 s to
±0.42 BPM worst case, mean phase error of the predicted beat 0.4-3.3 ms (gate: 20 ms); the
same at 30 FPS, 144 FPS and with ±30 % frame-time jitter; 120→140 BPM re-locks in under
4 s; silence gives confidence 0 and `pm_bpm` 0. A wider sweep (62-195 BPM, three
grooves) locks from 83 BPM up within 4 s; 62-76 BPM need ~5 s (four comb teeth at 1 s per
beat), and a 62-69 BPM backbeat with 8th-note hats reads as double time, a musically
ambiguous case.

**Cost:** 0.036 ms mean, 0.055 ms p95 per frame native (Release,
`PCMAudioBenchTest.RhythmAnalysisCostPerFrame`). The WASM target is < 0.2 ms at p95; the
perf HUD shows it as the **Rhythm (tempo/beat)** row (`rhythmMs`).

### Where the results go

- **Presets:** the `pm_*` variables, in every code context and in shaders. See
  [`MILK_PRESET_GUIDE.md`](MILK_PRESET_GUIDE.md#musical-time-pm_-variables).
- **C API** (`projectM-4/rhythm.h`): `projectm_get_rhythm_info()`,
  `projectm_get_rhythm_info_v2()` (the same values plus per-band onsets, centroid, flatness,
  RMS and bass/mid/treb loudness, in a struct that starts with its own size: set
  `struct_size = sizeof(projectm_rhythm_info_v2)` and pass the same size, and fields appended in
  later releases do not break the ABI), `projectm_set_rhythm_hint()` (a known tempo from a MIDI clock or track metadata replaces
  the estimate; the phase still locks to the audio), and the scheduling calls below.
- **WASM:** `get_rhythm_bpm()`, `get_rhythm_beat_phase()`, `get_rhythm_bar_phase()`,
  `get_rhythm_confidence()`, `get_rhythm_beat_index()`, `get_rhythm_section()`,
  `set_rhythm_hint()`; `set_rhythm_events(1)` reports beats, bars and sections to
  `globalThis.pmOnRhythmEvent` (only frames that carry one). `ProjectMContext.on('beat' |
  'bar' | 'section', cb)` wraps that in both render topologies (the worker relays the
  events as `rhythm-event` messages), and `getRhythmInfo()` polls.

### Musical scheduling

| Setting | C API | WASM / `ProjectMContext` |
|---------|-------|--------------------------|
| Switch presets every N bars, or on the first downbeat after a section change | `projectm_set_preset_switch_policy()`, `projectm_playlist_set_switch_policy()` | `set_preset_switch_policy()`, `setPresetSwitchPolicy('bars' \| 'section', bars)`, `?switchOn=bars&switchBars=16` on `projectm-core.html` |
| Transition length in beats | `projectm_set_soft_cut_duration_beats()` | `transition_set_duration_beats()`, `setTransitionDurationBeats()`, `?transitionBeats=1` |
| Hard cuts land on the beat | `projectm_set_hard_cut_on_beat()` | `set_hard_cut_on_beat()`, `setHardCutOnBeat()` |
| Known tempo | `projectm_set_rhythm_hint()` | `set_rhythm_hint()`, `setRhythmHint()`, `?bpm=128` |
| Host play head (DAW, OBS): tempo, beat position, bar start, time signature, playing | `projectm_set_rhythm_transport()`, or `projectm_host_transport_*` from the host kit | none |
| Switches only on phrase starts (4/8/16 bars from the last section change) | `projectm_set_preset_switch_phrase()` | `set_preset_switch_phrase()`, `setPresetSwitchPhrase()`, `?switchPhrase=8` |
| Hard ("drop") cut on each section change, landing on the next downbeat | `projectm_set_section_hard_cut()` | `set_section_hard_cut()`, `setSectionHardCut()`, `?dropCut=1` |
| Output latency compensation | `projectm_set_rhythm_latency()` | `set_rhythm_latency_ms()`, `setRhythmLatency(ms \| 'auto', nudgeMs)`, `?rhythmLatency=auto\|<ms>` (default `auto` on `projectm-core.html`), `?rhythmNudge=<ms>` / localStorage `rhythmLatencyNudge` |

Every musical policy falls back to the timer while the tempo is not known, and never
keeps a preset beyond twice its duration. Beat lengths fall back to seconds. The scheduling
logic is `PresetSwitchScheduler` (`src/libprojectM/PresetSwitchScheduler.*`), unit-tested
without a GL context.

### Host transport

`projectm_set_rhythm_transport()` replaces the tempo estimate *and* the beat phase with a host's
play head: the period is `60 / bpm`, the beat index is `floor(beat_position)` and bars start at
`bar_start` every `beats_per_bar` beats. Between two calls the clock runs at the host tempo, so
a host may publish once per audio block or once per frame. A position that moves backwards by
more than a quarter beat, or forwards by more than one beat past the expected one, is a jump
(loop, scrub): the clock moves there without a beat event. A stopped transport holds; a negative
position (count-in) holds at beat 0 until it reaches it. The hint is ignored while a transport is
set; passing `NULL` returns to the audio clock, continuing from where the transport left it.
Onsets, levels and sections still come from the audio. Thread rules and the host-kit bridge
(audio thread to render thread) are in [`HOST_KIT.md`](HOST_KIT.md); `RhythmAnalyzerTransport.*`
tests it.

### Switches land on the downbeat

With the `bars` or `section` policy and a known tempo, the switch request
(`projectm_preset_switch_requested_event`) fires **one bar early**: on the downbeat before the
one the switch is due on (`PresetSwitchScheduler::SwitchDueNextBar()`), or, for a section
change or a drop cut, on the frame the change is detected. The host loads the next preset as
usual; the WASM host prepares it on its per-host prepare thread (`WasmPresetPrepare.cpp`). The
engine initializes it at once but **holds** it (`projectm_preset_is_held_for_downbeat()`), keeps
the old preset rendering, and switches inside the downbeat frame's `RenderFrame()`, before that
frame renders. A preset that is not ready by then (its shaders still linking) waits for the next
downbeat; nothing stalls. The hold is dropped when the tempo is lost, and a load more than three
bars after the request is not held. `BeatLockedSwitchTest` checks the switch frame is the
downbeat frame at 120, 128 and 174 BPM, with and without latency compensation.

### Output latency

The beat clock locks to the audio as it reaches `PCM::Add()`, which in a browser is the
worklet tap: about `AudioContext.outputLatency + baseLatency` before the listener hears it.
`projectm_set_rhythm_latency()` runs the *reported* clock (beat and bar phase, beat index, beat
and bar events, every switch scheduled on them) that much behind the analysis clock; onsets,
levels and sections are not delayed. `RhythmLatencyTest` checks beat events land within one
frame of the audible beat at 85 ms. The ring adds no delay of its own: `render_frame()` drains
all of it every frame.

**Auto mode** (`ProjectMContext` option `rhythmLatency: 'auto'`, the default on
`projectm-core.html`): the context measures `outputLatency + baseLatency` of the shared
AudioContext every 3 s (it is only known once audio runs, and changes with the output device)
and adds `rhythmLatencyNudge`, the user's manual correction. Browsers that do not report
`outputLatency` (Safari before 17) get only `baseLatency`; use the nudge there.

### Limitations

- **Downbeats** come from low-band accents; music without an accented "one" falls back to
  the beat count, which may start a bar on any beat.

## The PCM ring: one ingest

Every producer writes into a single ring buffer that lives in the WASM heap and
is owned by `src/wasm/WasmPcmRing.cpp`. `render_frame()` drains everything
written since the last frame and hands it to `projectm_pcm_add_float()` in one
**stereo** call.

| | |
|---|---|
| Capacity | 16384 stereo frames (~0.37 s at 44.1 kHz) |
| Layout | `int32[4]` header — write index, capacity, read index, overruns — plus `float32[capacity * 2]` interleaved stereo |
| Handshake | producers publish the write index with `Atomics.store`; the drain reads it with a sequentially-consistent atomic load |
| Indices | frame counts wrapping at `capacity * 1024`, so neither side overflows int32 during a long session |
| Overrun policy | a drain that finds more than `capacity` frames outstanding skips forward to the newest ones and bumps the overrun counter — it skips rather than tearing |

Producers write at **audio rate**, not frame rate. A dropped animation frame
delays the audio by one frame instead of discarding a frame's worth of samples.

Descriptor exports (`get_pcm_ring_data_ptr`, `get_pcm_ring_header_ptr`,
`get_pcm_ring_capacity_frames`, `get_pcm_ring_index_modulus`) let JavaScript map
views over the ring; `html/projectm-pcm-ring.js` is the host-side writer, and
`html/worklets/projectm-audio-processor.js` writes each 128-sample quantum directly when the
page is cross-origin isolated.

### Transports

There is one ingest and two transports into it:

| Transport | When | Path |
|-----------|------|------|
| Direct ring write | cross-origin isolated (COOP/COEP), so the WASM heap is a `SharedArrayBuffer` | producer → ring |
| `postMessage` | no cross-origin isolation | producer → main thread / worker → same ring |

Both land in the same ring with the same overrun policy. The same holds for the
OffscreenCanvas render worker: the module there owns its ring and drains it in
`render_frame()`, and the host either writes it directly (descriptor posted back
over `pcm-ring`) or posts chunks the worker writes on arrival.

### What this replaced

`js_feed_stream_data_to_projectm` polled an `AnalyserNode` once per animation
frame and forwarded the newest **576 mono** samples of a 2048-sample window. At
48 kHz a 60 Hz page produces ~800 samples per frame, so ~28% of the signal was
never analysed, stereo separation was lost before the engine saw it, and the code
could only run on the main thread because it reached for `window` and
`document`. Both it and `js_initialize_stream_analyser` are gone.

## JavaScript ingress paths

### Single-active-source policy (`AudioSourceRouter`)

Multiple ingress paths can coexist in one host page (worklet decode, `#track`
stream analyser, external `postMessage` PCM, synthetic debug feeds). Without
coordination they all call `projectm_pcm_add_float` and **double-feed** the
engine.

`html/projectm-audio-source-router.js` (the one router module) enforces an
**exclusive** policy:

| Active source | Element (`#audio-stream-element`) | Worklet (`play_song()`) | External PCM |
|---------------|-----------------------------------|------------------|--------------|
| `none` | off | stopped | dropped |
| `element` | connected (`set_audio_source_to_stream(true)`) | stopped | dropped |
| `external` | off | stopped | accepted |
| `worklet` | off | playing | dropped |

- **`ProjectMContext`** creates a router from `audioSource` (`element` /
  `external` / `none`) and wires `projectm-external-pcm.js` through
  `feedGate` + `wrapExternalFeed`.
- **`projectm-core.html`** shares one router with `autoSwitchOnFeed: true` so
  the first FLAC/MOD PCM chunk or `play_song()` call promotes that path and mutes the
  others.
- Status is exposed as `context.getAudioSourceStatus()` and the custom-element
  event **`pm-audio-source`** (`detail`: `{ activeSource, streamEnabled,
  externalEnabled, workletAllowed }`).

There is no "mix" mode; see [Mixing](#mixing-not-implemented).

| Path | File | Feed size | Preprocessing |
|------|------|-----------|---------------|
| **Worklet** (local decode) | `html/worklets/projectm-audio-processor.js` | 128-frame quantum, stereo | none — written straight to the ring |
| **Media element** | `html/projectm-audio-element-source.js` → the same worklet | 128-frame quantum, stereo | none |
| **External PCM** | `html/projectm-external-pcm.js` | whole chunk, stereo | optional `externalPcmGain` |
| **Synthetic** | `html/projectm-synthetic-audio.js` | whole chunk | none |
| **Legacy uint8** | `add_audio_data()` | variable | Mono 8-bit centered at 128 (does not use the ring) |

FLAC “Start/Change Song” uses the worklet path: the `./flac/` decoder posts a WAV on
`BroadcastChannel('file')`, WASM writes it to MEMFS and calls `play_song()` (`pl()` before the rename). If
`projectMWorkletNode_Global_Cpp` is missing, playback never starts — hosts must call
`ensureWorkletReady()` on the music gesture and `installWorkletPlaybackSafetyNet()` after init
(`html/projectm-worklet-playback.js`).

All float paths write the same ring, so beat detection sees the same signal
regardless of source — there is no per-path analysis window left to keep in sync.

### External PCM tuning

```javascript
localStorage.externalPcmGain = "1.8";  // boost quiet FLAC/MOD analyser levels
setupExternalAudioReceiver({ debugRms: true });  // log RMS per chunk
```

See `docs/EMSCRIPTEN.md` § External Audio Sources for manual parity checks against
`#track` on `milk011.milk`.

### Synthetic / debug

| Tool | Enable | Purpose |
|------|--------|---------|
| `?audioTest=1` | `projectm-core.html` | Panel: silence / bass / mid / treble / beat / sweep |
| `?debugSender=1` | `projectm-core.html` | Local tone/mic → external PCM bridge |
| `window.feedPCMToModuleForDebug(buf, ch)` | always in core | Direct feed from console |

Generators live in `html/projectm-synthetic-audio.js`.

## External PCM sender / receiver contract

### Transport

| Channel | When to use | Origin check |
|---------|-------------|--------------|
| `window.postMessage` / `parent.postMessage` / `window.opener.postMessage` | Cross-origin popups and iframes | **Required** — receiver allowlist |
| `BroadcastChannel('projectm-audio')` | Same-origin embeds only | Not applicable (same page) |

Player-side helper: `html/projectm-pcm-bridge.js` (`createPcmSender`,
`installProjectMPcmBridge`).

#### FLAC player PCM capture (`html/projectm-pcm-bridge.js`)

The bridge patches `AudioNode.prototype.connect` before the player bundle builds
its graph. Any node connected to `context.destination` is also connected to a
per-context capture node: an `AudioWorkletNode` (ScriptProcessor fallback) that
sees every rendered sample once. That covers all three player modes: Streaming
(`<audio>` → `MediaElementSource`), Web Audio (`AudioBufferSourceNode`) and
AudioWorklet (the bundle's own processor). It posts interleaved stereo blocks of
1024 frames at the context's sample rate, tagged
`producer: 'projectm-flac-bridge'` with an increasing `seq` and the buffer
transferred, to the opener or parent. It uses the BroadcastChannel only when there is
no window to post to. Silent blocks are not sent.

It replaced an `AnalyserNode` polled once per animation frame. That poll re-sent
the newest 2048 mono samples on every frame, overlapping (~2.8x real time). It ran
alongside the bundle's own analyser pump and AudioWorklet PCM callback, each
posted to both the parent and the BroadcastChannel, so a same-origin host fed
~3.5x real-time audio into the engine's ring. The ring overran constantly
and presets stopped following the beat.

The host enforces one producer and one transport (`acceptExternalPcmChunk()` in
`html/projectm-external-pcm.js`):

- A tagged chunk whose `(producer, seq)` was seen recently is a duplicate and
  is dropped. This covers a sender that posts on both transports.
- Untagged chunks are dropped for `TAGGED_PRODUCER_HOLD_MS` (1 s) after the last
  tagged one. The bundle's own senders cannot be switched off without rebuilding it.
- Untagged BroadcastChannel chunks are dropped while untagged postMessage
  chunks are arriving (same stream, second transport).

#### Tab / system audio capture (`html/audio-capture.html`)

The **TAB** launcher in `projectm-core.html` (`window.openAudioCapture()`) opens
`audio-capture.html` as a same-origin popup. The production bezel
(`projectm_panel2.1ink`, served as `1ink.1ink`) reaches the same popup from
the audio-player button: the cycle is FLAC, MOD, tab/system capture, then
hide. Its Start button calls
`getDisplayMedia()` (`html/projectm-display-capture.js`), stops the video
track at once, and runs the audio track through the FLAC bridge's capture
worklet (ScriptProcessor fallback). It sends the same 1024-frame interleaved
stereo blocks, tagged `producer: 'projectm-display-capture'`, to the opener,
or on the BroadcastChannel when the opener is gone (a standalone tab, or COOP
severed it). Ending the share from the browser's own UI stops the capture.
If nothing loud arrives for 4 s, the status line says the audio is silent.
DRM-protected tabs (Spotify web, Netflix, …) usually capture as silence,
because the browser blanks Encrypted Media Extensions output.

#### PCM HUD (`html/projectm-pcm-hud.js`)

`ProjectMContext` starts it in both topologies. `globalThis.projectMPcmStats()`
returns the host ingress rate, the rate handed to the engine, the ring write
rate, the engine's drain rate (in the worker topology, read from the ring header
the render worker reports in its `stats` message) and the ring overrun count.
Add `?pcmhud=1` (or set `localStorage['projectm-pcm-hud'] = '1'`) for an
on-screen line. Every stage should read close to the sample rate: a host rate
well above it means several producers, a worker rate of 0 means nothing reaches
the worker, and climbing overruns mean the ring is drained more slowly than it
is written.

#### FLAC player decoding (`html/flac-player/decode-guard.js`)

The vendored FLAC player bundle decodes buffered files (AudioWorklet and Web
Audio modes; Streaming plays through an `<audio>` element) in a Worker running
`@wasm-audio-decoders/flac`. That decoder returns **0 samples** for FLACs whose
frame headers take the sample rate and sample size "from STREAMINFO" (codes
`0000` / `000`, first frame e.g. `ff f8 c0 10`), which every other decoder
accepts — `songs/Claws of the Angel.flac` is one. `index.html` installs
`decode-guard.js` before the bundle, which:

- strips an ID3v2 prefix and rewrites STREAMINFO-coded frame headers to explicit
  codes (in place, recomputing CRC-8 / CRC-16);
- sends such rewritten streams to the browser's decoder first
  (`OfflineAudioContext.decodeAudioData` at the STREAMINFO rate), because the
  WASM decoder still rejects some of that encoder's frames, and falls back to
  the WASM decoder with the rewritten headers;
- sends ordinary FLACs to the WASM decoder first and falls back to the browser's
  decoder on an error, an empty result, or fewer samples than STREAMINFO
  promises (the worker drops the decoder's error list);
- turns a decode nothing could recover into an error reply, so the player never
  builds a 0-channel `AudioWorkletNode`.

`tests/web/flac-decode-claws.test.mjs` covers this with small STREAMINFO-coded
fixtures in `tests/web/fixtures/flac/`. The shell's `index.html` is not
content-hashed, so `withProjectMAudioFlag()` adds `?rev=FLAC_PLAYER_SHELL_REV`
to the FLAC player URL; bump that constant whenever `html/flac-player/` changes.

### Message shape (sender → host)

```javascript
{
  type: 'pcm',              // required discriminator
  buffer: Float32Array,     // interleaved when channels === 2
  channels: 1 | 2,          // default stereo if omitted
  sampleRate: 44100,        // optional metadata (not resampled by host)
  producer: 'my-player',    // optional: tags a real-time stream (see above)
  seq: 1                    // with producer: increases by one per chunk
}
```

### Host preprocessing (receiver)

1. **Origin allowlist** — `setupExternalAudioReceiver({ allowedOrigins: [...] })`
   or `<project-m-visualizer external-pcm-origins='["https://player.example"]'>`.
   Untrusted `postMessage` origins are ignored (debug log only).
2. **Router gate** — when another source is active, chunks are **dropped** (not
   queued). See `AudioSourceRouter.externalFeedGate()`.
3. **Gain** — multiply by `externalPcmGain` (default `1.0`, overridable via
   `localStorage.externalPcmGain` or `setExternalPcmGain()`).
4. **Feed** — write the whole chunk into the PCM ring. Chunks are no longer
   trimmed to 576 frames: that trim only existed to mirror the analyser poll,
   which could forward one window per animation frame and dropped the rest.

### Queue behaviour (module not ready)

If WASM is not initialized yet, up to **24** chunks are retained; additional
chunks drop the **oldest** entry. A 100 ms flush interval replays the queue once
`Module` can accept PCM.

### Fixture tests

```bash
node --test tests/web/projectm-external-pcm.test.mjs \
  tests/web/projectm-audio-source-router.test.mjs \
  tests/web/projectm-pcm-ring.test.mjs \
  tests/web/projectm-audio-element-source.test.mjs
```

Optional Playwright host-layer smoke (no WASM build required):

```bash
node scripts/test_external_pcm_router_playwright.mjs
```

Two scenarios. `tests/wasm-smoke/external_pcm_router.html` runs a mock
`postMessage` producer and the `AudioSourceRouter` gate against a stub `Module`.
`tests/wasm-smoke/external_pcm_iframe_host.html` runs iframe → host → worker: a
feeder iframe plays a tone through the real FLAC bridge next to a stand-in for
the bundle's untagged sender, the host runs the real receiver on a worker
transport, and a stand-in render worker counts what arrives. The script checks
that the worker receives stereo at real time (0.8–1.25x the sample rate), that it
gets exactly what the host fed, and that the untagged duplicates were dropped.

## WASM initialization

- `projectm_set_beat_sensitivity(pm, 1.50)` at init (`projectM_emscripten.cpp`)
- Sensitivity scales detection **after** PCM ingestion; fix amplitude/window parity first
  when comparing sources.

## Verification

### 1. Native unit tests (recommended, no GL)

```bash
cmake -DBUILD_TESTING=ON ...
cmake --build cmake-build --config Debug --target projectM-unittest
./cmake-build/tests/libprojectM/Debug/projectM-unittest --gtest_filter=PCMAudioReactivity.*
```

`tests/libprojectM/PCMAudioReactivityTest.cpp` feeds synthetic sine/silence/beat
impulses directly into `PCM` and asserts:

- Silence → near-zero waveform
- Tone → non-zero waveform + spectrum
- 80 Hz vs 6 kHz → different spectral band energy
- Beat onset → `bass` relative spike
- Mono duplicates to right channel

### 2. Reference preset (visual)

Load `presets/tests/300-beatdetect-bassmidtreb.milk`:

- Red wave → **bass**
- Green wave → **mid**
- Blue wave → **treb**

Use `?audioTest=1` and switch bass / mid / treble modes; each band's wave should
rise/fall independently.

### 3. WASM automated smoke (optional)

```bash
# After WASM smoke build
node scripts/test_audio_reactivity_wasm.mjs cmake-build/wasm-smoke/projectm-v.030-thread.js
```

`tests/wasm-smoke/audio_reactivity.html` compares canvas channel means (silence vs
80 Hz vs 5 kHz) on the beatdetect preset.

### 4. Manual reference tracks

| Signal | Expected |
|--------|----------|
| Silence | Low `bass`/`mid`/`treb`; minimal wave motion |
| Steady 80 Hz sine | Strong bass band / red wave |
| Steady 800 Hz sine | Strong mid / green wave |
| Steady 5 kHz sine | Strong treb / blue wave |
| 120 BPM kick pattern | Rhythmic `bass` spikes |
| Frequency sweep | Band response migrates bass → treb |

## Multi-source policy (`AudioSourceRouter`)

### Problem: double-feed risk

Four JavaScript paths can all call `projectm_pcm_add_float` independently.  If two are
active simultaneously the PCM ring buffer is overwritten on every frame, producing
unpredictable waveforms and beat-detection artefacts.

### Exclusive policy

`html/projectm-audio-source-router.js` implements `AudioSourceRouter`, which
tracks exactly one *active* source at a time. Switching activates the new source
and closes the gate for the previous one:

```
router.setActiveSource('external')  → activeSource = 'external'
router.setActiveSource('element')   → activeSource = 'element'
router.canFeed('external')          → true only when activeSource === 'external'
router.externalFeedGate()           → canFeed('external'), promoting on autoSwitchOnFeed
```

`ProjectMContext` creates one router per context (`context.audioRouter`) — or
adopts one passed as `options.audioRouter`. Every router registers with the
page-level registry in the same module (`getHostAudioSourceRouter()`), which
`playSong()` and the worklet path consult. That registry is hand-written host
policy: the generated `html/generated/projectm-wasm-api.*` is ccall/direct
wrappers only, and `scripts/sync_wasm_link_common.sh` knows nothing about
sources. **Use `playSong(module, path)`, not the raw generated `playSong()` wrapper of `play_song()`**, from
host code: it is the gate, and drops the call when another source owns the
ingress path.

The external PCM feed is wrapped in a guard so chunks are checked before they
reach the engine:

```javascript
setupExternalAudioReceiver({
    feedGate: () => router.externalFeedGate(),
    onFeed: router.wrapExternalFeed(defaultFeedPCMToModule),
});
```

Chunks arriving when the router is not in `'external'` are dropped (`false`).

> **Note on WASM-managed paths**: the worklet is created by C++ inside the WASM
> module, so the router can stop its playback (`stop_worklet_playback`) but not
> unhook it. `set_audio_source_to_stream` is now only a record of the host's
> choice — with one ring behind every source, nothing in the render loop branches
> on it. In the render-worker topology both calls go through the
> `RenderTransport` instead of a module on this thread.

### Source names

| Name | Description |
|------|-------------|
| `'none'` | No source configured (initial / reset state) |
| `'worklet'` | Internal AudioWorklet (`html/worklets/projectm-audio-processor.js`) |
| `'element'` | Media element routed through the worklet (`#audio-stream-element`) |
| `'external'` | MOD/FLAC players via `postMessage` / `BroadcastChannel` |

### `pm-audio-source` event

Whenever the active source changes, `ProjectMContext` emits an `audio-source`
event and `<project-m-visualizer>` re-publishes it as `pm-audio-source`, with the
router's status as `detail`:

```javascript
viz.addEventListener('pm-audio-source', (event) => {
    console.log(event.detail);
    // → { activeSource: 'none' | 'worklet' | 'element' | 'external',
    //     streamEnabled, externalEnabled, workletAllowed }
});
```

### Accessing and switching the current source

```javascript
const context = new ProjectMContext({ canvas, audioSource: 'external', ... });
await context.start();

context.getAudioSourceStatus()?.activeSource;   // 'external'

// Runtime switch (e.g. a FLAC player popup opened while element audio plays):
context.setAudioSource('element');   // external PCM is gated from now on
context.setAudioSource('external');  // and back
```

### Mixing (not implemented)

Mixing multiple sources is intentionally **not** offered: double-feeding degrades
beat detection, and the router used to carry a `mode: 'exclusive' | 'mix'` option
whose `'mix'` value behaved exactly like exclusive. It was removed so embedders do
not think it works. When mixing is built it belongs in the Web Audio graph (a
`GainNode` + `ChannelMergerNode` summing the sources *before* the single
PCM-ring producer), never inside the engine, and the router grows a mode again
then.

---

## External PCM sender contract

This section documents the message shape expected by `html/projectm-external-pcm.js`
(the receiver) so that external players (`ford442/mod-player`,
`ford442/flac_player`, custom web players) can interoperate reliably.

### `postMessage` shape

```
{
  type:       'pcm',          // required, literal string
  buffer:     Float32Array,   // required — interleaved samples (see below)
  channels:   1 | 2,          // required — 1 = mono, 2 = stereo interleaved
  sampleRate: number          // optional but recommended (e.g. 44100, 48000)
}
```

Post to `window.opener` or the parent window:

```javascript
// Minimum viable sender (player page)
window.opener.postMessage(
    { type: 'pcm', buffer: float32Array, channels: 1, sampleRate: 48000 },
    '*'          // origin '*' is acceptable; receiver enforces its own allowlist
);
```

Also broadcast on `BroadcastChannel('projectm-audio')` for same-origin tabs:

```javascript
const bc = new BroadcastChannel('projectm-audio');
bc.postMessage({ type: 'pcm', buffer: float32Array, channels: 1 });
```

### Buffer layout

| `channels` | Buffer layout | `buffer.length` |
|-----------|---------------|-----------------|
| `1` (mono) | `[L0, L1, …, Ln]` | n samples |
| `2` (stereo) | `[L0, R0, L1, R1, …]` | 2n samples (interleaved) |

Stereo buffers with an **odd** total length are silently rejected.

### Analysis window

Send **≥ 576 samples per channel** per message for full beat-detection coverage.  The
receiver trims to the most recent 576 samples before feeding the engine (matching the
internal worklet and stream paths).  Sending fewer samples is allowed but reduces FFT
resolution.

```
Recommended: buffer.length ≥ 576 * channels (= 576 mono, 1152 stereo)
```

### Origin allowlist

The receiver enforces an origin allowlist.  External players must originate from an
allowed domain (the visualizer page's own origin is always trusted):

| Configuration | Default |
|---------------|---------|
| `setupExternalAudioReceiver({ allowedOrigins: [...] })` | `go.1ink.us`, `test.1ink.us`, `projectm.1ink.us`, `flac.1ink.us`, `mod.1ink.us` |
| `localStorage.externalPcmOrigins` | overrides the configured list |

Origins not in the allowlist are silently dropped (debug log only).

### Gain

If the external player's AnalyserNode output is quieter than the worklet path (common
for MOD/FLAC players that expose raw analyser amplitude), boost it:

```javascript
localStorage.externalPcmGain = "1.8";   // applied after the 576-sample trim
// or: setupExternalAudioReceiver({ gain: 1.8 })
```

### Player integration pattern

```javascript
// In ford442/mod-player or ford442/flac_player page:
function sendPcmToProjectM(analyserNode, sampleRate) {
    const buf = new Float32Array(576);
    analyserNode.getFloatTimeDomainData(buf);
    window.opener?.postMessage(
        { type: 'pcm', buffer: buf, channels: 1, sampleRate },
        '*'
    );
}
// Call sendPcmToProjectM() once per render frame (requestAnimationFrame).
```

This one-window-per-frame pattern is fine for a player that is the only sender.
`html/projectm-pcm-bridge.js` shows the better pattern: an
AudioWorklet capture that sends every sample once, in stereo, tagged with
`producer`/`seq`.

### Queue and backpressure

The receiver maintains a pending queue (max 24 chunks).  If the WASM module is not yet
ready, chunks are queued and flushed automatically once the module initialises.  When
the queue is full the **oldest** chunk is silently dropped (LIFO eviction).  Players
need not implement flow-control: sending at ~60 fps is fine.

### E2E smoke test (deferred)

A Playwright mock-producer test that exercises the full postMessage → allowlist →
`projectm_pcm_add_float` → audio-reactivity counter pipeline is tracked in
[issue #172](https://github.com/ford442/Project-M/issues/172).  The infrastructure
for it exists in `tests/wasm-smoke/` (Playwright, synthetic PCM, audio reactivity
helper); the fixture and job wiring are deferred to a follow-up PR.

---



| Symptom | Likely cause | Mitigation |
|---------|--------------|------------|
| External player less reactive than `#track` | Analyser amplitude lower; no gain stage | `externalPcmGain` |
| Preset “dead” on Signature GPU presets | Reactivity in warp shader only; audit shows `reactivity: none` in header | Add `bass_att` to `per_frame` or warp |
| Beat values stuck at 1.0 | Silence or constant-level tone after long average | Normal; test transients |
| One frame lag | Audio fed after render | Feed PCM before `_render_frame` each tick |
| Stale ring buffer | No new PCM while rendering | Silence slowly decays; keep feeding |
| Worklet vs stream mismatch | Was 512 vs 576 batch (fixed 2026-07) | Ensure current worklet + emscripten |

## Performance notes

Hot path: `PCM::UpdateFrameAudioData()` → FFT (`MilkdropFFT.cpp`) + loudness sums.
OpenMP parallelizes loudness band sums and other audio helpers when `ENABLE_OPENMP=ON`.
SIMD builds benefit from contiguous waveform copy in `PCM::CopyNewWaveformData`.

Perf HUD (`?perf=1`) shows **Audio FFT/Loudness** timing via `audio_analysis_ms`.

## Files

| File | Role |
|------|------|
| `html/worklets/projectm-audio-processor.js` | Web Audio worklet; batches PCM to main thread |
| `projectM_emscripten.cpp` | Worklet/stream glue, `_projectm_pcm_add_float_wrapper` |
| `html/projectm-external-pcm.js` | MOD/FLAC postMessage bridge |
| `html/projectm-audio-source-router.js` | `AudioSourceRouter` — exclusive single-source policy, host-router registry, `playSong()` gate |
| `html/projectm-synthetic-audio.js` | Test signal generators |
| `html/projectm-context.js` | `ProjectMContext` — wires router, exposes `getAudioSourceStatus()` / `setAudioSource()` |
| `src/libprojectM/Audio/PCM.cpp` | Ring buffer, FFT, beat detection |
| `src/libprojectM/Audio/Loudness.cpp` | bass/mid/treb relative values |
| `tests/libprojectM/PCMAudioReactivityTest.cpp` | Automated PCM tests |
| `tests/web/projectm-audio-source-router.test.mjs` | Unit tests for `AudioSourceRouter` and the host-router registry |
| `tests/web/projectm-external-pcm.test.mjs` | Unit tests for origin allowlist, queue drop, stereo/mono |

## Related docs

- [`docs/EMSCRIPTEN.md`](EMSCRIPTEN.md) — external source parity, COOP/COEP
- [`docs/PERFORMANCE.md`](PERFORMANCE.md) — OpenMP audio benchmarks
- [`docs/PRESET_METADATA.md`](PRESET_METADATA.md) — `reactivity` metadata field
