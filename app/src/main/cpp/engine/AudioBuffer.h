#ifndef CLARITY_AUDIO_BUFFER_H
#define CLARITY_AUDIO_BUFFER_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace clarity {

// Fixed-capacity interleaved Float32 buffer. prepare() allocates once; all
// subsequent use is allocation free so the buffer can back real-time paths.
class AudioBuffer {
 public:
  void prepare(int32_t capacityFrames, int32_t channels) {
    capacityFrames_ = capacityFrames > 0 ? capacityFrames : 0;
    channels_ = channels > 0 ? channels : 0;
    storage_.assign(static_cast<size_t>(capacityFrames_) * static_cast<size_t>(channels_), 0.0f);
  }

  float* data() noexcept { return storage_.data(); }
  const float* data() const noexcept { return storage_.data(); }

  int32_t capacityFrames() const noexcept { return capacityFrames_; }
  int32_t channels() const noexcept { return channels_; }
 private:
  std::vector<float> storage_;
  int32_t capacityFrames_ = 0;
  int32_t channels_ = 0;
};

}  // namespace clarity

#endif  // CLARITY_AUDIO_BUFFER_H
