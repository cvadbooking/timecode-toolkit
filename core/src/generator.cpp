#include "timecode/generator.hpp"

#include <algorithm>
#include <cmath>

namespace timecode {

void SynchronizedGenerator::configure(
    const GeneratorConfig& config) noexcept {
  config_ = config;
  config_.sampleRate =
      config.sampleRate > 1.0 ? config.sampleRate : 48000.0;
  config_.ltcAmplitude = std::clamp(config.ltcAmplitude, 0.0F, 1.0F);
  mtcRate_ = mapToMtc(config_.rate, config_.mappingPolicy);
  midi_.clear();
  value_ = {};
  epochFrame_ = 0;
  epochSample_ = 0;
  samplePosition_ = 0;
  nextQuarterExact_ = 0.0L;
  nextQuarterSample_ = 0;
  quarterIndex_ = 0;
  droppedEvents_ = 0;
  running_ = false;
  encoder_.configure({config_.sampleRate, config_.rate,
                      config_.ltcAmplitude, false, Direction::Stopped});
  FrameStamp frame{};
  frame.value = value_;
  frame.rate = config_.rate;
  encoder_.locate(frame);
}

bool SynchronizedGenerator::locate(Timecode value) noexcept {
  if (!isValid(value, config_.rate)) {
    return false;
  }
  value_ = value;
  epochFrame_ = toFrameNumber(value_, config_.rate);
  epochSample_ = samplePosition_;
  nextQuarterExact_ = static_cast<long double>(samplePosition_);
  nextQuarterSample_ = samplePosition_;
  quarterIndex_ = 0;

  FrameStamp frame{};
  frame.value = value_;
  frame.rate = config_.rate;
  frame.flags.dropFrame = config_.rate.dropFrame;
  frame.direction = running_ ? Direction::Forward : Direction::Stopped;
  frame.samplePosition = samplePosition_;
  encoder_.locate(frame);
  encoder_.setDirection(running_ ? Direction::Forward : Direction::Stopped);
  emitFullFrame();
  return true;
}

void SynchronizedGenerator::start() noexcept {
  if (running_) {
    return;
  }
  epochFrame_ = toFrameNumber(value_, config_.rate);
  epochSample_ = samplePosition_;
  nextQuarterExact_ = static_cast<long double>(samplePosition_);
  nextQuarterSample_ = samplePosition_;
  quarterIndex_ = 0;

  FrameStamp frame{};
  frame.value = value_;
  frame.rate = config_.rate;
  frame.flags.dropFrame = config_.rate.dropFrame;
  frame.direction = Direction::Forward;
  frame.samplePosition = samplePosition_;
  encoder_.locate(frame);
  encoder_.setDirection(Direction::Forward);
  running_ = true;
  emitFullFrame();
}

void SynchronizedGenerator::stop() noexcept {
  if (!running_) {
    return;
  }
  value_ = timecodeAt(samplePosition_);
  encoder_.setDirection(Direction::Stopped);
  running_ = false;
}

void SynchronizedGenerator::setAmplitude(float amplitude) noexcept {
  config_.ltcAmplitude = std::clamp(amplitude, 0.0F, 1.0F);
  encoder_.setAmplitude(config_.ltcAmplitude);
}

void SynchronizedGenerator::render(std::span<float> output) noexcept {
  if (!running_) {
    std::fill(output.begin(), output.end(), 0.0F);
    samplePosition_ += output.size();
    return;
  }

  const auto blockStart = samplePosition_;
  const auto blockEnd = blockStart + output.size();
  if (mtcRate_) {
    const auto quarterInterval =
        static_cast<long double>(config_.sampleRate) /
        (config_.rate.clock.value() * 4.0L);
    while (nextQuarterSample_ < blockEnd) {
      if ((quarterIndex_ % 8U) == 0) {
        sequence_.set(timecodeAt(nextQuarterSample_), *mtcRate_,
                      Direction::Forward);
      }
      auto event = sequence_.next(
          nextQuarterSample_ >= blockStart
              ? static_cast<std::uint32_t>(nextQuarterSample_ - blockStart)
              : 0);
      if (!midi_.push(event)) {
        ++droppedEvents_;
      }
      ++quarterIndex_;
      nextQuarterExact_ += quarterInterval;
      nextQuarterSample_ =
          static_cast<std::uint64_t>(std::llround(nextQuarterExact_));
    }
  }

  encoder_.render(output);
  samplePosition_ = blockEnd;
  value_ = timecodeAt(samplePosition_);
}

bool SynchronizedGenerator::popMidi(MidiEvent& event) noexcept {
  return midi_.pop(event);
}

GeneratorStatus SynchronizedGenerator::status() const noexcept {
  return {value_, running_, mtcRate_.has_value(), samplePosition_,
          droppedEvents_};
}

Timecode SynchronizedGenerator::timecodeAt(
    std::uint64_t sample) const noexcept {
  const auto delta = sample >= epochSample_ ? sample - epochSample_ : 0;
  const auto frameDelta = static_cast<std::int64_t>(std::floor(
      static_cast<long double>(delta) * config_.rate.clock.numerator /
      (static_cast<long double>(config_.sampleRate) *
       config_.rate.clock.denominator)));
  return fromFrameNumber(epochFrame_ + frameDelta, config_.rate);
}

void SynchronizedGenerator::emitFullFrame() noexcept {
  if (!mtcRate_) {
    return;
  }
  if (!midi_.push(makeFullFrame(value_, *mtcRate_))) {
    ++droppedEvents_;
  }
}

}  // namespace timecode
