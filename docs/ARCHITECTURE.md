# Architecture

## Constraints that shape the design

- The audio callback must never allocate, lock, log, touch the filesystem, run
  analysis, or wait for another thread.
- Decoding (MediaCodec) is blocking and runs on its own thread with a variable
  output rate.
- The analysis pipeline (Phase 3+) must never modify the samples sent to Oboe.
- The physical output rate may differ from the decoded source rate.
- Analysis-only operation means the playback path is a bypass.

## Components

```text
┌──────────────────────────── Kotlin ────────────────────────────┐
│ MainActivity / PlayerViewModel                                  │
│        │                                                        │
│   AudioController ──── AnalysisRepository (batched metrics)     │
│        │                     ▲                                  │
│        │                     │ poll every 100 ms                │
│   PcmDecoder thread ──────────┼──────────┐                      │
│   MediaExtractor → MediaCodec │          │                      │
│   → PcmConverter → Float32    │          │                      │
└───────────────┬───────────────┼──────────┼──────────────────────┘
                │ nativeWritePcm (batched)│ nativePollMetrics
┌───────────────▼───────────────┼──────────┼──────────────────────┐
│ Native (libclaritydsp.so)     │          │                      │
│  AudioEngine ── SPSC ring ──► render() ──┴──► DSPProcessor       │
│      │                         │             (gain + meters)    │
│      │                         ▼                                │
│      └──────────────────► OboeSink (Oboe) ──► device            │
└─────────────────────────────────────────────────────────────────┘
```

## Threads and ownership

| Thread | Owns | Rules |
|---|---|---|
| UI (main) | Compose state, transport intents | Never touches native buffers |
| Decoder (`ClarityPcmDecoder`) | `MediaExtractor`, `MediaCodec`, PCM conversion | Single producer of the ring; may block on a full ring |
| Oboe callback | `AudioEngine::render`, `DSPProcessor` | No allocation/locks/logging; single consumer |
| Metrics coroutine | `nativePollMetrics` | Atomics only, 10 Hz |
| Control (any) | `prepare/start/pause/stop/flush` | Serialised by `AudioEngine::controlMutex_`; never taken by `render` |

The ring buffer is strictly single-producer/single-consumer, so no lock is needed
between the decoder and the callback. Everything else that crosses a thread
boundary is either an atomic counter or a value captured before the callback
starts.

## Buffering

| Buffer | Size | Purpose |
|---|---|---|
| SPSC ring (floats) | `roundUpPow2(rate × 4.0 s × channels)` — 262144 frames (5.46 s) for 48 kHz stereo | Decoupled playback queue |
| Prefill | 150 ms of source audio | Playback starts only once the ring holds enough data |
| Stage | `(max(2048, burst×8) × 2 + 8)` frames | Resampler input, carries leftover frames across callbacks |
| Resampled scratch | `max(2048, burst×8)` frames | Resampler output / channel-map source |
| PCM chunk (Kotlin) | grows to the largest codec output buffer | Decode scratch, reused |

Memory for the playback path at 48 kHz stereo is roughly 1.6 MB, allocated once
in `prepare()`. Nothing grows during playback.

## Playback state machine

| From | Event | To |
|---|---|---|
| — | `prepare()` | `Idle` |
| `Idle` / `Paused` / `Completed` | `start()` / `resume()` | `Starting` → `Playing` |
| `Playing` | `pause()` | `Paused` |
| `Playing` | ring drained and end-of-stream signalled | `Completed` (set from the callback) |
| any | `stop()` | `Stopped` |
| any | sink open/start/pause failure, or stream disconnected | `Error` (+ error code) |
| `Stopped`/`Paused` | `shutdown()` | `Idle` |

`Completed` is decided inside `render()`: it requires end-of-stream, an empty
ring and no staged frames, so the last decoded block is always played.

## Underrun policy

`render()` never waits. If fewer frames are available than requested, the
remainder is left as silence, `underrunEvents` is incremented once per callback
and `underrunFrames` by the missing frame count. The end-of-stream case is
excluded so a normal file end does not report a spurious underrun.

## Seek protocol

1. `PcmDecoder.requestSeek(targetUs)` sets an atomic request; a blocked
   `writeWithBackpressure` loop exits at the next 2 ms tick.
2. The decoder thread calls `onSeekApplied`, which:
   - pauses the engine (Oboe `requestPause()` plus a bounded wait for the
     `Paused`/`Pausing` state, so no callback is in flight),
   - drops every queued frame (consumer-side drop: the producer index is
     never reset, so the single-producer invariant holds),
   - sets the position base to the target frame,
   - resumes only if playback was requested.
3. The decoder flushes `MediaCodec`, seeks the extractor to the closest sync
   sample and continues.

`AudioEngine::flush()` refuses to run while the engine is `Playing`; that is what
keeps the single-producer invariant intact.

## Rate conversion policy

The engine requests the source sample rate from Oboe and then compares
`stream->getSampleRate()` with it:

- equal → no conversion, samples go from the ring to the output untouched;
- different → `LinearResampler` converts with `step = sourceRate / outputRate`.

This is defensive: whether Oboe/AAudio resamples internally varies by platform
version and backend, and the engine must be correct either way. The UI reports
which case is active. See `docs/DSP_DESIGN.md` for the quality discussion.

## Channel mapping

The ring always stores the source layout (mono or stereo). If the sink
negotiates more channels (for example a mono file on a device that insists on a
stereo stream), `MapChannels` duplicates the mono channel or averages down to
mono. No widening, no decorrelation.

## Observability

All counters are atomics written by the callback and read by `metrics()`. Kotlin
polls once per 100 ms through a single JNI call that fills a 16-element
`double[]`; no per-sample JNI traffic exists. Diagnostics logging happens only
outside the callback (engine creation, control failures).

## Where the analysis pipeline attaches (Phase 3+)

The tap point is inside `render()`, immediately after frames are read from the
ring and before gain is applied:

```text
ring → [copy] → analysis SPSC ring → worker thread → analyzers → batched JNI
     → [original samples] → resample/map → gain → output
```

The copy is mandatory: analyzers must never write to the playback buffer. The
analysis ring drops frames when full and increments an overflow counter rather
than applying back-pressure to playback. That is Phase 3 work; it is not
implemented here, and no UI element pretends otherwise.

## Decisions and trade-offs

| Decision | Alternative considered | Why |
|---|---|---|
| SPSC ring with silence padding | Blocking queue | A blocked callback is an audible glitch; dropping/padding is not |
| `AudioSink` interface | Call Oboe directly from the engine | Keeps the engine host-testable without a device (`FakeSink`) |
| Consumer-side `flush()` precondition | Producer/consumer barrier protocol | Simpler and provably safe: the reset happens only when the consumer is paused |
| Linear resampler | Sinc/polyphase SRC | Small, allocation-free, adequate for rate mismatches; documented as a limitation |
| Rebuild engine on disconnect | Reuse the closed Oboe stream | Oboe streams cannot be reused after `onErrorAfterClose` |
| Batched metrics over JNI | Per-block callbacks | Avoids JNI churn and keeps the callback clean |
| Analyzers deferred | Stub analyzers now | Empty stubs invite fabricated UI values |
