#include "TimecodeToolkitVST3.h"

#include "IPlug_include_in_plug_src.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace {

timecode::FrameRate ReadRate(int value) noexcept {
  const auto first = static_cast<int>(timecode::RateId::Fps23_976);
  const auto last = static_cast<int>(timecode::RateId::Fps30);
  return timecode::FrameRate::from(
      static_cast<timecode::RateId>(std::clamp(value, first, last)));
}

timecode::MtcMappingPolicy MappingFor(timecode::RateId rate) noexcept {
  if (rate == timecode::RateId::Fps23_976) {
    return timecode::MtcMappingPolicy::PullDown24;
  }
  if (rate == timecode::RateId::Fps29_97Ndf) {
    return timecode::MtcMappingPolicy::PullDown30;
  }
  return timecode::MtcMappingPolicy::Strict;
}

}  // namespace

TimecodeToolkitVST3::TimecodeToolkitVST3(const iplug::InstanceInfo& info)
    : iplug::Plugin(info, iplug::MakeConfig(kNumParams, 1)) {
  GetParam(kMode)->InitEnum(
      "Mode", static_cast<int>(AdapterMode::LtcDecode),
      {"LTC Decode", "LTC Generate", "LTC to MTC", "MTC to LTC",
       "DAW Sync LTC + MTC"});
  GetParam(kChannel)->InitEnum("LTC Channel", 0, {"Left", "Right"});
  GetParam(kRate)->InitEnum(
      "Frame Rate", static_cast<int>(timecode::RateId::Fps30),
      {"23.976", "24", "25", "29.97 NDF", "29.97 DF", "30"});
  GetParam(kLevel)->InitDouble("LTC Level", -6.0, -60.0, 0.0, 0.1, "dB");
  GetParam(kFreewheel)->InitInt("Freewheel", 8, 0, 120, "frames");
  GetParam(kStartHours)->InitInt("Start Hours", 0, 0, 23);
  GetParam(kStartMinutes)->InitInt("Start Minutes", 0, 0, 59);
  GetParam(kStartSeconds)->InitInt("Start Seconds", 0, 0, 59);
  GetParam(kStartFrames)->InitInt("Start Frames", 0, 0, 29);
#ifdef TIMECODE_LOCAL_BRIDGE
  mBridgeClient =
      std::make_unique<timecode::ipc::PluginBridgeClient>(PLUG_NAME);
#endif
}

TimecodeToolkitVST3::~TimecodeToolkitVST3() = default;

#if IPLUG_DSP

void TimecodeToolkitVST3::OnReset() {
  mBlockStartSample = 0;
  mPendingMidiCount = 0;
  mDawSynced = false;
  mDawTransportRunning = false;
  mExpectedDawSample = 0.0;
  mLastDawSample = 0.0;
  mConfigDirty.store(true, std::memory_order_release);
  EnsureConfigured();
}

void TimecodeToolkitVST3::OnParamChange(int paramIdx) {
  if (paramIdx >= 0 && paramIdx < kNumParams) {
    mConfigDirty.store(true, std::memory_order_release);
  }
}

void TimecodeToolkitVST3::EnsureConfigured() noexcept {
  if (!mConfigDirty.exchange(false, std::memory_order_acq_rel)) {
    return;
  }

  mConfig.mode =
      static_cast<AdapterMode>(std::clamp(GetParam(kMode)->Int(), 0, 4));
  mConfig.channel = std::clamp(GetParam(kChannel)->Int(), 0, 1);
  mConfig.rate = ReadRate(GetParam(kRate)->Int());
  mConfig.amplitude = static_cast<float>(
      std::pow(10.0, GetParam(kLevel)->Value() / 20.0));
  mConfig.freewheelFrames =
      static_cast<std::uint32_t>(std::max(0, GetParam(kFreewheel)->Int()));
  mConfig.startTime = {
      static_cast<std::uint8_t>(
          std::clamp(GetParam(kStartHours)->Int(), 0, 23)),
      static_cast<std::uint8_t>(
          std::clamp(GetParam(kStartMinutes)->Int(), 0, 59)),
      static_cast<std::uint8_t>(
          std::clamp(GetParam(kStartSeconds)->Int(), 0, 59)),
      static_cast<std::uint8_t>(std::clamp(
          GetParam(kStartFrames)->Int(), 0,
          static_cast<int>(mConfig.rate.nominal) - 1))};
  if (mConfig.rate.dropFrame && mConfig.startTime.seconds == 0 &&
      (mConfig.startTime.minutes % 10) != 0 &&
      mConfig.startTime.frames < 2) {
    mConfig.startTime.frames = 2;
  }

  const auto sampleRate = GetSampleRate();
  mDecoder.configure({sampleRate, mConfig.rate, 0.01F, 0.15F,
                      mConfig.freewheelFrames});
  mEncoder.configure({sampleRate, mConfig.rate, mConfig.amplitude, false,
                      timecode::Direction::Forward});

  timecode::BridgeConfig bridgeConfig{};
  bridgeConfig.sampleRate = sampleRate;
  bridgeConfig.rate = mConfig.rate;
  bridgeConfig.mappingPolicy = MappingFor(mConfig.rate.id);
  bridgeConfig.freewheelFrames = mConfig.freewheelFrames;
  bridgeConfig.ltcAmplitude = mConfig.amplitude;
  mLtcToMtc.configure(bridgeConfig);
  mMtcToLtc.configure(bridgeConfig);
  mDawGenerator.configure(
      {sampleRate, mConfig.rate, MappingFor(mConfig.rate.id),
       mConfig.amplitude});
  mDawSynced = false;
}

