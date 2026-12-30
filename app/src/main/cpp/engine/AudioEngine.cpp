#include "engine/AudioEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

namespace clarity {
namespace {

void MapChannels(const float* source, float* destination, int32_t frames, int32_t sourceChannels,
                 int32_t destinationChannels) noexcept {
  if (sourceChannels == destinationChannels) {
    std::memcpy(destination, source,
                static_cast<size_t>(frames) * static_cast<size_t>(sourceChannels) * sizeof(float));
    return;
  }
  for (int32_t frame = 0; frame < frames; ++frame) {
    const float* in = source + static_cast<size_t>(frame) * static_cast<size_t>(sourceChannels);
    float* out = destination + static_cast<size_t>(frame) * static_cast<size_t>(destinationChannels);
    if (sourceChannels == 1) {
      for (int32_t channel = 0; channel < destinationChannels; ++channel) {
        out[channel] = in[0];
      }
    } else if (destinationChannels == 1) {
      float sum = 0.0f;
      for (int32_t channel = 0; channel < sourceChannels; ++channel) {
        sum += in[channel];
      }
      out[0] = sum / static_cast<float>(sourceChannels);
    } else {
      for (int32_t channel = 0; channel < destinationChannels; ++channel) {
        out[channel] = in[channel < sourceChannels ? channel : 0];
      }
    }
  }
}

}  // namespace

AudioEngine::AudioEngine(std::unique_ptr<AudioSink> sink, const EngineConfig& config)
    : sink_(std::move(sink)), config_(config), ring_(ComputeRingCapacityFloats(config)) {}

AudioEngine::~AudioEngine() { shutdown(); }

bool AudioEngine::prepare() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (prepared_) {
    return true;
  }
  if (sink_ == nullptr || config_.sourceSampleRate < kMinSampleRate ||
      config_.sourceSampleRate > kMaxSampleRate || config_.sourceChannels < 1 ||
      config_.sourceChannels > kMaxChannels) {
    setError(EngineError::InvalidConfig);
    setState(EngineState::Error);
    return false;
  }

  SinkConfig sinkConfig;
  sinkConfig.sampleRate = config_.sourceSampleRate;
  sinkConfig.channels = config_.sourceChannels;
  if (!sink_->open(sinkConfig)) {
    setError(EngineError::SinkOpenFailed);
    setState(EngineState::Error);
    return false;
  }

  const int32_t sinkRate = sink_->sampleRate() > 0 ? sink_->sampleRate() : config_.sourceSampleRate;
  outputChannels_ = sink_->channels() > 0 ? sink_->channels() : config_.sourceChannels;
  resampling_ = sinkRate != config_.sourceSampleRate;
  resampleStep_ = resampling_ ? static_cast<double>(config_.sourceSampleRate) /
                                    static_cast<double>(sinkRate)
                              : 1.0;
  resampler_.prepare(config_.sourceChannels, resampleStep_);

  const int32_t burst = std::max<int32_t>(1, sink_->framesPerBurst());
  const int32_t workingFrames = std::max<int32_t>(2048, burst * 8);
  stage_.prepare(workingFrames * 2 + 8, config_.sourceChannels);
  resampled_.prepare(workingFrames, config_.sourceChannels);
  processor_.prepare(outputChannels_);
  prefillFrames_ =
      static_cast<int32_t>(std::max(0.0, config_.prefillSeconds) * config_.sourceSampleRate);

  sink_->setRenderCallback(&AudioEngine::RenderTrampoline, this);
  prepared_ = true;
  setState(EngineState::Idle);
  return true;
}

bool AudioEngine::start() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (!prepared_) {
    setError(EngineError::NotPrepared);
    return false;
  }
  if (state_.load(std::memory_order_relaxed) == static_cast<int32_t>(EngineState::Playing)) {
    return true;
  }
  sink_->setRenderCallback(&AudioEngine::RenderTrampoline, this);
  setState(EngineState::Starting);
  if (!sink_->start()) {
    setError(EngineError::SinkStartFailed);
    setState(EngineState::Error);
    return false;
  }
  setState(EngineState::Playing);
  return true;
}

bool AudioEngine::pause() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (!prepared_) {
    return false;
  }
  if (!sink_->pause()) {
    setError(EngineError::SinkPauseFailed);
    return false;
  }
  setState(EngineState::Paused);
  return true;
}

