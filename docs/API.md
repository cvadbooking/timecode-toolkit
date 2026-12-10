# Core API guide

## LTC generation

Configure `LtcEncoder` once, locate with a `FrameStamp`, then call `render` for
each output block. The output span may have any length. Calls preserve bit and
frame phase.

```cpp
timecode::LtcEncoder encoder;
encoder.configure({48000.0, rate, 0.8F, false,
                   timecode::Direction::Forward});
encoder.locate(frame);
encoder.render(output);
```

## LTC decoding

Feed mono floating-point PCM to `LtcDecoder::process`. Drain all available
`FrameStamp` values after each block. `samplePosition` identifies the decoded
frame observation point in the decoder's input timeline.

The decoder queue has fixed capacity. Drain it regularly; realtime processing
will never allocate or block to preserve unread frames.

## MTC

`makeQuarterFrame` and `makeFullFrame` return fixed-size `MidiEvent` values.
`MtcDecoder` accepts complete MIDI messages and emits an assembled frame only
after a coherent quarter-frame cycle or valid Full Frame SysEx.

Timestamps passed to `MtcDecoder` and bridges must use one monotonic domain. In
audio applications, use absolute sample positions and preserve host-provided
event offsets.

## Conversion bridges

`LtcToMtcBridge::processAudio` accepts LTC PCM. Drain `popMidi` before the next
large block to avoid its bounded queue filling.

`MtcToLtcBridge::processMidi` accepts one complete MIDI message and its absolute
sample timestamp. Call `renderAudio` in timeline order. The bridge outputs
silence before MTC acquisition and treats Full Frame as a stopped locate until
quarter-frame motion is observed.

## Threading

An instance belongs to one processing thread. The fixed queues are bounded but
not multi-producer/multi-consumer synchronization primitives. Adapters must not
call configuration, locate, or state mutation concurrently with processing.
