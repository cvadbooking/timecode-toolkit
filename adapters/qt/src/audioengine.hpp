#pragma once

#include "timecode/bridge.hpp"
#include "timecode/realtime.hpp"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QIODevice>
#include <QObject>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

class QAudioSink;
class QAudioSource;

class AudioEngine final : public QObject {
  Q_OBJECT

 public:
  enum class Mode { LtcToMtc, MtcToLtc };

  struct Settings {
    Mode mode{Mode::LtcToMtc};
    timecode::FrameRate rate{
        timecode::FrameRate::from(timecode::RateId::Fps30)};
    std::uint32_t channel{0};
    std::uint32_t freewheelFrames{8};
    float level{0.8F};
  };

  struct Snapshot {
    timecode::BridgeState state{timecode::BridgeState::Unlocked};
    timecode::Timecode value{};
    timecode::Direction direction{timecode::Direction::Stopped};
    std::uint64_t droppedEvents{0};
    double latencyFrames{0.0};
    float inputPeak{0.0F};
  };

  explicit AudioEngine(QObject* parent = nullptr);
  ~AudioEngine() override;

  bool start(const QAudioDevice& input, const QAudioDevice& output,
             const Settings& settings);
  void stop();
  [[nodiscard]] bool running() const noexcept { return running_; }
  [[nodiscard]] QString errorString() const { return error_; }
  [[nodiscard]] Snapshot snapshot() const noexcept;

  void setMidiOutput(std::function<void(std::span<const std::uint8_t>)> output);
  void enqueueMidi(std::span<const std::uint8_t> message) noexcept;

 signals:
  void runningChanged(bool running);
  void errorOccurred(const QString& message);

 private:
  class OutputDevice;
  struct QueuedMidi {
    std::array<std::uint8_t, 1024> bytes{};
    std::uint16_t size{0};
    std::uint64_t timestamp{0};
  };

  static constexpr std::size_t kMidiQueueCapacity = 256;

  QAudioFormat chooseFormat(const QAudioDevice& device,
                            int requiredChannels) const;
  void consumeInput();
  qint64 renderOutput(char* data, qint64 maxSize) noexcept;
  void publish(const timecode::BridgeStatus& status) noexcept;
  bool popMidi(QueuedMidi& message) noexcept;

  Settings settings_{};
  QAudioFormat format_{};
  std::unique_ptr<QAudioSource> source_;
  std::unique_ptr<QAudioSink> sink_;
  std::unique_ptr<OutputDevice> outputDevice_;
  QIODevice* inputDevice_{nullptr};
  timecode::LtcToMtcBridge ltcToMtc_;
  timecode::MtcToLtcBridge mtcToLtc_;
  std::function<void(std::span<const std::uint8_t>)> midiOutput_;
  std::vector<float> mono_;
  std::vector<float> rendered_;
  QString error_;
  bool running_{false};

  timecode::SpscQueue<QueuedMidi, kMidiQueueCapacity> midiQueue_{};
  std::atomic<std::uint64_t> renderedSamples_{0};
  std::atomic<std::uint64_t> adapterDrops_{0};

  std::atomic<int> state_{static_cast<int>(timecode::BridgeState::Unlocked)};
  std::atomic<int> hours_{0};
  std::atomic<int> minutes_{0};
  std::atomic<int> seconds_{0};
  std::atomic<int> frames_{0};
  std::atomic<int> direction_{static_cast<int>(timecode::Direction::Stopped)};
  std::atomic<std::uint64_t> coreDrops_{0};
  std::atomic<double> latencyFrames_{0.0};
  std::atomic<float> inputPeak_{0.0F};
};
