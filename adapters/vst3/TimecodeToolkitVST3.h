#pragma once

#include "IPlug_include_in_plug_hdr.h"

#include "timecode/bridge.hpp"
#include "timecode/generator.hpp"

#ifdef TIMECODE_LOCAL_BRIDGE
#include "ipc_plugin_client.hpp"
#endif

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

enum EParams {
  kMode = 0,
  kChannel,
  kRate,
  kLevel,
  kFreewheel,
  kStartHours,
  kStartMinutes,
  kStartSeconds,
  kStartFrames,
  kNumParams
};

enum class AdapterMode : int {
  LtcDecode = 0,
  LtcGenerate,
  LtcToMtc,
  MtcToLtc,
  DawSyncGenerate
};

class TimecodeToolkitVST3 final : public iplug::Plugin {
 public:
  explicit TimecodeToolkitVST3(const iplug::InstanceInfo& info);
  ~TimecodeToolkitVST3() override;

#if IPLUG_DSP
  void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs,
                    int nFrames) override;
  void ProcessMidiMsg(const iplug::IMidiMsg& msg) override;
  void ProcessSysEx(const iplug::ISysEx& msg) override;
  void OnReset() override;
  void OnParamChange(int paramIdx) override;
#endif

 private:
#if IPLUG_DSP
  static constexpr int kScratchFrames = 4096;
  static constexpr std::size_t kPendingMidiCapacity = 256;

  struct RuntimeConfig {
    AdapterMode mode{AdapterMode::LtcDecode};
    int channel{0};
    timecode::FrameRate rate{
        timecode::FrameRate::from(timecode::RateId::Fps30)};
    float amplitude{0.5F};
    std::uint32_t freewheelFrames{8};
    timecode::Timecode startTime{};
  };

  void EnsureConfigured() noexcept;
  void ProcessChunk(iplug::sample** inputs, iplug::sample** outputs,
                    int offset, int nFrames) noexcept;
  void ProcessRange(iplug::sample** inputs, iplug::sample** outputs,
                    int offset, int nFrames) noexcept;
  void ProcessDawSync(iplug::sample** inputs, iplug::sample** outputs,
                      int nFrames) noexcept;
  void AlignDawGenerator(double hostSamplePosition,
                         bool transportRunning) noexcept;
  void SendCoreMidi(const timecode::MidiEvent& event,
                    int blockOffset) noexcept;
  void QueueMtc(std::span<const std::uint8_t> bytes, int offset) noexcept;
  void ConsumeBridgeInput() noexcept;
  void PublishBridgeStatus() noexcept;

  struct PendingMidi {
    std::array<std::uint8_t, 10> bytes{};
    std::uint8_t size{0};
    int offset{0};
  };

  RuntimeConfig mConfig{};
  std::atomic_bool mConfigDirty{true};
  std::uint64_t mBlockStartSample{0};
  double mExpectedDawSample{0.0};
  double mLastDawSample{0.0};
  bool mDawSynced{false};
  bool mDawTransportRunning{false};
  std::array<float, kScratchFrames> mScratch{};
  std::array<PendingMidi, kPendingMidiCapacity> mPendingMidi{};
  std::size_t mPendingMidiCount{0};

  timecode::LtcDecoder mDecoder{};
  timecode::FrameStamp mLastDecoded{};
  timecode::LtcEncoder mEncoder{};
  timecode::LtcToMtcBridge mLtcToMtc{};
  timecode::MtcToLtcBridge mMtcToLtc{};
  timecode::SynchronizedGenerator mDawGenerator{};
#ifdef TIMECODE_LOCAL_BRIDGE
  std::unique_ptr<timecode::ipc::PluginBridgeClient> mBridgeClient;
#endif
#endif
};
