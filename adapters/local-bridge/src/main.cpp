#include "timecode/generator.hpp"
#include "timecode/ipc/protocol.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>

#include <boost/asio.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/beast.hpp>
#include <boost/json.hpp>
#include <boost/json/src.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <mach/mach_time.h>
#include <sys/stat.h>
#include <unistd.h>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace json = boost::json;
using tcp = asio::ip::tcp;
using LocalSocket = asio::local::stream_protocol;
using ErrorCode = boost::system::error_code;
using namespace std::chrono_literals;

namespace {

constexpr std::uint16_t kDefaultPort = 47653;
constexpr std::string_view kServerName = "timecode-local-bridge/1";

struct Options {
  std::uint16_t port{kDefaultPort};
  std::filesystem::path socketPath;
  std::optional<std::filesystem::path> documentRoot;
};

std::filesystem::path defaultSocketPath() {
  if (const char* home = std::getenv("HOME")) {
    return std::filesystem::path(home) / "Library/Application Support" /
           "TimecodeToolkit/bridge.sock";
  }
  return "/tmp/timecode-toolkit-bridge.sock";
}

std::optional<std::uint16_t> parsePort(std::string_view text) {
  try {
    const auto value = std::stoul(std::string(text));
    if (value > 0 && value <= 65535) {
      return static_cast<std::uint16_t>(value);
    }
  } catch (...) {
  }
  return std::nullopt;
}

Options parseOptions(int argc, char** argv) {
  Options options;
  options.socketPath = defaultSocketPath();
#ifdef TIMECODE_BRIDGE_DEFAULT_WEB_ROOT
  options.documentRoot = TIMECODE_BRIDGE_DEFAULT_WEB_ROOT;
#endif
  const auto executableDirectory =
      std::filesystem::absolute(argv[0]).parent_path();
  const std::array packagedWebRoots{
      executableDirectory / ".." / "share" / "timecode-local-bridge" / "web",
      executableDirectory / ".." / "Resources" / "web"};
  for (const auto& candidate : packagedWebRoots) {
    if (std::filesystem::is_directory(candidate)) {
      options.documentRoot = std::filesystem::weakly_canonical(candidate);
      break;
    }
  }
  if (const char* value = std::getenv("TIMECODE_BRIDGE_PORT")) {
    const auto port = parsePort(value);
    if (!port) {
      throw std::runtime_error("TIMECODE_BRIDGE_PORT must be in 1..65535");
    }
    options.port = *port;
  }
  if (const char* value = std::getenv("TIMECODE_BRIDGE_SOCKET")) {
    options.socketPath = value;
  }
  if (const char* value = std::getenv("TIMECODE_BRIDGE_WEB_ROOT")) {
    options.documentRoot = value;
  }

  for (int i = 1; i < argc; ++i) {
    const std::string_view argument(argv[i]);
    const auto requireValue = [&](std::string_view flag) -> std::string_view {
      if (++i >= argc) {
        throw std::runtime_error(std::string(flag) + " requires a value");
      }
      return argv[i];
    };
    if (argument == "--port") {
      const auto port = parsePort(requireValue(argument));
      if (!port) {
        throw std::runtime_error("--port must be in 1..65535");
      }
      options.port = *port;
    } else if (argument == "--socket") {
      options.socketPath = requireValue(argument);
    } else if (argument == "--web-root") {
      options.documentRoot = requireValue(argument);
    } else if (argument == "--help") {
      std::cout
          << "Usage: timecode-local-bridge [--port PORT] [--socket PATH] "
             "[--web-root DIRECTORY]\n"
          << "Environment: TIMECODE_BRIDGE_PORT, TIMECODE_BRIDGE_SOCKET, "
             "TIMECODE_BRIDGE_WEB_ROOT\n";
      std::exit(EXIT_SUCCESS);
    } else {
      throw std::runtime_error("unknown argument: " + std::string(argument));
    }
  }
  return options;
}

std::string uuidString(
    const std::array<std::uint8_t, timecode::ipc::kPluginIdBytes>& bytes) {
  constexpr char digits[] = "0123456789abcdef";
  std::string value;
  value.reserve(36);
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      value.push_back('-');
    }
    value.push_back(digits[bytes[i] >> 4U]);
    value.push_back(digits[bytes[i] & 0x0FU]);
  }
  return value;
}

std::string mimeType(const std::filesystem::path& path) {
  const auto extension = path.extension().string();
  if (extension == ".html") return "text/html; charset=utf-8";
  if (extension == ".js") return "text/javascript; charset=utf-8";
  if (extension == ".css") return "text/css; charset=utf-8";
  if (extension == ".json") return "application/json";
  if (extension == ".svg") return "image/svg+xml";
  if (extension == ".png") return "image/png";
  if (extension == ".ico") return "image/x-icon";
  if (extension == ".wasm") return "application/wasm";
  return "application/octet-stream";
}

