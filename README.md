# Clarity DSP

**An experimental framework for understanding, measuring, and carefully processing digital audio signals.**

Clarity DSP is a standalone Android audio laboratory. v0.1 is deliberately an
analytical instrument, not an enhancement product: playback is bit-transparent
and no processing is applied to the signal beyond user-controlled playback gain.

> **Measure first. Understand the signal. Process only when justified.**

---

## Status

| Phase | Scope | State |
|---|---|---|
| 1 | Android project initialisation, native build | **Complete** |
| 2 | PCM decoding, Oboe playback, file selection, transport controls | **Complete** |
| 3 | Native buffer architecture, analysis thread separation | Partial (SPSC ring buffer exists; analysis tap is Phase 3 work) |
| 4 | RMS / spectral flux / envelope analyzers | Not started |
| 5 | Transient detection | Not started |
| 6 | Visualization | Placeholder screen, no fabricated data |
| 7 | Automated tests, real-device validation | Host + JVM tests done; **no device validation yet** |

Nothing in this repository claims to improve audio quality. The Analyzer screen
shows only measurements that are actually computed; every unbuilt module is
labelled as such.

## What Phase 1–2 delivers

- Complete Android Studio project (Kotlin + Jetpack Compose, AGP 8.7.3).
- Native C++17 engine built with CMake and linked against Google Oboe 1.9.3 via Prefab.
- Local audio selection through the Storage Access Framework (no storage permission).
- PCM decoding with `MediaExtractor` + `MediaCodec`, converted to interleaved Float32.
- Lock-free SPSC ring buffer between the decoder thread and the Oboe callback.
- Play / pause / seek / playback gain, position reporting, end-of-stream handling.
- Output-integrity instrumentation: peak, clipped samples, underruns, queue-full
  events, queued frames, negotiated output rate, resampling state.
- Documented native interface: [`docs/NATIVE_AUDIO_INTERFACE.md`](docs/NATIVE_AUDIO_INTERFACE.md).
- 40 automated tests (32 native, 8 JVM), all passing in this environment.

## Requirements

- Android Studio Koala (2024.1.1) or newer, or the command line toolchain below.
- JDK 17+ (the reference build used JDK 21).
- Android SDK Platform 35, Build-Tools 35.0.0.
- Android NDK 27.0.12077973.
- CMake 3.22.1 (installed through the SDK Manager).
- For the host test build only: a C++17 compiler and network access to fetch GoogleTest.

## Dependency versions

| Component | Version |
|---|---|
| Android Gradle Plugin | 8.7.3 |
| Gradle | 8.9 |
| Kotlin | 2.0.21 (with the Compose compiler plugin) |
| Compose BOM | 2024.09.00 |
| androidx.activity:activity-compose | 1.9.3 |
| androidx.lifecycle (viewmodel/runtime compose, ktx) | 2.8.7 |
| kotlinx-coroutines-android | 1.9.0 |
| Google Oboe | 1.9.3 (`com.google.oboe:oboe`, consumed as a Prefab package) |
| GoogleTest (host tests) | 1.15.0 |
| compileSdk / targetSdk | 35 |
| minSdk | 26 (Android 8.0) |
| NDK | 27.0.12077973 |
| CMake | 3.22.1 |
| ABI filters | arm64-v8a, armeabi-v7a, x86_64 |

**Why minSdk 26:** MediaCodec float output, reliable `KEY_PCM_ENCODING`
reporting and modern AAudio-backed Oboe paths are all dependable from API 26,
and Android 8.0+ covers the overwhelming majority of devices that can run a
low-latency analysis tool. It also avoids the legacy OpenSL-only behaviour that
complicates buffer sizing. Android 12 (API 31) is comfortably inside this range.

## Build

### Android Studio

1. Open the project root (`Clarity-DSP`) in Android Studio.
2. Let Gradle sync; install SDK Platform 35, Build-Tools 35.0.0, NDK 27.0.12077973
   and CMake 3.22.1 when prompted.
3. Run the `app` configuration on a device or emulator with API 26+.

### Command line

```bash
export ANDROID_HOME=$HOME/Android/Sdk
export JAVA_HOME=/path/to/jdk-17-or-newer

./gradlew assembleDebug          # APK + native libraries for all three ABIs
./gradlew testDebugUnitTest      # JVM unit tests (PCM conversion)
```

The debug APK is written to `app/build/outputs/apk/debug/app-debug.apk` and
contains `libclaritydsp.so`, `liboboe.so` and `libc++_shared.so` for each ABI.

### Native tests on the host

The platform-independent core (ring buffer, resampler, DSP stage, engine) builds
without Android:

```bash
cmake -S . -B host-build -DCMAKE_BUILD_TYPE=Debug
cmake --build host-build -j
ctest --test-dir host-build --output-on-failure
```

GoogleTest is fetched from GitHub on the first configure.

## Project layout

