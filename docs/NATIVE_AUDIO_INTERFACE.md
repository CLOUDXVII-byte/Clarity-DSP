# Native audio interface

Library: `libclaritydsp.so`  
Java class: `dev.clarity.dsp.audio.NativeAudioEngine`  
Registration: `JNI_OnLoad` → `RegisterNatives` (no name-mangled exports to keep in
sync). Errors are reported as integer codes, never as exceptions thrown from
native code.

## Function reference

| Function | Signature | Thread | Returns |
|---|---|---|---|
| `nativeCreate` | `(IID)J` — sampleRate, channels, ringBufferSeconds | control | handle `> 0`, or `-errorCode`, or `0` on allocation failure |
| `nativeDestroy` | `(J)V` | control | — (shuts down and frees) |
| `nativeStart` | `(J)I` | control | `0`, or error code |
| `nativePause` | `(J)I` | control | `0`, or error code |
| `nativeResume` | `(J)I` | control | `0`, or error code |
| `nativeFlush` | `(J)Z` | control, **paused/stopped only** | `true` if the queue was dropped |
| `nativeSetPositionFrames` | `(JJ)V` | control | — (sets the position base) |
| `nativeWritePcm` | `(J[FII)I` — samples, sampleOffset, frames | decoder thread | frames accepted (`< frames` ⇒ ring full) |
| `nativeSetGain` | `(JF)V` | any | — (clamped to 0…1) |
| `nativeSignalEndOfStream` | `(J)V` | decoder thread | — |
| `nativePollMetrics` | `(J[D)Z` | any | `true` if `out` was filled (length ≥ 16) |
| `nativeVersion` | `()Ljava/lang/String;` | any | e.g. `0.1.0-phase2` |

### `nativeCreate`

Opens the Oboe output stream at the requested source rate and channel count and
allocates every buffer. If the device refuses a mono stream, it retries with two
channels; the engine then duplicates the mono channel. The call is relatively
slow (device open) and must not run on the UI thread.

### `nativeWritePcm`

The only high-traffic entry point. It copies interleaved Float32 frames into the
SPSC ring under a short `GetPrimitiveArrayCritical` section; no Java callbacks
occur while the critical section is held. Callers must retry the unconsumed
remainder when the return value is smaller than `frames`.

Sample offset is in **samples**, not frames: `sampleOffset = frameOffset *
channels`.

### `nativeFlush`

Drops every queued frame, clears the staged frames and the resampler state. The
drop is consumer-side (the producer index is never reset), but the staged frames
belong to the callback thread, so the engine must be paused or stopped when the
call arrives. The function returns `false` when the engine is playing or a
callback is still in flight.

## Metric array layout

`nativePollMetrics` fills a `double[16]` in one call (10 Hz from Kotlin). Index
constants live in `clarity::MetricIndex` and are mirrored in
`NativeAudioEngine`/`EngineMetrics.from()`.

| Index | Field | Unit |
|---|---|---|
| 0 | `positionFrames` | source frames (base + consumed) |
| 1 | `renderedFrames` | frames written to the sink |
| 2 | `underrunEvents` | callbacks with a shortfall |
| 3 | `underrunFrames` | frames of silence inserted |
| 4 | `clippedSamples` | samples with &#124;x&#124; ≥ 1.0 |
| 5 | `queueFullEvents` | short `nativeWritePcm` calls |
| 6 | `queuedFrames` | frames buffered |
| 7 | `state` | `EngineState` ordinal |
| 8 | `outputSampleRate` | Hz actually delivered by the sink |
| 9 | `resamplingActive` | 0/1 |
| 10 | `outputChannels` | sink channel count |
| 11 | `errorCode` | `EngineError` ordinal |
| 12 | `blockPeak` | linear, last callback block |
| 13 | `sessionPeak` | linear, max since `nativeCreate` |
| 14 | `gain` | 0…1 |
| 15 | `endOfStream` | 0/1 |

## States

| Value | State | Meaning |
|---|---|---|
| 0 | `Idle` | prepared, not started |
| 1 | `Starting` | sink start requested |
| 2 | `Playing` | callback is rendering |
| 3 | `Paused` | sink paused; no audio rendered |
| 4 | `Completed` | end-of-stream reached and the ring fully drained |
| 5 | `Stopped` | stopped by the host |
| 6 | `Error` | see error code |

`Completed` is set from the audio callback, so it always follows the last audible
frame.

## Error codes

| Value | Error | Typical cause |
|---|---|---|
| 0 | `None` | — |
| 1 | `InvalidConfig` | sample rate outside 8–192 kHz, channels outside 1–2 |
| 2 | `SinkOpenFailed` | Oboe could not open a stream |
| 3 | `SinkStartFailed` | Oboe refused to start |
| 4 | `StreamDisconnected` | device/route change; stream closed by the platform |
| 5 | `NotPrepared` | control call before `nativeCreate` succeeded |
| 6 | `SinkPauseFailed` | Oboe refused to pause |

## Buffering contract

- Ring capacity: `roundUpPow2(rate × seconds × channels)` floats (default 4 s,
  i.e. 262144 frames at 48 kHz stereo).
- Prefill: playback emits silence until the ring holds 150 ms of audio (or
  end-of-stream is signalled). Prefill frames are not counted as underruns.
- The callback never blocks: a shortfall becomes silence plus an underrun count.
- Back-pressure is the producer's job: `nativeWritePcm` returns a short count and
  the decoder sleeps ~2 ms before retrying.
- Overflow of the analysis queue (Phase 3) will drop frames and increment a
  counter rather than stall playback.

## Seek / flush sequence

```text
1. nativePause(handle)                // wait for Paused
2. nativeFlush(handle)                // drops ring + resampler state
3. nativeSetPositionFrames(handle, f) // new position base
4. nativeResume(handle)               // only if playback was requested
```

Calling `nativeFlush` while playing returns `false` by design.

## Rate and channel contract

- The engine requests the source rate; the sink reports the rate it actually
  delivers. If they differ, the engine resamples with linear interpolation and
  sets `resamplingActive = 1`.
- The ring stores the source layout. Output channels may exceed source channels;
  mono is duplicated, stereo is averaged down if the sink insists on mono.
- Mid-stream format changes from the decoder are rejected with an error rather
  than silently reconfiguring the engine.

## Lifecycle example

```kotlin
val engine = NativeAudioEngine.create(44100, 2)      // opens Oboe, allocates ring
decoder.start(sink)                                  // fills the ring
engine.start()                                       // 0 == Playing
// ... decoder calls engine.writePcm(...) repeatedly ...
engine.setGain(0.8f)
engine.pause(); engine.flush(); engine.setPositionFrames(seekFrame); engine.resume()
engine.signalEndOfStream()                           // state becomes Completed when drained
engine.close()                                       // shutdown + free
```

## Constraints

- Nothing in the callback path allocates, locks, logs, reads files or waits for
  another thread. Verified by inspection of `AudioEngine::render`,
  `DSPProcessor::process`, `MapChannels` and `OboeSink::onAudioReady`.
- Control calls are serialised internally; `nativeWritePcm` must come from one
  thread only (the decoder).
- Handles are opaque pointers; using one after `nativeDestroy` is undefined
  behaviour. Kotlin guards this with a `closed` flag and stops the decoder before
  destroying the engine.
