#include "ipc_plugin_client.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <random>
#include <span>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace timecode::ipc {
namespace {

std::string socketPath() {
  if (const auto* configured = std::getenv("TIMECODE_BRIDGE_SOCKET");
      configured != nullptr && configured[0] != '\0') {
    return configured;
  }
  if (const auto* home = std::getenv("HOME");
      home != nullptr && home[0] != '\0') {
    return std::string(home) +
           "/Library/Application Support/TimecodeToolkit/bridge.sock";
  }
  return "/tmp/timecode-toolkit-bridge.sock";
}

bool writeAll(int socket, std::span<const std::byte> bytes) noexcept {
  while (!bytes.empty()) {
    const auto written =
        ::send(socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
    if (written < 0 && errno == EINTR) {
      continue;
    }
    if (written <= 0) {
      return false;
    }
    bytes = bytes.subspan(static_cast<std::size_t>(written));
  }
  return true;
}

bool readAll(int socket, std::span<std::byte> bytes) noexcept {
  while (!bytes.empty()) {
    const auto received = ::recv(socket, bytes.data(), bytes.size(), 0);
    if (received < 0 && errno == EINTR) {
      continue;
    }
    if (received <= 0) {
      return false;
    }
    bytes = bytes.subspan(static_cast<std::size_t>(received));
  }
  return true;
}

template <typename T>
bool sendMessage(int socket, MessageType type, std::uint64_t requestId,
                 const T& payload) noexcept {
  Header header{};
  header.type = type;
  header.payloadSize = sizeof(T);
  header.requestId = requestId;
  const auto headerBytes = encode(header);
  const auto payloadBytes = encode(payload);
  return writeAll(socket, headerBytes) && writeAll(socket, payloadBytes);
}

}  // namespace

PluginBridgeClient::PluginBridgeClient(std::string name)
    : name_(std::move(name)) {
  std::random_device random;
  for (auto& byte : pluginId_) {
    byte = static_cast<std::uint8_t>(random());
  }
  // RFC 4122 variant/version bits make IDs recognizable in diagnostics.
  pluginId_[6] = static_cast<std::uint8_t>((pluginId_[6] & 0x0FU) | 0x40U);
  pluginId_[8] = static_cast<std::uint8_t>((pluginId_[8] & 0x3FU) | 0x80U);
  worker_ = std::jthread(
      [this](std::stop_token stopToken) { run(stopToken); });
}

PluginBridgeClient::~PluginBridgeClient() {
  worker_.request_stop();
  if (worker_.joinable()) {
    worker_.join();
  }
}

bool PluginBridgeClient::publish(
    const PluginStatusPayload& status) noexcept {
  if (statuses_.push(status)) {
    return true;
  }
  droppedSnapshots_.fetch_add(1, std::memory_order_relaxed);
  return false;
}

bool PluginBridgeClient::popCommand(
    PluginCommandPayload& command) noexcept {
  return commands_.pop(command);
}

bool PluginBridgeClient::popMidi(MidiPayload& midi) noexcept {
  return midi_.pop(midi);
}

void PluginBridgeClient::run(std::stop_token stopToken) {
  using namespace std::chrono_literals;
  while (!stopToken.stop_requested()) {
    const auto socket = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (socket < 0) {
      std::this_thread::sleep_for(250ms);
      continue;
    }

    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto path = socketPath();
    if (path.size() >= sizeof(address.sun_path)) {
      ::close(socket);
      std::this_thread::sleep_for(1s);
      continue;
    }
    std::copy(path.begin(), path.end(), address.sun_path);
    address.sun_path[path.size()] = '\0';

    if (::connect(socket, reinterpret_cast<const sockaddr*>(&address),
                  sizeof(address)) == 0) {
      connected_.store(true, std::memory_order_release);
      (void)session(socket, stopToken);
      connected_.store(false, std::memory_order_release);
    }
    ::close(socket);
    if (!stopToken.stop_requested()) {
      std::this_thread::sleep_for(250ms);
    }
  }
}

bool PluginBridgeClient::session(int socket, std::stop_token stopToken) {
  RegisterPluginPayload registration{};
  registration.pluginId = pluginId_;
  const auto nameSize = std::min(name_.size(), registration.name.size() - 1);
  std::copy_n(name_.data(), nameSize, registration.name.data());
  registration.processId = static_cast<std::uint32_t>(::getpid());
  registration.capabilities = 0x7U;  // status, commands, and MIDI
  std::uint64_t requestId = 1;
  if (!sendMessage(socket, MessageType::RegisterPlugin, requestId++,
                   registration)) {
    return false;
  }

  while (!stopToken.stop_requested()) {
    PluginStatusPayload latest{};
    PluginStatusPayload status{};
    bool haveStatus = false;
    while (statuses_.pop(status)) {
      latest = status;
      haveStatus = true;
    }
    if (haveStatus) {
      latest.monotonicNanoseconds =
          static_cast<std::uint64_t>(
              std::chrono::duration_cast<std::chrono::nanoseconds>(
                  std::chrono::steady_clock::now().time_since_epoch())
                  .count());
      if (!sendMessage(socket, MessageType::PluginStatus, requestId++,
                       latest)) {
        return false;
      }
    }

    pollfd descriptor{socket, POLLIN, 0};
    const auto pollResult = ::poll(&descriptor, 1, 10);
    if (pollResult < 0 && errno == EINTR) {
      continue;
    }
    if (pollResult < 0 || (descriptor.revents & (POLLERR | POLLHUP)) != 0) {
      return false;
    }
    if (pollResult == 0 || (descriptor.revents & POLLIN) == 0) {
      continue;
    }

    Header header{};
    auto headerBytes =
        std::span<std::byte>(reinterpret_cast<std::byte*>(&header),
                             sizeof(header));
    if (!readAll(socket, headerBytes) || !validHeader(header)) {
      return false;
    }
    if (header.type == MessageType::PluginCommand &&
        header.payloadSize == sizeof(PluginCommandPayload)) {
      PluginCommandPayload command{};
      auto bytes = std::span<std::byte>(
          reinterpret_cast<std::byte*>(&command), sizeof(command));
      if (!readAll(socket, bytes) || !commands_.push(command)) {
        return false;
      }
    } else if (header.type == MessageType::Midi &&
               header.payloadSize == sizeof(MidiPayload)) {
      MidiPayload message{};
      auto bytes = std::span<std::byte>(
          reinterpret_cast<std::byte*>(&message), sizeof(message));
      if (!readAll(socket, bytes) || !midi_.push(message)) {
        return false;
      }
    } else {
      std::array<std::byte, kMaximumPayloadBytes> discarded{};
      if (!readAll(socket, std::span(discarded).first(header.payloadSize))) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace timecode::ipc
