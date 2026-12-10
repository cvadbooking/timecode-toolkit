# React WebAssembly adapter

This lightweight React/Vite application can run the C++ codecs in an
`AudioWorkletProcessor` or consume structured timecode from the native Local
Bridge. It supports LTC monitoring, MTC monitoring, bidirectional conversion,
and a synchronized LTC+MTC generator.

The baseline copies 128-frame Web Audio quanta through ordinary WebAssembly
memory. It does not require `SharedArrayBuffer`, threads, cross-origin
isolation, or COOP/COEP headers.

## Requirements

- Emscripten with C++20 support
- Node.js and npm
- Chromium-based browser for Web MIDI
- HTTPS in production; localhost is a secure context
- IAC Driver buses for Logic MTC routing
- BlackHole 2ch for Logic LTC routing

Full Frame MTC requires Web MIDI SysEx permission. If denied, quarter-frame
messages continue and Full Frame events are skipped with a visible warning.

The Local Bridge transport does not request microphone access, select an audio
output, or use Web MIDI. It receives structured status/MIDI over WebSocket and
delegates generator timing to the daemon's native generator and CoreMIDI
endpoint.

## Build and run

```sh
cd adapters/web
npm ci
cd ../..

emcmake cmake -S . -B build-web \
  -DCMAKE_BUILD_TYPE=Release \
  -DTIMECODE_BUILD_TESTS=OFF \
  -DTIMECODE_BUILD_TOOLS=OFF \
  -DTIMECODE_BUILD_WEB=ON
cmake --build build-web --target timecode_web_bundle --parallel

python3 -m http.server 8000 --directory build-web/adapters/web/dist
```

Open <http://localhost:8000>. The CMake target first builds the React UI, then
places the generated single-file Emscripten module and AudioWorklet beside it.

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

```sh
cd adapters/web
npm test
npm run build
```

Browser permissions, IAC routing, BlackHole routing, and Logic chase behavior
still require the manual loopback procedure in `docs/LOGIC_LOOPBACK.md`.
