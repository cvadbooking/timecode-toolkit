#pragma once

#include "timecode/ltc.hpp"
#include "timecode/mtc.hpp"

#include <cstdint>
#include <span>

namespace timecode {

enum class BridgeState : std::uint8_t {
  Unlocked,
  Locked,
  Freewheeling,
  UnsupportedRate,
};

struct BridgeStatus {
  BridgeState state{BridgeState::Unlocked};
  Timecode value{};
  Direction direction{Direction::Stopped};
  std::uint64_t samplePosition{0};
  std::uint64_t droppedEvents{0};
  double latencyFrames{0.0};
};

struct BridgeConfig {
  double sampleRate{48000.0};
  FrameRate rate{FrameRate::from(RateId::Fps30)};
  MtcMappingPolicy mappingPolicy{MtcMappingPolicy::Strict};
  std::uint32_t freewheelFrames{8};
  float ltcAmplitude{0.8F};
};

class LtcToMtcBridge {
 public:
  void configure(const BridgeConfig& config) noexcept;
  void processAudio(std::span<const float> input) noexcept;
  [[nodiscard]] bool popMidi(MidiEvent& event) noexcept;
  [[nodiscard]] BridgeStatus status() const noexcept { return status_; }

 private:
  void schedule(std::uint64_t blockStart, std::uint32_t blockSize) noexcept;

  BridgeConfig config_{};
  LtcDecoder decoder_{};
  MtcQuarterFrameSequence sequence_{};
  FixedQueue<MidiEvent, 64> midi_{};
  BridgeStatus status_{};
  std::optional<MtcRateCode> mtcRate_{};
  std::uint64_t nextQuarterSample_{0};
  long double nextQuarterExact_{0.0L};
  std::uint64_t samplePosition_{0};
  std::uint32_t quarterIndex_{0};
  bool sequenceReady_{false};
};

class MtcToLtcBridge {
 public:
  void configure(const BridgeConfig& config) noexcept;
  void processMidi(std::span<const std::uint8_t> bytes,
                   std::uint64_t sampleTimestamp) noexcept;
  void renderAudio(std::span<float> output) noexcept;
  [[nodiscard]] BridgeStatus status() const noexcept { return status_; }

 private:
  void accept(const MtcDecodedFrame& frame) noexcept;

  BridgeConfig config_{};
  MtcDecoder mtc_{};
  LtcEncoder encoder_{};
  TimecodeClock clock_{};
  BridgeStatus status_{};
  std::uint64_t lastMtcSample_{0};
  bool haveMtc_{false};
};

}  // namespace timecode
