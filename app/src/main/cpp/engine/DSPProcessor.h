#ifndef CLARITY_DSP_PROCESSOR_H
#define CLARITY_DSP_PROCESSOR_H

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace clarity {

// Playback-path processing stage and output-integrity meters.
//
// v0.1 is analysis-only: process() applies playback gain and measures the output
// but never changes the sample values when gain == 1.0f, so the bypass path is
// bit-transparent. Future processing modules plug in here and stay individually
// switchable.
class DSPProcessor {
 public:
  void prepare(int32_t channels) {
    channels_ = channels > 0 ? channels : 0;
    resetMeters();
  }

  void resetMeters() {
    clipSamples_.store(0, std::memory_order_relaxed);
    sessionPeak_.store(0.0f, std::memory_order_relaxed);
    blockPeak_.store(0.0f, std::memory_order_relaxed);
  }

  void setGain(float gain) {
    if (gain < 0.0f) {
      gain = 0.0f;
    }
    if (gain > 1.0f) {
      gain = 1.0f;
    }
    gain_.store(gain, std::memory_order_relaxed);
  }

  float gain() const { return gain_.load(std::memory_order_relaxed); }

  // Audio-callback safe: no allocation, no locks, no logging.
  void process(float* interleaved, int32_t frames) {
    if (interleaved == nullptr || frames <= 0 || channels_ <= 0) {
      return;
    }
    const float gain = gain_.load(std::memory_order_relaxed);
    const size_t samples = static_cast<size_t>(frames) * static_cast<size_t>(channels_);

    if (gain != 1.0f) {
      for (size_t i = 0; i < samples; ++i) {
        interleaved[i] *= gain;
      }
    }

    float peak = 0.0f;
    int64_t clipped = 0;
    for (size_t i = 0; i < samples; ++i) {
      const float magnitude = interleaved[i] < 0.0f ? -interleaved[i] : interleaved[i];
      if (magnitude > peak) {
        peak = magnitude;
      }
      if (magnitude >= 1.0f) {
        ++clipped;
      }
    }

    blockPeak_.store(peak, std::memory_order_relaxed);
    if (clipped > 0) {
      clipSamples_.fetch_add(clipped, std::memory_order_relaxed);
    }
    float current = sessionPeak_.load(std::memory_order_relaxed);
    while (peak > current &&
           !sessionPeak_.compare_exchange_weak(current, peak, std::memory_order_relaxed)) {
    }
  }

  int64_t clippedSamples() const { return clipSamples_.load(std::memory_order_relaxed); }
  float blockPeak() const { return blockPeak_.load(std::memory_order_relaxed); }
  float sessionPeak() const { return sessionPeak_.load(std::memory_order_relaxed); }

 private:
  int32_t channels_ = 0;
  std::atomic<float> gain_{1.0f};
  std::atomic<float> blockPeak_{0.0f};
  std::atomic<float> sessionPeak_{0.0f};
  std::atomic<int64_t> clipSamples_{0};
};

}  // namespace clarity

#endif  // CLARITY_DSP_PROCESSOR_H
