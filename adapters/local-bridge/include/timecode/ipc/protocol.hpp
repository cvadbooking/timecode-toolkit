#pragma once

#include <algorithm>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>

namespace timecode::ipc {

inline constexpr std::uint32_t kMagic = 0x54434C42U;  // "TCLB"
inline constexpr std::uint16_t kProtocolVersion = 1;
inline constexpr std::size_t kMaximumPayloadBytes = 64 * 1024;
inline constexpr std::size_t kPluginIdBytes = 16;
inline constexpr std::size_t kPluginNameBytes = 64;

enum class MessageType : std::uint16_t {
  RegisterPlugin = 1,
  UnregisterPlugin = 2,
  Heartbeat = 3,
  PluginStatus = 4,
  PluginCommand = 5,
  Midi = 6,
  Ack = 100,
  Error = 101,
};

enum class ErrorCode : std::uint32_t {
  None = 0,
  BadMagic = 1,
  UnsupportedVersion = 2,
  UnknownMessage = 3,
  InvalidPayload = 4,
  NotRegistered = 5,
  DuplicatePlugin = 6,
  PayloadTooLarge = 7,
  InternalError = 8,
};

// All integer fields are little-endian. The daemon currently supports native
// little-endian macOS hosts; byte helpers below keep wire parsing explicit.
struct Header {
  std::uint32_t magic{kMagic};
  std::uint16_t version{kProtocolVersion};
  MessageType type{MessageType::Heartbeat};
  std::uint32_t payloadSize{0};
  std::uint64_t requestId{0};
};
static_assert(sizeof(Header) == 24);
static_assert(std::is_trivially_copyable_v<Header>);

struct RegisterPluginPayload {
  std::array<std::uint8_t, kPluginIdBytes> pluginId{};
  std::array<char, kPluginNameBytes> name{};
  std::uint32_t processId{0};
  std::uint32_t capabilities{0};
};
static_assert(std::is_trivially_copyable_v<RegisterPluginPayload>);

struct PluginStatusPayload {
  std::uint32_t flags{0};
  std::uint32_t sampleRate{0};
  std::uint64_t samplePosition{0};
  std::uint64_t droppedEvents{0};
  std::uint64_t monotonicNanoseconds{0};
  std::uint32_t mode{0};
  std::uint32_t rateId{0};
  std::int32_t direction{0};
  std::array<std::uint8_t, 4> timecode{};
  std::array<std::uint8_t, 4> startTime{};
};
static_assert(std::is_trivially_copyable_v<PluginStatusPayload>);

inline constexpr std::uint32_t kStatusTransportRunning = 1U << 0U;
inline constexpr std::uint32_t kStatusDropFrame = 1U << 1U;
inline constexpr std::uint32_t kStatusLocked = 1U << 2U;

enum class CommandAction : std::uint32_t {
  Start = 1,
  Stop = 2,
  Locate = 3,
};

struct PluginCommandPayload {
  CommandAction action{CommandAction::Stop};
  std::array<std::uint8_t, 4> timecode{};
};
static_assert(std::is_trivially_copyable_v<PluginCommandPayload>);

struct MidiPayload {
  std::uint64_t timestampNanoseconds{0};
  std::uint32_t size{0};
  std::array<std::uint8_t, 16> bytes{};
};
static_assert(std::is_trivially_copyable_v<MidiPayload>);

struct ErrorPayload {
  ErrorCode code{ErrorCode::None};
  std::array<char, 124> message{};
};
static_assert(std::is_trivially_copyable_v<ErrorPayload>);

template <typename T>
[[nodiscard]] std::array<std::byte, sizeof(T)> encode(const T& value) noexcept {
  static_assert(std::is_trivially_copyable_v<T>);
  std::array<std::byte, sizeof(T)> bytes{};
  std::memcpy(bytes.data(), &value, sizeof(T));
  return bytes;
}

template <typename T>
[[nodiscard]] bool decode(std::span<const std::byte> bytes, T& value) noexcept {
  static_assert(std::is_trivially_copyable_v<T>);
  if (bytes.size() != sizeof(T)) {
    return false;
  }
  std::memcpy(&value, bytes.data(), sizeof(T));
  return true;
}

[[nodiscard]] inline bool validHeader(const Header& header) noexcept {
  return header.magic == kMagic && header.version == kProtocolVersion &&
         header.payloadSize <= kMaximumPayloadBytes;
}

[[nodiscard]] inline std::string_view pluginName(
    const RegisterPluginPayload& payload) noexcept {
  const auto end = std::find(payload.name.begin(), payload.name.end(), '\0');
  return {payload.name.data(),
          static_cast<std::size_t>(end - payload.name.begin())};
}

}  // namespace timecode::ipc
