#include "timecode/ltc.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void writeU16(std::ostream& stream, std::uint16_t value) {
  const std::array<char, 2> bytes{
      static_cast<char>(value & 0xFFU),
      static_cast<char>((value >> 8U) & 0xFFU)};
  stream.write(bytes.data(), bytes.size());
}

void writeU32(std::ostream& stream, std::uint32_t value) {
  const std::array<char, 4> bytes{
      static_cast<char>(value & 0xFFU),
      static_cast<char>((value >> 8U) & 0xFFU),
      static_cast<char>((value >> 16U) & 0xFFU),
      static_cast<char>((value >> 24U) & 0xFFU)};
  stream.write(bytes.data(), bytes.size());
}

bool parseTimecode(std::string_view text, timecode::Timecode& value) {
  unsigned h = 0;
  unsigned m = 0;
  unsigned s = 0;
  unsigned f = 0;
  if (std::sscanf(std::string(text).c_str(), "%u:%u:%u:%u", &h, &m, &s,
                  &f) != 4) {
    return false;
  }
  value = {static_cast<std::uint8_t>(h), static_cast<std::uint8_t>(m),
           static_cast<std::uint8_t>(s), static_cast<std::uint8_t>(f)};
  return true;
}

timecode::FrameRate parseRate(std::string_view text) {
  if (text == "23.976") {
    return timecode::FrameRate::from(timecode::RateId::Fps23_976);
  }
  if (text == "24") {
    return timecode::FrameRate::from(timecode::RateId::Fps24);
  }
  if (text == "25") {
    return timecode::FrameRate::from(timecode::RateId::Fps25);
  }
  if (text == "29.97ndf") {
    return timecode::FrameRate::from(timecode::RateId::Fps29_97Ndf);
  }
  if (text == "29.97df") {
    return timecode::FrameRate::from(timecode::RateId::Fps29_97Df);
  }
  return timecode::FrameRate::from(timecode::RateId::Fps30);
}

int generate(const char* path, std::string_view rateText,
             std::string_view startText, std::string_view secondsText) {
  const auto rate = parseRate(rateText);
  timecode::Timecode start{};
  if (!parseTimecode(startText, start) || !timecode::isValid(start, rate)) {
    std::cerr << "Invalid start timecode\n";
    return 2;
  }
  double seconds = 0;
  try {
    seconds = std::stod(std::string(secondsText));
  } catch (...) {
    return 2;
  }
  constexpr std::uint32_t sampleRate = 48000;
  const auto sampleCount =
      static_cast<std::size_t>(std::ceil(seconds * sampleRate));
  std::vector<float> audio(sampleCount);
  timecode::LtcEncoder encoder;
  encoder.configure({sampleRate, rate, 0.8F, false,
                     timecode::Direction::Forward});
  timecode::FrameStamp frame{};
  frame.value = start;
  frame.rate = rate;
  encoder.locate(frame);
  encoder.render(audio);

  std::ofstream output(path, std::ios::binary);
  if (!output) {
    std::cerr << "Cannot open output file\n";
    return 3;
  }
  const auto dataBytes = static_cast<std::uint32_t>(sampleCount * 2);
  output.write("RIFF", 4);
  writeU32(output, 36 + dataBytes);
  output.write("WAVEfmt ", 8);
  writeU32(output, 16);
  writeU16(output, 1);
  writeU16(output, 1);
  writeU32(output, sampleRate);
  writeU32(output, sampleRate * 2);
  writeU16(output, 2);
  writeU16(output, 16);
  output.write("data", 4);
  writeU32(output, dataBytes);
  for (const auto sample : audio) {
    const auto pcm = static_cast<std::int16_t>(
        std::clamp(sample, -1.0F, 1.0F) * 32767.0F);
    writeU16(output, static_cast<std::uint16_t>(pcm));
  }
  return 0;
}

void usage() {
  std::cerr
      << "Usage: timecode_cli generate OUTPUT.wav RATE HH:MM:SS:FF SECONDS\n"
      << "Rates: 23.976 24 25 29.97ndf 29.97df 30\n";
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 6 && std::string_view(argv[1]) == "generate") {
    return generate(argv[2], argv[3], argv[4], argv[5]);
  }
  usage();
  return 1;
}
