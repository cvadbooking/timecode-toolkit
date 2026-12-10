#include "timecode/ltc.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace timecode {
namespace {

constexpr std::array<std::uint8_t, 16> kSync{
    0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1};

void putBcd(LtcBits& bits, std::size_t offset, std::uint8_t value,
            std::uint8_t unitsBits, std::uint8_t tensBits) noexcept {
  const auto units = static_cast<std::uint8_t>(value % 10);
  const auto tens = static_cast<std::uint8_t>(value / 10);
  for (std::uint8_t i = 0; i < unitsBits; ++i) {
    bits[offset + i] = (units >> i) & 1U;
  }
  for (std::uint8_t i = 0; i < tensBits; ++i) {
    bits[offset + 8 + i] = (tens >> i) & 1U;
  }
}

std::uint8_t getBcd(const LtcBits& bits, std::size_t offset,
                    std::uint8_t unitsBits, std::uint8_t tensBits) noexcept {
  std::uint8_t units = 0;
  std::uint8_t tens = 0;
  for (std::uint8_t i = 0; i < unitsBits; ++i) {
    units |= static_cast<std::uint8_t>(bits[offset + i] << i);
  }
  for (std::uint8_t i = 0; i < tensBits; ++i) {
    tens |= static_cast<std::uint8_t>(bits[offset + 8 + i] << i);
  }
  return static_cast<std::uint8_t>(tens * 10 + units);
}

bool hasSync(const LtcBits& bits) noexcept {
  return std::equal(kSync.begin(), kSync.end(), bits.begin() + 64);
}

}  // namespace

LtcBits packLtcFrame(const FrameStamp& frame) noexcept {
  LtcBits bits{};
  putBcd(bits, 0, frame.value.frames, 4, 2);
  putBcd(bits, 16, frame.value.seconds, 4, 3);
  putBcd(bits, 32, frame.value.minutes, 4, 3);
  putBcd(bits, 48, frame.value.hours, 4, 2);

  constexpr std::array<std::size_t, 8> userOffsets{4, 12, 20, 28,
                                                   36, 44, 52, 60};
  for (std::size_t nibble = 0; nibble < userOffsets.size(); ++nibble) {
    for (std::size_t bit = 0; bit < 4; ++bit) {
      bits[userOffsets[nibble] + bit] =
          (frame.userBits[nibble] >> bit) & 1U;
    }
  }

  bits[10] = frame.flags.dropFrame || frame.rate.dropFrame;
  bits[11] = frame.flags.colorFrame;
  const bool is25 = frame.rate.nominal == 25;
  const auto bgf0Bit = is25 ? 27U : 43U;
  const auto bgf1Bit = 58U;
  const auto bgf2Bit = is25 ? 43U : 59U;
  const auto parityBit = is25 ? 59U : 27U;
  bits[bgf0Bit] = frame.flags.binaryGroupFlags & 1U;
  bits[bgf1Bit] = (frame.flags.binaryGroupFlags >> 1U) & 1U;
  bits[bgf2Bit] = (frame.flags.binaryGroupFlags >> 2U) & 1U;
  bits[parityBit] = 0;
  std::copy(kSync.begin(), kSync.end(), bits.begin() + 64);
  unsigned ones = 0;
  for (const auto bit : bits) {
    ones += bit;
  }
  // The correction bit makes the total count of zeroes (and ones) even.
  if ((ones % 2U) != 0) {
    bits[parityBit] = 1;
  } else {
    bits[parityBit] = 0;
  }
  return bits;
}

