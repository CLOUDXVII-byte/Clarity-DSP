#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "engine/AudioEngine.h"

namespace {

// In-memory sink that stands in for the Oboe backend so the engine can be driven
// deterministically from a test thread.
class FakeSink : public clarity::AudioSink {
 public:
  bool open(const clarity::SinkConfig& config) override {
    requestedRate_ = config.sampleRate;
    requestedChannels_ = config.channels;
    rate_ = rateOverride_ > 0 ? rateOverride_ : config.sampleRate;
    channels_ = channelsOverride_ > 0 ? channelsOverride_ : config.channels;
    open_ = openResult_;
    return openResult_;
  }

  void close() override { open_ = false; }
  bool start() override {
    if (!open_ || !startResult_) {
      return false;
    }
    running_ = true;
    return true;
  }
  bool pause() override {
    running_ = false;
    return true;
  }
  bool stop() override {
    running_ = false;
    return true;
  }

  int32_t sampleRate() const override { return rate_; }
  int32_t channels() const override { return channels_; }
  int32_t framesPerBurst() const override { return 256; }

  void setRenderCallback(RenderCallback callback, void* context) override {
    callback_ = callback;
    context_ = context;
  }
  bool streamDisconnected() const override { return disconnected_; }

  void pull(int32_t frames) {
    lastBlock_.assign(static_cast<size_t>(frames) * static_cast<size_t>(channels_), 0.0f);
    ASSERT_NE(callback_, nullptr);
    callback_(context_, lastBlock_.data(), frames);
  }

  const std::vector<float>& lastBlock() const { return lastBlock_; }
  int32_t requestedRate() const { return requestedRate_; }
  int32_t requestedChannels() const { return requestedChannels_; }
  bool running() const { return running_; }

  bool openResult_ = true;
  bool startResult_ = true;
  int32_t rateOverride_ = 0;
  int32_t channelsOverride_ = 0;
  bool disconnected_ = false;

 private:
  RenderCallback callback_ = nullptr;
  void* context_ = nullptr;
  std::vector<float> lastBlock_;
  int32_t rate_ = 0;
  int32_t channels_ = 0;
  int32_t requestedRate_ = 0;
  int32_t requestedChannels_ = 0;
  bool open_ = false;
  bool running_ = false;
};

struct EngineHarness {
  explicit EngineHarness(int32_t sourceRate = 48000, int32_t sourceChannels = 2,
                         double ringSeconds = 0.05, double prefillSeconds = 0.0) {
    clarity::EngineConfig config;
    config.sourceSampleRate = sourceRate;
    config.sourceChannels = sourceChannels;
    config.ringBufferSeconds = ringSeconds;
    config.prefillSeconds = prefillSeconds;
    auto sink = std::make_unique<FakeSink>();
    sink_ = sink.get();
    engine = std::make_unique<clarity::AudioEngine>(std::move(sink), config);
  }

  std::unique_ptr<clarity::AudioEngine> engine;
  FakeSink* sink_ = nullptr;
};

std::vector<float> MakeRamp(int32_t frames, int32_t channels, float start = 0.0f,
                            float step = 0.01f) {
  std::vector<float> signal(static_cast<size_t>(frames) * channels);
  for (size_t i = 0; i < signal.size(); ++i) {
    signal[i] = start + step * static_cast<float>(i);
  }
  return signal;
}

TEST(AudioEngine, PrepareOpensSinkAndStartsPlaying) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  EXPECT_EQ(harness.sink_->requestedRate(), 48000);
  EXPECT_EQ(harness.sink_->requestedChannels(), 2);
  EXPECT_TRUE(harness.engine->start());
  EXPECT_EQ(harness.engine->metrics().state, static_cast<int32_t>(clarity::EngineState::Playing));
  EXPECT_FALSE(harness.engine->resampling());
}

TEST(AudioEngine, RejectsInvalidConfiguration) {
  clarity::EngineConfig config;
  config.sourceSampleRate = 4000;  // below kMinSampleRate
  auto sink = std::make_unique<FakeSink>();
  clarity::AudioEngine engine(std::move(sink), config);
  EXPECT_FALSE(engine.prepare());
  EXPECT_EQ(engine.metrics().state, static_cast<int32_t>(clarity::EngineState::Error));
  EXPECT_EQ(engine.metrics().errorCode, static_cast<int32_t>(clarity::EngineError::InvalidConfig));
}

