# Embedding projectM in a host: the host kit

How an application that embeds projectM (an OBS source, a CLAP plugin, a VJ output, a player)
gets audio in, frames out and musical time. The decisions behind it, including which integration
lives where and under which license, are in [ADR 0003](adr/0003-host-integrations.md).

There are three pieces:

| Piece | Header | Library | What it does |
|---|---|---|---|
| Frame readback | `projectM-4/frame_readback.h` | libprojectM | Reads rendered frames into a ring of pixel-pack buffers behind fences, without stalling the frame |
| Host transport | `projectM-4/rhythm.h` (`projectm_set_rhythm_transport()`) | libprojectM | Locks the beat clock to the host's tempo and play head |
| Host kit | `projectM-4/host_kit.h` | `libprojectM::host-kit` (`-DENABLE_HOST_KIT=ON`) | Audio adapter (any rate and layout, resampled, lock-free), CPU frame output (RGBA/BGRA/NV12, newest frame to a consumer thread), transport bridge (audio thread to render thread) |

```cmake
find_package(projectM4 REQUIRED)
find_package(projectM4HostKit REQUIRED)
target_link_libraries(my-host PRIVATE libprojectM::host-kit libprojectM::projectM)
```

`integrations/host-kit-smoke/` is the smallest complete consumer of the installed packages, and
CI builds it after installing.

## Threads

Plugins live on threads the host owns. Each function has one thread it belongs on:

| Call | Thread | Blocks? | Allocates? |
|---|---|---|---|
| `projectm_host_audio_push_interleaved/planar()` | audio (one producer) | never | never |
| `projectm_host_transport_publish*()` | audio (one producer) | never | never |
| `projectm_host_transport_apply()` | render | never | never |
| `projectm_host_audio_feed()` / `_read()` | render (one consumer) | never | never |
| `projectm_host_output_submit()` / `_pump()` | render, context current | no, unless `wait` | only when the frame size changes |
| `projectm_host_output_take()` | one consumer (encoder, sender) | never | never |
| every `projectm_*` engine call | the thread whose GL context the instance uses | (as before) | (as before) |
| `*_create()` / `*_destroy()` | any, but not while another thread uses the object | | yes |

An instance does not care which thread it is on. It may be created, rendered and destroyed on a
thread that did not load the library, as long as its GL context is current there. Two instances
on two threads with two contexts render exactly what each renders alone.
`HostKitThreading.TwoHostsOnTwoThreadsRenderWhatTheyRenderAlone` runs two complete hosts at once
(instance, audio adapter, output and transport, all created and destroyed on the worker threads)
and compares every frame with serial runs.

## A plugin's frame, end to end

```c
/* Audio thread, every block. */
projectm_host_audio_push_planar(audio, (const void* const*) channels, PROJECTM_HOST_SAMPLE_FLOAT32, frames);
projectm_host_transport_publish(transport, tempo, song_pos_beats, bar_start, tsig_num, playing,
                                projectm_host_clock_seconds());

/* Render thread, every frame, with the instance's context current. */
projectm_host_transport_apply(transport, instance, projectm_host_clock_seconds());
projectm_host_audio_feed(audio, instance);
projectm_opengl_render_frame_fbo(instance, fbo);

/* Only for a CPU consumer (NDI, PipeWire, an encoder): */
projectm_host_output_submit(output, instance, fbo, width, height, frame_number);
projectm_host_output_pump(output, instance, false);

/* Consumer thread. */
projectm_host_frame frame = {.struct_size = sizeof(frame)};
if (projectm_host_output_take(output, &frame)) {
    send(frame.planes[0], frame.strides[0], frame.planes[1], frame.strides[1]);
}
```

An offline host (export, tests) passes its own time base: `publish(..., timestamp = t)` and
`apply(..., now = t)` with the frame time it gives `projectm_render_offline_frame()`, and
`projectm_host_audio_read()` to get the frame's audio instead of `feed()`.

## Audio in

`projectm_host_audio_create(input_rate, channels, output_rate)` takes 1 kHz to 768 kHz, 1 to 64
channels, float32 or int16, interleaved or planar. Channel 0 is left and channel 1 is right. The
rest are dropped, because the front pair comes first in WAVE, CLAP and OBS order. Mono goes to
both. The output rate defaults to `PROJECTM_HOST_ENGINE_SAMPLE_RATE` (44.1 kHz), which the
analysis is tuned for: FFT band edges and a 10 ms onset hop.

Between the threads sits a single-producer, single-consumer ring holding one second of resampled
audio. If the render thread stops feeding, the producer drops the newest audio once the ring is
full. It counts the drop in `projectm_host_audio_overflows()` and returns at once. It never waits.

The resampler (`src/host-kit/Resampler.*`) is a Kaiser-windowed sinc (beta 8.6) with 64 taps at
the lower rate, stretched by the ratio when downsampling. It has 512 phases with linear
interpolation between them and unity DC gain per phase. Equal rates pass straight through. Output
time 0 is input time 0, so there is no delay to compensate. The last half kernel (32 input
samples) waits for the input after it. Measured 2026-12 against an ideal 44.1 kHz sine:

