#pragma once

#include "timecode/timecode.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace timecode {

using LtcBits = std::array<std::uint8_t, 80>;

[[nodiscard]] LtcBits packLtcFrame(const FrameStamp& frame) noexcept;
[[nodiscard]] bool unpackLtcFrame(const LtcBits& bits, FrameRate rate,
                                  FrameStamp& frame) noexcept;

struct LtcEncoderConfig {
  double sampleRate{48000.0};
  FrameRate rate{FrameRate::from(RateId::Fps30)};
  float amplitude{0.8F};
  bool inverted{false};
  Direction direction{Direction::Forward};
};

class LtcEncoder {
 public:
  void configure(const LtcEncoderConfig& config) noexcept;
  void locate(const FrameStamp& frame) noexcept;
  void setDirection(Direction direction) noexcept;
  void setAmplitude(float amplitude) noexcept;
  void render(std::span<float> output) noexcept;

  [[nodiscard]] FrameStamp currentFrame() const noexcept { return frame_; }

 private:
  void loadFrame() noexcept;
  void advanceBit() noexcept;

  LtcEncoderConfig config_{};
  FrameStamp frame_{};
  LtcBits bits_{};
  std::uint8_t bitIndex_{0};
  long double bitPhase_{0.0L};
  float level_{-0.8F};
  bool midpointToggled_{false};
};

struct LtcDecoderConfig {
  double sampleRate{48000.0};
  FrameRate rate{FrameRate::from(RateId::Fps30)};
  float minimumLevel{0.01F};
  float hysteresis{0.15F};
  std::uint32_t freewheelFrames{2};
};

struct LtcDecoderStatus {
  bool locked{false};
  float confidence{0.0F};
  std::uint64_t edges{0};
  std::uint64_t rejectedIntervals{0};
  std::uint64_t decodedFrames{0};
};

class LtcDecoder {
 public:
  void configure(const LtcDecoderConfig& config) noexcept;
  void reset() noexcept;
  void process(std::span<const float> input) noexcept;
  [[nodiscard]] bool popFrame(FrameStamp& frame) noexcept;
  [[nodiscard]] LtcDecoderStatus status() const noexcept { return status_; }

 private:
  void acceptBit(std::uint8_t bit) noexcept;
  void inspectSync() noexcept;

  LtcDecoderConfig config_{};
  FixedQueue<FrameStamp, 16> frames_{};
  LtcDecoderStatus status_{};
  std::array<std::uint8_t, 80> bitWindow_{};
  std::size_t bitCount_{0};
  std::size_t bitWrite_{0};
  std::uint64_t samplePosition_{0};
  std::uint64_t lastEdgeSample_{0};
  float envelope_{0.0F};
  float dc_{0.0F};
  int polarity_{0};
  bool haveEdge_{false};
  bool pendingShort_{false};
  double halfBitEstimate_{10.0};
};

}  // namespace timecode