constexpr std::string_view kDefaultPage = R"(<!doctype html>
<html><head><meta charset="utf-8"><title>Timecode Local Bridge</title>
<style>body{font:16px system-ui;margin:3rem;max-width:42rem}code{background:#eee;padding:.2rem}</style>
</head><body><h1>Timecode Local Bridge</h1>
<p>The native bridge is running. Connect the toolkit UI to <code>/ws</code>.</p>
</body></html>)";

class WebSocketSession;

struct PluginRecord {
  std::string id;
  std::string name;
  std::uint32_t processId{0};
  std::uint32_t capabilities{0};
  std::uint32_t flags{0};
  std::uint32_t sampleRate{0};
  std::uint64_t samplePosition{0};
  std::uint64_t droppedEvents{0};
  std::uint32_t mode{0};
  std::uint32_t rateId{0};
  std::int32_t direction{0};
  std::array<std::uint8_t, 4> timecode{};
  std::array<std::uint8_t, 4> startTime{};
  std::chrono::steady_clock::time_point lastSeen;
  std::function<void(const timecode::ipc::PluginCommandPayload&)>
      commandSender;
  std::function<void(const timecode::ipc::MidiPayload&)> midiSender;
};

class MidiOutput {
 public:
  using InputHandler = std::function<void(std::vector<std::uint8_t>)>;

  MidiOutput() {
    try {
      check(MIDIClientCreate(CFSTR("Timecode Toolkit Local Bridge"), nullptr,
                             nullptr, &client_),
            "MIDIClientCreate");
      check(
          MIDISourceCreate(client_, CFSTR("Timecode Toolkit To DAW"), &source_),
          "MIDISourceCreate");
      check(MIDIDestinationCreate(client_, CFSTR("Timecode Toolkit From DAW"),
                                  &MidiOutput::receive, this, &destination_),
            "MIDIDestinationCreate");
      available_ = true;
    } catch (const std::exception& exception) {
      std::cerr << "CoreMIDI unavailable; continuing without virtual ports: "
                << exception.what() << '\n';
      if (destination_) MIDIEndpointDispose(destination_);
      if (source_) MIDIEndpointDispose(source_);
      if (client_) MIDIClientDispose(client_);
      destination_ = 0;
      source_ = 0;
      client_ = 0;
    }
  }

  ~MidiOutput() {
    if (destination_) MIDIEndpointDispose(destination_);
    if (source_) MIDIEndpointDispose(source_);
    if (client_) MIDIClientDispose(client_);
  }

  MidiOutput(const MidiOutput&) = delete;
  MidiOutput& operator=(const MidiOutput&) = delete;

  void setInputHandler(InputHandler handler) {
    inputHandler_ = std::move(handler);
  }

  void send(const timecode::MidiEvent& event, double sampleRate) {
    if (!available_) return;
    std::array<std::byte, 256> storage{};
    auto* packets = reinterpret_cast<MIDIPacketList*>(storage.data());
    auto* packet = MIDIPacketListInit(packets);
    mach_timebase_info_data_t timebase{};
    mach_timebase_info(&timebase);
    const auto nanoseconds =
        static_cast<long double>(event.sampleOffset) * 1'000'000'000.0L /
        std::max(1.0, sampleRate);
    const auto ticks = static_cast<MIDITimeStamp>(
        nanoseconds * timebase.denom / timebase.numer);
    const auto timestamp = mach_absolute_time() + ticks;
    packet = MIDIPacketListAdd(packets, storage.size(), packet, timestamp,
                               event.size, event.bytes.data());
    if (!packet) {
      throw std::runtime_error("MIDI packet did not fit in packet list");
    }
    check(MIDIReceived(source_, packets), "MIDIReceived");
  }

  [[nodiscard]] bool available() const noexcept { return available_; }

 private:
  static void receive(const MIDIPacketList* packets, void* context, void*) {
    if (packets == nullptr || context == nullptr) return;
    auto& self = *static_cast<MidiOutput*>(context);
    auto* packet = &packets->packet[0];
    for (UInt32 index = 0; index < packets->numPackets; ++index) {
      if (self.inputHandler_) {
        self.inputHandler_(std::vector<std::uint8_t>(
            packet->data, packet->data + packet->length));
      }
      packet = MIDIPacketNext(packet);
    }
  }

  static void check(OSStatus status, std::string_view operation) {
    if (status != noErr) {
      throw std::runtime_error(std::string(operation) +
                               " failed with OSStatus " +
                               std::to_string(status));
    }
  }

  MIDIClientRef client_{0};
  MIDIEndpointRef source_{0};
  MIDIEndpointRef destination_{0};
  InputHandler inputHandler_;
  bool available_{false};
};

class BridgeState : public std::enable_shared_from_this<BridgeState> {
 public:
  BridgeState(asio::io_context& io, std::uint16_t port)
      : io_(io), timer_(io), port_(port) {
    configureGenerator({});
  }