bool unpackLtcFrame(const LtcBits& bits, FrameRate rate,
                    FrameStamp& frame) noexcept {
  if (!hasSync(bits)) {
    return false;
  }

  FrameStamp result{};
  result.rate = rate;
  result.value.frames = getBcd(bits, 0, 4, 2);
  result.value.seconds = getBcd(bits, 16, 4, 3);
  result.value.minutes = getBcd(bits, 32, 4, 3);
  result.value.hours = getBcd(bits, 48, 4, 2);
  if (!isValid(result.value, rate)) {
    return false;
  }

  constexpr std::array<std::size_t, 8> userOffsets{4, 12, 20, 28,
                                                   36, 44, 52, 60};
  for (std::size_t nibble = 0; nibble < userOffsets.size(); ++nibble) {
    for (std::size_t bit = 0; bit < 4; ++bit) {
      result.userBits[nibble] |=
          static_cast<std::uint8_t>(bits[userOffsets[nibble] + bit] << bit);
    }
  }
  result.flags.dropFrame = bits[10] != 0;
  result.flags.colorFrame = bits[11] != 0;
  const bool is25 = rate.nominal == 25;
  const auto bgf0Bit = is25 ? 27U : 43U;
  const auto bgf2Bit = is25 ? 43U : 59U;
  result.flags.binaryGroupFlags = static_cast<std::uint8_t>(
      bits[bgf0Bit] | (bits[58] << 1U) | (bits[bgf2Bit] << 2U));
  frame = result;
  return true;
}

void LtcEncoder::configure(const LtcEncoderConfig& config) noexcept {
  config_ = config;
  config_.sampleRate =
      config.sampleRate > 1.0 ? config.sampleRate : 48000.0;
  config_.amplitude = std::clamp(config.amplitude, 0.0F, 1.0F);
  frame_.rate = config_.rate;
  frame_.flags.dropFrame = config_.rate.dropFrame;
  frame_.direction = config_.direction;
  bitIndex_ = 0;
  bitPhase_ = 0.0L;
  midpointToggled_ = false;
  level_ = config_.inverted ? config_.amplitude : -config_.amplitude;
  loadFrame();
  level_ = -level_;
}

void LtcEncoder::locate(const FrameStamp& frame) noexcept {
  frame_ = frame;
  frame_.rate = config_.rate;
  frame_.direction = config_.direction;
  bitIndex_ = 0;
  bitPhase_ = 0.0L;
  midpointToggled_ = false;
  loadFrame();
}

void LtcEncoder::setDirection(Direction direction) noexcept {
  config_.direction = direction;
  frame_.direction = direction;
}

void LtcEncoder::setAmplitude(float amplitude) noexcept {
  const auto old = config_.amplitude;
  config_.amplitude = std::clamp(amplitude, 0.0F, 1.0F);
  if (old > 0.0F) {
    level_ = std::copysign(config_.amplitude, level_);
  }
}

void LtcEncoder::loadFrame() noexcept {
  bits_ = packLtcFrame(frame_);
  if (config_.direction == Direction::Reverse) {
    std::reverse(bits_.begin(), bits_.end());
  }
}

void LtcEncoder::advanceBit() noexcept {
  bitIndex_ = static_cast<std::uint8_t>(bitIndex_ + 1);
  if (bitIndex_ == 80) {
    bitIndex_ = 0;
    const auto delta =
        config_.direction == Direction::Reverse ? -1 : 1;
    frame_.value = addFrames(frame_.value, delta, config_.rate);
    loadFrame();
  }
  level_ = -level_;
  midpointToggled_ = false;
}

void LtcEncoder::render(std::span<float> output) noexcept {
  if (config_.direction == Direction::Stopped) {
    std::fill(output.begin(), output.end(), 0.0F);
    return;
  }
  const auto bitIncrement =
      static_cast<long double>(config_.rate.clock.value() * 80.0) /
      config_.sampleRate;
  for (auto& sample : output) {
    sample = level_;
    const auto previous = bitPhase_;
    bitPhase_ += bitIncrement;
    if (bits_[bitIndex_] != 0 && !midpointToggled_ && previous < 0.5L &&
        bitPhase_ >= 0.5L) {
      level_ = -level_;
      midpointToggled_ = true;
    }
    while (bitPhase_ >= 1.0L) {
      bitPhase_ -= 1.0L;
      advanceBit();
    }
    ++frame_.samplePosition;
  }
}

void LtcDecoder::configure(const LtcDecoderConfig& config) noexcept {
  config_ = config;
  config_.sampleRate =
      config.sampleRate > 1.0 ? config.sampleRate : 48000.0;
  halfBitEstimate_ =
      config_.sampleRate / (config_.rate.clock.value() * 160.0);
  reset();
}

