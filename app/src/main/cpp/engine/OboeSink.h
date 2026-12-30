#ifndef CLARITY_OBOE_SINK_H
#define CLARITY_OBOE_SINK_H

#include <oboe/Oboe.h>

#include <atomic>
#include <cstdint>
#include <memory>

#include "engine/AudioSink.h"

namespace clarity {

// Oboe output backend. Every Oboe call happens on a control thread; the data
// callback only forwards to the engine's render function.
class OboeSink : public AudioSink,
                 public oboe::AudioStreamDataCallback,
                 public oboe::AudioStreamErrorCallback {
 public:
  OboeSink() = default;
  ~OboeSink() override;

  OboeSink(const OboeSink&) = delete;
  OboeSink& operator=(const OboeSink&) = delete;

  bool open(const SinkConfig& config) override;
  void close() override;
  bool start() override;
  bool pause() override;
  bool stop() override;

  int32_t sampleRate() const override;
  int32_t channels() const override;
  int32_t framesPerBurst() const override;
  void setRenderCallback(RenderCallback callback, void* context) override;
  bool streamDisconnected() const override;

  // Audio callback thread: no allocation, no locking, no logging.
  oboe::DataCallbackResult onAudioReady(oboe::AudioStream* stream, void* audioData,
                                       int32_t numFrames) override;
  void onErrorAfterClose(oboe::AudioStream* stream, oboe::Result error) override;

 private:
  std::shared_ptr<oboe::AudioStream> stream_;
  std::atomic<RenderCallback> callback_{nullptr};
  std::atomic<void*> context_{nullptr};
  std::atomic<bool> disconnected_{false};
  std::atomic<int32_t> lastResult_{0};
  int32_t sampleRate_ = 0;
  int32_t channels_ = 0;
  int32_t framesPerBurst_ = 0;
};

}  // namespace clarity

#endif  // CLARITY_OBOE_SINK_H
