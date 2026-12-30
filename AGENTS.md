# Repository notes for agents

## Build and test commands

```bash
# Android app (needs ANDROID_HOME + JDK 17+; NDK 27.0.12077973, CMake 3.22.1)
./gradlew assembleDebug
./gradlew testDebugUnitTest

# Native core tests on the host (fetches GoogleTest 1.15.0 on first configure)
cmake -S . -B host-build -DCMAKE_BUILD_TYPE=Debug
cmake --build host-build -j
ctest --test-dir host-build --output-on-failure
```

## Layout facts

- Two CMake projects: root `CMakeLists.txt` = host build of the platform-independent
  core plus tests; `app/src/main/cpp/CMakeLists.txt` = Android shared library
  (`libclaritydsp.so`) using Oboe through Prefab (`find_package(oboe CONFIG REQUIRED)`).
- `AudioEngine` is platform independent and takes an `AudioSink`. `OboeSink` is the
  only Android-specific sink; `native-tests/test_audio_engine.cpp` has a `FakeSink`.
- Real-time rules: nothing in `AudioEngine::render` / `DSPProcessor::process` may
  allocate, lock, log, or block. Counters are atomics read by `metrics()`.
- `flush()` requires playback to be paused or stopped (single-producer ring reset).
- Metric array layout is defined by `clarity::MetricIndex` and mirrored in
  `NativeAudioEngine.kt` / `EngineMetrics.from()`; keep both in sync.
- JNI uses `RegisterNatives` in `JNI_OnLoad`; method names live in
  `app/src/main/cpp/jni/NativeBridge.cpp`.

## Current phase

Phase 1–2 complete (project, native build, Oboe playback, PCM decode, transport).
Phase 3–7 (analysis pipeline, transient detection, visualization, device
validation) are not implemented. Do not add placeholder measurements to the UI.