  void start() {
    midi_.setInputHandler([weak = weak_from_this()](
                              std::vector<std::uint8_t> bytes) {
      if (const auto self = weak.lock()) {
        asio::post(self->io_,
                   [self, bytes = std::move(bytes)]() mutable {
                     self->receiveMidi(std::move(bytes));
                   });
      }
    });
    nextRender_ = std::chrono::steady_clock::now();
    scheduleRender();
  }
  void stop() {
    timer_.cancel();
    generator_.stop();
  }

  bool registerPlugin(PluginRecord record) {
    record.lastSeen = std::chrono::steady_clock::now();
    const auto name = record.name;
    const auto [entry, inserted] =
        plugins_.emplace(record.id, std::move(record));
    if (inserted) {
      std::cerr << "Plugin connected: " << name << " (" << entry->first
                << ")\n";
    }
    return inserted;
  }

  void unregisterPlugin(const std::string& id) {
    if (plugins_.erase(id) != 0) {
      std::cerr << "Plugin disconnected: " << id << '\n';
    }
  }

  bool heartbeat(const std::string& id) {
    const auto found = plugins_.find(id);
    if (found == plugins_.end()) return false;
    found->second.lastSeen = std::chrono::steady_clock::now();
    return true;
  }

  bool updatePlugin(const std::string& id,
                    const timecode::ipc::PluginStatusPayload& status) {
    const auto found = plugins_.find(id);
    if (found == plugins_.end()) return false;
    found->second.flags = status.flags;
    found->second.sampleRate = status.sampleRate;
    found->second.samplePosition = status.samplePosition;
    found->second.droppedEvents = status.droppedEvents;
    found->second.mode = status.mode;
    found->second.rateId = status.rateId;
    found->second.direction = status.direction;
    found->second.timecode = status.timecode;
    found->second.startTime = status.startTime;
    found->second.lastSeen = std::chrono::steady_clock::now();
    return true;
  }

  void receiveMidi(std::vector<std::uint8_t> bytes) {
    lastMidi_ = std::move(bytes);
    ++midiInputCount_;
    if (lastMidi_.size() <= timecode::ipc::MidiPayload{}.bytes.size()) {
      timecode::ipc::MidiPayload message{};
      message.size = static_cast<std::uint32_t>(lastMidi_.size());
      std::copy(lastMidi_.begin(), lastMidi_.end(), message.bytes.begin());
      for (const auto& [id, plugin] : plugins_) {
        (void)id;
        if (plugin.midiSender) plugin.midiSender(message);
      }
    }
  }

  json::object statusJson() const {
    const auto status = generator_.status();
    json::array plugins;
    for (const auto& [id, plugin] : plugins_) {
      plugins.emplace_back(json::object{
          {"id", id},
          {"name", plugin.name},
          {"processId", plugin.processId},
          {"capabilities", plugin.capabilities},
          {"flags", plugin.flags},
          {"sampleRate", plugin.sampleRate},
          {"samplePosition", plugin.samplePosition},
          {"droppedEvents", plugin.droppedEvents},
          {"mode", plugin.mode},
          {"rateId", plugin.rateId},
          {"direction", plugin.direction},
          {"timecode", json::array{plugin.timecode[0], plugin.timecode[1],
                                   plugin.timecode[2], plugin.timecode[3]}},
          {"startTime", json::array{plugin.startTime[0], plugin.startTime[1],
                                    plugin.startTime[2], plugin.startTime[3]}},
      });
    }
    json::array lastMidi;
    for (const auto byte : lastMidi_) {
      lastMidi.emplace_back(byte);
    }
    return {
        {"schema", "timecode-toolkit.local-bridge"},
        {"version", timecode::ipc::kProtocolVersion},
        {"type", "status"},
        {"schemaVersion", timecode::ipc::kProtocolVersion},
        {"source", "bridge"},
        {"running", status.running},
        {"state", status.running ? 1 : 0},
        {"timecode",
         json::array{status.value.hours, status.value.minutes,
                     status.value.seconds, status.value.frames}},
        {"samplePosition", status.samplePosition},
        {"mtcSupported", status.mtcSupported},
        {"droppedEvents", status.droppedEvents},
        {"rate", rateName(config_.rate.id)},
        {"sampleRate", config_.sampleRate},
        {"ltcAmplitude", config_.ltcAmplitude},
        {"midiAvailable", midi_.available()},
        {"midiInputCount", midiInputCount_},
        {"lastMidi", std::move(lastMidi)},
        {"midiEndpoints",
         json::object{{"toDaw", "Timecode Toolkit To DAW"},
                      {"fromDaw", "Timecode Toolkit From DAW"}}},
        {"plugins", std::move(plugins)},
    };
  }

