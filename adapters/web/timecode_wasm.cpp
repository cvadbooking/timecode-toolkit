#include "timecode/bridge.hpp"
#include "timecode/generator.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define TC_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define TC_EXPORT
#endif

namespace {

enum class Mode : std::uint32_t {
  LtcToMtc = 0,
  MtcToLtc = 1,
  Generator = 2,
};

struct Adapter {
  Mode mode{Mode::LtcToMtc};
  timecode::LtcToMtcBridge ltcToMtc;
  timecode::MtcToLtcBridge mtcToLtc;
  timecode::SynchronizedGenerator generator;
};

timecode::FrameRate rateFromId(std::uint32_t id) noexcept {
  if (id > static_cast<std::uint32_t>(timecode::RateId::Fps30)) {
    id = static_cast<std::uint32_t>(timecode::RateId::Fps30);
  }
  return timecode::FrameRate::from(static_cast<timecode::RateId>(id));
}

timecode::BridgeStatus statusFor(const Adapter& adapter) noexcept {
  if (adapter.mode == Mode::LtcToMtc) {
    return adapter.ltcToMtc.status();
  }
  if (adapter.mode == Mode::MtcToLtc) {
    return adapter.mtcToLtc.status();
  }
  const auto generated = adapter.generator.status();
  timecode::BridgeStatus status{};
  status.state = generated.mtcSupported
                     ? (generated.running ? timecode::BridgeState::Locked
                                          : timecode::BridgeState::Unlocked)
                     : timecode::BridgeState::UnsupportedRate;
  status.value = generated.value;
  status.direction = generated.running ? timecode::Direction::Forward
                                       : timecode::Direction::Stopped;
  status.samplePosition = generated.samplePosition;
  status.droppedEvents = generated.droppedEvents;
  return status;
}

}  // namespace

