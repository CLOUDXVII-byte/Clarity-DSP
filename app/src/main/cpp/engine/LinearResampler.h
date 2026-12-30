#ifndef CLARITY_LINEAR_RESAMPLER_H
#define CLARITY_LINEAR_RESAMPLER_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace clarity {

// Streaming linear-interpolation sample-rate converter.
//
// Quality: linear interpolation is acceptable for small rate deltas (for example
// 44.1 kHz material on a 48 kHz device) but it has a sinc^2 magnitude response,
// so it rolls off high frequencies and folds some aliasing back below Nyquist.
// It exists so that playback stays bit-transparent whenever the output device
// runs at the source rate, and so that rate mismatches never break playback.
// It is deliberately not a mastering-grade converter.
//
// step = sourceSampleRate / outputSampleRate, i.e. input frames consumed per
// output frame. State (fractional position and the previous input frame) is kept
// across calls so chunk boundaries do not introduce discontinuities.
class LinearResampler {
 public:
  void prepare(int32_t channels, double step) {
    channels_ = channels > 0 ? channels : 0;
    step_ = step > 0.0 ? step : 1.0;
    reset();
  }

  void reset() {
    hasPrevious_ = false;
    position_ = 0.0;
    previous_.assign(static_cast<size_t>(channels_), 0.0f);
  }

  // Writes at most outputCapacity frames into output. Returns frames produced and
  // reports how many input frames may be discarded through consumedFrames.
  int32_t process(const float* input, int32_t inputFrames, float* output, int32_t outputCapacity,
                  int32_t* consumedFrames) {
    if (consumedFrames != nullptr) {
      *consumedFrames = 0;
    }
    if (channels_ <= 0 || input == nullptr || output == nullptr || inputFrames <= 0 ||
        outputCapacity <= 0) {
      return 0;
    }
    if (!hasPrevious_) {
      std::copy(input, input + channels_, previous_.begin());
      hasPrevious_ = true;
    }

    int32_t produced = 0;
    while (produced < outputCapacity) {
      const int32_t index = static_cast<int32_t>(std::floor(position_));
      if (index + 1 >= inputFrames) {
        break;
      }
      const double fraction = position_ - static_cast<double>(index);
      const float* left =
          index < 0 ? previous_.data() : input + static_cast<size_t>(index) * channels_;
      const float* right = input + static_cast<size_t>(index + 1) * channels_;
      float* destination = output + static_cast<size_t>(produced) * channels_;
      for (int32_t channel = 0; channel < channels_; ++channel) {
        const double a = left[channel];
        const double b = right[channel];
        destination[channel] = static_cast<float>(a + (b - a) * fraction);
      }
      ++produced;
      position_ += step_;
    }

    int32_t consumed = static_cast<int32_t>(std::floor(position_));
    consumed = std::clamp(consumed, 0, inputFrames);
    if (consumed > 0) {
      std::copy(input + static_cast<size_t>(consumed - 1) * channels_,
                input + static_cast<size_t>(consumed) * channels_, previous_.begin());
      position_ -= static_cast<double>(consumed);
      if (consumedFrames != nullptr) {
        *consumedFrames = consumed;
      }
    }
    return produced;
  }

 private:
  int32_t channels_ = 0;
  double step_ = 1.0;
  double position_ = 0.0;
  bool hasPrevious_ = false;
  std::vector<float> previous_;
};

}  // namespace clarity

#endif  // CLARITY_LINEAR_RESAMPLER_H