  json::object handleCommand(const json::object& command) {
    const auto* commandValue = command.if_contains("command");
    if (!commandValue || !commandValue->is_string()) {
      throw std::runtime_error("'command' must be a string");
    }
    const std::string action(commandValue->as_string());
    if (action == "start") {
      generator_.start();
    } else if (action == "stop") {
      generator_.stop();
    } else if (action == "locate") {
      const auto* value = command.if_contains("timecode");
      if (!value || !value->is_string()) {
        throw std::runtime_error("'timecode' must be HH:MM:SS:FF");
      }
      const auto parsed = parseTimecode(value->as_string());
      if (!parsed || !generator_.locate(*parsed)) {
        throw std::runtime_error("invalid timecode for configured frame rate");
      }
    } else if (action == "config") {
      auto next = config_;
      if (const auto* value = command.if_contains("sampleRate")) {
        if (!value->is_number()) {
          throw std::runtime_error("'sampleRate' must be a number");
        }
        next.sampleRate = value->to_number<double>();
        if (next.sampleRate < 8000.0 || next.sampleRate > 384000.0) {
          throw std::runtime_error("'sampleRate' must be in 8000..384000");
        }
      }
      if (const auto* value = command.if_contains("rate")) {
        if (!value->is_string()) {
          throw std::runtime_error("'rate' must be a string");
        }
        const auto rate = parseRate(value->as_string());
        if (!rate) {
          throw std::runtime_error(
              "'rate' must be 23.976, 24, 25, 29.97ndf, 29.97df, or 30");
        }
        next.rate = timecode::FrameRate::from(*rate);
      }
      if (const auto* value = command.if_contains("ltcAmplitude")) {
        if (!value->is_number()) {
          throw std::runtime_error("'ltcAmplitude' must be a number");
        }
        next.ltcAmplitude = static_cast<float>(value->to_number<double>());
        if (next.ltcAmplitude < 0.0F || next.ltcAmplitude > 1.0F) {
          throw std::runtime_error("'ltcAmplitude' must be in 0..1");
        }
      }
      if (const auto* value = command.if_contains("mappingPolicy")) {
        if (!value->is_string()) {
          throw std::runtime_error("'mappingPolicy' must be a string");
        }
        const std::string policy(value->as_string());
        if (policy == "strict") {
          next.mappingPolicy = timecode::MtcMappingPolicy::Strict;
        } else if (policy == "pullDown24") {
          next.mappingPolicy = timecode::MtcMappingPolicy::PullDown24;
        } else if (policy == "pullDown30") {
          next.mappingPolicy = timecode::MtcMappingPolicy::PullDown30;
        } else {
          throw std::runtime_error(
              "'mappingPolicy' must be strict, pullDown24, or pullDown30");
        }
      }
      configureGenerator(next);
    } else if (action == "plugin") {
      const auto* idValue = command.if_contains("pluginId");
      const auto* actionValue = command.if_contains("action");
      if (!idValue || !idValue->is_string() || !actionValue ||
          !actionValue->is_string()) {
        throw std::runtime_error(
            "plugin command requires string pluginId and action");
      }
      const auto found = plugins_.find(std::string(idValue->as_string()));
      if (found == plugins_.end() || !found->second.commandSender) {
        throw std::runtime_error("plugin is not connected");
      }
      timecode::ipc::PluginCommandPayload payload{};
      const std::string pluginAction(actionValue->as_string());
      if (pluginAction == "start") {
        payload.action = timecode::ipc::CommandAction::Start;
      } else if (pluginAction == "stop") {
        payload.action = timecode::ipc::CommandAction::Stop;
      } else if (pluginAction == "locate") {
        payload.action = timecode::ipc::CommandAction::Locate;
        const auto* value = command.if_contains("timecode");
        if (!value || !value->is_string()) {
          throw std::runtime_error(
              "plugin locate requires HH:MM:SS:FF timecode");
        }
        const auto parsed = parseTimecode(value->as_string());
        if (!parsed) throw std::runtime_error("invalid plugin timecode");
        payload.timecode = {parsed->hours, parsed->minutes, parsed->seconds,
                            parsed->frames};
      } else {
        throw std::runtime_error(
            "plugin action must be start, stop, or locate");
      }
      found->second.commandSender(payload);
    } else if (action == "midi") {
      const auto* value = command.if_contains("bytes");
      if (!value || !value->is_array() || value->as_array().empty() ||
          value->as_array().size() > timecode::MidiEvent{}.bytes.size()) {
        throw std::runtime_error(
            "midi bytes must contain 1..10 byte values");
      }
      timecode::MidiEvent event{};
      event.size =
          static_cast<std::uint8_t>(value->as_array().size());
      for (std::size_t index = 0; index < value->as_array().size(); ++index) {
        const auto& byte = value->as_array()[index];
        if (!byte.is_int64() || byte.as_int64() < 0 ||
            byte.as_int64() > 255) {
          throw std::runtime_error("midi bytes must be integers in 0..255");
        }
        event.bytes[index] = static_cast<std::uint8_t>(byte.as_int64());
      }
      midi_.send(event, config_.sampleRate);
    } else if (action != "status") {
      throw std::runtime_error("unknown command: " + action);
    }
    auto response = statusJson();
    response["ok"] = true;
    return response;
  }

  [[nodiscard]] std::uint16_t port() const noexcept { return port_; }