| Input rate | 1 kHz SNR | 15 kHz SNR |
|---|---|---|
| 8 kHz | 122.7 dB | – |
| 22.05 kHz | 91.5 dB | – |
| 32 kHz | 137.3 dB | – |
| 48 kHz | 99.7 dB | 97.6 dB |
| 96 kHz | 102.6 dB | 97.1 dB |
| 192 kHz | 103.4 dB | 97.0 dB |

Content above 22.05 kHz is suppressed to −90 dB (23 kHz at 48 kHz in), −99 dB (30 kHz at 96 kHz)
and −108 dB (60 kHz at 192 kHz). `HostKitAudio.ResamplerReproducesASineFromEveryCommonRate` and
`ResamplerRejectsAliases` hold the floor at 85 dB and −80 dB.

## Frames out

A host that can use a texture renders into its own framebuffer with
`projectm_opengl_render_frame_fbo()` and shares that texture (OBS on GL, Spout, Syphon). It needs
nothing below.

A host that needs pixels uses the engine's readback ring. `projectm_readback_submit()` queues a
copy of the framebuffer into the next free slot and inserts a fence.
`projectm_readback_acquire()` returns the oldest frame once its fence has signalled. Frames come
out in submission order. The ring has 3 slots by default (1 to 8 with
`projectm_readback_set_depth()`). When every slot is busy, submit refuses the frame and counts it
(`dropped`) instead of waiting. Rows come bottom first as GL reads them, or top first with
`PROJECTM_READBACK_TOP_ROW_FIRST`. `PROJECTM_READBACK_WAIT` waits for the GPU, for shutdown and
offline export.

`projectm_host_output` wraps the ring for a consumer on another thread:

- `pump()` takes every finished frame, converts only the newest, and publishes it through a
  lock-free triple buffer.
- `take()` returns that frame if it is new. Its planes stay valid until the next `take()`.
- `replaced` counts frames the consumer never saw. `dropped_by_ring` counts frames the ring
  refused.

| Format | Planes | Notes |
|---|---|---|
| `PROJECTM_HOST_PIXEL_RGBA8` | 1, `width * 4` per row | As rendered, alpha included |
| `PROJECTM_HOST_PIXEL_BGRA8` | 1, `width * 4` per row | NDI, DirectShow, OBS async video |
| `PROJECTM_HOST_PIXEL_NV12` | Y, then interleaved CbCr at half resolution | BT.709, limited range (Y 16–235, C 16–240), on the gamma-encoded values. Odd sizes repeat the edge to even, and both strides are the width rounded up to even |

`projectm_host_convert_rgba()` is the same conversion for a host that reads pixels itself.

## Musical time

`projectm_set_rhythm_transport()` replaces the beat clock's audio lock with the host's play head.
The bridge calls it for you. These are the rules a host can rely on:

- Beat index and phase are `floor(beat_position)` and its fraction. Bars start at `bar_start`
  and are `beats_per_bar` long (1 to 32).
- A beat event fires once on the frame the position crosses an integer. Beat 0 fires when a
  count-in (negative position) reaches it. A position that wobbles back across a beat by less than
  a quarter beat does not fire it twice.
- A jump backwards, or more than a beat ahead of where the clock would be, moves the clock with no
  beat event. Scrubbing, loop points and locating do not trigger beat-locked preset switches.
- While stopped (`playing = 0`) the clock holds and no beats fire.
- Between calls the clock runs at `bpm` from the last position. The bridge extrapolates the
  published position to the render time, by at most one second, so a stalled audio thread does
  not run the clock away.
- Confidence reads 1 and the tempo hint is ignored while a transport is set. With `NULL` the
  audio-locked clock (or the hint) takes over from where the transport left it.
- Onsets, levels and sections are still analyzed from the audio. The output latency
  (`projectm_set_rhythm_latency()`) still delays what is reported.

`projectm_host_transport_publish_tempo()` is for hosts with a tempo and no play head (tap tempo,
track metadata). The clock free-runs at that tempo and locks its phase to the audio.
`publish_none()` hands everything back to the analysis.

## Tests

| Test | Needs | Covers |
|---|---|---|
| `RhythmAnalyzerTransport.*` (`projectM-unittest`) | – | the clock rules above |
| `FrameReadbackTest.*` (`projectM-unittest`) | GL | the ring matches a synchronous read, FIFO order, dropping, short info structs, the transport through the C API |
| `HostKitAudio.*`, `HostKitConvert.*` (`projectM-host-kit-test`) | – | resampler accuracy and aliasing, layouts and formats, overflow, two-thread ring |
| `HostKitGpuTest.*`, `HostKitThreading.*` (`projectM-host-kit-test`) | GL | output, NV12 planes, the bridge, feeding, two hosts on two threads |

Build with `-DENABLE_HOST_KIT=ON -DBUILD_TESTING=ON`. `ctest -R HostKit` runs the host-kit suite,
under `xvfb-run` when there is no display.
