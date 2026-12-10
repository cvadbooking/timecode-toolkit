# Qt desktop adapter

This optional Qt 6 Widgets application bridges LTC audio to MTC MIDI, or MTC
MIDI to LTC audio. It uses `QAudioSource`/`QAudioSink` for audio and RtMidi for
physical MIDI ports.

## Build

Qt is only searched for when the repository's `TIMECODE_BUILD_QT` option is
enabled. RtMidi is optional at configure time, so the UI can still be built to
inspect audio support when RtMidi is unavailable.

```sh
cmake -S ../.. -B ../../build-qt \
  -DTIMECODE_BUILD_QT=ON \
  -DTIMECODE_BUILD_TESTS=ON
cmake --build ../../build-qt --config Release
```

If RtMidi is installed in a nonstandard prefix, pass
`-DTIMECODE_QT_RTMIDI_ROOT=/path/to/prefix`. To deliberately make an
audio-only build, pass `-DTIMECODE_QT_ENABLE_RTMIDI=OFF`.

The executable is named `timecode_qt`. Select the bridge direction, frame
rate, devices, audio channel, LTC output level, and freewheel duration before
starting. Rates that cannot be represented by strict MTC mapping are shown as
`UNSUPPORTED RATE` by the bridge.

## macOS

Install Qt 6 and RtMidi with Homebrew:

```sh
brew install qt rtmidi
cmake -S ../.. -B ../../build-qt \
  -DTIMECODE_BUILD_QT=ON \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix rtmidi)"
cmake --build ../../build-qt
```

The first audio-input start triggers the macOS microphone permission prompt.
For a distributed signed bundle, add an `NSMicrophoneUsageDescription` to its
`Info.plist` and enable the appropriate hardened-runtime audio-input
entitlement. RtMidi uses CoreMIDI; use Audio MIDI Setup to create or inspect
ports.

## Windows

Install Qt 6 with the Qt Online Installer and build with the matching MSVC
toolchain. Install RtMidi through vcpkg:

```powershell
vcpkg install rtmidi:x64-windows
cmake -S ../.. -B ../../build-qt `
  -DTIMECODE_BUILD_QT=ON `
  -DCMAKE_PREFIX_PATH="C:\Qt\6.8.0\msvc2022_64" `
  -DCMAKE_TOOLCHAIN_FILE="C:\src\vcpkg\scripts\buildsystems\vcpkg.cmake"
cmake --build ../../build-qt --config Release
```

Adjust the Qt version and paths to the local installation. The application
uses Windows audio devices exposed by Qt Multimedia and WinMM MIDI through
RtMidi. Deploy Qt runtime DLLs with `windeployqt` before running the executable
on a machine without Qt installed.

## Callback behavior

RtMidi input callbacks copy complete MIDI messages into a bounded,
single-producer/single-consumer queue. The audio output callback is the only
thread that mutates the MTC-to-LTC core bridge. Status is published through
atomics for the UI timer. The LTC-to-MTC path is driven by Qt's input-device
notifications, and MIDI sends happen outside the core bridge. Queue overflow
is counted in the visible drop total.
