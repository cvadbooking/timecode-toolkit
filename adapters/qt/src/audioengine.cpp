#include "audioengine.hpp"

#include <QAudioSink>
#include <QAudioSource>
#include <QMediaDevices>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

class AudioEngine::OutputDevice final : public QIODevice {
 public:
  explicit OutputDevice(AudioEngine& engine) : engine_(engine) {}

  qint64 readData(char* data, qint64 maxSize) override {
    return engine_.renderOutput(data, maxSize);
  }
  qint64 writeData(const char*, qint64) override { return -1; }

 private:
  AudioEngine& engine_;
};

AudioEngine::AudioEngine(QObject* parent) : QObject(parent) {
  mono_.reserve(65536);
  rendered_.reserve(65536);
}

AudioEngine::~AudioEngine() { stop(); }

QAudioFormat AudioEngine::chooseFormat(const QAudioDevice& device,
                                       int requiredChannels) const {
  const auto preferred = device.preferredFormat();
  const auto channels =
      std::clamp(requiredChannels, std::max(1, device.minimumChannelCount()),
                 std::max(1, device.maximumChannelCount()));
  for (const auto sampleRate : {48000, preferred.sampleRate()}) {
    for (const auto sampleFormat :
         {QAudioFormat::Float, QAudioFormat::Int16}) {
      QAudioFormat requested;
      requested.setSampleRate(sampleRate);
      requested.setChannelCount(channels);
      requested.setSampleFormat(sampleFormat);
      if (device.isFormatSupported(requested)) {
        return requested;
      }
    }
  }
  return preferred;
}

bool AudioEngine::start(const QAudioDevice& input, const QAudioDevice& output,
                        const Settings& settings) {
  stop();
  settings_ = settings;
  const auto& device =
      settings.mode == Mode::LtcToMtc ? input : output;
  if (device.isNull()) {
    error_ = settings.mode == Mode::LtcToMtc
                 ? tr("No audio input device is available.")
                 : tr("No audio output device is available.");
    emit errorOccurred(error_);
    return false;
  }

  const auto requiredChannels =
      settings.mode == Mode::LtcToMtc
          ? static_cast<int>(settings.channel + 1)
          : std::max(1, device.preferredFormat().channelCount());
  format_ = chooseFormat(device, requiredChannels);
  if (format_.sampleFormat() != QAudioFormat::Float &&
      format_.sampleFormat() != QAudioFormat::Int16) {
    error_ = tr("The selected device does not expose float or 16-bit PCM.");
    emit errorOccurred(error_);
    return false;
  }
  if (settings.mode == Mode::LtcToMtc &&
      settings.channel >=
          static_cast<std::uint32_t>(format_.channelCount())) {
    error_ = tr("The selected channel is unavailable in the device's "
                "supported PCM formats.");
    emit errorOccurred(error_);
    return false;
  }

  timecode::BridgeConfig config;
  config.sampleRate = format_.sampleRate();
  config.rate = settings.rate;
  config.freewheelFrames = settings.freewheelFrames;
  config.ltcAmplitude = std::clamp(settings.level, 0.0F, 1.0F);
  ltcToMtc_.configure(config);
  mtcToLtc_.configure(config);
  midiRead_.store(0, std::memory_order_relaxed);
  midiWrite_.store(0, std::memory_order_relaxed);
  renderedSamples_.store(0, std::memory_order_relaxed);
  adapterDrops_.store(0, std::memory_order_relaxed);
  publish({});

  if (settings.mode == Mode::LtcToMtc) {
    source_ = std::make_unique<QAudioSource>(input, format_);
    inputDevice_ = source_->start();
    if (!inputDevice_) {
      error_ = tr("Could not start the selected audio input.");
      source_.reset();
      emit errorOccurred(error_);
      return false;
    }
    connect(inputDevice_, &QIODevice::readyRead, this,
            &AudioEngine::consumeInput);
  } else {
    outputDevice_ = std::make_unique<OutputDevice>(*this);
    outputDevice_->open(QIODevice::ReadOnly);
    sink_ = std::make_unique<QAudioSink>(output, format_);
    sink_->start(outputDevice_.get());
    if (sink_->error() != QAudio::NoError) {
      error_ = tr("Could not start the selected audio output.");
      sink_.reset();
      outputDevice_.reset();
      emit errorOccurred(error_);
      return false;
    }
  }

  error_.clear();
  running_ = true;
  emit runningChanged(true);
  return true;
}

void AudioEngine::stop() {
  if (source_) {
    source_->stop();
  }
  if (sink_) {
    sink_->stop();
  }
  inputDevice_ = nullptr;
  source_.reset();
  sink_.reset();
  if (outputDevice_) {
    outputDevice_->close();
  }
  outputDevice_.reset();
  if (running_) {
    running_ = false;
    emit runningChanged(false);
  }
}

void AudioEngine::setMidiOutput(
    std::function<void(std::span<const std::uint8_t>)> output) {
  midiOutput_ = std::move(output);
}

