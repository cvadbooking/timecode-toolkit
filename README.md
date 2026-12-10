# Timecode Toolkit

Portable C++20 LTC and MIDI Time Code codecs, converters, and synchronized
generation, with optional iPlug2 AUv2/VST3, Qt 6, React/WebAssembly, and native
macOS Local Bridge adapters.

## Features

- LTC frame packing, biphase-mark PCM generation, and adaptive PCM decoding
- MTC quarter-frame and Full Frame SysEx encoding/decoding
- LTC-to-MTC and MTC-to-LTC bridges with sample timestamps and freewheel state
- 24, 25, 29.97 drop-frame, and 30 fps MTC interoperability
- Explicit pull-rate policy for 23.976 and 29.97 non-drop
- Allocation-free, lock-free core processing APIs
- Optional AUv2/VST3 and Qt applications, plus a React/AudioWorklet web app
- Loopback-only web/plugin IPC with automatic CoreMIDI endpoints for Logic

## Build the core

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Optional adapters are disabled by default:

```sh
cmake -S . -B build-qt -DTIMECODE_BUILD_QT=ON
cmake -S . -B build-vst -DTIMECODE_BUILD_VST3=ON \
  -DIPLUG2_DIR=/path/to/iPlug2
emcmake cmake -S . -B build-web -DTIMECODE_BUILD_WEB=ON
cmake -S . -B build-bridge -DTIMECODE_BUILD_LOCAL_BRIDGE=ON
```

See each adapter's README for dependency and runtime setup. The Logic/browser
test route is documented in `docs/LOGIC_LOOPBACK.md`.

## Core usage

The public API is under `core/include/timecode`. Audio methods accept
caller-owned `std::span` buffers and retain state across arbitrary block
boundaries. MIDI events include sample offsets so hosts can preserve timing.
Do not call configuration or UI methods from an audio callback.

## Rate semantics

`FrameRate` deliberately separates nominal frame numbering from rational clock
rate. MTC has only four wire rate codes. The toolkit will not silently label
23.976 as 24 or 29.97 non-drop as 30; applications must select the matching
pull-down mapping policy.

## Status

The core and generated-signal round trips are covered by automated tests. The
bridge-enabled macOS AUv2 compiles and passes `auval`; the bridge HTTP,
WebSocket, plug-in registry, React generator, and CoreMIDI endpoint creation
have been exercised locally. Final Logic chase jitter measurements, code
signing, notarization, and installer behavior remain release validation items.
