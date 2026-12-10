#include "timecode/ipc/protocol.hpp"

#include <cassert>
#include <cstring>
#include <string>

int main() {
  using namespace timecode::ipc;

  Header header;
  header.type = MessageType::RegisterPlugin;
  header.payloadSize = sizeof(RegisterPluginPayload);
  header.requestId = 42;
  const auto encodedHeader = encode(header);

  Header decodedHeader;
  assert(decode(encodedHeader, decodedHeader));
  assert(validHeader(decodedHeader));
  assert(decodedHeader.type == MessageType::RegisterPlugin);
  assert(decodedHeader.payloadSize == sizeof(RegisterPluginPayload));
  assert(decodedHeader.requestId == 42);

  RegisterPluginPayload registration;
  registration.pluginId[0] = 0xAB;
  std::memcpy(registration.name.data(), "Test Plugin", 11);
  registration.processId = 1234;
  const auto encodedRegistration = encode(registration);

  RegisterPluginPayload decodedRegistration;
  assert(decode(encodedRegistration, decodedRegistration));
  assert(pluginName(decodedRegistration) == "Test Plugin");
  assert(decodedRegistration.pluginId[0] == 0xAB);
  assert(decodedRegistration.processId == 1234);

  PluginStatusPayload status;
  status.flags = kStatusTransportRunning | kStatusLocked;
  status.sampleRate = 48000;
  status.samplePosition = 96000;
  status.rateId = 5;
  status.timecode = {1, 2, 3, 4};
  const auto encodedStatus = encode(status);
  PluginStatusPayload decodedStatus;
  assert(decode(encodedStatus, decodedStatus));
  assert(decodedStatus.samplePosition == 96000);
  assert(decodedStatus.timecode == status.timecode);

  PluginCommandPayload command;
  command.action = CommandAction::Locate;
  command.timecode = {10, 11, 12, 13};
  const auto encodedCommand = encode(command);
  PluginCommandPayload decodedCommand;
  assert(decode(encodedCommand, decodedCommand));
  assert(decodedCommand.action == CommandAction::Locate);
  assert(decodedCommand.timecode == command.timecode);

  MidiPayload midi;
  midi.size = 2;
  midi.bytes[0] = 0xF1;
  midi.bytes[1] = 0x70;
  const auto encodedMidi = encode(midi);
  MidiPayload decodedMidi;
  assert(decode(encodedMidi, decodedMidi));
  assert(decodedMidi.size == 2 && decodedMidi.bytes[0] == 0xF1);

  auto badHeader = decodedHeader;
  badHeader.magic = 0;
  assert(!validHeader(badHeader));
  badHeader = decodedHeader;
  badHeader.payloadSize = kMaximumPayloadBytes + 1;
  assert(!validHeader(badHeader));

  std::array<std::byte, 3> shortPayload{};
  assert(!decode(std::span<const std::byte>(shortPayload),
                 decodedRegistration));
  return 0;
}
