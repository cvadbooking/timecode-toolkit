#include "timecode/ltc.hpp"
#include "timecode/mtc.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  timecode::MtcDecoder mtc;
  timecode::MtcDecodedFrame decoded{};
  const auto bytes = std::span<const std::uint8_t>(data, size);
  (void)mtc.processShortMessage(bytes, size, decoded);
  (void)mtc.processSysEx(bytes, size, decoded);

  if (size >= 80) {
    timecode::LtcBits bits{};
    for (std::size_t i = 0; i < bits.size(); ++i) {
      bits[i] = data[i] & 1U;
    }
    timecode::FrameStamp frame{};
    (void)timecode::unpackLtcFrame(
        bits, timecode::FrameRate::from(timecode::RateId::Fps30), frame);
  }
  return 0;
}