 private:
  void configureGenerator(const timecode::GeneratorConfig& config) {
    config_ = config;
    generator_.configure(config_);
    const auto blockSize =
        std::max<std::size_t>(1, static_cast<std::size_t>(config_.sampleRate /
                                                          100.0));
    audioScratch_.assign(blockSize, 0.0F);
  }

  void scheduleRender() {
    timer_.expires_at(nextRender_);
    timer_.async_wait([self = shared_from_this()](const ErrorCode& error) {
      if (error == asio::error::operation_aborted) return;
      if (error) {
        std::cerr << "generator timer: " << error.message() << '\n';
        return;
      }
      self->nextRender_ += 10ms;
      const auto now = std::chrono::steady_clock::now();
      if (self->nextRender_ + 100ms < now) {
        self->nextRender_ = now;
      }
      self->generator_.render(self->audioScratch_);
      timecode::MidiEvent event;
      while (self->generator_.popMidi(event)) {
        try {
          self->midi_.send(event, self->config_.sampleRate);
        } catch (const std::exception& exception) {
          std::cerr << "CoreMIDI output: " << exception.what() << '\n';
        }
      }
      self->expirePlugins();
      self->scheduleRender();
    });
  }

  void expirePlugins() {
    const auto cutoff = std::chrono::steady_clock::now() - 15s;
    std::erase_if(plugins_,
                  [cutoff](const auto& item) {
                    return item.second.lastSeen < cutoff;
                  });
  }

  static std::optional<timecode::Timecode> parseTimecode(
      std::string_view text) {
    unsigned hours = 0;
    unsigned minutes = 0;
    unsigned seconds = 0;
    unsigned frames = 0;
    char trailing = '\0';
    if (std::sscanf(std::string(text).c_str(), "%u:%u:%u:%u%c", &hours,
                    &minutes, &seconds, &frames, &trailing) != 4 ||
        hours > 255 || minutes > 255 || seconds > 255 || frames > 255) {
      return std::nullopt;
    }
    return timecode::Timecode{static_cast<std::uint8_t>(hours),
                              static_cast<std::uint8_t>(minutes),
                              static_cast<std::uint8_t>(seconds),
                              static_cast<std::uint8_t>(frames)};
  }

  static std::optional<timecode::RateId> parseRate(std::string_view rate) {
    if (rate == "23.976") return timecode::RateId::Fps23_976;
    if (rate == "24") return timecode::RateId::Fps24;
    if (rate == "25") return timecode::RateId::Fps25;
    if (rate == "29.97ndf") return timecode::RateId::Fps29_97Ndf;
    if (rate == "29.97df") return timecode::RateId::Fps29_97Df;
    if (rate == "30") return timecode::RateId::Fps30;
    return std::nullopt;
  }

  static std::string_view rateName(timecode::RateId rate) {
    switch (rate) {
      case timecode::RateId::Fps23_976: return "23.976";
      case timecode::RateId::Fps24: return "24";
      case timecode::RateId::Fps25: return "25";
      case timecode::RateId::Fps29_97Ndf: return "29.97ndf";
      case timecode::RateId::Fps29_97Df: return "29.97df";
      case timecode::RateId::Fps30: return "30";
    }
    return "unknown";
  }

  asio::io_context& io_;
  asio::steady_timer timer_;
  std::uint16_t port_;
  std::chrono::steady_clock::time_point nextRender_{};
  timecode::GeneratorConfig config_{};
  timecode::SynchronizedGenerator generator_;
  MidiOutput midi_;
  std::vector<float> audioScratch_;
  std::unordered_map<std::string, PluginRecord> plugins_;
  std::vector<std::uint8_t> lastMidi_;
  std::uint64_t midiInputCount_{0};
};

class PluginSession : public std::enable_shared_from_this<PluginSession> {
 public:
  PluginSession(LocalSocket::socket socket, std::shared_ptr<BridgeState> state)
      : socket_(std::move(socket)), state_(std::move(state)) {}

  ~PluginSession() {
    if (pluginId_) state_->unregisterPlugin(*pluginId_);
  }

  void run() { readHeader(); }

  void sendCommand(const timecode::ipc::PluginCommandPayload& command) {
    const auto bytes = timecode::ipc::encode(command);
    send(timecode::ipc::MessageType::PluginCommand, bytes);
  }

  void sendMidi(const timecode::ipc::MidiPayload& midi) {
    const auto bytes = timecode::ipc::encode(midi);
    send(timecode::ipc::MessageType::Midi, bytes);
  }

 private:
  void readHeader() {
    asio::async_read(socket_, asio::buffer(headerBytes_),
                     [self = shared_from_this()](const ErrorCode& error,
                                                 std::size_t) {
                       if (error) return;
                       timecode::ipc::Header header;
                       if (!timecode::ipc::decode(
                               std::span<const std::byte>(self->headerBytes_),
                               header)) {
                         return;
                       }
                       self->header_ = header;
                       if (header.magic != timecode::ipc::kMagic) {
                         self->sendError(
                             timecode::ipc::ErrorCode::BadMagic, "bad magic");
                       } else if (header.version !=
                                  timecode::ipc::kProtocolVersion) {
                         self->sendError(
                             timecode::ipc::ErrorCode::UnsupportedVersion,
                             "unsupported protocol version");
                       } else if (header.payloadSize >
                                  timecode::ipc::kMaximumPayloadBytes) {
                         self->sendError(
                             timecode::ipc::ErrorCode::PayloadTooLarge,
                             "payload exceeds 64 KiB");
                       } else {
                         self->payload_.resize(header.payloadSize);
                         self->readPayload();
                       }
                     });
  }

