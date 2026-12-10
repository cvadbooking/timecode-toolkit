#include "ipc_plugin_client.hpp"

#include <chrono>
#include <thread>

int main() {
  timecode::ipc::PluginBridgeClient client("IPC Smoke Plugin");
  timecode::ipc::PluginStatusPayload status{};
  status.flags =
      timecode::ipc::kStatusTransportRunning | timecode::ipc::kStatusLocked;
  status.sampleRate = 48000;
  status.samplePosition = 96000;
  status.rateId = 5;
  status.timecode = {1, 2, 3, 4};
  for (int attempt = 0; attempt < 100; ++attempt) {
    (void)client.publish(status);
    if (client.connected()) {
      std::this_thread::sleep_for(std::chrono::seconds(10));
      return client.connected() ? 0 : 2;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return 1;
}
