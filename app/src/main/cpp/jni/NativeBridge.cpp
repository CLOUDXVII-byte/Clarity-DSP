#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>

#include "engine/AudioEngine.h"
#include "engine/EngineConfig.h"
#include "engine/OboeSink.h"

namespace {

constexpr const char* kLogTag = "ClarityDSP";
constexpr const char* kEngineClass = "dev/clarity/dsp/audio/NativeAudioEngine";

struct NativeEngine {
  std::unique_ptr<clarity::AudioEngine> engine;
};

clarity::AudioEngine* ToEngine(jlong handle) {
  auto* native = reinterpret_cast<NativeEngine*>(handle);
  return native != nullptr ? native->engine.get() : nullptr;
}

void LogError(const char* operation, int32_t code) {
  __android_log_print(ANDROID_LOG_ERROR, kLogTag, "%s failed (error code %d)", operation, code);
}

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL NativeCreate(JNIEnv* /*env*/, jclass /*clazz*/, jint sampleRate,
                                    jint channels, jdouble ringSeconds) {
  clarity::EngineConfig config;
  config.sourceSampleRate = sampleRate;
  config.sourceChannels = channels;
  if (ringSeconds > 0.0) {
    config.ringBufferSeconds = ringSeconds;
  }

  auto* native = new (std::nothrow) NativeEngine();
  if (native == nullptr) {
    return 0;
  }
  native->engine = std::make_unique<clarity::AudioEngine>(std::make_unique<clarity::OboeSink>(),
                                                          config);
  if (!native->engine->prepare()) {
    const int32_t error = native->engine->metrics().errorCode;
    LogError("prepare", error);
    delete native;
    return error > 0 ? -static_cast<jlong>(error) : -1;
  }
  __android_log_print(ANDROID_LOG_INFO, kLogTag, "engine created: source %d Hz, %d ch", sampleRate,
                      channels);
  return reinterpret_cast<jlong>(native);
}

JNIEXPORT void JNICALL NativeDestroy(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
  auto* native = reinterpret_cast<NativeEngine*>(handle);
  if (native == nullptr) {
    return;
  }
  native->engine->shutdown();
  delete native;
  __android_log_print(ANDROID_LOG_INFO, kLogTag, "engine destroyed");
}

JNIEXPORT jint JNICALL NativeStart(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine == nullptr || !engine->start()) {
    const int32_t error = engine != nullptr ? engine->metrics().errorCode : 0;
    LogError("start", error);
    return error > 0 ? error : 1;
  }
  return 0;
}

JNIEXPORT jint JNICALL NativePause(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine == nullptr || !engine->pause()) {
    const int32_t error = engine != nullptr ? engine->metrics().errorCode : 0;
    LogError("pause", error);
    return error > 0 ? error : 1;
  }
  return 0;
}

JNIEXPORT jint JNICALL NativeResume(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine == nullptr || !engine->resume()) {
    const int32_t error = engine != nullptr ? engine->metrics().errorCode : 0;
    LogError("resume", error);
    return error > 0 ? error : 1;
  }
  return 0;
}

JNIEXPORT jboolean JNICALL NativeFlush(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine == nullptr) {
    return JNI_FALSE;
  }
  return engine->flush() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL NativeSetPositionFrames(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle,
                                              jlong sourceFrames) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine != nullptr) {
    engine->setPositionBase(sourceFrames);
  }
}

// Batched transfer: one JNI call per decoded chunk, never per sample.
JNIEXPORT jint JNICALL NativeWritePcm(JNIEnv* env, jclass /*clazz*/, jlong handle,
                                      jfloatArray data, jint sampleOffset, jint frames) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine == nullptr || data == nullptr || frames <= 0 || sampleOffset < 0) {
    return 0;
  }
  const jsize length = env->GetArrayLength(data);
  const int32_t channels = engine->config().sourceChannels;
  const jsize availableSamples = length - sampleOffset;
  if (availableSamples <= 0) {
    return 0;
  }
  const jint requestedFrames = std::min<jint>(frames, availableSamples / channels);
  if (requestedFrames <= 0) {
    return 0;
  }

  auto* samples = static_cast<jfloat*>(env->GetPrimitiveArrayCritical(data, nullptr));
  if (samples == nullptr) {
    return 0;
  }
  const int32_t accepted = engine->write(samples + sampleOffset, requestedFrames);
  env->ReleasePrimitiveArrayCritical(data, samples, JNI_ABORT);
  return accepted;
}

