# iPlug2 Audio Unit and VST3 adapter

This optional adapter builds Timecode Toolkit as headless AUv2 and VST3
MIDI-capable audio effects. Logic Pro uses the AUv2 build; VST3 is retained for
REAPER and other hosts. It has one stereo input bus, one stereo output bus,
MIDI input, and MIDI output. The AU also supports a zero-input/stereo-output
layout so generation can run without a sidechain.

## Requirements

- CMake 3.21 or newer (the toolkit's top-level requirement)
- A current iPlug2 checkout with its CMake support
- The VST3 SDK/dependencies expected by that iPlug2 checkout
- A C++20 compiler

iPlug2 is deliberately not downloaded by this project. Prepare its
dependencies using the scripts and platform instructions shipped with the
checkout. In particular, iPlug2 commonly expects the Steinberg SDK under its
`Dependencies/IPlug` tree.

Configure from the toolkit root:

```sh
cmake -S . -B build-vst3 \
  -DTIMECODE_BUILD_TESTS=OFF \
  -DTIMECODE_BUILD_VST3=ON \
  -DIPLUG_DEPLOY_PLUGINS=OFF \
  -DIPLUG2_DIR=/absolute/path/to/iPlug2
cmake --build build-vst3 --config Release
```

On macOS the targets are `TimecodeToolkitVST3-au` and
`TimecodeToolkitVST3-vst3`. Enable deployment during a local test build with
`-DIPLUG_DEPLOY_PLUGINS=ON`, then validate the Audio Unit:

```sh
auval -v aumf TcTk Rmto
```

Logic presents the `aumf` component from its software-instrument slot under
MIDI-controlled Audio Units. LTC generation needs no input. LTC decode and
conversion modes require a stereo sidechain/input route.

`IPLUG2_DIR` is mandatory and must contain `iPlug2.cmake`. The adapter uses the
current `include(iPlug2.cmake)`, `find_package(iPlug2)`, and
`iplug_add_plugin(... FORMATS VST3)` integration. Since iPlug2's CMake surface
is evolving, pinning a known iPlug2 revision in production builds is
recommended.

## Parameters and routing

- **Mode**: LTC Decode, LTC Generate, LTC to MTC, MTC to LTC, or DAW Sync
  LTC + MTC
- **LTC Channel**: left or right input/output channel
- **Frame Rate**: 23.976, 24, 25, 29.97 NDF, 29.97 DF, or 30 fps
- **LTC Level**: generated LTC level from -60 dBFS to 0 dBFS
- **Freewheel**: 0 to 120 frames
- **Start Hours/Minutes/Seconds/Frames**: the SMPTE value corresponding to
  sample zero on the DAW timeline

Audio passes through unchanged in decode and LTC-to-MTC modes. Generate and
MTC-to-LTC modes replace the selected output channel with LTC and pass the
other channel through. LTC Generate starts at `00:00:00:00` when processing is
reset. LTC Decode drains and tracks the core decoder but intentionally has no
custom status UI; use LTC-to-MTC when decoded timecode must leave the plugin.

DAW Sync LTC + MTC reads the host sample playhead and transport state for every
audio block. It emits silence while stopped, starts LTC and quarter-frame MTC
at the current playhead position, and realigns after seeks, loops, or other
timeline discontinuities. Set the four Start parameters to Logic's project
SMPTE start (commonly `01:00:00:00`); AU/VST hosts do not expose that project
offset through a portable plugin API. The LTC waveform is aligned to the
sub-frame sample position rather than merely restarting at the nearest frame.

For MTC conversion, 23.976 is represented using the MTC 24 fps code and 29.97
NDF using the MTC 30 fps code. This is the toolkit core's pull-down mapping;
native MTC has no distinct codes for those two rates.

The adapter processes fixed-size internal chunks, so it does not allocate when
a host supplies an unusually large audio block. Generated quarter-frame and
full-frame events retain the core event's sample offset relative to the host
audio block.

## Host MIDI and SysEx caveats

VST3 represents MIDI through host event buses, and host behavior is not
uniform:

- Some hosts do not deliver MIDI Time Code to effect plugins at all.
- Some hosts expose only channel voice events and filter system-common `F1`
  quarter-frame messages.
- Full-frame MTC is SysEx. Some VST3 hosts filter incoming or outgoing SysEx,
  or do not route SysEx from an audio effect.
- AUv2 emits quarter-frame MTC only. Full Frame output is disabled because the
  current iPlug2 AUv2 SysEx sender under-allocates its CoreMIDI packet buffer.
  Incoming MIDI and SysEx are consumed only when needed and are not echoed.
- Some hosts accept MIDI output only from instrument/MIDI-effect categories,
  despite this plugin advertising MIDI output as an audio effect.
- Hosts may quantize event timing even though this adapter supplies
  sample-relative offsets.

The adapter transparently forwards incoming short MIDI and SysEx in addition
to consuming MTC in MTC-to-LTC mode. Avoid routing its MIDI output back to its
input unless a feedback loop is intended.

Test MIDI routing, `F1`, SysEx, and timing in each target host. Audio-only LTC
generation/decoding does not depend on host MIDI support.

## Validation status

Both formats have been compile-validated on macOS against the current iPlug2
master branch; the AUv2 build passes Apple's full `auval` suite. The toolkit
does not vendor iPlug2 or the Steinberg SDK, so plugin builds remain explicitly
gated by `IPLUG2_DIR`. Logic routing and timing still require the host
validation described above.