TEST(AudioEngine, PlaybackIsBitTransparentAtUnityGain) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = MakeRamp(512, 2, -0.5f, 0.001f);
  ASSERT_EQ(harness.engine->write(input.data(), 512), 512);

  harness.sink_->pull(256);
  const std::vector<float>& block = harness.sink_->lastBlock();
  ASSERT_EQ(block.size(), 512u);
  for (size_t i = 0; i < block.size(); ++i) {
    EXPECT_FLOAT_EQ(block[i], input[i]);
  }
  EXPECT_EQ(harness.engine->metrics().positionFrames, 256);
}

TEST(AudioEngine, PrefillHoldsSilenceWithoutCountingUnderruns) {
  EngineHarness harness(48000, 2, 0.05, 0.01);  // 480 frames of prefill
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = MakeRamp(100, 2, 0.5f);
  ASSERT_EQ(harness.engine->write(input.data(), 100), 100);
  harness.sink_->pull(256);
  for (float sample : harness.sink_->lastBlock()) {
    EXPECT_FLOAT_EQ(sample, 0.0f);
  }
  EXPECT_EQ(harness.engine->metrics().underrunEvents, 0);
  EXPECT_EQ(harness.engine->metrics().positionFrames, 0);

  const std::vector<float> more = MakeRamp(400, 2, 0.6f);
  ASSERT_EQ(harness.engine->write(more.data(), 400), 400);
  harness.sink_->pull(256);
  EXPECT_NE(harness.sink_->lastBlock()[0], 0.0f);
  EXPECT_EQ(harness.engine->metrics().positionFrames, 256);
}

TEST(AudioEngine, StarvedRingIsPaddedAndCounted) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  harness.sink_->pull(256);
  for (float sample : harness.sink_->lastBlock()) {
    EXPECT_FLOAT_EQ(sample, 0.0f);
  }
  const clarity::EngineMetrics metrics = harness.engine->metrics();
  EXPECT_EQ(metrics.underrunEvents, 1);
  EXPECT_EQ(metrics.underrunFrames, 256);
  EXPECT_EQ(metrics.state, static_cast<int32_t>(clarity::EngineState::Playing));
}

TEST(AudioEngine, FullQueueReportsShortWriteAndPlaybackContinues) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = MakeRamp(6000, 2, 0.0f, 0.0001f);
  const int32_t accepted = harness.engine->write(input.data(), 6000);
  EXPECT_LT(accepted, 6000);
  EXPECT_GT(accepted, 0);
  EXPECT_EQ(harness.engine->metrics().queueFullEvents, 1);

  harness.sink_->pull(256);
  for (size_t i = 0; i < 512; ++i) {
    EXPECT_FLOAT_EQ(harness.sink_->lastBlock()[i], input[i]);
  }
  EXPECT_EQ(harness.engine->metrics().underrunEvents, 0);
}

TEST(AudioEngine, ResamplesWhenTheDeviceRateDiffers) {
  EngineHarness harness(48000, 2, 0.2, 0.0);
  harness.sink_->rateOverride_ = 44100;
  ASSERT_TRUE(harness.engine->prepare());
  EXPECT_TRUE(harness.engine->resampling());
  ASSERT_TRUE(harness.engine->start());

  std::vector<float> input(4800 * 2, 0.25f);
  ASSERT_EQ(harness.engine->write(input.data(), 4800), 4800);

  for (int block = 0; block < 10; ++block) {
    harness.sink_->pull(441);
    for (float sample : harness.sink_->lastBlock()) {
      EXPECT_NEAR(sample, 0.25f, 1e-6f);
    }
  }

  const clarity::EngineMetrics metrics = harness.engine->metrics();
  EXPECT_EQ(metrics.outputSampleRate, 44100);
  EXPECT_EQ(metrics.resamplingActive, 1);
  EXPECT_EQ(metrics.renderedFrames, 4410);
  EXPECT_EQ(metrics.underrunEvents, 0);
  EXPECT_NEAR(static_cast<double>(metrics.positionFrames), 4800.0, 4.0);
}

TEST(AudioEngine, MapsMonoSourceToStereoDevice) {
  EngineHarness harness(48000, 1);
  harness.sink_->channelsOverride_ = 2;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = {0.1f, 0.2f, 0.3f, 0.4f};
  ASSERT_EQ(harness.engine->write(input.data(), 4), 4);

  harness.sink_->pull(4);
  const std::vector<float>& block = harness.sink_->lastBlock();
  ASSERT_EQ(block.size(), 8u);
  for (int frame = 0; frame < 4; ++frame) {
    EXPECT_FLOAT_EQ(block[static_cast<size_t>(frame) * 2], input[static_cast<size_t>(frame)]);
    EXPECT_FLOAT_EQ(block[static_cast<size_t>(frame) * 2 + 1], input[static_cast<size_t>(frame)]);
  }
}

