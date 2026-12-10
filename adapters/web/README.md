# React WebAssembly adapter

This lightweight React/Vite application can run the C++ codecs in an
`AudioWorkletProcessor` or consume structured timecode from the native Local
Bridge. It supports LTC monitoring, MTC monitoring, bidirectional conversion,
and a synchronized LTC+MTC generator.

The baseline copies 128-frame Web Audio quanta through ordinary WebAssembly
memory. It does not require `SharedArrayBuffer`, threads, cross-origin
isolation, or COOP/COEP headers.

## Requirements

- Release build pins are Emscripten **6.0.6**, CMake **4.5.0**, Node.js
  **22.17.1**, and npm **10.9.2**. Use the committed npm lockfile with `npm ci`.
- Chromium for the release smoke test and Web MIDI
- HTTPS in production; localhost is a secure context
- IAC Driver buses and BlackHole 2ch are optional devices for Logic loopback.

The Browser transport's generator plays LTC through the default audio output.
It can run without a microphone, MIDI device, or Local Bridge. LTC monitoring
requires permission to capture audio. To route MTC to or from a device, use
**Authorize / refresh devices** and select the MIDI port. The authorization
button also requests microphone access to populate the audio device lists.

Full Frame MTC requires Web MIDI SysEx permission. If denied, quarter-frame
messages continue and Full Frame events are skipped with a visible warning.

The Local Bridge transport does not request microphone access, select an audio
output, or use Web MIDI. It receives structured status/MIDI over WebSocket and
delegates generator timing to the daemon's native generator and CoreMIDI
endpoint.

## Build and run the standalone demo

Activate Emscripten 6.0.6 in your shell before configuring. With an existing
emsdk checkout, run `./emsdk install 6.0.6`, `./emsdk activate 6.0.6`, and
`source ./emsdk_env.sh` from that checkout. Put the pinned Node.js and CMake
versions on `PATH` after activating emsdk. Run the following from the
repository root with a fresh build directory.

```sh
npm --prefix adapters/web ci

emcmake cmake -S . -B build-web \
  -DCMAKE_BUILD_TYPE=Release \
  -DTIMECODE_BUILD_TESTS=OFF \
  -DTIMECODE_BUILD_TOOLS=OFF \
  -DTIMECODE_BUILD_WEB=ON
cmake --build build-web --target timecode_web_bundle --parallel

python3 -m http.server 8000 --directory build-web/adapters/web/dist
```

If your Emscripten installation has a read-only cache, export
`EM_CACHE="$PWD/build-web/emscripten-cache"` before the configure and build
commands.

Open <http://localhost:8000>, keep **Browser audio / Web MIDI** selected, choose
**Synchronized LTC + MTC generator**, click **Start adapter**, then click
**Start** in the Generator panel. The readout should advance and the audio meter
should register a signal. LTC sounds like a loud buzz. Lower the system volume
before starting. Click **Stop** in the Generator panel and then **Stop adapter**.

Deploy or package the entire `build-web/adapters/web/dist` directory contents,
including `index.html`, `assets/`, `audio-worklet.js`, and the single-file
`timecode_wasm.js`. Include the repository license with the release bundle.
The asset URLs are relative, so the same files serve at the site root or
under `/timecode-toolkit/`. For a downloaded bundle, unpack it and serve the
directory containing `index.html` with
`python3 -m http.server 8000 --directory path/to/demo`.

To stage the reusable [npm browser SDK](sdk), build the
`timecode_npm_package` target and run `npm pack ./build-web/adapters/web/npm`
from the repository root. If your Emscripten distribution omits the upstream
`LICENSE` and `AUTHORS` files, supply those files from the matching Emscripten
release with `-DTIMECODE_EMSCRIPTEN_NOTICE_DIR=/path/to/notices`.

## Local Bridge

Choose **Local Bridge** in the Transport field when the native daemon is
running. When the daemon serves this application, the default URL is the
same-origin `ws://<host>/ws` (or `wss://` for HTTPS). When the UI is hosted
separately, enter the daemon URL explicitly; its standard endpoint is
`ws://127.0.0.1:47653/ws`.

The source picker discovers connected plugin instances and daemon-native
sources. Diagnostics show the WebSocket connection, plugin registry state, and
CoreMIDI endpoint state. Generator Start, Locate, and Stop are sent as native
generator commands, so browser/WebSocket scheduling is not used to clock MTC.
The client reconnects with jittered exponential backoff and restores the
selected source.

The v1 JSON protocol uses this envelope on every message:

```json
{
  "schema": "timecode-toolkit.local-bridge",
  "version": 1,
  "type": "status"
}
```

Client message types are `client.hello`, `sources.request`, `source.select`,
and `generator.command`. Server types are `server.hello`, `diagnostics`,
`sources`/`sources.snapshot`, `status`, `midi`, and `error`. Status fields may
be top-level or in `payload`; MIDI contains a `bytes` array and optional
`direction`. Messages with another schema/version or malformed MIDI bytes are
rejected and surfaced in the UI.

## Modes

- **LTC monitor / convert to MTC:** BlackHole or microphone input is decoded;
  timestamped MTC is sent to the selected IAC output.
- **MTC monitor / convert to LTC:** selected IAC input disciplines continuous
  LTC sent to the selected audio output.
- **Synchronized generator:** one sample clock emits aligned LTC audio and MTC.
- **MTC readout:** receives and displays MTC while muting generated audio.

All four modes remain available with either transport. The Browser transport
retains the existing AudioWorklet/WASM, audio-device, and Web MIDI behavior.

The application feature-detects `AudioContext.setSinkId()` for BlackHole output
selection. Browsers without it use the current system output and show a
warning. Capture requests disable echo cancellation, noise suppression, AGC,
and voice isolation.

## Tests

From the repository root, after building the full CMake bundle:

```sh
npm --prefix adapters/web test
npm exec --prefix adapters/web -- playwright-core install chromium --only-shell
npm --prefix adapters/web run test:browser
```

On Linux CI, use `playwright-core install --with-deps chromium --only-shell`
in the installation command to provision the browser's system libraries.
The lockfile pins Playwright Core **1.56.1**, which installs Chromium Headless
Shell **141.0.7390.37** (revision **1194**). Set `TIMECODE_WEB_DIST` to the
absolute bundle directory if you configured CMake somewhere other than
`build-web`. Set `TIMECODE_CHROMIUM_EXECUTABLE` to an absolute executable path
to test a locally installed Chromium build.

The browser smoke test serves the bundle over localhost at both `/` and
`/timecode-toolkit/`. Each run starts with a fresh browser context, exercises
the generator controls, checks for advancing timecode and nonzero output,
decodes a one-second capture from the live generator using the bundled
AudioWorklet in an offline audio context, and verifies stop and silence.
It uses Chromium's silent audio sink so the Web Audio clock can run without
an operating system audio device.
The test fails if the generator requests microphone or MIDI permissions or
opens a Local Bridge WebSocket.

Browser permissions, IAC routing, BlackHole routing, and Logic chase behavior
still require the manual loopback procedure in `docs/LOGIC_LOOPBACK.md`.