extern "C" {

struct TcStatus {
  std::uint32_t state;
  std::uint32_t hours;
  std::uint32_t minutes;
  std::uint32_t seconds;
  std::uint32_t frames;
  std::int32_t direction;
  std::uint32_t samplePositionLow;
  std::uint32_t samplePositionHigh;
  std::uint32_t droppedEventsLow;
  std::uint32_t droppedEventsHigh;
  double latencyFrames;
};

TC_EXPORT Adapter* tc_create(std::uint32_t mode, double sampleRate,
                             std::uint32_t rateId, std::uint32_t mappingPolicy,
                             std::uint32_t freewheelFrames,
                             float ltcAmplitude) noexcept {
  if (sampleRate <= 0.0 || mode > 2 ||
      mappingPolicy >
          static_cast<std::uint32_t>(timecode::MtcMappingPolicy::PullDown30)) {
    return nullptr;
  }

  auto adapter = std::make_unique<Adapter>();
  adapter->mode = static_cast<Mode>(mode);
  timecode::BridgeConfig config{};
  config.sampleRate = sampleRate;
  config.rate = rateFromId(rateId);
  config.mappingPolicy =
      static_cast<timecode::MtcMappingPolicy>(mappingPolicy);
  config.freewheelFrames = freewheelFrames;
  config.ltcAmplitude = std::clamp(ltcAmplitude, 0.0F, 1.0F);
  if (adapter->mode == Mode::LtcToMtc) {
    adapter->ltcToMtc.configure(config);
  } else if (adapter->mode == Mode::MtcToLtc) {
    adapter->mtcToLtc.configure(config);
  } else {
    adapter->generator.configure(
        {config.sampleRate, config.rate, config.mappingPolicy,
         config.ltcAmplitude});
  }
  return adapter.release();
}

TC_EXPORT void tc_destroy(Adapter* adapter) noexcept { delete adapter; }

TC_EXPORT void tc_process_input(Adapter* adapter, const float* samples,
                                std::uint32_t frames) noexcept {
  if (adapter == nullptr || samples == nullptr ||
      adapter->mode != Mode::LtcToMtc) {
    return;
  }
  adapter->ltcToMtc.processAudio(std::span(samples, frames));
}

TC_EXPORT void tc_render_output(Adapter* adapter, float* samples,
                                std::uint32_t frames) noexcept {
  if (samples == nullptr) {
    return;
  }
  if (adapter == nullptr ||
      (adapter->mode != Mode::MtcToLtc &&
       adapter->mode != Mode::Generator)) {
    std::fill_n(samples, frames, 0.0F);
    return;
  }
  if (adapter->mode == Mode::Generator) {
    adapter->generator.render(std::span(samples, frames));
  } else {
    adapter->mtcToLtc.renderAudio(std::span(samples, frames));
  }
}

TC_EXPORT void tc_process_midi(Adapter* adapter, const std::uint8_t* bytes,
                               std::uint32_t size,
                               std::uint32_t sampleTimestampLow,
                               std::uint32_t sampleTimestampHigh) noexcept {
  if (adapter == nullptr || bytes == nullptr || size == 0 ||
      adapter->mode != Mode::MtcToLtc) {
    return;
  }
  const auto sampleTimestamp =
      static_cast<std::uint64_t>(sampleTimestampLow) |
      (static_cast<std::uint64_t>(sampleTimestampHigh) << 32U);
  adapter->mtcToLtc.processMidi(std::span(bytes, size), sampleTimestamp);
}

TC_EXPORT std::uint32_t tc_pop_midi(Adapter* adapter, std::uint8_t* bytes,
                                    std::uint32_t capacity,
                                    std::uint32_t* sampleOffset) noexcept {
  if (adapter == nullptr || bytes == nullptr || sampleOffset == nullptr ||
      (adapter->mode != Mode::LtcToMtc &&
       adapter->mode != Mode::Generator)) {
    return 0;
  }
  timecode::MidiEvent event{};
  const auto available =
      adapter->mode == Mode::Generator
          ? adapter->generator.popMidi(event)
          : adapter->ltcToMtc.popMidi(event);
  if (!available || event.size > capacity) {
    return 0;
  }
  std::copy_n(event.bytes.data(), event.size, bytes);
  *sampleOffset = event.sampleOffset;
  return event.size;
}

TC_EXPORT void tc_generator_start(Adapter* adapter) noexcept {
  if (adapter != nullptr && adapter->mode == Mode::Generator) {
    adapter->generator.start();
  }
}

TC_EXPORT void tc_generator_stop(Adapter* adapter) noexcept {
  if (adapter != nullptr && adapter->mode == Mode::Generator) {
    adapter->generator.stop();
  }
}

TC_EXPORT std::uint32_t tc_generator_locate(
    Adapter* adapter, std::uint32_t hours, std::uint32_t minutes,
    std::uint32_t seconds, std::uint32_t frames) noexcept {
  if (adapter == nullptr || adapter->mode != Mode::Generator ||
      hours > 255 || minutes > 255 || seconds > 255 || frames > 255) {
    return 0;
  }
  return adapter->generator.locate(
             {static_cast<std::uint8_t>(hours),
              static_cast<std::uint8_t>(minutes),
              static_cast<std::uint8_t>(seconds),
              static_cast<std::uint8_t>(frames)})
             ? 1U
             : 0U;
}

TC_EXPORT void tc_get_status(const Adapter* adapter, TcStatus* result) noexcept {
  if (result == nullptr) {
    return;
  }
  *result = {};
  if (adapter == nullptr) {
    return;
  }
  const auto status = statusFor(*adapter);
  result->state = static_cast<std::uint32_t>(status.state);
  result->hours = status.value.hours;
  result->minutes = status.value.minutes;
  result->seconds = status.value.seconds;
  result->frames = status.value.frames;
  result->direction = static_cast<std::int32_t>(status.direction);
  result->samplePositionLow =
      static_cast<std::uint32_t>(status.samplePosition);
  result->samplePositionHigh =
      static_cast<std::uint32_t>(status.samplePosition >> 32U);
  result->droppedEventsLow =
      static_cast<std::uint32_t>(status.droppedEvents);
  result->droppedEventsHigh =
      static_cast<std::uint32_t>(status.droppedEvents >> 32U);
  result->latencyFrames = status.latencyFrames;
}

}  // extern "C"