void AudioEngine::consumeInput() {
  if (!inputDevice_ || settings_.mode != Mode::LtcToMtc) {
    return;
  }
  const auto bytes = inputDevice_->readAll();
  const auto channels = std::max(1, format_.channelCount());
  const auto bytesPerSample = format_.bytesPerSample();
  const auto frameBytes = channels * bytesPerSample;
  if (frameBytes <= 0) {
    return;
  }
  const auto frameCount = bytes.size() / frameBytes;
  mono_.resize(static_cast<std::size_t>(frameCount));
  const auto selected =
      std::min<int>(settings_.channel, channels - 1);
  float peak = 0.0F;

  for (qsizetype frame = 0; frame < frameCount; ++frame) {
    const auto offset = frame * frameBytes + selected * bytesPerSample;
    float sample = 0.0F;
    if (format_.sampleFormat() == QAudioFormat::Float) {
      std::memcpy(&sample, bytes.constData() + offset, sizeof(sample));
    } else {
      std::int16_t pcm = 0;
      std::memcpy(&pcm, bytes.constData() + offset, sizeof(pcm));
      sample = static_cast<float>(pcm) /
               static_cast<float>(std::numeric_limits<std::int16_t>::max());
    }
    mono_[static_cast<std::size_t>(frame)] = sample;
    peak = std::max(peak, std::fabs(sample));
  }

  ltcToMtc_.processAudio(mono_);
  timecode::MidiEvent event;
  while (ltcToMtc_.popMidi(event)) {
    if (midiOutput_) {
      midiOutput_(
          std::span<const std::uint8_t>(event.bytes.data(), event.size));
    } else {
      adapterDrops_.fetch_add(1, std::memory_order_relaxed);
    }
  }
  inputPeak_.store(peak, std::memory_order_relaxed);
  publish(ltcToMtc_.status());
}

qint64 AudioEngine::renderOutput(char* data, qint64 maxSize) noexcept {
  if (maxSize <= 0) {
    return 0;
  }
  const auto channels = std::max(1, format_.channelCount());
  const auto bytesPerSample = format_.bytesPerSample();
  const auto frameBytes = channels * bytesPerSample;
  const auto frameCount = frameBytes > 0 ? maxSize / frameBytes : 0;
  if (frameCount <= 0) {
    std::memset(data, 0, static_cast<std::size_t>(maxSize));
    return maxSize;
  }

  QueuedMidi message;
  while (popMidi(message)) {
    mtcToLtc_.processMidi(
        std::span<const std::uint8_t>(message.bytes.data(), message.size),
        message.timestamp);
  }

  rendered_.resize(static_cast<std::size_t>(frameCount));
  mtcToLtc_.renderAudio(rendered_);
  for (qint64 frame = 0; frame < frameCount; ++frame) {
    const auto sample = rendered_[static_cast<std::size_t>(frame)];
    for (int channel = 0; channel < channels; ++channel) {
      const auto offset = frame * frameBytes + channel * bytesPerSample;
      if (format_.sampleFormat() == QAudioFormat::Float) {
        std::memcpy(data + offset, &sample, sizeof(sample));
      } else {
        const auto pcm = static_cast<std::int16_t>(
            std::clamp(sample, -1.0F, 1.0F) *
            std::numeric_limits<std::int16_t>::max());
        std::memcpy(data + offset, &pcm, sizeof(pcm));
      }
    }
  }
  const auto written = frameCount * frameBytes;
  if (written < maxSize) {
    std::memset(data + written, 0,
                static_cast<std::size_t>(maxSize - written));
  }
  renderedSamples_.fetch_add(static_cast<std::uint64_t>(frameCount),
                            std::memory_order_relaxed);
  publish(mtcToLtc_.status());
  return maxSize;
}

void AudioEngine::enqueueMidi(
    std::span<const std::uint8_t> message) noexcept {
  if (message.empty() || message.size() > QueuedMidi{}.bytes.size()) {
    adapterDrops_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  QueuedMidi queued{};
  std::copy(message.begin(), message.end(), queued.bytes.begin());
  queued.size = static_cast<std::uint16_t>(message.size());
  queued.timestamp = renderedSamples_.load(std::memory_order_relaxed);
  if (!midiQueue_.push(queued)) {
    adapterDrops_.fetch_add(1, std::memory_order_relaxed);
  }
}

bool AudioEngine::popMidi(QueuedMidi& message) noexcept {
  return midiQueue_.pop(message);
}

void AudioEngine::publish(const timecode::BridgeStatus& status) noexcept {
  state_.store(static_cast<int>(status.state), std::memory_order_relaxed);
  hours_.store(status.value.hours, std::memory_order_relaxed);
  minutes_.store(status.value.minutes, std::memory_order_relaxed);
  seconds_.store(status.value.seconds, std::memory_order_relaxed);
  frames_.store(status.value.frames, std::memory_order_relaxed);
  direction_.store(static_cast<int>(status.direction),
                   std::memory_order_relaxed);
  coreDrops_.store(status.droppedEvents, std::memory_order_relaxed);
  latencyFrames_.store(status.latencyFrames, std::memory_order_relaxed);
}

AudioEngine::Snapshot AudioEngine::snapshot() const noexcept {
  Snapshot result;
  result.state =
      static_cast<timecode::BridgeState>(state_.load(std::memory_order_relaxed));
  result.value.hours =
      static_cast<std::uint8_t>(hours_.load(std::memory_order_relaxed));
  result.value.minutes =
      static_cast<std::uint8_t>(minutes_.load(std::memory_order_relaxed));
  result.value.seconds =
      static_cast<std::uint8_t>(seconds_.load(std::memory_order_relaxed));
  result.value.frames =
      static_cast<std::uint8_t>(frames_.load(std::memory_order_relaxed));
  result.direction = static_cast<timecode::Direction>(
      direction_.load(std::memory_order_relaxed));
  result.droppedEvents =
      coreDrops_.load(std::memory_order_relaxed) +
      adapterDrops_.load(std::memory_order_relaxed);
  result.latencyFrames =
      latencyFrames_.load(std::memory_order_relaxed);
  result.inputPeak = inputPeak_.load(std::memory_order_relaxed);
  return result;
}
