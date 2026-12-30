#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <vector>

#include "engine/LinearResampler.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> MakeSine(int frames, int channels, double frequency, double sampleRate) {
  std::vector<float> signal(static_cast<size_t>(frames) * channels);
  for (int frame = 0; frame < frames; ++frame) {
    const float value =
        static_cast<float>(0.5 * std::sin(2.0 * kPi * frequency * frame / sampleRate));
    for (int channel = 0; channel < channels; ++channel) {
      signal[static_cast<size_t>(frame) * channels + channel] =
          channel == 0 ? value : -value;
    }
  }
  return signal;
}

TEST(LinearResampler, IdentityWhenStepIsOne) {
  clarity::LinearResampler resampler;
  resampler.prepare(2, 1.0);

  const std::vector<float> input = MakeSine(256, 2, 1000.0, 48000.0);
  std::vector<float> output(input.size());
  int32_t consumed = 0;
  const int32_t produced = resampler.process(input.data(), 256, output.data(), 256, &consumed);

  EXPECT_EQ(produced, 255);
  EXPECT_EQ(consumed, 255);
  for (int32_t i = 0; i < produced * 2; ++i) {
    EXPECT_FLOAT_EQ(output[static_cast<size_t>(i)], input[static_cast<size_t>(i)]);
  }
}

TEST(LinearResampler, PreservesDcLevelWhenDownsampling) {
  clarity::LinearResampler resampler;
  resampler.prepare(2, 48000.0 / 44100.0);

  std::vector<float> input(4800 * 2);
  for (size_t i = 0; i < input.size(); ++i) {
    input[i] = (i % 2 == 0) ? 0.25f : -0.5f;
  }
  std::vector<float> output(4800 * 2);
  int32_t consumed = 0;
  const int32_t produced = resampler.process(input.data(), 4800, output.data(), 4800, &consumed);

  ASSERT_GT(produced, 4000);
  for (int32_t frame = 0; frame < produced; ++frame) {
    EXPECT_NEAR(output[static_cast<size_t>(frame) * 2], 0.25, 1e-6);
    EXPECT_NEAR(output[static_cast<size_t>(frame) * 2 + 1], -0.5, 1e-6);
  }
}

TEST(LinearResampler, ProducesExpectedFrameCountForKnownRatio) {
  clarity::LinearResampler resampler;
  const double step = 48000.0 / 44100.0;
  resampler.prepare(1, step);

  std::vector<float> input(48000, 0.1f);
  std::vector<float> output(48000);
  int32_t consumed = 0;
  const int32_t produced = resampler.process(input.data(), 48000, output.data(), 48000, &consumed);

  EXPECT_NEAR(static_cast<double>(produced), 44100.0, 2.0);
  EXPECT_GE(consumed, 47990);
}

// Chunk boundaries must not introduce discontinuities: processing the same input
// in blocks has to yield the same samples as processing it in one call.
TEST(LinearResampler, ChunkedProcessingMatchesSingleCall) {
  const double step = 44100.0 / 48000.0;
  const std::vector<float> input = MakeSine(2000, 2, 440.0, 48000.0);

  clarity::LinearResampler single;
  single.prepare(2, step);
  std::vector<float> singleOutput(4096 * 2);
  int32_t singleConsumed = 0;
  const int32_t singleProduced =
      single.process(input.data(), 2000, singleOutput.data(), 4096, &singleConsumed);

  clarity::LinearResampler chunked;
  chunked.prepare(2, step);
  std::vector<float> chunkedOutput;
  int32_t offset = 0;
  int32_t totalProduced = 0;
  while (offset + 1 < 2000) {
    const int32_t chunk = std::min(64, 2000 - offset);
    std::vector<float> block(static_cast<size_t>(chunk) * 2);
    int32_t consumed = 0;
    const int32_t produced =
        chunked.process(input.data() + static_cast<size_t>(offset) * 2, chunk, block.data(),
                        chunk, &consumed);
    chunkedOutput.insert(chunkedOutput.end(), block.begin(),
                         block.begin() + static_cast<size_t>(produced) * 2);
    totalProduced += produced;
    offset += consumed;
    if (consumed == 0) {
      break;
    }
  }

  EXPECT_EQ(totalProduced, singleProduced);
  ASSERT_LE(static_cast<size_t>(totalProduced) * 2, chunkedOutput.size());
  for (int32_t i = 0; i < singleProduced * 2; ++i) {
    EXPECT_NEAR(chunkedOutput[static_cast<size_t>(i)], singleOutput[static_cast<size_t>(i)], 1e-6);
  }
}

TEST(LinearResampler, ResetClearsState) {
  clarity::LinearResampler resampler;
  resampler.prepare(1, 2.0);

  std::vector<float> input(64, 0.75f);
  std::vector<float> output(64);
  int32_t consumed = 0;
  resampler.process(input.data(), 64, output.data(), 64, &consumed);
  resampler.reset();

  const int32_t produced = resampler.process(input.data(), 64, output.data(), 64, &consumed);
  ASSERT_GT(produced, 0);
  EXPECT_FLOAT_EQ(output[0], 0.75f);
}

}  // namespace
