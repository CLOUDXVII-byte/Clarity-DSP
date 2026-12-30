#ifndef CLARITY_AUDIO_SINK_H
#define CLARITY_AUDIO_SINK_H

#include <cstdint>

namespace clarity {

struct SinkConfig {
  int32_t sampleRate = 48000;
  int32_t channels = 2;
  int32_t framesPerBurstHint = 0;  // 0 leaves the choice to the backend
};

// Output backend abstraction. The Android implementation wraps Oboe; the host
// tests use an in-memory fake so the engine can be exercised without a device.
class AudioSink {
 public:
  // Plain function pointer instead of std::function: no allocation or indirection
  // cost inside the audio callback.
  using RenderCallback = void (*)(void* context, float* output, int32_t frames);

  virtual ~AudioSink() = default;

  virtual bool open(const SinkConfig& config) = 0;
  virtual void close() = 0;
  virtual bool start() = 0;
  virtual bool pause() = 0;
  virtual bool stop() = 0;

  // Rate and channel count actually delivered to the callback. These may differ
  // from the requested values when the platform negotiates a different stream.
  virtual int32_t sampleRate() const = 0;
  virtual int32_t channels() const = 0;
  virtual int32_t framesPerBurst() const = 0;

  virtual void setRenderCallback(RenderCallback callback, void* context) = 0;
  virtual bool streamDisconnected() const = 0;
};

}  // namespace clarity

#endif  // CLARITY_AUDIO_SINK_H
