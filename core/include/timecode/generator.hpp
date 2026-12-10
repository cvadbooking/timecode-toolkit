#pragma once

#include "timecode/ltc.hpp"
#include "timecode/mtc.hpp"

#include <cstdint>
#include <span>

namespace timecode {

struct GeneratorConfig {
  double sampleRate{48000.0};
  FrameRate rate{FrameRate::from(RateId::Fps30)};
  MtcMappingPolicy mappingPolicy{MtcMappingPolicy::Strict};
  float ltcAmplitude{0.8F};
};

struct GeneratorStatus {
  Timecode value{};
  bool running{false};
  bool mtcSupported{true};
  std::uint64_t samplePosition{0};
  std::uint64_t droppedEvents{0};
};

class SynchronizedGenerator {
 public:
  void configure(const GeneratorConfig& config) noexcept;
  bool locate(Timecode value) noexcept;
  void start() noexcept;
  void stop() noexcept;
  void setAmplitude(float amplitude) noexcept;

  void render(std::span<float> output) noexcept;
  [[nodiscard]] bool popMidi(MidiEvent& event) noexcept;
  [[nodiscard]] GeneratorStatus status() const noexcept;

 private:
  [[nodiscard]] Timecode timecodeAt(std::uint64_t sample) const noexcept;
  void emitFullFrame() noexcept;

  GeneratorConfig config_{};
  LtcEncoder encoder_{};
  MtcQuarterFrameSequence sequence_{};
  FixedQueue<MidiEvent, 64> midi_{};
  std::optional<MtcRateCode> mtcRate_{};
  Timecode value_{};
  std::int64_t epochFrame_{0};
  std::uint64_t epochSample_{0};
  std::uint64_t samplePosition_{0};
  long double nextQuarterExact_{0.0L};
  std::uint64_t nextQuarterSample_{0};
  std::uint32_t quarterIndex_{0};
  std::uint64_t droppedEvents_{0};
  bool running_{false};
};

}  // namespace timecode
