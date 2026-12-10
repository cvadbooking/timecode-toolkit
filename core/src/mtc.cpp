#include "timecode/mtc.hpp"

#include <algorithm>

namespace timecode {
namespace {

std::uint8_t quarterNibble(std::uint8_t piece, const Timecode& value,
                           MtcRateCode rate) noexcept {
  switch (piece & 7U) {
    case 0:
      return value.frames & 0x0FU;
    case 1:
      return (value.frames >> 4U) & 0x01U;
    case 2:
      return value.seconds & 0x0FU;
    case 3:
      return (value.seconds >> 4U) & 0x03U;
    case 4:
      return value.minutes & 0x0FU;
    case 5:
      return (value.minutes >> 4U) & 0x03U;
    case 6:
      return value.hours & 0x0FU;
    case 7:
    default:
      return static_cast<std::uint8_t>(((value.hours >> 4U) & 0x01U) |
                                       (static_cast<std::uint8_t>(rate) << 1U));
  }
}

FrameRate frameRateFor(MtcRateCode code) noexcept {
  switch (code) {
    case MtcRateCode::Fps24:
      return FrameRate::from(RateId::Fps24);
    case MtcRateCode::Fps25:
      return FrameRate::from(RateId::Fps25);
    case MtcRateCode::Fps29_97Drop:
      return FrameRate::from(RateId::Fps29_97Df);
    case MtcRateCode::Fps30:
    default:
      return FrameRate::from(RateId::Fps30);
  }
}

}  // namespace

MidiEvent makeQuarterFrame(std::uint8_t piece, const Timecode& value,
                           MtcRateCode rate,
                           std::uint32_t sampleOffset) noexcept {
  MidiEvent event{};
  event.bytes[0] = 0xF1;
  event.bytes[1] = static_cast<std::uint8_t>(
      ((piece & 7U) << 4U) | quarterNibble(piece, value, rate));
  event.size = 2;
  event.sampleOffset = sampleOffset;
  return event;
}

MidiEvent makeFullFrame(const Timecode& value, MtcRateCode rate,
                        std::uint8_t deviceId) noexcept {
  MidiEvent event{};
  event.bytes = {0xF0,
                 0x7F,
                 static_cast<std::uint8_t>(deviceId & 0x7F),
                 0x01,
                 0x01,
                 static_cast<std::uint8_t>(
                     value.hours |
                     (static_cast<std::uint8_t>(rate) << 5U)),
                 value.minutes,
                 value.seconds,
                 value.frames,
                 0xF7};
  event.size = 10;
  return event;
}

bool parseFullFrame(std::span<const std::uint8_t> bytes, Timecode& value,
                    MtcRateCode& rate) noexcept {
  if (bytes.size() != 10 || bytes[0] != 0xF0 || bytes[1] != 0x7F ||
      bytes[3] != 0x01 || bytes[4] != 0x01 || bytes[9] != 0xF7) {
    return false;
  }
  const auto rawRate = static_cast<std::uint8_t>((bytes[5] >> 5U) & 0x03U);
  rate = static_cast<MtcRateCode>(rawRate);
  value.hours = bytes[5] & 0x1FU;
  value.minutes = bytes[6] & 0x3FU;
  value.seconds = bytes[7] & 0x3FU;
  value.frames = bytes[8] & 0x1FU;
  return isValid(value, frameRateFor(rate));
}

void MtcDecoder::reset() noexcept {
  pieces_.fill(0);
  receivedMask_ = 0;
  lastPiece_ = -1;
  direction_ = Direction::Stopped;
}

bool MtcDecoder::processShortMessage(
    std::span<const std::uint8_t> message, std::uint64_t timestamp,
    MtcDecodedFrame& result) noexcept {
  if (message.size() < 2 || message[0] != 0xF1) {
    return false;
  }
  const auto piece = static_cast<int>((message[1] >> 4U) & 7U);
  const auto nibble = message[1] & 0x0FU;
  if (lastPiece_ >= 0) {
    const auto forward = (lastPiece_ + 1) & 7;
    const auto reverse = (lastPiece_ + 7) & 7;
    const auto nextDirection =
        piece == forward   ? Direction::Forward
        : piece == reverse ? Direction::Reverse
                           : Direction::Stopped;
    if (nextDirection == Direction::Stopped ||
        (direction_ != Direction::Stopped && nextDirection != direction_)) {
      receivedMask_ = 0;
    }
    direction_ = nextDirection;
  }
  pieces_[static_cast<std::size_t>(piece)] = nibble;
  receivedMask_ |= static_cast<std::uint8_t>(1U << piece);
  lastPiece_ = piece;
  if (receivedMask_ != 0xFFU) {
    return false;
  }

  Timecode value{};
  value.frames =
      static_cast<std::uint8_t>(pieces_[0] | ((pieces_[1] & 1U) << 4U));
  value.seconds =
      static_cast<std::uint8_t>(pieces_[2] | ((pieces_[3] & 3U) << 4U));
  value.minutes =
      static_cast<std::uint8_t>(pieces_[4] | ((pieces_[5] & 3U) << 4U));
  value.hours =
      static_cast<std::uint8_t>(pieces_[6] | ((pieces_[7] & 1U) << 4U));
  const auto rate =
      static_cast<MtcRateCode>((pieces_[7] >> 1U) & 0x03U);
  if (!isValid(value, frameRateFor(rate))) {
    receivedMask_ = 0;
    return false;
  }

  result = {value,
            rate,
            direction_ == Direction::Stopped ? Direction::Forward : direction_,
            timestamp,
            false};
  // Preserve the most recent piece but require a new coherent cycle.
  receivedMask_ = static_cast<std::uint8_t>(1U << piece);
  return true;
}

bool MtcDecoder::processSysEx(std::span<const std::uint8_t> message,
                              std::uint64_t timestamp,
                              MtcDecodedFrame& result) noexcept {
  Timecode value{};
  MtcRateCode rate{};
  if (!parseFullFrame(message, value, rate)) {
    return false;
  }
  result = {value, rate, Direction::Stopped, timestamp, true};
  reset();
  return true;
}

void MtcQuarterFrameSequence::set(Timecode value, MtcRateCode rate,
                                  Direction direction) noexcept {
  value_ = value;
  rate_ = rate;
  direction_ = direction;
  piece_ = direction == Direction::Reverse ? 7 : 0;
}

MidiEvent MtcQuarterFrameSequence::next(
    std::uint32_t sampleOffset) noexcept {
  const auto event = makeQuarterFrame(piece_, value_, rate_, sampleOffset);
  if (direction_ == Direction::Reverse) {
    piece_ = static_cast<std::uint8_t>((piece_ + 7U) & 7U);
  } else {
    piece_ = static_cast<std::uint8_t>((piece_ + 1U) & 7U);
  }
  return event;
}

}  // namespace timecode