JNIEXPORT void JNICALL NativeSetGain(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle, jfloat gain) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine != nullptr) {
    engine->setGain(gain);
  }
}

JNIEXPORT void JNICALL NativeSignalEndOfStream(JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine != nullptr) {
    engine->signalEndOfStream();
  }
}

// One batched poll per UI tick. Layout matches clarity::MetricIndex.
JNIEXPORT jboolean JNICALL NativePollMetrics(JNIEnv* env, jclass /*clazz*/, jlong handle,
                                             jdoubleArray out) {
  clarity::AudioEngine* engine = ToEngine(handle);
  if (engine == nullptr || out == nullptr || env->GetArrayLength(out) < clarity::kMetricCount) {
    return JNI_FALSE;
  }
  const clarity::EngineMetrics metrics = engine->metrics();
  const double values[clarity::kMetricCount] = {
      static_cast<double>(metrics.positionFrames),
      static_cast<double>(metrics.renderedFrames),
      static_cast<double>(metrics.underrunEvents),
      static_cast<double>(metrics.underrunFrames),
      static_cast<double>(metrics.clippedSamples),
      static_cast<double>(metrics.queueFullEvents),
      static_cast<double>(metrics.queuedFrames),
      static_cast<double>(metrics.state),
      static_cast<double>(metrics.outputSampleRate),
      static_cast<double>(metrics.resamplingActive),
      static_cast<double>(metrics.outputChannels),
      static_cast<double>(metrics.errorCode),
      metrics.blockPeak,
      metrics.sessionPeak,
      metrics.gain,
      static_cast<double>(metrics.endOfStream),
  };
  env->SetDoubleArrayRegion(out, 0, clarity::kMetricCount, values);
  return JNI_TRUE;
}

JNIEXPORT jstring JNICALL NativeVersion(JNIEnv* env, jclass /*clazz*/) {
  return env->NewStringUTF("0.1.0-phase2");
}

}  // extern "C"

JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void* /*reserved*/) {
  JNIEnv* env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK || env == nullptr) {
    return JNI_ERR;
  }
  jclass engineClass = env->FindClass(kEngineClass);
  if (engineClass == nullptr) {
    return JNI_ERR;
  }
  const JNINativeMethod methods[] = {
      {"nativeCreate", "(IID)J", reinterpret_cast<void*>(NativeCreate)},
      {"nativeDestroy", "(J)V", reinterpret_cast<void*>(NativeDestroy)},
      {"nativeStart", "(J)I", reinterpret_cast<void*>(NativeStart)},
      {"nativePause", "(J)I", reinterpret_cast<void*>(NativePause)},
      {"nativeResume", "(J)I", reinterpret_cast<void*>(NativeResume)},
      {"nativeFlush", "(J)Z", reinterpret_cast<void*>(NativeFlush)},
      {"nativeSetPositionFrames", "(JJ)V", reinterpret_cast<void*>(NativeSetPositionFrames)},
      {"nativeWritePcm", "(J[FII)I", reinterpret_cast<void*>(NativeWritePcm)},
      {"nativeSetGain", "(JF)V", reinterpret_cast<void*>(NativeSetGain)},
      {"nativeSignalEndOfStream", "(J)V", reinterpret_cast<void*>(NativeSignalEndOfStream)},
      {"nativePollMetrics", "(J[D)Z", reinterpret_cast<void*>(NativePollMetrics)},
      {"nativeVersion", "()Ljava/lang/String;", reinterpret_cast<void*>(NativeVersion)},
  };
  const jint count = static_cast<jint>(sizeof(methods) / sizeof(methods[0]));
  if (env->RegisterNatives(engineClass, methods, count) != JNI_OK) {
    return JNI_ERR;
  }
  return JNI_VERSION_1_6;
}
