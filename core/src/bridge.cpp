#include "timecode/bridge.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace timecode {
namespace {

FrameRate rateFromMtc(MtcRateCode code) noexcept {
  switch (code) {
    case MtcRateCode::Fps24:
      return FrameRate::from(RateId::Fps24);
    case MtcRateCode::Fps25:
      return FrameRate::from(RateId::Fps25);
    case MtcRateCode::Fps29_97Drop:
      return FrameRate::from(RateId::Fps29_97Df);
    case MtcRateCode::Fps30:
    default:
      return FrameRate::from(RateId::Fps30);
  }
}

}  // namespace

void LtcToMtcBridge::configure(const BridgeConfig& config) noexcept {
  config_ = config;
  decoder_.configure({config.sampleRate, config.rate, 0.01F, 0.15F,
                      config.freewheelFrames});
  midi_.clear();
  status_ = {};
  mtcRate_ = mapToMtc(config.rate, config.mappingPolicy);
  if (!mtcRate_) {
    status_.state = BridgeState::UnsupportedRate;
  }
  nextQuarterSample_ = 0;
  nextQuarterExact_ = 0.0L;
  samplePosition_ = 0;
  quarterIndex_ = 0;
  sequenceReady_ = false;
}

void LtcToMtcBridge::processAudio(std::span<const float> input) noexcept {
  const auto blockStart = samplePosition_;
  decoder_.process(input);
  FrameStamp frame{};
  while (decoder_.popFrame(frame)) {
    const bool acquired = status_.state != BridgeState::Locked;
    status_.state =
        mtcRate_ ? BridgeState::Locked : BridgeState::UnsupportedRate;
    status_.value = frame.value;
    status_.direction = frame.direction;
    status_.samplePosition = frame.samplePosition;
    status_.latencyFrames = 2.0;
    if (!mtcRate_) {
      continue;
    }
    if (!sequenceReady_) {
      sequence_.set(frame.value, *mtcRate_, frame.direction);
      nextQuarterExact_ = static_cast<long double>(frame.samplePosition);
      nextQuarterSample_ = frame.samplePosition;
      quarterIndex_ = 0;
      sequenceReady_ = true;
    }
    if (acquired) {
      auto full = makeFullFrame(frame.value, *mtcRate_);
      full.sampleOffset =
          frame.samplePosition >= blockStart
              ? static_cast<std::uint32_t>(frame.samplePosition - blockStart)
              : 0;
      if (!midi_.push(full)) {
        ++status_.droppedEvents;
      }
    }
  }
  schedule(blockStart, static_cast<std::uint32_t>(input.size()));
  samplePosition_ += input.size();
}

void LtcToMtcBridge::schedule(std::uint64_t blockStart,
                              std::uint32_t blockSize) noexcept {
  if (!sequenceReady_ || !mtcRate_) {
    return;
  }
  const auto blockEnd = blockStart + blockSize;
  const auto quarterInterval =
      static_cast<long double>(config_.sampleRate) /
      (config_.rate.clock.value() * 4.0L);
  while (nextQuarterSample_ < blockEnd) {
    if (nextQuarterSample_ >= blockStart) {
      if (quarterIndex_ != 0 && (quarterIndex_ % 8U) == 0) {
        sequence_.set(status_.value, *mtcRate_, status_.direction);
      }
      auto event = sequence_.next(
          static_cast<std::uint32_t>(nextQuarterSample_ - blockStart));
      if (!midi_.push(event)) {
        ++status_.droppedEvents;
      }
      ++quarterIndex_;
    }
    nextQuarterExact_ += quarterInterval;
    nextQuarterSample_ =
        static_cast<std::uint64_t>(std::llround(nextQuarterExact_));
  }
}

bool LtcToMtcBridge::popMidi(MidiEvent& event) noexcept {
  return midi_.pop(event);
}

void MtcToLtcBridge::configure(const BridgeConfig& config) noexcept {
  config_ = config;
  mtc_.reset();
  encoder_.configure({config.sampleRate, config.rate, config.ltcAmplitude,
                      false, Direction::Forward});
  clock_.configure(config.sampleRate, config.rate);
  status_ = {};
  lastMtcSample_ = 0;
  haveMtc_ = false;
}

void MtcToLtcBridge::processMidi(std::span<const std::uint8_t> bytes,
                                 std::uint64_t sampleTimestamp) noexcept {
  MtcDecodedFrame frame{};
  const auto decoded =
      !bytes.empty() && bytes[0] == 0xF0
          ? mtc_.processSysEx(bytes, sampleTimestamp, frame)
          : mtc_.processShortMessage(bytes, sampleTimestamp, frame);
  if (decoded) {
    accept(frame);
  }
}

void MtcToLtcBridge::accept(const MtcDecodedFrame& decoded) noexcept {
  const auto incomingRate = rateFromMtc(decoded.rate);
  const auto configuredCode =
      mapToMtc(config_.rate, config_.mappingPolicy);
  if (!configuredCode || *configuredCode != decoded.rate) {
    status_.state = BridgeState::UnsupportedRate;
    return;
  }

  auto compensated = decoded.value;
  if (!decoded.fullFrame) {
    compensated =
        addFrames(decoded.value,
                  decoded.direction == Direction::Reverse ? -2 : 2,
                  incomingRate);
  }
  const auto current = encoder_.currentFrame();
  const auto error =
      toFrameNumber(compensated, config_.rate) -
      toFrameNumber(current.value, config_.rate);
  const bool hardLocate = decoded.fullFrame || !haveMtc_ ||
                          std::llabs(error) > 2;

  clock_.setDirection(decoded.fullFrame ? Direction::Stopped
                                        : decoded.direction);
  clock_.discipline(compensated, decoded.timestamp, hardLocate);
  encoder_.setDirection(decoded.fullFrame ? Direction::Stopped
                                          : decoded.direction);
  if (hardLocate) {
    FrameStamp frame{};
    frame.value = compensated;
    frame.rate = config_.rate;
    frame.flags.dropFrame = config_.rate.dropFrame;
    frame.direction = decoded.direction;
    frame.samplePosition = decoded.timestamp;
    encoder_.locate(frame);
  }

  haveMtc_ = true;
  lastMtcSample_ = decoded.timestamp;
  status_.state = BridgeState::Locked;
  status_.value = compensated;
  status_.direction = decoded.direction;
  status_.samplePosition = decoded.timestamp;
  status_.latencyFrames = decoded.fullFrame ? 0.0 : 2.0;
}

void MtcToLtcBridge::renderAudio(std::span<float> output) noexcept {
  if (!haveMtc_) {
    std::fill(output.begin(), output.end(), 0.0F);
    status_.state = BridgeState::Unlocked;
    status_.samplePosition += output.size();
    return;
  }
  encoder_.render(output);
  clock_.advance(static_cast<std::uint32_t>(output.size()));
  status_.value = encoder_.currentFrame().value;
  status_.samplePosition += output.size();

  const auto timeout = static_cast<std::uint64_t>(
      std::ceil(config_.freewheelFrames * config_.sampleRate /
                config_.rate.clock.value()));
  if (status_.samplePosition > lastMtcSample_ + timeout) {
    status_.state = BridgeState::Freewheeling;
  }
}

}  // namespace timecode
