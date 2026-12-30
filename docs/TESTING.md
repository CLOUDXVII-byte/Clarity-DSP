# Testing

## Strategy

Three layers, each chosen because it can actually run without a phone:

1. **Native unit/integration tests (host).** The engine is platform independent:
   it talks to an `AudioSink`, not to Oboe. `FakeSink` is a real implementation of
   that interface (no mocking framework, no stubbed internals), so the tests drive
   the same `render()` code path that Oboe drives on a device, synchronously and
   deterministically.
2. **JVM unit tests.** PCM conversion is pure Kotlin (`PcmConverter`), so the most
   error-prone part of the decode path is covered without an emulator.
3. **Build verification.** `./gradlew assembleDebug` compiles and links
   `libclaritydsp.so` against Oboe for arm64-v8a, armeabi-v7a and x86_64, which
   proves the JNI signatures, CMake configuration and Prefab consumption.

What is *not* covered here is anything that needs real hardware: actual callback
timing, underruns on a device, thermal behaviour, OEM codec quirks. See the
device checklist at the end; it has **not** been executed.

## Running the tests

```bash
# Native (fetches GoogleTest 1.15.0 on first configure)
cmake -S . -B host-build -DCMAKE_BUILD_TYPE=Debug
cmake --build host-build -j
ctest --test-dir host-build --output-on-failure

# JVM
./gradlew testDebugUnitTest
# report: app/build/reports/tests/testDebugUnitTest/index.html
```

## Native test inventory

### `test_ring_buffer.cpp` — SPSC ring buffer (7 tests)

| Test | Verifies |
|---|---|
| `RoundsCapacityUpToPowerOfTwo` | Capacity rounding and initial occupancy |
| `WriteReadPreservesOrder` | FIFO ordering of a basic transfer |
| `WriteIsTruncatedWhenFull` | Short write instead of overwrite when full |
| `WrapsAroundWithoutLosingData` | Index wrap-around over 100 iterations |
| `DiscardAllDropsQueuedElements` | Consumer-side drop keeps the producer invariant |
| `ResetEmptiesBothIndices` | Quiescent reset |
| `ConcurrentProducerConsumerTransfersEveryValueInOrder` | 500 000 values across two real threads, no loss, no reordering |

### `test_resampler.cpp` — linear resampler (5 tests)

| Test | Verifies |
|---|---|
| `IdentityWhenStepIsOne` | Bit-exact pass-through at ratio 1.0 |
| `PreservesDcLevelWhenDownsampling` | DC levels (per channel) survive 48 → 44.1 kHz |
| `ProducesExpectedFrameCountForKnownRatio` | 48 000 input frames yield ≈ 44 100 output frames |
| `ChunkedProcessingMatchesSingleCall` | No discontinuity at chunk boundaries (sample-by-sample equality) |
| `ResetClearsState` | State reset for a new session |

### `test_dsp_processor.cpp` — playback stage and meters (6 tests)

| Test | Verifies |
|---|---|
| `UnityGainIsBitTransparent` | `memcmp` equality at unity gain |
| `AppliesGain` | Gain scaling |
| `ClampsGain` | Gain clamped to [0, 1] |
| `CountsClippedSamples` | Samples at or above full scale are counted |
| `TracksSessionPeakAcrossBlocks` | Session peak is monotonic, block peak is per block |
| `SilenceProducesZeroMeters` | Silence produces exact zeros, no false clipping |

### `test_audio_engine.cpp` — engine behaviour (14 tests)

| Test | Verifies |
|---|---|
| `PrepareOpensSinkAndStartsPlaying` | Sink is opened at the source rate/channels; state becomes Playing |
| `RejectsInvalidConfiguration` | Sample rate below the minimum is rejected with `InvalidConfig` |
| `PlaybackIsBitTransparentAtUnityGain` | End-to-end sample equality through ring and callback |
| `PrefillHoldsSilenceWithoutCountingUnderruns` | Prefill emits silence and does not count underruns |
| `StarvedRingIsPaddedAndCounted` | Empty ring → silence plus one underrun event |
| `FullQueueReportsShortWriteAndPlaybackContinues` | Short write when full, playback unaffected |
| `ResamplesWhenTheDeviceRateDiffers` | Device at 44.1 kHz, source 48 kHz: DC preserved, no underruns, counters correct |
| `MapsMonoSourceToStereoDevice` | Mono duplicated into both channels |
| `ReachesCompletedAfterEndOfStream` | `Completed` only after the last block has been played |
| `PauseSilencesOutputAndResumeRestoresIt` | Paused output is silent; resume continues from the same position |
| `FlushOnlyWorksWhilePausedAndDropsQueuedAudio` | Flush is refused while playing; drops the queue and rebases position |
| `PositionBaseIsAddedToConsumedFrames` | Seek position reporting |
| `ReportsDisconnectedStreamAsError` | Stream disconnection surfaces as `Error` + `StreamDisconnected` |
| `ShutdownReturnsToIdleAndRejectsWrites` | Shutdown returns to `Idle` and further writes are rejected |

