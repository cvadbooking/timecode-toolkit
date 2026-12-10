#pragma once

#include "timecode/ipc/protocol.hpp"
#include "timecode/realtime.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace timecode::ipc {

class PluginBridgeClient {
 public:
  explicit PluginBridgeClient(std::string name);
  ~PluginBridgeClient();

  PluginBridgeClient(const PluginBridgeClient&) = delete;
  PluginBridgeClient& operator=(const PluginBridgeClient&) = delete;

  [[nodiscard]] bool publish(const PluginStatusPayload& status) noexcept;
  [[nodiscard]] bool popCommand(PluginCommandPayload& command) noexcept;
  [[nodiscard]] bool popMidi(MidiPayload& midi) noexcept;
  [[nodiscard]] bool connected() const noexcept {
    return connected_.load(std::memory_order_acquire);
  }
  [[nodiscard]] std::uint64_t droppedSnapshots() const noexcept {
    return droppedSnapshots_.load(std::memory_order_relaxed);
  }

 private:
  void run(std::stop_token stopToken);
  [[nodiscard]] bool session(int socket, std::stop_token stopToken);

  std::string name_;
  std::array<std::uint8_t, kPluginIdBytes> pluginId_{};
  timecode::SpscQueue<PluginStatusPayload, 128> statuses_{};
  timecode::SpscQueue<PluginCommandPayload, 32> commands_{};
  timecode::SpscQueue<MidiPayload, 128> midi_{};
  std::atomic_bool connected_{false};
  std::atomic<std::uint64_t> droppedSnapshots_{0};
  std::jthread worker_;
};

}  // namespace timecode::ipc