void TimecodeToolkitVST3::ProcessMidiMsg(const iplug::IMidiMsg& msg) {
  EnsureConfigured();

  if (mConfig.mode == AdapterMode::MtcToLtc && msg.mStatus == 0xF1) {
    const std::array<std::uint8_t, 2> bytes{msg.mStatus, msg.mData1};
    QueueMtc(bytes, msg.mOffset);
  }
}

void TimecodeToolkitVST3::ProcessSysEx(const iplug::ISysEx& msg) {
  EnsureConfigured();

  if (mConfig.mode == AdapterMode::MtcToLtc && msg.mData != nullptr &&
      msg.mSize > 0) {
    QueueMtc(std::span<const std::uint8_t>(
                 msg.mData, static_cast<std::size_t>(msg.mSize)),
             msg.mOffset);
  }
}

void TimecodeToolkitVST3::ProcessBlock(iplug::sample** inputs,
                                       iplug::sample** outputs,
                                       int nFrames) {
  EnsureConfigured();
  ConsumeBridgeInput();

  if (mConfig.mode == AdapterMode::DawSyncGenerate) {
    ProcessDawSync(inputs, outputs, std::max(0, nFrames));
    PublishBridgeStatus();
    mPendingMidiCount = 0;
    mBlockStartSample += static_cast<std::uint64_t>(std::max(0, nFrames));
    return;
  }

  if (mConfig.mode == AdapterMode::MtcToLtc && mPendingMidiCount != 0) {
    // Hosts normally provide ordered events, but preserve sample accuracy even
    // when they do not. Insertion sort is bounded and allocation-free.
    for (std::size_t i = 1; i < mPendingMidiCount; ++i) {
      auto value = mPendingMidi[i];
      auto position = i;
      while (position > 0 &&
             mPendingMidi[position - 1].offset > value.offset) {
        mPendingMidi[position] = mPendingMidi[position - 1];
        --position;
      }
      mPendingMidi[position] = value;
    }

    int cursor = 0;
    for (std::size_t i = 0; i < mPendingMidiCount; ++i) {
      const auto eventOffset =
          std::clamp(mPendingMidi[i].offset, cursor, std::max(0, nFrames));
      ProcessRange(inputs, outputs, cursor, eventOffset - cursor);
      const auto& event = mPendingMidi[i];
      mMtcToLtc.processMidi(
          std::span<const std::uint8_t>(event.bytes.data(), event.size),
          mBlockStartSample + static_cast<std::uint64_t>(eventOffset));
      cursor = eventOffset;
    }
    ProcessRange(inputs, outputs, cursor, std::max(0, nFrames) - cursor);
  } else {
    ProcessRange(inputs, outputs, 0, std::max(0, nFrames));
  }
  PublishBridgeStatus();
  mPendingMidiCount = 0;
  mBlockStartSample += static_cast<std::uint64_t>(std::max(0, nFrames));
}