bool AudioEngine::resume() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (!prepared_) {
    setError(EngineError::NotPrepared);
    return false;
  }
  if (state_.load(std::memory_order_relaxed) == static_cast<int32_t>(EngineState::Playing)) {
    return true;
  }
  setState(EngineState::Starting);
  if (!sink_->start()) {
    setError(EngineError::SinkStartFailed);
    setState(EngineState::Error);
    return false;
  }
  setState(EngineState::Playing);
  return true;
}

void AudioEngine::stop() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (!prepared_) {
    return;
  }
  sink_->stop();
  armed_.store(false, std::memory_order_relaxed);
  setState(EngineState::Stopped);
}

void AudioEngine::shutdown() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (!prepared_) {
    return;
  }
  sink_->stop();
  sink_->close();
  prepared_ = false;
  armed_.store(false, std::memory_order_relaxed);
  setState(EngineState::Idle);
}

bool AudioEngine::flush() {
  std::lock_guard<std::mutex> lock(controlMutex_);
  if (!prepared_) {
    return false;
  }
  if (state_.load(std::memory_order_relaxed) == static_cast<int32_t>(EngineState::Playing)) {
    return false;
  }
  for (int attempt = 0; attempt < 100 && rendering_.load(std::memory_order_acquire); ++attempt) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (rendering_.load(std::memory_order_acquire)) {
    return false;
  }
  // Consumer-side drop: the producer index is never reset, so the single-producer
  // invariant holds even if the decoder thread is still alive.
  ring_.discardAll();
  stageFrames_ = 0;
  resampler_.reset();
  armed_.store(false, std::memory_order_relaxed);
  endOfStream_.store(false, std::memory_order_relaxed);
  consumedSinceBase_.store(0, std::memory_order_relaxed);
  return true;
}

void AudioEngine::setPositionBase(int64_t sourceFrames) {
  positionBaseFrames_.store(sourceFrames > 0 ? sourceFrames : 0, std::memory_order_relaxed);
  consumedSinceBase_.store(0, std::memory_order_relaxed);
}

int32_t AudioEngine::write(const float* interleaved, int32_t frames) {
  if (interleaved == nullptr || frames <= 0 || !prepared_) {
    return 0;
  }
  const size_t requested = static_cast<size_t>(frames) * static_cast<size_t>(config_.sourceChannels);
  const size_t stored = ring_.write(interleaved, requested);
  const int32_t accepted = static_cast<int32_t>(stored / static_cast<size_t>(config_.sourceChannels));
  if (accepted < frames) {
    queueFullEvents_.fetch_add(1, std::memory_order_relaxed);
  }
  return accepted;
}

void AudioEngine::signalEndOfStream() { endOfStream_.store(true, std::memory_order_relaxed); }

void AudioEngine::setGain(float gain) { processor_.setGain(gain); }

int32_t AudioEngine::queuedFrames() const {
  return static_cast<int32_t>(ring_.availableToRead() /
                              static_cast<size_t>(config_.sourceChannels));
}

int32_t AudioEngine::stageTargetFrames(int32_t outputFrames) const {
  return static_cast<int32_t>(std::ceil(static_cast<double>(outputFrames) * resampleStep_)) + 2;
}

void AudioEngine::RenderTrampoline(void* context, float* output, int32_t frames) {
  static_cast<AudioEngine*>(context)->render(output, frames);
}

