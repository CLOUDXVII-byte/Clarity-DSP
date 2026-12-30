#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "engine/DSPProcessor.h"

namespace {

TEST(DSPProcessor, UnityGainIsBitTransparent) {
  clarity::DSPProcessor processor;
  processor.prepare(2);

  std::vector<float> buffer = {0.5f, -0.5f, 0.125f, -0.125f, 0.0f, 1.0f};
  const std::vector<float> original = buffer;
  processor.process(buffer.data(), 3);

  EXPECT_EQ(std::memcmp(buffer.data(), original.data(), buffer.size() * sizeof(float)), 0);
}

TEST(DSPProcessor, AppliesGain) {
  clarity::DSPProcessor processor;
  processor.prepare(2);
  processor.setGain(0.5f);

  std::vector<float> buffer = {1.0f, -1.0f, 0.5f, -0.5f};
  processor.process(buffer.data(), 2);

  EXPECT_FLOAT_EQ(buffer[0], 0.5f);
  EXPECT_FLOAT_EQ(buffer[1], -0.5f);
  EXPECT_FLOAT_EQ(buffer[2], 0.25f);
  EXPECT_FLOAT_EQ(buffer[3], -0.25f);
}

TEST(DSPProcessor, ClampsGain) {
  clarity::DSPProcessor processor;
  processor.prepare(1);
  processor.setGain(4.0f);
  EXPECT_FLOAT_EQ(processor.gain(), 1.0f);
  processor.setGain(-1.0f);
  EXPECT_FLOAT_EQ(processor.gain(), 0.0f);
}

TEST(DSPProcessor, CountsClippedSamples) {
  clarity::DSPProcessor processor;
  processor.prepare(2);
  processor.resetMeters();

  std::vector<float> buffer = {1.0f, -1.2f, 0.99f, 0.0f};
  processor.process(buffer.data(), 2);

  EXPECT_EQ(processor.clippedSamples(), 2);
  EXPECT_FLOAT_EQ(processor.sessionPeak(), 1.2f);
  EXPECT_FLOAT_EQ(processor.blockPeak(), 1.2f);
}

TEST(DSPProcessor, TracksSessionPeakAcrossBlocks) {
  clarity::DSPProcessor processor;
  processor.prepare(1);
  processor.resetMeters();

  std::vector<float> first = {0.1f, -0.2f};
  processor.process(first.data(), 2);
  EXPECT_FLOAT_EQ(processor.sessionPeak(), 0.2f);

  std::vector<float> second = {0.05f, -0.04f};
  processor.process(second.data(), 2);
  EXPECT_FLOAT_EQ(processor.blockPeak(), 0.05f);
  EXPECT_FLOAT_EQ(processor.sessionPeak(), 0.2f);
}

TEST(DSPProcessor, SilenceProducesZeroMeters) {
  clarity::DSPProcessor processor;
  processor.prepare(2);
  processor.resetMeters();

  std::vector<float> silence(512, 0.0f);
  processor.process(silence.data(), 256);

  EXPECT_FLOAT_EQ(processor.blockPeak(), 0.0f);
  EXPECT_FLOAT_EQ(processor.sessionPeak(), 0.0f);
  EXPECT_EQ(processor.clippedSamples(), 0);
}

}  // namespace
