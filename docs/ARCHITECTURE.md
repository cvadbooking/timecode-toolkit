# Architecture and realtime contract

## Data flow

The core has no framework or operating-system dependencies. Adapters own audio
devices, MIDI ports, threads, and presentation.

```text
PCM input -> LtcDecoder -> FrameStamp -> LtcToMtcBridge -> timestamped MIDI
MIDI input -> MtcDecoder -> TimecodeClock -> MtcToLtcBridge -> LtcEncoder -> PCM
```

`FrameStamp::samplePosition` is the end-of-frame observation point. MIDI
quarter-frame events use offsets relative to the current process block.

## Realtime rules

After configuration, `render`, `process`, `processAudio`, `processMidi`, and
queue operations:

- perform no dynamic allocation;
- acquire no mutexes;
- perform no file, network, console, or device I/O;
- throw no exceptions;
- accept arbitrary block sizes and retain phase between calls.

Adapters must preallocate conversion buffers and move UI/status information via
bounded queues or atomically published snapshots. A full output queue drops the
new event and increments `BridgeStatus::droppedEvents`; it never blocks audio.

## Clock and latency

LTC is clocked from the audio sample position using rational frame rates. The
encoder uses a fractional bit-phase accumulator, avoiding a requirement that
the sample rate divide evenly by `fps * 80`.

An MTC quarter-frame cycle spans two timecode frames. The bridge compensates the
assembled address by two frames in the observed transport direction. Full Frame
SysEx is treated as a locate and has no implicit motion.

Ordinary MTC timing jitter is absorbed by `TimecodeClock`; a Full Frame message,
initial acquisition, rate change, or an error greater than two frames causes a
hard locate. When MTC stops, LTC continues and reports `Freewheeling` after the
configured interval.

## Decoder behavior

The LTC decoder removes slow DC offset, tracks signal envelope, applies adaptive
hysteresis, classifies short/long edge intervals, reconstructs biphase bits, and
searches for forward or reverse sync. Confidence falls as edge intervals are
rejected. Integrators should treat confidence and continuity as health signals,
not only the lock boolean.

The input should be unprocessed PCM. Disable AGC, echo cancellation, noise
suppression, and voice isolation wherever the platform permits.