  void readPayload() {
    if (payload_.empty()) {
      handleMessage();
      return;
    }
    asio::async_read(socket_, asio::buffer(payload_),
                     [self = shared_from_this()](const ErrorCode& error,
                                                 std::size_t) {
                       if (!error) self->handleMessage();
                     });
  }

  void handleMessage() {
    using timecode::ipc::MessageType;
    switch (header_.type) {
      case MessageType::RegisterPlugin: {
        timecode::ipc::RegisterPluginPayload payload;
        if (!timecode::ipc::decode(
                std::span<const std::byte>(payload_), payload)) {
          sendError(timecode::ipc::ErrorCode::InvalidPayload,
                    "invalid register payload");
          return;
        }
        const auto id = uuidString(payload.pluginId);
        PluginRecord record{};
        record.id = id;
        record.name = std::string(timecode::ipc::pluginName(payload));
        record.processId = payload.processId;
        record.capabilities = payload.capabilities;
        const auto weak = weak_from_this();
        record.commandSender = [weak](
                                   const timecode::ipc::PluginCommandPayload&
                                       command) {
          if (const auto self = weak.lock()) self->sendCommand(command);
        };
        record.midiSender =
            [weak](const timecode::ipc::MidiPayload& midi) {
              if (const auto self = weak.lock()) self->sendMidi(midi);
            };
        if (pluginId_ || !state_->registerPlugin(std::move(record))) {
          sendError(timecode::ipc::ErrorCode::DuplicatePlugin,
                    "plugin is already registered");
          return;
        }
        pluginId_ = id;
        sendAck();
        break;
      }
      case MessageType::UnregisterPlugin:
        if (!requireRegistration()) return;
        state_->unregisterPlugin(*pluginId_);
        pluginId_.reset();
        sendAck();
        break;
      case MessageType::Heartbeat:
        if (!requireRegistration()) return;
        state_->heartbeat(*pluginId_);
        sendAck();
        break;
      case MessageType::PluginStatus: {
        if (!requireRegistration()) return;
        timecode::ipc::PluginStatusPayload status;
        if (!timecode::ipc::decode(
                std::span<const std::byte>(payload_), status)) {
          sendError(timecode::ipc::ErrorCode::InvalidPayload,
                    "invalid status payload");
          return;
        }
        state_->updatePlugin(*pluginId_, status);
        sendAck();
        break;
      }
      default:
        sendError(timecode::ipc::ErrorCode::UnknownMessage,
                  "unknown message type");
        break;
    }
    readHeader();
  }

  bool requireRegistration() {
    if (pluginId_) return true;
    sendError(timecode::ipc::ErrorCode::NotRegistered,
              "register before sending this message");
    return false;
  }

  void sendAck() { send(timecode::ipc::MessageType::Ack, {}); }

  void sendError(timecode::ipc::ErrorCode code, std::string_view message) {
    timecode::ipc::ErrorPayload payload;
    payload.code = code;
    const auto count = std::min(message.size(), payload.message.size() - 1);
    std::memcpy(payload.message.data(), message.data(), count);
    const auto bytes = timecode::ipc::encode(payload);
    send(timecode::ipc::MessageType::Error, bytes);
  }

  void send(timecode::ipc::MessageType type,
            std::span<const std::byte> payload) {
    timecode::ipc::Header response;
    response.type = type;
    response.payloadSize = static_cast<std::uint32_t>(payload.size());
    response.requestId = header_.requestId;
    const auto header = timecode::ipc::encode(response);
    std::vector<std::byte> message(header.size() + payload.size());
    std::memcpy(message.data(), header.data(), header.size());
    if (!payload.empty()) {
      std::memcpy(message.data() + header.size(), payload.data(),
                  payload.size());
    }
    const auto writing = !outbound_.empty();
    outbound_.push_back(std::move(message));
    if (!writing) writeNext();
  }

  void writeNext() {
    asio::async_write(socket_, asio::buffer(outbound_.front()),
                      [self = shared_from_this()](const ErrorCode& error,
                                                  std::size_t) {
                        if (error) return;
                        self->outbound_.pop_front();
                        if (!self->outbound_.empty()) self->writeNext();
                      });
  }

  LocalSocket::socket socket_;
  std::shared_ptr<BridgeState> state_;
  std::optional<std::string> pluginId_;
  timecode::ipc::Header header_{};
  std::array<std::byte, sizeof(timecode::ipc::Header)> headerBytes_{};
  std::vector<std::byte> payload_;
  std::deque<std::vector<std::byte>> outbound_;
};

