#ifndef CLARITY_AUDIO_ENGINE_H
#define CLARITY_AUDIO_ENGINE_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

#include "engine/AudioBuffer.h"
#include "engine/AudioSink.h"
#include "engine/DSPProcessor.h"
#include "engine/EngineConfig.h"
#include "engine/LinearResampler.h"
#include "threading/SpscRingBuffer.h"

namespace clarity {

// Playback engine: a lock-free SPSC ring fed by the decoder thread and drained by
// the audio callback.
//
// Threading contract
//   - write()           : decoder thread only (single producer)
//   - render()          : audio callback thread only (single consumer)
//   - start/pause/...   : control thread(s), serialised by controlMutex_
//   - metrics()         : any thread, atomics only
//
// render() performs no allocation, no locking, no logging, no file access and
// never waits for the decoder: a starved ring is filled with silence and counted
// as an underrun.
class AudioEngine {
 public:
  AudioEngine(std::unique_ptr<AudioSink> sink, const EngineConfig& config);
  ~AudioEngine();

  AudioEngine(const AudioEngine&) = delete;
  AudioEngine& operator=(const AudioEngine&) = delete;

  // Opens the sink and allocates every buffer. Control thread.
  bool prepare();

  bool start();   // arm + start the sink; also resumes from Paused
  bool pause();
  bool resume();
  void stop();
  void shutdown();

  // Drops queued audio. Requires playback to be paused or stopped: the caller
  // must not call this while the sink is running.
  bool flush();

  // Position reporting base, set after a seek: position = base + consumed.
  void setPositionBase(int64_t sourceFrames);

  // Decoder thread. Returns the number of frames accepted; a short count means
  // the ring was full and the producer must retry.
  int32_t write(const float* interleaved, int32_t frames);

  void signalEndOfStream();
  void setGain(float gain);

  EngineMetrics metrics() const;
  const EngineConfig& config() const { return config_; }
  int32_t outputChannels() const { return outputChannels_; }
  bool resampling() const { return resampling_; }
  int32_t queuedFrames() const;
  bool prepared() const { return prepared_; }

 private:
  static void RenderTrampoline(void* context, float* output, int32_t frames);
  void render(float* output, int32_t frames) noexcept;
  void setState(EngineState state) noexcept;
  void setError(EngineError error) noexcept;
  int32_t stageTargetFrames(int32_t outputFrames) const;

  std::unique_ptr<AudioSink> sink_;
  EngineConfig config_;
  // Written once by prepare() on the control thread, read by the decoder and the
  // audio callback; atomics keep the hand-off well defined.
  std::atomic<int32_t> outputChannels_{0};
  std::atomic<double> resampleStep_{1.0};
  std::atomic<bool> resampling_{false};
  std::atomic<bool> prepared_{false};
  std::atomic<int32_t> prefillFrames_{0};

  SpscRingBuffer<float> ring_;
  AudioBuffer stage_;
  AudioBuffer resampled_;
  DSPProcessor processor_;
  LinearResampler resampler_;

  std::atomic<int32_t> state_{static_cast<int32_t>(EngineState::Idle)};
  std::atomic<int32_t> error_{static_cast<int32_t>(EngineError::None)};
  std::atomic<bool> rendering_{false};
  std::atomic<bool> armed_{false};
  std::atomic<bool> endOfStream_{false};
  std::atomic<int64_t> positionBaseFrames_{0};
  std::atomic<int64_t> consumedSinceBase_{0};
  std::atomic<int64_t> renderedFrames_{0};
  std::atomic<int64_t> underrunEvents_{0};
  std::atomic<int64_t> underrunFrames_{0};
  std::atomic<int64_t> queueFullEvents_{0};
  int32_t stageFrames_ = 0;  // audio callback thread only
  mutable std::mutex controlMutex_;
};

}  // namespace clarity

#endif  // CLARITY_AUDIO_ENGINE_H