TEST(AudioEngine, ReachesCompletedAfterEndOfStream) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = MakeRamp(512, 2);
  ASSERT_EQ(harness.engine->write(input.data(), 512), 512);
  harness.engine->signalEndOfStream();

  harness.sink_->pull(256);
  EXPECT_EQ(harness.engine->metrics().state, static_cast<int32_t>(clarity::EngineState::Playing));
  harness.sink_->pull(256);
  EXPECT_EQ(harness.engine->metrics().state, static_cast<int32_t>(clarity::EngineState::Playing));
  harness.sink_->pull(256);
  EXPECT_EQ(harness.engine->metrics().state, static_cast<int32_t>(clarity::EngineState::Completed));
  EXPECT_EQ(harness.engine->metrics().underrunEvents, 0);
}

TEST(AudioEngine, PauseSilencesOutputAndResumeRestoresIt) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = MakeRamp(1024, 2);
  ASSERT_EQ(harness.engine->write(input.data(), 1024), 1024);

  ASSERT_TRUE(harness.engine->pause());
  EXPECT_EQ(harness.engine->metrics().state, static_cast<int32_t>(clarity::EngineState::Paused));
  harness.sink_->pull(128);
  for (float sample : harness.sink_->lastBlock()) {
    EXPECT_FLOAT_EQ(sample, 0.0f);
  }
  EXPECT_EQ(harness.engine->metrics().positionFrames, 0);

  ASSERT_TRUE(harness.engine->resume());
  harness.sink_->pull(128);
  EXPECT_FLOAT_EQ(harness.sink_->lastBlock()[0], input[0]);
  EXPECT_EQ(harness.engine->metrics().positionFrames, 128);
}

TEST(AudioEngine, FlushOnlyWorksWhilePausedAndDropsQueuedAudio) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  const std::vector<float> input = MakeRamp(1024, 2);
  ASSERT_EQ(harness.engine->write(input.data(), 1024), 1024);
  harness.sink_->pull(256);

  EXPECT_FALSE(harness.engine->flush());

  ASSERT_TRUE(harness.engine->pause());
  harness.engine->setPositionBase(1000);
  ASSERT_TRUE(harness.engine->flush());
  EXPECT_EQ(harness.engine->queuedFrames(), 0);
  EXPECT_EQ(harness.engine->metrics().positionFrames, 1000);
  EXPECT_EQ(harness.engine->metrics().underrunEvents, 0);

  ASSERT_TRUE(harness.engine->resume());
  harness.sink_->pull(256);
  for (float sample : harness.sink_->lastBlock()) {
    EXPECT_FLOAT_EQ(sample, 0.0f);
  }
  EXPECT_EQ(harness.engine->metrics().underrunEvents, 1);
}

TEST(AudioEngine, PositionBaseIsAddedToConsumedFrames) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());
  harness.engine->setPositionBase(1000);

  const std::vector<float> input = MakeRamp(512, 2);
  ASSERT_EQ(harness.engine->write(input.data(), 512), 512);
  harness.sink_->pull(256);
  EXPECT_EQ(harness.engine->metrics().positionFrames, 1256);
}

TEST(AudioEngine, ReportsDisconnectedStreamAsError) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());

  harness.sink_->disconnected_ = true;
  const clarity::EngineMetrics metrics = harness.engine->metrics();
  EXPECT_EQ(metrics.state, static_cast<int32_t>(clarity::EngineState::Error));
  EXPECT_EQ(metrics.errorCode, static_cast<int32_t>(clarity::EngineError::StreamDisconnected));
}

TEST(AudioEngine, ShutdownReturnsToIdleAndRejectsWrites) {
  EngineHarness harness;
  ASSERT_TRUE(harness.engine->prepare());
  ASSERT_TRUE(harness.engine->start());
  harness.engine->shutdown();
  EXPECT_EQ(harness.engine->metrics().state, static_cast<int32_t>(clarity::EngineState::Idle));
  EXPECT_FALSE(harness.engine->prepared());
  const std::vector<float> input = MakeRamp(64, 2);
  EXPECT_EQ(harness.engine->write(input.data(), 64), 0);
}

}  // namespace