void TimecodeToolkitVST3::ProcessDawSync(iplug::sample** inputs,
                                         iplug::sample** outputs,
                                         int nFrames) noexcept {
  for (int channel = 0; channel < 2; ++channel) {
    if (outputs == nullptr || outputs[channel] == nullptr) {
      continue;
    }
    if (inputs != nullptr && inputs[channel] != nullptr) {
      std::copy_n(inputs[channel], nFrames, outputs[channel]);
    } else {
      std::fill_n(outputs[channel], nFrames, static_cast<iplug::sample>(0));
    }
  }

  auto hostSample = GetSamplePos();
  if (!std::isfinite(hostSample)) {
    hostSample = mExpectedDawSample;
  }
  const auto transportRunning = GetTransportIsRunning();
  if (transportRunning && mDawSynced &&
      std::abs(hostSample - mLastDawSample) < 0.5 &&
      std::abs(hostSample - mExpectedDawSample) > 1.0) {
    // iPlug2's AUv2 adapter ignores a host sample position equal to zero.
    // A repeated position while playing therefore identifies a loop/seek to
    // the project origin; recover the value before checking discontinuity.
    hostSample = 0.0;
  }
  const auto discontinuity =
      !mDawSynced || transportRunning != mDawTransportRunning ||
      std::abs(hostSample - mExpectedDawSample) > 1.0;
  if (discontinuity) {
    AlignDawGenerator(hostSample, transportRunning);
  }

  if (!transportRunning) {
    if (outputs != nullptr && outputs[mConfig.channel] != nullptr) {
      std::fill_n(outputs[mConfig.channel], nFrames,
                  static_cast<iplug::sample>(0));
    }
  } else {
    for (int cursor = 0; cursor < nFrames; cursor += kScratchFrames) {
      const auto count = std::min(kScratchFrames, nFrames - cursor);
      const auto scratch =
          std::span<float>(mScratch.data(), static_cast<std::size_t>(count));
      mDawGenerator.render(scratch);
      if (outputs != nullptr && outputs[mConfig.channel] != nullptr) {
        for (int frame = 0; frame < count; ++frame) {
          outputs[mConfig.channel][cursor + frame] =
              static_cast<iplug::sample>(
                  mScratch[static_cast<std::size_t>(frame)]);
        }
      }
      timecode::MidiEvent event{};
      while (mDawGenerator.popMidi(event)) {
        SendCoreMidi(event, cursor);
      }
    }
  }

  mLastDawSample = hostSample;
  mExpectedDawSample =
      transportRunning ? hostSample + static_cast<double>(nFrames)
                       : hostSample;
  mDawTransportRunning = transportRunning;
  mDawSynced = true;
}

void TimecodeToolkitVST3::AlignDawGenerator(
    double hostSamplePosition, bool transportRunning) noexcept {
  const auto sampleRate = std::max(1.0, GetSampleRate());
  const auto sample = static_cast<std::int64_t>(
      std::llround(hostSamplePosition));
  const auto framePosition = static_cast<std::int64_t>(std::floor(
      static_cast<long double>(sample) * mConfig.rate.clock.numerator /
      (static_cast<long double>(sampleRate) *
       mConfig.rate.clock.denominator)));
  const auto frameStart = static_cast<std::int64_t>(std::ceil(
      static_cast<long double>(framePosition) * sampleRate *
      mConfig.rate.clock.denominator / mConfig.rate.clock.numerator));
  const auto samplesIntoFrame =
      static_cast<std::uint32_t>(std::max<std::int64_t>(
          0, sample - frameStart));
  const auto startFrame =
      timecode::toFrameNumber(mConfig.startTime, mConfig.rate);
  const auto value =
      timecode::fromFrameNumber(startFrame + framePosition, mConfig.rate);

  mDawGenerator.stop();
  (void)mDawGenerator.locate(value);
  if (transportRunning) {
    mDawGenerator.start();
  }

  auto remaining = samplesIntoFrame;
  while (remaining != 0) {
    const auto count =
        std::min<std::uint32_t>(remaining, kScratchFrames);
    mDawGenerator.render(
        std::span<float>(mScratch.data(), static_cast<std::size_t>(count)));
    remaining -= count;
  }

  timecode::MidiEvent event{};
  timecode::MidiEvent fullFrame{};
  bool haveFullFrame = false;
  while (mDawGenerator.popMidi(event)) {
    if (event.size > 3) {
      fullFrame = event;
      haveFullFrame = true;
    }
  }
  if (haveFullFrame) {
    fullFrame.sampleOffset = 0;
    SendCoreMidi(fullFrame, 0);
  }
}

void TimecodeToolkitVST3::ProcessRange(iplug::sample** inputs,
                                       iplug::sample** outputs, int offset,
                                       int nFrames) noexcept {
  const auto end = offset + nFrames;
  for (auto cursor = offset; cursor < end; cursor += kScratchFrames) {
    ProcessChunk(inputs, outputs, cursor,
                 std::min(kScratchFrames, end - cursor));
  }
}

