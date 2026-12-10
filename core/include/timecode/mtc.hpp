#pragma once

#include "timecode/timecode.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace timecode {

struct MidiEvent {
  std::array<std::uint8_t, 10> bytes{};
  std::uint8_t size{0};
  std::uint32_t sampleOffset{0};
};

[[nodiscard]] MidiEvent makeQuarterFrame(std::uint8_t piece,
                                         const Timecode& value,
                                         MtcRateCode rate,
                                         std::uint32_t sampleOffset = 0) noexcept;
[[nodiscard]] MidiEvent makeFullFrame(const Timecode& value,
                                      MtcRateCode rate,
                                      std::uint8_t deviceId = 0x7F) noexcept;

[[nodiscard]] bool parseFullFrame(std::span<const std::uint8_t> bytes,
                                  Timecode& value,
                                  MtcRateCode& rate) noexcept;

struct MtcDecodedFrame {
  Timecode value{};
  MtcRateCode rate{MtcRateCode::Fps30};
  Direction direction{Direction::Forward};
  std::uint64_t timestamp{0};
  bool fullFrame{false};
};

class MtcDecoder {
 public:
  void reset() noexcept;
  bool processShortMessage(std::span<const std::uint8_t> message,
                           std::uint64_t timestamp,
                           MtcDecodedFrame& result) noexcept;
  bool processSysEx(std::span<const std::uint8_t> message,
                    std::uint64_t timestamp,
                    MtcDecodedFrame& result) noexcept;

 private:
  std::array<std::uint8_t, 8> pieces_{};
  std::uint8_t receivedMask_{0};
  int lastPiece_{-1};
  Direction direction_{Direction::Stopped};
};

class MtcQuarterFrameSequence {
 public:
  void set(Timecode value, MtcRateCode rate,
           Direction direction = Direction::Forward) noexcept;
  [[nodiscard]] MidiEvent next(std::uint32_t sampleOffset = 0) noexcept;
  [[nodiscard]] std::uint8_t piece() const noexcept { return piece_; }

 private:
  Timecode value_{};
  MtcRateCode rate_{MtcRateCode::Fps30};
  Direction direction_{Direction::Forward};
  std::uint8_t piece_{0};
};

}  // namespace timecode
