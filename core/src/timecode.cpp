#include "timecode/timecode.hpp"

#include <algorithm>
#include <cmath>

namespace timecode {
namespace {

constexpr std::int64_t kSecondsPerDay = 24 * 60 * 60;

std::int64_t framesPerDay(const FrameRate& rate) noexcept {
  const auto nominalFrames = kSecondsPerDay * rate.nominal;
  if (!rate.dropFrame) {
    return nominalFrames;
  }
  return nominalFrames - (2 * 54 * 24);
}

std::int64_t positiveModulo(std::int64_t value,
                            std::int64_t modulus) noexcept {
  const auto result = value % modulus;
  return result < 0 ? result + modulus : result;
}

}  // namespace

bool isValid(const Timecode& value, const FrameRate& rate) noexcept {
  if (value.hours >= 24 || value.minutes >= 60 || value.seconds >= 60 ||
      value.frames >= rate.nominal) {
    return false;
  }
  if (rate.dropFrame && value.seconds == 0 && (value.minutes % 10) != 0 &&
      value.frames < 2) {
    return false;
  }
  return true;
}

std::int64_t toFrameNumber(const Timecode& value,
                           const FrameRate& rate) noexcept {
  if (!isValid(value, rate)) {
    return -1;
  }
  const auto totalSeconds =
      (static_cast<std::int64_t>(value.hours) * 3600) +
      (static_cast<std::int64_t>(value.minutes) * 60) + value.seconds;
  auto result = totalSeconds * rate.nominal + value.frames;
  if (rate.dropFrame) {
    const auto totalMinutes =
        static_cast<std::int64_t>(value.hours) * 60 + value.minutes;
    result -= 2 * (totalMinutes - totalMinutes / 10);
  }
  return result;
}

Timecode fromFrameNumber(std::int64_t frame,
                         const FrameRate& rate) noexcept {
  frame = positiveModulo(frame, framesPerDay(rate));
  auto nominalFrame = frame;
  if (rate.dropFrame) {
    constexpr std::int64_t framesPer10Minutes = 17982;
    constexpr std::int64_t framesPerDropMinute = 1798;
    const auto tenMinuteBlocks = frame / framesPer10Minutes;
    const auto remainder = frame % framesPer10Minutes;
    nominalFrame += 18 * tenMinuteBlocks;
    if (remainder >= 2) {
      nominalFrame += 2 * ((remainder - 2) / framesPerDropMinute);
    }
  }

  Timecode result{};
  result.frames = static_cast<std::uint8_t>(nominalFrame % rate.nominal);
  const auto totalSeconds = nominalFrame / rate.nominal;
  result.seconds = static_cast<std::uint8_t>(totalSeconds % 60);
  result.minutes = static_cast<std::uint8_t>((totalSeconds / 60) % 60);
  result.hours = static_cast<std::uint8_t>((totalSeconds / 3600) % 24);
  return result;
}

Timecode addFrames(const Timecode& value, std::int64_t delta,
                   const FrameRate& rate) noexcept {
  const auto current = toFrameNumber(value, rate);
  return fromFrameNumber((current < 0 ? 0 : current) + delta, rate);
}

std::optional<MtcRateCode> mapToMtc(const FrameRate& rate,
                                    MtcMappingPolicy policy) noexcept {
  if (rate.mtcCode.has_value()) {
    return rate.mtcCode;
  }
  if (rate.id == RateId::Fps23_976 && policy == MtcMappingPolicy::PullDown24) {
    return MtcRateCode::Fps24;
  }
  if (rate.id == RateId::Fps29_97Ndf &&
      policy == MtcMappingPolicy::PullDown30) {
    return MtcRateCode::Fps30;
  }
  return std::nullopt;
}

void TimecodeClock::configure(double sampleRate, FrameRate rate) noexcept {
  sampleRate_ = sampleRate > 1.0 ? sampleRate : 48000.0;
  rate_ = rate;
  framePosition_ = 0.0L;
  samplePosition_ = 0;
  pendingCorrection_ = 0.0L;
}

void TimecodeClock::locate(Timecode value,
                           std::uint64_t samplePosition) noexcept {
  const auto frame = toFrameNumber(value, rate_);
  framePosition_ = static_cast<long double>(frame < 0 ? 0 : frame);
  samplePosition_ = samplePosition;
  pendingCorrection_ = 0.0L;
}

void TimecodeClock::setDirection(Direction direction) noexcept {
  direction_ = direction;
}

void TimecodeClock::setSlewLimit(double framesPerSecond) noexcept {
  slewLimit_ = std::max(0.0, framesPerSecond);
}

void TimecodeClock::discipline(Timecode observed,
                               std::uint64_t samplePosition,
                               bool hardLocate) noexcept {
  const auto observedFrame = toFrameNumber(observed, rate_);
  if (observedFrame < 0) {
    return;
  }

  const auto elapsed =
      samplePosition >= samplePosition_ ? samplePosition - samplePosition_ : 0;
  const auto direction = static_cast<int>(direction_);
  const auto projected =
      framePosition_ +
      static_cast<long double>(elapsed) * rate_.clock.value() /
          sampleRate_ * direction;
  auto difference = static_cast<long double>(observedFrame) - projected;
  const auto day = static_cast<long double>(framesPerDay(rate_));
  if (difference > day / 2) {
    difference -= day;
  } else if (difference < -day / 2) {
    difference += day;
  }

  if (hardLocate || std::fabs(difference) > rate_.nominal) {
    framePosition_ = static_cast<long double>(observedFrame);
    samplePosition_ = samplePosition;
    pendingCorrection_ = 0.0L;
  } else {
    pendingCorrection_ = difference;
  }
}

void TimecodeClock::advance(std::uint32_t samples) noexcept {
  if (direction_ == Direction::Stopped) {
    samplePosition_ += samples;
    return;
  }

  const auto seconds = static_cast<long double>(samples) / sampleRate_;
  const auto base = seconds * rate_.clock.value() *
                    static_cast<int>(direction_);
  const auto maxCorrection = seconds * slewLimit_;
  const auto correction =
      std::clamp(pendingCorrection_, -maxCorrection, maxCorrection);
  framePosition_ += base + correction;
  pendingCorrection_ -= correction;
  samplePosition_ += samples;

  const auto day = static_cast<long double>(framesPerDay(rate_));
  framePosition_ = std::fmod(framePosition_, day);
  if (framePosition_ < 0) {
    framePosition_ += day;
  }
}

Timecode TimecodeClock::timecode() const noexcept {
  return fromFrameNumber(static_cast<std::int64_t>(std::floor(framePosition_)),
                         rate_);
}

double TimecodeClock::fractionalFrame() const noexcept {
  return static_cast<double>(framePosition_ - std::floor(framePosition_));
}

}  // namespace timecode