void TimecodeToolkitVST3::ProcessChunk(iplug::sample** inputs,
                                       iplug::sample** outputs, int offset,
                                       int nFrames) noexcept {
  for (int channel = 0; channel < 2; ++channel) {
    if (outputs == nullptr || outputs[channel] == nullptr) {
      continue;
    }
    auto* output = outputs[channel] + offset;
    if (inputs != nullptr && inputs[channel] != nullptr) {
      std::copy_n(inputs[channel] + offset, nFrames, output);
    } else {
      std::fill_n(output, nFrames, static_cast<iplug::sample>(0));
    }
  }

  const auto selected = mConfig.channel;
  if (mConfig.mode == AdapterMode::LtcDecode ||
      mConfig.mode == AdapterMode::LtcToMtc) {
    if (inputs != nullptr && inputs[selected] != nullptr) {
      for (int frame = 0; frame < nFrames; ++frame) {
        mScratch[static_cast<std::size_t>(frame)] =
            static_cast<float>(inputs[selected][offset + frame]);
      }
    } else {
      std::fill_n(mScratch.data(), nFrames, 0.0F);
    }
  }

  const auto scratch = std::span<float>(
      mScratch.data(), static_cast<std::size_t>(nFrames));

  switch (mConfig.mode) {
    case AdapterMode::LtcDecode: {
      mDecoder.process(std::span<const float>(scratch));
      timecode::FrameStamp decoded{};
      while (mDecoder.popFrame(decoded)) {
        mLastDecoded = decoded;
      }
      break;
    }
    case AdapterMode::LtcGenerate:
      mEncoder.render(scratch);
      if (outputs != nullptr && outputs[selected] != nullptr) {
        for (int frame = 0; frame < nFrames; ++frame) {
          outputs[selected][offset + frame] = static_cast<iplug::sample>(
              mScratch[static_cast<std::size_t>(frame)]);
        }
      }
      break;
    case AdapterMode::LtcToMtc: {
      mLtcToMtc.processAudio(std::span<const float>(scratch));
      timecode::MidiEvent event{};
      while (mLtcToMtc.popMidi(event)) {
        SendCoreMidi(event, offset);
      }
      break;
    }
    case AdapterMode::MtcToLtc:
      mMtcToLtc.renderAudio(scratch);
      if (outputs != nullptr && outputs[selected] != nullptr) {
        for (int frame = 0; frame < nFrames; ++frame) {
          outputs[selected][offset + frame] = static_cast<iplug::sample>(
              mScratch[static_cast<std::size_t>(frame)]);
        }
      }
      break;
    case AdapterMode::DawSyncGenerate:
      break;
  }
}

void TimecodeToolkitVST3::SendCoreMidi(const timecode::MidiEvent& event,
                                       int blockOffset) noexcept {
  const auto offset =
      blockOffset + static_cast<int>(event.sampleOffset);
  if (event.size > 0 && event.size <= 3) {
    const auto data1 = event.size > 1 ? event.bytes[1] : 0;
    const auto data2 = event.size > 2 ? event.bytes[2] : 0;
    SendMidiMsg(iplug::IMidiMsg(offset, event.bytes[0], data1, data2));
  } else if (event.size > 3) {
#ifdef AU_API
    // iPlug2's AUv2 SysEx sender allocates only the payload size, without
    // MIDIPacketList overhead. Suppress Full Frame output on AUv2 to avoid a
    // host crash; quarter-frame MTC remains available for running chase.
    return;
#else
    SendSysEx(iplug::ISysEx(offset, event.bytes.data(), event.size));
#endif
  }
}

void TimecodeToolkitVST3::QueueMtc(
    std::span<const std::uint8_t> bytes, int offset) noexcept {
  if ((bytes.size() != 2 && bytes.size() != 10) ||
      mPendingMidiCount == mPendingMidi.size()) {
    return;
  }
  auto& event = mPendingMidi[mPendingMidiCount++];
  std::copy(bytes.begin(), bytes.end(), event.bytes.begin());
  event.size = static_cast<std::uint8_t>(bytes.size());
  event.offset = std::max(0, offset);
}