class PluginServer {
 public:
  PluginServer(asio::io_context& io, std::filesystem::path path,
               std::shared_ptr<BridgeState> state)
      : acceptor_(io), path_(std::move(path)), state_(std::move(state)) {
    std::filesystem::create_directories(path_.parent_path());
    std::filesystem::remove(path_);
    acceptor_.open();
    acceptor_.bind(LocalSocket::endpoint(path_.string()));
    ::chmod(path_.c_str(), S_IRUSR | S_IWUSR);
    acceptor_.listen();
  }

  ~PluginServer() { std::filesystem::remove(path_); }

  void run() { accept(); }

 private:
  void accept() {
    acceptor_.async_accept([this](const ErrorCode& error,
                                  LocalSocket::socket socket) {
      if (!error) {
        std::make_shared<PluginSession>(std::move(socket), state_)->run();
      } else if (error != asio::error::operation_aborted) {
        std::cerr << "plugin socket accept: " << error.message() << '\n';
      }
      if (acceptor_.is_open()) accept();
    });
  }

  LocalSocket::acceptor acceptor_;
  std::filesystem::path path_;
  std::shared_ptr<BridgeState> state_;
};

bool allowedOrigin(const http::request<http::string_body>& request,
                   std::uint16_t port) {
  const auto origin = request[http::field::origin];
  if (origin.empty()) return true;  // Native clients do not send Origin.
  const std::string expectedIp = "http://127.0.0.1:" + std::to_string(port);
  const std::string expectedHost = "http://localhost:" + std::to_string(port);
  return origin == expectedIp || origin == expectedHost;
}

class WebSocketSession
    : public std::enable_shared_from_this<WebSocketSession> {
 public:
  WebSocketSession(tcp::socket socket, std::shared_ptr<BridgeState> state)
      : socket_(std::move(socket)),
        state_(std::move(state)),
        statusTimer_(socket_.get_executor()) {}

  void accept(http::request<http::string_body> request) {
    socket_.set_option(
        websocket::stream_base::timeout::suggested(beast::role_type::server));
    socket_.set_option(websocket::stream_base::decorator(
        [](websocket::response_type& response) {
          response.set(http::field::server, kServerName);
        }));
    socket_.async_accept(
        request, [self = shared_from_this()](const ErrorCode& error) {
          if (!error) {
            self->queue(json::serialize(self->state_->statusJson()));
            self->read();
            self->scheduleStatus();
          }
        });
  }

 private:
  void read() {
    socket_.async_read(
        buffer_, [self = shared_from_this()](const ErrorCode& error,
                                             std::size_t) {
          if (error) {
            self->close();
            return;
          }
          try {
            const auto parsed = json::parse(
                beast::buffers_to_string(self->buffer_.data()));
            if (!parsed.is_object()) {
              throw std::runtime_error("message must be a JSON object");
            }
            self->queue(
                json::serialize(self->state_->handleCommand(parsed.as_object())));
          } catch (const std::exception& exception) {
            self->queue(json::serialize(json::object{
                {"schema", "timecode-toolkit.local-bridge"},
                {"version", timecode::ipc::kProtocolVersion},
                {"type", "error"},
                {"ok", false},
                {"message", exception.what()}}));
          }
          self->buffer_.consume(self->buffer_.size());
          self->read();
        });
  }

  void queue(std::string message) {
    if (closed_) return;
    const bool writing = !outbound_.empty();
    outbound_.push_back(std::move(message));
    if (!writing) write();
  }

  void write() {
    socket_.text(true);
    socket_.async_write(
        asio::buffer(outbound_.front()),
        [self = shared_from_this()](const ErrorCode& error, std::size_t) {
          if (error) {
            self->close();
            return;
          }
          self->outbound_.pop_front();
          if (!self->outbound_.empty()) self->write();
        });
  }

  void scheduleStatus() {
    statusTimer_.expires_after(100ms);
    statusTimer_.async_wait(
        [self = shared_from_this()](const ErrorCode& error) {
          if (error || self->closed_) return;
          self->queue(json::serialize(self->state_->statusJson()));
          self->scheduleStatus();
        });
  }

  void close() {
    if (closed_) return;
    closed_ = true;
    statusTimer_.cancel();
  }

  websocket::stream<beast::tcp_stream> socket_;
  std::shared_ptr<BridgeState> state_;
  asio::steady_timer statusTimer_;
  beast::flat_buffer buffer_;
  std::deque<std::string> outbound_;
  bool closed_{false};
};

class HttpSession : public std::enable_shared_from_this<HttpSession> {
 public:
  HttpSession(tcp::socket socket, std::shared_ptr<BridgeState> state,
              std::optional<std::filesystem::path> documentRoot)
      : stream_(std::move(socket)),
        state_(std::move(state)),
        documentRoot_(std::move(documentRoot)) {}

  void run() {
    http::async_read(stream_, buffer_, request_,
                     [self = shared_from_this()](const ErrorCode& error,
                                                 std::size_t) {
                       if (!error) self->handle();
                     });
  }