void LtcDecoder::reset() noexcept {
  frames_.clear();
  status_ = {};
  bitWindow_.fill(0);
  bitCount_ = 0;
  bitWrite_ = 0;
  samplePosition_ = 0;
  lastEdgeSample_ = 0;
  envelope_ = 0.0F;
  dc_ = 0.0F;
  polarity_ = 0;
  haveEdge_ = false;
  pendingShort_ = false;
}

void LtcDecoder::process(std::span<const float> input) noexcept {
  for (const auto sample : input) {
    dc_ += 0.0005F * (sample - dc_);
    const auto centered = sample - dc_;
    envelope_ += 0.01F * (std::fabs(centered) - envelope_);
    const auto threshold =
        std::max(config_.minimumLevel, envelope_ * config_.hysteresis);

    int nextPolarity = polarity_;
    if (centered > threshold) {
      nextPolarity = 1;
    } else if (centered < -threshold) {
      nextPolarity = -1;
    }

    if (polarity_ != 0 && nextPolarity != polarity_) {
      ++status_.edges;
      if (haveEdge_) {
        const auto interval =
            static_cast<double>(samplePosition_ - lastEdgeSample_);
        const auto ratio = interval / halfBitEstimate_;
        if (ratio >= 0.55 && ratio <= 1.45) {
          halfBitEstimate_ = halfBitEstimate_ * 0.98 + interval * 0.02;
          if (pendingShort_) {
            acceptBit(1);
            pendingShort_ = false;
          } else {
            pendingShort_ = true;
          }
        } else if (ratio > 1.45 && ratio <= 2.8) {
          halfBitEstimate_ =
              halfBitEstimate_ * 0.98 + (interval * 0.5) * 0.02;
          if (pendingShort_) {
            ++status_.rejectedIntervals;
            pendingShort_ = false;
          }
          acceptBit(0);
        } else {
          ++status_.rejectedIntervals;
          pendingShort_ = false;
          status_.locked = false;
        }
      }
      lastEdgeSample_ = samplePosition_;
      haveEdge_ = true;
    }
    polarity_ = nextPolarity;
    ++samplePosition_;
  }
}

bool LtcDecoder::popFrame(FrameStamp& frame) noexcept {
  return frames_.pop(frame);
}

void LtcDecoder::acceptBit(std::uint8_t bit) noexcept {
  bitWindow_[bitWrite_] = bit;
  bitWrite_ = (bitWrite_ + 1) % bitWindow_.size();
  bitCount_ = std::min(bitCount_ + 1, bitWindow_.size());
  if (bitCount_ == bitWindow_.size()) {
    inspectSync();
  }
}

void LtcDecoder::inspectSync() noexcept {
  LtcBits candidate{};
  for (std::size_t i = 0; i < candidate.size(); ++i) {
    candidate[i] = bitWindow_[(bitWrite_ + i) % bitWindow_.size()];
  }

  bool reverse = false;
  if (!hasSync(candidate)) {
    auto reversed = candidate;
    std::reverse(reversed.begin(), reversed.end());
    if (!hasSync(reversed)) {
      return;
    }
    candidate = reversed;
    reverse = true;
  }

  FrameStamp frame{};
  if (!unpackLtcFrame(candidate, config_.rate, frame)) {
    return;
  }
  frame.direction = reverse ? Direction::Reverse : Direction::Forward;
  frame.samplePosition = samplePosition_;
  const auto total = status_.edges + status_.rejectedIntervals;
  frame.confidence =
      total == 0
          ? 0.0F
          : std::clamp(1.0F - static_cast<float>(status_.rejectedIntervals) /
                                  static_cast<float>(total),
                       0.0F, 1.0F);
  frame.discontinuity =
      status_.locked ? Discontinuity::None : Discontinuity::Acquired;
  status_.locked = true;
  status_.confidence = frame.confidence;
  ++status_.decodedFrames;
  (void)frames_.push(frame);
}

}  // namespace timecode