void AudioEngine::render(float* output, int32_t frames) noexcept {
  if (output == nullptr || frames <= 0) {
    return;
  }
  rendering_.store(true, std::memory_order_release);

  const int32_t sourceChannels = config_.sourceChannels;
  const size_t outputSamples = static_cast<size_t>(frames) * static_cast<size_t>(outputChannels_);
  std::memset(output, 0, outputSamples * sizeof(float));

  const bool playing =
      state_.load(std::memory_order_relaxed) == static_cast<int32_t>(EngineState::Playing);
  if (playing) {
    const int32_t queued = queuedFrames();
    bool renderAudio = true;
    if (!armed_.load(std::memory_order_relaxed)) {
      if (queued >= prefillFrames_ || endOfStream_.load(std::memory_order_relaxed)) {
        armed_.store(true, std::memory_order_relaxed);
      } else {
        renderAudio = false;  // prefill: silence without underrun accounting
      }
    }

    if (renderAudio) {
      const int32_t workingFrames = std::min(frames, resampled_.capacityFrames());
      int32_t produced = 0;

      if (!resampling_ && outputChannels_ == sourceChannels) {
        produced = static_cast<int32_t>(
            ring_.read(output, static_cast<size_t>(workingFrames) * sourceChannels) /
            sourceChannels);
        consumedSinceBase_.fetch_add(produced, std::memory_order_relaxed);
      } else if (resampling_) {
        const int32_t target = std::min(stageTargetFrames(workingFrames), stage_.capacityFrames());
        const int32_t want = target - stageFrames_;
        if (want > 0) {
          const int32_t available = queuedFrames();
          const int32_t take = std::min(want, available);
          if (take > 0) {
            const size_t stored = ring_.read(
                stage_.data() + static_cast<size_t>(stageFrames_) * sourceChannels,
                static_cast<size_t>(take) * sourceChannels);
            stageFrames_ += static_cast<int32_t>(stored / sourceChannels);
          }
        }
        int32_t consumed = 0;
        produced = resampler_.process(stage_.data(), stageFrames_, resampled_.data(), workingFrames,
                                      &consumed);
        if (consumed > 0) {
          stageFrames_ -= consumed;
          if (stageFrames_ > 0) {
            std::memmove(stage_.data(),
                         stage_.data() + static_cast<size_t>(consumed) * sourceChannels,
                         static_cast<size_t>(stageFrames_) * sourceChannels * sizeof(float));
          }
          consumedSinceBase_.fetch_add(consumed, std::memory_order_relaxed);
        }
        MapChannels(resampled_.data(), output, produced, sourceChannels, outputChannels_);
      } else {
        const int32_t received = static_cast<int32_t>(
            ring_.read(resampled_.data(), static_cast<size_t>(workingFrames) * sourceChannels) /
            sourceChannels);
        MapChannels(resampled_.data(), output, received, sourceChannels, outputChannels_);
        produced = received;
        consumedSinceBase_.fetch_add(produced, std::memory_order_relaxed);
      }

      const bool endOfStream = endOfStream_.load(std::memory_order_relaxed);
      if (produced < frames && !(endOfStream && produced == 0)) {
        underrunEvents_.fetch_add(1, std::memory_order_relaxed);
        underrunFrames_.fetch_add(frames - produced, std::memory_order_relaxed);
      }
      if (endOfStream && produced == 0 && queuedFrames() == 0 && stageFrames_ == 0) {
        setState(EngineState::Completed);
      }
    }
  }

  renderedFrames_.fetch_add(frames, std::memory_order_relaxed);
  processor_.process(output, frames);
  rendering_.store(false, std::memory_order_release);
}

void AudioEngine::setState(EngineState state) noexcept {
  state_.store(static_cast<int32_t>(state), std::memory_order_relaxed);
}

void AudioEngine::setError(EngineError error) noexcept {
  error_.store(static_cast<int32_t>(error), std::memory_order_relaxed);
}

EngineMetrics AudioEngine::metrics() const {
  EngineMetrics result;
  result.positionFrames = positionBaseFrames_.load(std::memory_order_relaxed) +
                          consumedSinceBase_.load(std::memory_order_relaxed);
  result.renderedFrames = renderedFrames_.load(std::memory_order_relaxed);
  result.underrunEvents = underrunEvents_.load(std::memory_order_relaxed);
  result.underrunFrames = underrunFrames_.load(std::memory_order_relaxed);
  result.clippedSamples = processor_.clippedSamples();
  result.queueFullEvents = queueFullEvents_.load(std::memory_order_relaxed);
  result.queuedFrames = queuedFrames();
  result.state = state_.load(std::memory_order_relaxed);
  result.outputSampleRate = sink_ != nullptr ? sink_->sampleRate() : 0;
  result.resamplingActive = resampling_ ? 1 : 0;
  result.outputChannels = outputChannels_;
  result.errorCode = error_.load(std::memory_order_relaxed);
  result.blockPeak = processor_.blockPeak();
  result.sessionPeak = processor_.sessionPeak();
  result.gain = processor_.gain();
  result.endOfStream = endOfStream_.load(std::memory_order_relaxed) ? 1 : 0;

  if (prepared_ && sink_ != nullptr && sink_->streamDisconnected()) {
    result.state = static_cast<int32_t>(EngineState::Error);
    result.errorCode = static_cast<int32_t>(EngineError::StreamDisconnected);
  }
  return result;
}

}  // namespace clarity
