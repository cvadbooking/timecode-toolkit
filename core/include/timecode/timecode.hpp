#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace timecode {

struct Rational {
  std::int64_t numerator{0};
  std::int64_t denominator{1};

  [[nodiscard]] constexpr double value() const noexcept {
    return static_cast<double>(numerator) / static_cast<double>(denominator);
  }
};

enum class RateId : std::uint8_t {
  Fps23_976,
  Fps24,
  Fps25,
  Fps29_97Ndf,
  Fps29_97Df,
  Fps30,
};

enum class MtcRateCode : std::uint8_t {
  Fps24 = 0,
  Fps25 = 1,
  Fps29_97Drop = 2,
  Fps30 = 3,
};

enum class MtcMappingPolicy : std::uint8_t {
  Strict,
  PullDown24,
  PullDown30,
};

struct FrameRate {
  RateId id{RateId::Fps30};
  Rational clock{30, 1};
  std::uint8_t nominal{30};
  bool dropFrame{false};
  std::optional<MtcRateCode> mtcCode{MtcRateCode::Fps30};

  [[nodiscard]] static constexpr FrameRate from(RateId value) noexcept {
    switch (value) {
      case RateId::Fps23_976:
        return {value, {24000, 1001}, 24, false, std::nullopt};
      case RateId::Fps24:
        return {value, {24, 1}, 24, false, MtcRateCode::Fps24};
      case RateId::Fps25:
        return {value, {25, 1}, 25, false, MtcRateCode::Fps25};
      case RateId::Fps29_97Ndf:
        return {value, {30000, 1001}, 30, false, std::nullopt};
      case RateId::Fps29_97Df:
        return {value, {30000, 1001}, 30, true, MtcRateCode::Fps29_97Drop};
      case RateId::Fps30:
      default:
        return {RateId::Fps30, {30, 1}, 30, false, MtcRateCode::Fps30};
    }
  }
};

struct Timecode {
  std::uint8_t hours{0};
  std::uint8_t minutes{0};
  std::uint8_t seconds{0};
  std::uint8_t frames{0};

  [[nodiscard]] constexpr bool operator==(const Timecode&) const noexcept = default;
};

using UserBits = std::array<std::uint8_t, 8>;

struct LtcFlags {
  bool dropFrame{false};
  bool colorFrame{false};
  std::uint8_t binaryGroupFlags{0};
};

enum class Direction : std::int8_t {
  Reverse = -1,
  Stopped = 0,
  Forward = 1,
};

enum class Discontinuity : std::uint8_t {
  None,
  Acquired,
  Locate,
  Dropout,
  RateChanged,
};

struct FrameStamp {
  Timecode value{};
  FrameRate rate{};
  UserBits userBits{};
  LtcFlags flags{};
  Direction direction{Direction::Forward};
  std::uint64_t samplePosition{0};
  float confidence{1.0F};
  Discontinuity discontinuity{Discontinuity::None};
};

[[nodiscard]] bool isValid(const Timecode& value, const FrameRate& rate) noexcept;
[[nodiscard]] std::int64_t toFrameNumber(const Timecode& value,
                                         const FrameRate& rate) noexcept;
[[nodiscard]] Timecode fromFrameNumber(std::int64_t frame,
                                       const FrameRate& rate) noexcept;
[[nodiscard]] Timecode addFrames(const Timecode& value, std::int64_t delta,
                                 const FrameRate& rate) noexcept;
[[nodiscard]] std::optional<MtcRateCode> mapToMtc(
    const FrameRate& rate, MtcMappingPolicy policy) noexcept;

class TimecodeClock {
 public:
  void configure(double sampleRate, FrameRate rate) noexcept;
  void locate(Timecode value, std::uint64_t samplePosition = 0) noexcept;
  void setDirection(Direction direction) noexcept;
  void setSlewLimit(double framesPerSecond) noexcept;
  void discipline(Timecode observed, std::uint64_t samplePosition,
                  bool hardLocate) noexcept;
  void advance(std::uint32_t samples) noexcept;

  [[nodiscard]] Timecode timecode() const noexcept;
  [[nodiscard]] FrameRate rate() const noexcept { return rate_; }
  [[nodiscard]] Direction direction() const noexcept { return direction_; }
  [[nodiscard]] std::uint64_t samplePosition() const noexcept {
    return samplePosition_;
  }
  [[nodiscard]] double fractionalFrame() const noexcept;

 private:
  FrameRate rate_{FrameRate::from(RateId::Fps30)};
  double sampleRate_{48000.0};
  long double framePosition_{0.0L};
  std::uint64_t samplePosition_{0};
  Direction direction_{Direction::Forward};
  double slewLimit_{0.25};
  long double pendingCorrection_{0.0L};
};

template <typename T, std::size_t Capacity>
class FixedQueue {
 public:
  [[nodiscard]] bool push(const T& value) noexcept {
    if (size_ == Capacity) {
      return false;
    }
    values_[write_] = value;
    write_ = (write_ + 1) % Capacity;
    ++size_;
    return true;
  }

  [[nodiscard]] bool pop(T& value) noexcept {
    if (size_ == 0) {
      return false;
    }
    value = values_[read_];
    read_ = (read_ + 1) % Capacity;
    --size_;
    return true;
  }

  void clear() noexcept { read_ = write_ = size_ = 0; }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }

 private:
  std::array<T, Capacity> values_{};
  std::size_t read_{0};
  std::size_t write_{0};
  std::size_t size_{0};
};

}  // namespace timecode
