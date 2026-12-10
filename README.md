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

## Build and install

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix "$PWD/install"
```

Use CMake 3.21 or newer for direct builds and a C++20 compiler.

## Integrate the SDK

In your application's CMake project:

```cmake
find_package(timecode 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE timecode::core)
```

Set `CMAKE_PREFIX_PATH` to the install directory when configuring your app.
To embed from source, use CMake `FetchContent` with a pinned tag or commit:

```cmake
include(FetchContent)
FetchContent_Declare(timecode_toolkit
  GIT_REPOSITORY https://github.com/cvadbooking/timecode-toolkit.git
  GIT_TAG v0.1.0
)
FetchContent_MakeAvailable(timecode_toolkit)
target_link_libraries(my_app PRIVATE timecode::core)
```

See the [standalone CMake consumer](examples/cmake-consumer) and the
[API guide](docs/API.md).

## Integrate with JavaScript or TypeScript

The [browser SDK](adapters/web/sdk) wraps the WebAssembly worklet for web
applications. See the [TypeScript example](examples/web-consumer) for asset
loading, audio graph setup, and LTC round-trip verification.

## Run the standalone demos

Download the browser demo ZIP or a platform CLI archive from
[GitHub Releases](https://github.com/cvadbooking/timecode-toolkit/releases).

Generate two seconds of 25 fps LTC at 48 kHz using the installed CLI:

```sh
./install/bin/timecode_cli generate demo.wav 25 01:00:00:00 2
```

On Windows, run `install\bin\timecode_cli.exe` with the same arguments.
If using a CLI archive, run the executable from the extracted directory.

Extract the browser ZIP, serve its directory with
`python3 -m http.server 8000 --directory path/to/demo`, and open
`http://localhost:8000`. Choose **Browser** transport and the synchronized
generator to try LTC generation without capture hardware or a daemon.
See the [WebAssembly build guide](adapters/web) to build the demo from source.

## Build optional adapters

Optional adapters are disabled by default:

```sh
cmake -S . -B build-qt -DTIMECODE_BUILD_QT=ON
./scripts/bootstrap-iplug2.sh
cmake -S . -B build-vst -DTIMECODE_BUILD_VST3=ON \
  -DIPLUG2_DIR="$PWD/.deps/iPlug2"
emcmake cmake -S . -B build-web -DTIMECODE_BUILD_WEB=ON
cmake -S . -B build-bridge -DTIMECODE_BUILD_LOCAL_BRIDGE=ON
```

The iPlug2 bootstrap is only needed for AU/VST builds; it does not affect core,
CLI, Qt, or web builds. See each adapter's README for dependency and runtime
setup. The Logic/browser test route is documented in `docs/LOGIC_LOOPBACK.md`.
For the end-to-end macOS AU/VST-to-browser bridge setup and troubleshooting,
see the [Local Bridge runbook](docs/LOCAL_BRIDGE_RUNBOOK.md).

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

## License

[MIT](LICENSE). Copyright 2026 Charles Van Alst Danner.

## Contributing

Open an [issue](https://github.com/cvadbooking/timecode-toolkit/issues) with the
toolkit version, OS, frame rate, and steps to reproduce. For audio or MIDI
routing issues, include the adapter, host, and sample rate. Run the relevant
build and tests before opening a pull request.
