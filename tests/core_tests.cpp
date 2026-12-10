#include "timecode/bridge.hpp"
#include "timecode/generator.hpp"
#include "timecode/ltc.hpp"
#include "timecode/mtc.hpp"
#include "timecode/realtime.hpp"
#include "timecode/timecode.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

namespace {
std::atomic<std::size_t> allocationCount{0};
}

void* operator new(std::size_t size) {
  allocationCount.fetch_add(1, std::memory_order_relaxed);
  if (auto* memory = std::malloc(size)) {
    return memory;
  }
  std::abort();
}

void* operator new[](std::size_t size) {
  allocationCount.fetch_add(1, std::memory_order_relaxed);
  if (auto* memory = std::malloc(size)) {
    return memory;
  }
  std::abort();
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept {
  std::free(memory);
}

namespace {

int failures = 0;

void check(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

void testTimecodeArithmetic() {
  const auto rate = timecode::FrameRate::from(timecode::RateId::Fps29_97Df);
  check(!timecode::isValid({0, 1, 0, 0}, rate),
        "drop-frame skips frame 00");
  check(timecode::isValid({0, 10, 0, 0}, rate),
        "tenth minute does not drop");
  check(timecode::addFrames({0, 0, 59, 29}, 1, rate) ==
            timecode::Timecode{0, 1, 0, 2},
        "drop-frame minute boundary");
  check(timecode::addFrames({23, 59, 59, 29}, 1, rate) ==
            timecode::Timecode{0, 0, 0, 0},
        "24-hour wrap");
  for (std::int64_t frame = 0; frame < 200000; frame += 997) {
    const auto value = timecode::fromFrameNumber(frame, rate);
    check(timecode::toFrameNumber(value, rate) == frame,
          "drop-frame conversion round trip");
  }
}

void testLongRunningClock() {
  constexpr double sampleRate = 48000.0;
  const auto rate = timecode::FrameRate::from(timecode::RateId::Fps29_97Df);
  timecode::TimecodeClock clock;
  clock.configure(sampleRate, rate);
  clock.locate({0, 0, 0, 0});
  for (int interval = 0; interval < 360; ++interval) {
    clock.advance(static_cast<std::uint32_t>(sampleRate * 10.0));
  }
  check(clock.timecode() == timecode::Timecode{1, 0, 0, 0},
        "sample clock remains aligned after one hour");
}

void testLtcPacking() {
  timecode::FrameStamp input{};
  input.value = {12, 34, 56, 20};
  input.rate = timecode::FrameRate::from(timecode::RateId::Fps25);
  input.userBits = {1, 2, 3, 4, 5, 6, 7, 8};
  input.flags = {false, true, 7};
  const auto bits = timecode::packLtcFrame(input);
  const auto oneCount =
      std::count(bits.begin(), bits.end(), static_cast<std::uint8_t>(1));
  check((oneCount % 2) == 0, "LTC correction bit preserves word polarity");
  check(bits[27] == 1 && bits[58] == 1 && bits[43] == 1,
        "25 fps binary-group flag positions");
  timecode::FrameStamp output{};
  check(timecode::unpackLtcFrame(bits, input.rate, output),
        "packed LTC frame decodes");
  check(output.value == input.value, "LTC time fields round trip");
  check(output.userBits == input.userBits, "LTC user bits round trip");
  check(output.flags.colorFrame, "LTC color flag round trip");
  check(output.flags.binaryGroupFlags == input.flags.binaryGroupFlags,
        "LTC binary-group flags round trip");

  input.rate = timecode::FrameRate::from(timecode::RateId::Fps30);
  const auto filmBits = timecode::packLtcFrame(input);
  check(filmBits[43] == 1 && filmBits[58] == 1 && filmBits[59] == 1,
        "24/30 fps binary-group flag positions");
}

void testLtcAudioRoundTrip() {
  constexpr double sampleRate = 48000.0;
  const auto rate = timecode::FrameRate::from(timecode::RateId::Fps25);
  timecode::LtcEncoder encoder;
  encoder.configure({sampleRate, rate, 0.7F, false,
                     timecode::Direction::Forward});
  timecode::FrameStamp start{};
  start.value = {1, 2, 3, 4};
  start.rate = rate;
  encoder.locate(start);

  std::vector<float> audio(static_cast<std::size_t>(sampleRate));
  encoder.render(audio);
  timecode::LtcDecoder decoder;
  decoder.configure({sampleRate, rate});
  for (std::size_t offset = 0; offset < audio.size(); offset += 127) {
    const auto count = std::min<std::size_t>(127, audio.size() - offset);
    decoder.process(std::span<const float>(audio.data() + offset, count));
  }
  timecode::FrameStamp decoded{};
  std::size_t frames = 0;
  while (decoder.popFrame(decoded)) {
    ++frames;
  }
  check(frames > 10, "LTC decoder locks on generated audio");
  check(decoder.status().locked, "LTC decoder reports lock");
}

void testLtcRatesAndDirection() {
  constexpr std::array rateIds{
      timecode::RateId::Fps23_976, timecode::RateId::Fps24,
      timecode::RateId::Fps25,     timecode::RateId::Fps29_97Ndf,
      timecode::RateId::Fps29_97Df, timecode::RateId::Fps30};
  for (const auto rateId : rateIds) {
    for (const auto direction :
         {timecode::Direction::Forward, timecode::Direction::Reverse}) {
      constexpr double sampleRate = 44100.0;
      const auto rate = timecode::FrameRate::from(rateId);
      timecode::LtcEncoder encoder;
      encoder.configure({sampleRate, rate, 0.5F, false, direction});
      timecode::FrameStamp start{};
      start.value = {2, 20, 30, 10};
      start.rate = rate;
      start.direction = direction;
      encoder.locate(start);
      std::vector<float> audio(static_cast<std::size_t>(sampleRate / 2));
      encoder.render(audio);
      for (std::size_t i = 0; i < audio.size(); ++i) {
        const auto noise =
            static_cast<float>(std::sin(static_cast<double>(i) * 12.345)) *
            0.003F;
        audio[i] += noise + 0.02F;
      }
      timecode::LtcDecoder decoder;
      decoder.configure({sampleRate, rate});
      for (std::size_t offset = 0; offset < audio.size(); offset += 113) {
        const auto count = std::min<std::size_t>(113, audio.size() - offset);
        decoder.process(
            std::span<const float>(audio.data() + offset, count));
      }
      timecode::FrameStamp decoded{};
      std::size_t count = 0;
      while (decoder.popFrame(decoded)) {
        ++count;
      }
      check(count >= 3, "LTC rates/directions decode with noise and DC");
      if (count != 0) {
        check(decoded.direction == direction,
              "LTC decoder identifies playback direction");
      }
    }
  }
}

void testMtc() {
  const timecode::Timecode input{21, 43, 12, 17};
  const auto full =
      timecode::makeFullFrame(input, timecode::MtcRateCode::Fps25);
  timecode::Timecode parsed{};
  timecode::MtcRateCode parsedRate{};
  check(timecode::parseFullFrame(
            std::span<const std::uint8_t>(full.bytes.data(), full.size),
            parsed, parsedRate),
        "MTC full frame parses");
  check(parsed == input && parsedRate == timecode::MtcRateCode::Fps25,
        "MTC full frame round trip");

  timecode::MtcDecoder decoder;
  timecode::MtcDecodedFrame result{};
  bool complete = false;
  for (std::uint8_t piece = 0; piece < 8; ++piece) {
    const auto event =
        timecode::makeQuarterFrame(piece, input,
                                   timecode::MtcRateCode::Fps25);
    complete = decoder.processShortMessage(
        std::span<const std::uint8_t>(event.bytes.data(), event.size), piece,
        result);
  }
  check(complete, "MTC quarter-frame sequence completes");
  check(result.value == input, "MTC quarter-frame fields round trip");

  decoder.reset();
  complete = false;
  for (int piece = 7; piece >= 0; --piece) {
    const auto event = timecode::makeQuarterFrame(
        static_cast<std::uint8_t>(piece), input,
        timecode::MtcRateCode::Fps25);
    complete = decoder.processShortMessage(
        std::span<const std::uint8_t>(event.bytes.data(), event.size),
        static_cast<std::uint64_t>(7 - piece), result);
  }
  check(complete && result.direction == timecode::Direction::Reverse,
        "reverse MTC quarter-frame sequence decodes");
}

void testBridgeSmoke() {
  timecode::BridgeConfig config{};
  config.sampleRate = 48000.0;
  config.rate = timecode::FrameRate::from(timecode::RateId::Fps25);

  timecode::MtcToLtcBridge bridge;
  bridge.configure(config);
  const auto locate =
      timecode::makeFullFrame({1, 0, 0, 0}, timecode::MtcRateCode::Fps25);
  bridge.processMidi(
      std::span<const std::uint8_t>(locate.bytes.data(), locate.size), 0);
  std::array<float, 512> output{};
  bridge.renderAudio(output);
  double energy = 0;
  for (const auto sample : output) {
    energy += std::fabs(sample);
  }
  // A full-frame locate intentionally stops until quarter-frame motion arrives.
  check(energy == 0.0, "full-frame locate does not imply transport motion");
}

void testLtcToMtcQuarterFrameTiming() {
  constexpr double sampleRate = 48000.0;
  const auto rate = timecode::FrameRate::from(timecode::RateId::Fps25);
  timecode::LtcEncoder encoder;
  encoder.configure({sampleRate, rate});
  encoder.locate({1, 0, 0, 0});

  timecode::LtcToMtcBridge bridge;
  bridge.configure({sampleRate, rate});
  timecode::MtcDecoder decoder;
  timecode::MtcDecodedFrame decoded{};
  std::array<float, 128> audio{};
  bool complete = false;
  std::uint64_t blockStart = 0;

  for (int block = 0; block < 200 && !complete; ++block) {
    encoder.render(audio);
    bridge.processAudio(audio);
    timecode::MidiEvent event{};
    while (bridge.popMidi(event)) {
      if (event.size == 2) {
        complete = decoder.processShortMessage(
            std::span<const std::uint8_t>(event.bytes.data(), event.size),
            blockStart + event.sampleOffset, decoded);
      }
    }
    blockStart += audio.size();
  }

  check(complete, "LTC-to-MTC bridge emits a complete quarter-frame cycle");
  check(timecode::addFrames(decoded.value, 1, rate) == bridge.status().value,
        "LTC-to-MTC leaves standard two-frame compensation to the receiver");
}

void testSynchronizedGenerator() {
  constexpr double sampleRate = 48000.0;
  const auto rate = timecode::FrameRate::from(timecode::RateId::Fps25);
  timecode::SynchronizedGenerator generator;
  generator.configure({sampleRate, rate});
  check(generator.locate({1, 0, 0, 0}), "generator accepts valid locate");
  generator.start();

  constexpr std::size_t sixFrames = 11520;
  std::vector<float> audio(sixFrames);
  timecode::MtcDecoder mtc;
  timecode::MtcDecodedFrame mtcFrame{};
  bool receivedQuarterFrame = false;
  std::uint64_t blockStart = 0;
  for (std::size_t offset = 0; offset < audio.size(); offset += 127) {
    const auto count = std::min<std::size_t>(127, audio.size() - offset);
    generator.render(std::span<float>(audio.data() + offset, count));
    timecode::MidiEvent event{};
    while (generator.popMidi(event)) {
      const auto bytes =
          std::span<const std::uint8_t>(event.bytes.data(), event.size);
      if (event.size == 2) {
        receivedQuarterFrame =
            mtc.processShortMessage(bytes, blockStart + event.sampleOffset,
                                    mtcFrame) ||
            receivedQuarterFrame;
      }
    }
    blockStart += count;
  }
  check(receivedQuarterFrame, "generator emits a complete MTC cycle");
  check(timecode::addFrames(mtcFrame.value, 2, rate) ==
            generator.status().value,
        "generated MTC and LTC sample clock remain frame aligned");

  timecode::LtcDecoder ltc;
  ltc.configure({sampleRate, rate});
  ltc.process(audio);
  timecode::FrameStamp ltcFrame{};
  check(ltc.popFrame(ltcFrame), "generator emits decodable LTC");
}

void testRealtimeOperationsDoNotAllocate() {
  const auto rate = timecode::FrameRate::from(timecode::RateId::Fps30);
  timecode::LtcEncoder encoder;
  encoder.configure({48000.0, rate});
  timecode::LtcDecoder decoder;
  decoder.configure({48000.0, rate});
  timecode::SynchronizedGenerator generator;
  generator.configure({48000.0, rate});
  generator.start();
  std::array<float, 256> audio{};

  const auto before = allocationCount.load(std::memory_order_relaxed);
  encoder.render(audio);
  decoder.process(audio);
  generator.render(audio);
  timecode::MidiEvent midi{};
  while (generator.popMidi(midi)) {
  }
  timecode::FrameStamp frame{};
  (void)decoder.popFrame(frame);
  const auto after = allocationCount.load(std::memory_order_relaxed);
  check(before == after, "audio-thread core operations do not allocate");
}

void testSpscQueue() {
  timecode::SpscQueue<std::uint32_t, 4> queue;
  check(queue.empty(), "SPSC queue starts empty");
  check(queue.push(10) && queue.push(20) && queue.push(30),
        "SPSC queue accepts its bounded capacity");
  check(!queue.push(40), "SPSC queue reports overflow");
  std::uint32_t value = 0;
  check(queue.pop(value) && value == 10, "SPSC queue preserves FIFO order");
  check(queue.pop(value) && value == 20, "SPSC queue pops second value");
  check(queue.push(40), "SPSC queue wraps after a pop");
  check(queue.pop(value) && value == 30, "SPSC queue pops wrapped predecessor");
  check(queue.pop(value) && value == 40, "SPSC queue pops wrapped value");
  check(!queue.pop(value) && queue.empty(), "SPSC queue reports underflow");
  check(queue.push(50), "SPSC queue accepts data before clear");
  queue.clear();
  check(queue.empty() && !queue.pop(value), "SPSC queue clears safely");

  timecode::SpscQueue<std::uint32_t, 64> concurrent;
  constexpr std::uint32_t itemCount = 100000;
  std::thread producer([&] {
    for (std::uint32_t item = 0; item < itemCount; ++item) {
      while (!concurrent.push(item)) {
        std::this_thread::yield();
      }
    }
  });
  bool ordered = true;
  for (std::uint32_t expected = 0; expected < itemCount; ++expected) {
    while (!concurrent.pop(value)) {
      std::this_thread::yield();
    }
    ordered = ordered && value == expected;
  }
  producer.join();
  check(ordered && concurrent.empty(),
        "SPSC acquire/release ordering holds across threads");
}

}  // namespace

int main() {
  testTimecodeArithmetic();
  testLongRunningClock();
  testLtcPacking();
  testLtcAudioRoundTrip();
  testLtcRatesAndDirection();
  testMtc();
  testBridgeSmoke();
  testLtcToMtcQuarterFrameTiming();
  testSynchronizedGenerator();
  testRealtimeOperationsDoNotAllocate();
  testSpscQueue();
  if (failures == 0) {
    std::cout << "All timecode core tests passed\n";
  }
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
