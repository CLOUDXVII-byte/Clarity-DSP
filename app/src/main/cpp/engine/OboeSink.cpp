#include "engine/OboeSink.h"

#include <chrono>
#include <cstring>
#include <functional>
#include <thread>

namespace clarity {
namespace {

// Bounded wait for an asynchronous stream state change. Called from control
// threads only.
bool WaitForState(const std::shared_ptr<oboe::AudioStream>& stream,
                  const std::function<bool(oboe::StreamState)>& predicate, int timeoutMs) {
  if (!stream) {
    return false;
  }
  for (int elapsed = 0; elapsed < timeoutMs; ++elapsed) {
    if (predicate(stream->getState())) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return predicate(stream->getState());
}

}  // namespace

OboeSink::~OboeSink() { close(); }

bool OboeSink::open(const SinkConfig& config) {
  close();
  if (config.sampleRate <= 0 || config.channels <= 0) {
    return false;
  }

  oboe::AudioStreamBuilder builder;
  builder.setDirection(oboe::Direction::Output)
      ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
      ->setSharingMode(oboe::SharingMode::Shared)
      ->setFormat(oboe::AudioFormat::Float)
      ->setChannelCount(config.channels)
      ->setSampleRate(config.sampleRate)
      ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
      ->setUsage(oboe::Usage::Media)
      ->setContentType(oboe::ContentType::Music)
      ->setDataCallback(this)
      ->setErrorCallback(this);

  oboe::Result result = builder.openStream(stream_);
  if (result != oboe::Result::OK && config.channels == 1) {
    // Some devices refuse mono output streams; stereo with duplicated channels
    // is the fallback and the engine handles the channel mapping.
    builder.setChannelCount(2);
    result = builder.openStream(stream_);
  }

  lastResult_.store(static_cast<int32_t>(result));
  if (result != oboe::Result::OK || !stream_) {
    stream_.reset();
    return false;
  }

  sampleRate_ = stream_->getSampleRate();
  channels_ = stream_->getChannelCount();
  framesPerBurst_ = stream_->getFramesPerBurst();
  disconnected_.store(false);
  return true;
}

void OboeSink::close() {
  if (stream_) {
    stream_->requestStop();
    stream_->close();
    stream_.reset();
  }
  sampleRate_ = 0;
  channels_ = 0;
  framesPerBurst_ = 0;
}

bool OboeSink::start() {
  if (!stream_ || disconnected_.load()) {
    return false;
  }
  const oboe::Result result = stream_->requestStart();
  lastResult_.store(static_cast<int32_t>(result));
  return result == oboe::Result::OK;
}

bool OboeSink::pause() {
  if (!stream_) {
    return false;
  }
  const oboe::Result result = stream_->requestPause();
  lastResult_.store(static_cast<int32_t>(result));
  if (result != oboe::Result::OK) {
    return false;
  }
  return WaitForState(stream_,
                      [](oboe::StreamState state) {
                        return state == oboe::StreamState::Paused ||
                               state == oboe::StreamState::Pausing;
                      },
                      200);
}

bool OboeSink::stop() {
  if (!stream_) {
    return false;
  }
  const oboe::Result result = stream_->requestStop();
  lastResult_.store(static_cast<int32_t>(result));
  if (result != oboe::Result::OK) {
    return false;
  }
  return WaitForState(stream_,
                      [](oboe::StreamState state) {
                        return state != oboe::StreamState::Started &&
                               state != oboe::StreamState::Starting;
                      },
                      200);
}

int32_t OboeSink::sampleRate() const { return sampleRate_; }

int32_t OboeSink::channels() const { return channels_; }

int32_t OboeSink::framesPerBurst() const { return framesPerBurst_; }

void OboeSink::setRenderCallback(RenderCallback callback, void* context) {
  context_.store(context);
  callback_.store(callback);
}

bool OboeSink::streamDisconnected() const { return disconnected_.load(); }

oboe::DataCallbackResult OboeSink::onAudioReady(oboe::AudioStream* /*stream*/, void* audioData,
                                                int32_t numFrames) {
  auto* output = static_cast<float*>(audioData);
  const RenderCallback callback = callback_.load(std::memory_order_acquire);
  if (callback != nullptr && channels_ > 0) {
    callback(context_.load(std::memory_order_acquire), output, numFrames);
  } else if (output != nullptr) {
    std::memset(output, 0,
                static_cast<size_t>(numFrames) * static_cast<size_t>(channels_) * sizeof(float));
  }
  return oboe::DataCallbackResult::Continue;
}

void OboeSink::onErrorAfterClose(oboe::AudioStream* /*stream*/, oboe::Result error) {
  // Runs on a system thread when the stream is torn down (device change, route
  // change, or server restart). The stream cannot be reused: the controller
  // rebuilds the engine when it observes the disconnected flag.
  lastResult_.store(static_cast<int32_t>(error));
  disconnected_.store(true);
}

}  // namespace clarity