 private:
  void handle() {
    if (websocket::is_upgrade(request_) && request_.target() == "/ws") {
      if (!allowedOrigin(request_, state_->port())) {
        send(http::status::forbidden, "text/plain",
             "WebSocket Origin is not allowed\n");
        return;
      }
      std::make_shared<WebSocketSession>(stream_.release_socket(), state_)
          ->accept(std::move(request_));
      return;
    }
    if (request_.method() != http::verb::get &&
        request_.method() != http::verb::head) {
      send(http::status::method_not_allowed, "text/plain",
           "Only GET and HEAD are supported\n");
      return;
    }
    if (request_.target() == "/health") {
      const auto body = json::serialize(json::object{
          {"ok", true},
          {"service", "timecode-local-bridge"},
          {"protocolVersion", timecode::ipc::kProtocolVersion},
      });
      send(http::status::ok, "application/json", body);
      return;
    }

    const std::string target(request_.target());
    if (target.find("..") != std::string::npos ||
        target.find('\\') != std::string::npos || target.empty() ||
        target.front() != '/') {
      send(http::status::bad_request, "text/plain", "Invalid path\n");
      return;
    }
    if (!documentRoot_) {
      if (target == "/" || target == "/index.html") {
        send(http::status::ok, "text/html; charset=utf-8",
             std::string(kDefaultPage));
      } else {
        send(http::status::not_found, "text/plain", "Not found\n");
      }
      return;
    }

    auto relative = target == "/" ? "index.html" : target.substr(1);
    const auto path = *documentRoot_ / relative;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
      send(http::status::not_found, "text/plain", "Not found\n");
      return;
    }
    std::ostringstream content;
    content << file.rdbuf();
    send(http::status::ok, mimeType(path), content.str());
  }

  void send(http::status status, std::string contentType, std::string body) {
    response_ =
        http::response<http::string_body>(status, request_.version());
    response_.set(http::field::server, kServerName);
    response_.set(http::field::content_type, std::move(contentType));
    response_.set(http::field::cache_control, "no-store");
    response_.keep_alive(false);
    if (request_.method() != http::verb::head) response_.body() = std::move(body);
    response_.prepare_payload();
    http::async_write(stream_, response_,
                      [self = shared_from_this()](const ErrorCode&, std::size_t) {
                        ErrorCode ignored;
                        self->stream_.socket().shutdown(
                            tcp::socket::shutdown_send, ignored);
                      });
  }

  beast::tcp_stream stream_;
  std::shared_ptr<BridgeState> state_;
  std::optional<std::filesystem::path> documentRoot_;
  beast::flat_buffer buffer_;
  http::request<http::string_body> request_;
  http::response<http::string_body> response_;
};

class HttpServer {
 public:
  HttpServer(asio::io_context& io, std::uint16_t port,
             std::shared_ptr<BridgeState> state,
             std::optional<std::filesystem::path> documentRoot)
      : acceptor_(io),
        state_(std::move(state)),
        documentRoot_(std::move(documentRoot)) {
    const tcp::endpoint endpoint(asio::ip::make_address("127.0.0.1"), port);
    acceptor_.open(endpoint.protocol());
    acceptor_.set_option(asio::socket_base::reuse_address(true));
    acceptor_.bind(endpoint);
    acceptor_.listen(asio::socket_base::max_listen_connections);
  }

  void run() { accept(); }

 private:
  void accept() {
    acceptor_.async_accept([this](const ErrorCode& error, tcp::socket socket) {
      if (!error) {
        const auto peer = socket.remote_endpoint();
        if (peer.address().is_loopback()) {
          std::make_shared<HttpSession>(std::move(socket), state_, documentRoot_)
              ->run();
        }
      } else if (error != asio::error::operation_aborted) {
        std::cerr << "HTTP accept: " << error.message() << '\n';
      }
      if (acceptor_.is_open()) accept();
    });
  }

  tcp::acceptor acceptor_;
  std::shared_ptr<BridgeState> state_;
  std::optional<std::filesystem::path> documentRoot_;
};

}  // namespace

int main(int argc, char** argv) {
  try {
    const auto options = parseOptions(argc, argv);
    if (options.documentRoot &&
        !std::filesystem::is_directory(*options.documentRoot)) {
      throw std::runtime_error("web root is not a directory: " +
                               options.documentRoot->string());
    }

    asio::io_context io;
    auto state = std::make_shared<BridgeState>(io, options.port);
    PluginServer pluginServer(io, options.socketPath, state);
    HttpServer httpServer(io, options.port, state, options.documentRoot);
    asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](const ErrorCode&, int) {
      state->stop();
      io.stop();
    });

    pluginServer.run();
    httpServer.run();
    state->start();
    std::cout << "Timecode Local Bridge listening on http://127.0.0.1:"
              << options.port << "\nPlugin socket: " << options.socketPath
              << '\n';
    io.run();
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "timecode-local-bridge: " << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