void TimecodeToolkitVST3::ConsumeBridgeInput() noexcept {
#ifdef TIMECODE_LOCAL_BRIDGE
  if (!mBridgeClient) {
    return;
  }
  timecode::ipc::PluginCommandPayload command{};
  while (mBridgeClient->popCommand(command)) {
    if (mConfig.mode != AdapterMode::LtcGenerate) {
      continue;
    }
    if (command.action == timecode::ipc::CommandAction::Start) {
      mEncoder.setDirection(timecode::Direction::Forward);
    } else if (command.action == timecode::ipc::CommandAction::Stop) {
      mEncoder.setDirection(timecode::Direction::Stopped);
    } else if (command.action == timecode::ipc::CommandAction::Locate) {
      timecode::FrameStamp frame{};
      frame.value = {command.timecode[0], command.timecode[1],
                     command.timecode[2], command.timecode[3]};
      frame.rate = mConfig.rate;
      frame.direction = timecode::Direction::Forward;
      if (timecode::isValid(frame.value, mConfig.rate)) {
        mEncoder.locate(frame);
      }
    }
  }

  timecode::ipc::MidiPayload midi{};
  while (mBridgeClient->popMidi(midi)) {
    if (mConfig.mode == AdapterMode::MtcToLtc && midi.size <= midi.bytes.size()) {
      QueueMtc(std::span<const std::uint8_t>(midi.bytes.data(), midi.size), 0);
    }
  }
#endif
}

void TimecodeToolkitVST3::PublishBridgeStatus() noexcept {
#ifdef TIMECODE_LOCAL_BRIDGE
  if (!mBridgeClient) {
    return;
  }
  timecode::ipc::PluginStatusPayload payload{};
  payload.sampleRate =
      static_cast<std::uint32_t>(std::max(0.0, GetSampleRate()));
  payload.mode = static_cast<std::uint32_t>(mConfig.mode);
  payload.rateId = static_cast<std::uint32_t>(mConfig.rate.id);
  payload.startTime = {mConfig.startTime.hours, mConfig.startTime.minutes,
                       mConfig.startTime.seconds, mConfig.startTime.frames};
  if (mConfig.rate.dropFrame) {
    payload.flags |= timecode::ipc::kStatusDropFrame;
  }

  timecode::Timecode value{};
  timecode::Direction direction = timecode::Direction::Stopped;
  if (mConfig.mode == AdapterMode::LtcDecode) {
    const auto status = mDecoder.status();
    value = mLastDecoded.value;
    direction = mLastDecoded.direction;
    payload.samplePosition = mLastDecoded.samplePosition;
    if (status.locked) {
      payload.flags |= timecode::ipc::kStatusLocked;
    }
  } else if (mConfig.mode == AdapterMode::LtcGenerate) {
    const auto frame = mEncoder.currentFrame();
    value = frame.value;
    direction = frame.direction;
    payload.samplePosition = frame.samplePosition;
  } else if (mConfig.mode == AdapterMode::LtcToMtc) {
    const auto status = mLtcToMtc.status();
    value = status.value;
    direction = status.direction;
    payload.samplePosition = status.samplePosition;
    payload.droppedEvents = status.droppedEvents;
    if (status.state == timecode::BridgeState::Locked) {
      payload.flags |= timecode::ipc::kStatusLocked;
    }
  } else if (mConfig.mode == AdapterMode::MtcToLtc) {
    const auto status = mMtcToLtc.status();
    value = status.value;
    direction = status.direction;
    payload.samplePosition = status.samplePosition;
    payload.droppedEvents = status.droppedEvents;
    if (status.state == timecode::BridgeState::Locked) {
      payload.flags |= timecode::ipc::kStatusLocked;
    }
  } else {
    const auto status = mDawGenerator.status();
    value = status.value;
    direction =
        status.running ? timecode::Direction::Forward
                       : timecode::Direction::Stopped;
    payload.samplePosition = status.samplePosition;
    payload.droppedEvents = status.droppedEvents;
    if (status.running) {
      payload.flags |= timecode::ipc::kStatusLocked;
    }
  }
  if (mConfig.mode == AdapterMode::DawSyncGenerate &&
      mDawTransportRunning) {
    payload.flags |= timecode::ipc::kStatusTransportRunning;
  }
  payload.direction = static_cast<std::int32_t>(direction);
  payload.timecode = {value.hours, value.minutes, value.seconds, value.frames};
  if (!mBridgeClient->publish(payload)) {
    // The bridge is telemetry/control only; dropping a snapshot is preferable
    // to blocking the host audio callback.
  }
#endif
}

#endif