```text
Clarity-DSP/
├── app/
│   ├── build.gradle.kts
│   └── src/
│       ├── main/
│       │   ├── AndroidManifest.xml
│       │   ├── java/dev/clarity/dsp/
│       │   │   ├── MainActivity.kt
│       │   │   ├── PlayerViewModel.kt
│       │   │   ├── AudioController.kt
│       │   │   ├── AudioFileManager.kt
│       │   │   ├── AnalysisRepository.kt
│       │   │   ├── audio/{NativeAudioEngine,PcmDecoder,PcmConverter}.kt
│       │   │   └── ui/{ClarityTheme,Components,PlayerScreen,AnalyzerScreen,SettingsScreen}.kt
│       │   └── cpp/
│       │       ├── CMakeLists.txt
│       │       ├── engine/{AudioEngine,DSPProcessor,OboeSink,AudioSink,AudioBuffer,EngineConfig,LinearResampler}
│       │       ├── threading/SpscRingBuffer.h
│       │       └── jni/NativeBridge.cpp
│       └── test/java/dev/clarity/dsp/audio/PcmConverterTest.kt
├── native-tests/
│   ├── test_ring_buffer.cpp
│   ├── test_resampler.cpp
│   ├── test_dsp_processor.cpp
│   └── test_audio_engine.cpp
├── docs/{ARCHITECTURE,DSP_DESIGN,TESTING,NATIVE_AUDIO_INTERFACE}.md
├── CMakeLists.txt          # host build of the core + tests
└── gradle/libs.versions.toml
```

### Deliberate deviation from the proposed tree

`app/src/main/cpp/analysis/` and the analyzer test files are **not** created yet.
Shipping empty analyzer classes or stub `test_rms.cpp` files would suggest
functionality that does not exist, and the Phase 4 interfaces are better designed
against real requirements than guessed now. The analysis directory is created in
Phase 3/4 together with the first real analyzer. Everything else follows the
proposed layout, with Kotlin files placed under `dev/clarity/dsp`.

## How playback works (short version)

```text
MediaExtractor -> MediaCodec -> Float32 conversion (Kotlin)
      -> nativeWritePcm (batched JNI) -> SPSC ring buffer (native)
      -> Oboe callback: ring -> [linear resample if needed] -> channel map
         -> gain + peak/clip metering -> device
```

The callback never allocates, locks, logs, touches the filesystem or waits for
the decoder. A starved ring is padded with silence and counted as an underrun.
Details: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## Test results

Environment: Debian 13 x86_64 container, GCC 14.2, CMake 4.5.2 (host), JDK 21,
NDK 27.0.12077973, Gradle 8.9, Oboe 1.9.3.

| Suite | Tests | Result |
|---|---|---|
| `test_ring_buffer` (SPSC correctness, wrap-around, concurrent producer/consumer) | 7 | pass |
| `test_resampler` (identity, DC, ratio, chunk continuity) | 5 | pass |
| `test_dsp_processor` (bit-transparency, gain, clipping, peak tracking) | 6 | pass |
| `test_audio_engine` (prefill, underrun, queue-full, resample, channel map, EOS, pause, flush, disconnect) | 14 | pass |
| `PcmConverterTest` (8/16/24/32-bit/float conversion) | 8 | pass |
| `./gradlew assembleDebug` | — | pass, 3 ABIs, no compiler warnings |

**No on-device or emulator validation has been performed.** The build host has no
KVM, so no audio callback ever ran on real hardware in this environment. The
performance targets (no underruns, CPU, battery) are therefore **unverified**;
see [`docs/TESTING.md`](docs/TESTING.md) for the device checklist that still has
to be executed.

## Known limitations

1. **Not device-tested.** Compilation, linkage and host/JVM logic are verified;
   real-time behaviour on a phone is not.
2. **Linear resampling only.** Used exclusively when the device negotiates a rate
   different from the source (for example 44.1 kHz material on a 48 kHz stream).
   Linear interpolation rolls off high frequencies and aliases slightly. It never
   runs when the rates match, so the common path stays bit-exact.
3. **Pause is immediate.** There is no fade-out/fade-in ramp, so pausing or
   seeking mid-signal can produce a click. Deliberate for v0.1: no processing is
   added before measurement is trustworthy.
4. **Seek relies on `MediaCodec.flush()`.** Codec-specific data is not
   re-submitted after a flush. This is the common approach for audio decoders but
   is unverified across all OEM codecs.
5. **Fixed output format per file.** If a decoder reports a different sample rate
   or channel count mid-stream, the session is stopped with an explanatory error
   instead of silently reconfiguring.
6. **Mono and stereo only.** No multichannel downmix.
7. **Position is source-frame based.** It counts frames pulled from the ring and
   ignores output latency (buffer plus device), so it can lead the audible
   position by a few tens of milliseconds.
8. **Ring capacity rounds up to a power of two.** A 4.0 s request at 48 kHz
   stereo becomes 5.46 s (262144 frames).
9. **Analysis pipeline absent.** No RMS, spectral flux, envelope or transient
   values are produced in v0.1; the Analyzer screen states this explicitly.
10. **No file browsing UI.** One file at a time through the SAF picker.

## Non-goals for v0.1

No AI enhancement, stereo widening, transient boosting, loudness normalisation,
harmonic enhancement, neural separation, system-wide capture, or analogue-DAC
claims. None of these may compromise the measurement framework.

## Further documentation

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — threads, ownership, state machine, decisions.
- [`docs/DSP_DESIGN.md`](docs/DSP_DESIGN.md) — formats, bit-transparency, metering definitions, planned analyzers.
- [`docs/TESTING.md`](docs/TESTING.md) — test inventory, results, device checklist.
- [`docs/NATIVE_AUDIO_INTERFACE.md`](docs/NATIVE_AUDIO_INTERFACE.md) — the JNI contract.
