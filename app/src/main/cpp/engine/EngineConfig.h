#ifndef CLARITY_ENGINE_CONFIG_H
#define CLARITY_ENGINE_CONFIG_H

#include <cstddef>
#include <cstdint>

namespace clarity {

constexpr int32_t kMinSampleRate = 8000;
constexpr int32_t kMaxSampleRate = 192000;
constexpr int32_t kMaxChannels = 2;

enum class EngineState : int32_t {
  Idle = 0,
  Starting = 1,
  Playing = 2,
  Paused = 3,
  Completed = 4,
  Stopped = 5,
  Error = 6,
};

enum class EngineError : int32_t {
  None = 0,
  InvalidConfig = 1,
  SinkOpenFailed = 2,
  SinkStartFailed = 3,
  StreamDisconnected = 4,
  NotPrepared = 5,
  SinkPauseFailed = 6,
};

struct EngineConfig {
  int32_t sourceSampleRate = 48000;
  int32_t sourceChannels = 2;
  int32_t outputChannels = 0;  // 0 mirrors sourceChannels
  double ringBufferSeconds = 4.0;
  double prefillSeconds = 0.15;
};

// Index layout of the single double[] batch that crosses JNI once per poll.
// Kotlin mirrors this in NativeAudioEngine.MetricIndex.
enum class MetricIndex : int32_t {
  PositionFrames = 0,
  RenderedFrames = 1,
  UnderrunEvents = 2,
  UnderrunFrames = 3,
  ClippedSamples = 4,
  QueueFullEvents = 5,
  QueuedFrames = 6,
  State = 7,
  OutputSampleRate = 8,
  ResamplingActive = 9,
  OutputChannels = 10,
  ErrorCode = 11,
  BlockPeak = 12,
  SessionPeak = 13,
  Gain = 14,
  EndOfStream = 15,
  Count = 16,
};

constexpr int32_t kMetricCount = static_cast<int32_t>(MetricIndex::Count);

struct EngineMetrics {
  int64_t positionFrames = 0;
  int64_t renderedFrames = 0;
  int64_t underrunEvents = 0;
  int64_t underrunFrames = 0;
  int64_t clippedSamples = 0;
  int64_t queueFullEvents = 0;
  int32_t queuedFrames = 0;
  int32_t state = 0;
  int32_t outputSampleRate = 0;
  int32_t resamplingActive = 0;
  int32_t outputChannels = 0;
  int32_t errorCode = 0;
  double blockPeak = 0.0;
  double sessionPeak = 0.0;
  double gain = 1.0;
  int32_t endOfStream = 0;
};

// Ring capacity in interleaved floats. Rounded up by SpscRingBuffer.
inline size_t ComputeRingCapacityFloats(const EngineConfig& config) {
  const double frames = static_cast<double>(config.sourceSampleRate) * config.ringBufferSeconds;
  const double floats = frames * static_cast<double>(config.sourceChannels);
  if (floats < 1024.0) {
    return 1024;
  }
  return static_cast<size_t>(floats);
}

}  // namespace clarity

#endif  // CLARITY_ENGINE_CONFIG_H