## JVM test inventory

`app/src/test/java/dev/clarity/dsp/audio/PcmConverterTest.kt` (8 tests):

| Test | Verifies |
|---|---|
| `frame count accounts for encoding and channels` | Frame arithmetic for 8/16/24/float and channel counts |
| `rejects unknown encodings` | Unknown `AudioFormat` encodings fail loudly |
| `converts 16 bit PCM to normalised floats` | Full scale and −0.5 scaling |
| `converts 24 bit packed PCM with sign extension` | +1.0, −1.0, 0.0, +0.5 with three-byte packing |
| `passes float PCM through unchanged` | Float path is exact |
| `converts 8 bit unsigned PCM around the 128 bias` | Unsigned bias removal |
| `converts 32 bit integer PCM` | Int32 normalisation |
| `honours the readable region of the source buffer` | Position/limit respected (MediaCodec offsets) |

## Results

Environment: Debian 13 x86_64 container, GCC 14.2, CMake 4.5.2 (host), JDK
21.0.13, Gradle 8.9, AGP 8.7.3, NDK 27.0.12077973, Oboe 1.9.3, GoogleTest 1.15.0.

```text
1/4 Test #1: test_ring_buffer ...... Passed   0.01 sec   (7 tests)
2/4 Test #2: test_resampler ........ Passed   0.00 sec   (5 tests)
3/4 Test #3: test_dsp_processor .... Passed   0.00 sec   (6 tests)
4/4 Test #4: test_audio_engine ..... Passed   0.01 sec   (14 tests)
100% tests passed, 0 tests failed out of 4

PcmConverterTest: tests="8" failures="0" errors="0" skipped="0"
./gradlew assembleDebug: BUILD SUCCESSFUL (libclaritydsp.so, liboboe.so, libc++_shared.so
                         for arm64-v8a, armeabi-v7a, x86_64)
```

Total: 40 automated tests, 40 passing. No compiler warnings in the native or
Kotlin builds.

Two tests failed on the first run and were fixed as test defects, not by changing
engine behaviour: one asserted on sample 0 of a ramp that starts at 0.0, and one
requested 4800 frames from a ring sized for 4096.

## Not covered / known gaps

- **No device or emulator run.** The build host has no KVM, so no Oboe callback
  ever executed on hardware here. Performance targets are unverified.
- `OboeSink` itself (open/pause/stop/state waits, `onErrorAfterClose`) is only
  compile-verified.
- `PcmDecoder` (MediaExtractor/MediaCodec loop, seek via `MediaCodec.flush()`)
  is only compile-verified.
- Compose UI has no UI tests.
- No performance benchmarks (CPU, memory, battery).

## Device checklist (Phase 7, not yet executed)

1. Open a 44.1 kHz stereo MP3/AAC/FLAC and confirm the output-rate row in
   Settings; play for 10 minutes and confirm `underrunEvents` stays at 0.
2. Repeat with a 48 kHz file and with a 96 kHz file.
3. Seek repeatedly during playback; confirm no crash, no stuck state, and that
   position tracking stays consistent.
4. Pause for several minutes, resume; confirm the ring does not overflow the
   counter unexpectedly and playback restarts cleanly.
5. Disconnect/reconnect a Bluetooth headset during playback; confirm the
   disconnect is reported and the one automatic rebuild recovers playback at the
   same position.
6. Play a full-scale 0 dBFS file and confirm `clippedSamples` increments.
7. Play a silent file and confirm `sessionPeak` is exactly 0 and no transients
   are reported.
8. Background the app during playback, return, and confirm state consistency.
9. Measure CPU with `adb shell top` and battery drain over 30 minutes.
10. Verify with a mono file that output channels report 2 (or 1) and audio is
    centred.
