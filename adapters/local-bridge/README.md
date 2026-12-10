# macOS Local Bridge

`timecode-local-bridge` is the native localhost companion for the browser and
plug-in adapters. It owns the synchronized generator and CoreMIDI endpoints,
serves a web UI, accepts WebSocket control, and tracks local plug-in clients on
a Unix domain socket.

## Build

Boost 1.75 or newer headers are required. With Homebrew:

```sh
brew install boost
cmake -S adapters/local-bridge -B build-local-bridge \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-local-bridge --parallel
ctest --test-dir build-local-bridge --output-on-failure
```

For the integrated daemon, web bundle, and plug-in worker:

```sh
cmake -S . -B build-bridge -DTIMECODE_BUILD_LOCAL_BRIDGE=ON
cmake --build build-bridge --parallel
```

When the web adapter dependencies are installed, the daemon target builds and
serves the production React bundle by default.

## Run

If you configured this directory directly, run:

```sh
./build-local-bridge/timecode-local-bridge
```

If you configured from the repository root with `-B build-bridge`, run:

```sh
./build-bridge/adapters/local-bridge/timecode-local-bridge
```

Leave the process running while using the browser or plug-in. Open
`http://127.0.0.1:47653`; the same service provides the web UI and the
`/ws` WebSocket endpoint. For the complete AU/VST-to-browser setup and
troubleshooting steps, see the [Local Bridge runbook](../../docs/LOCAL_BRIDGE_RUNBOOK.md).

Defaults:

- HTTP/WebSocket: `http://127.0.0.1:47653`, WebSocket at `/ws`
- Health check: `GET /health`
- Plug-in socket:
  `~/Library/Application Support/TimecodeToolkit/bridge.sock`
- CoreMIDI source: `Timecode Toolkit To DAW`
- CoreMIDI destination: `Timecode Toolkit From DAW`

`--port`, `--socket`, and `--web-root` override those values. Equivalent
environment variables are `TIMECODE_BRIDGE_PORT`, `TIMECODE_BRIDGE_SOCKET`,
and `TIMECODE_BRIDGE_WEB_ROOT`. Without a web root, a small built-in status
page is served.

The HTTP listener binds only to IPv4 loopback. Browser WebSocket upgrades must
have an Origin of `http://127.0.0.1:<port>` or
`http://localhost:<port>`. Native clients without an Origin header are allowed.
The Unix socket is created mode `0600`.

## WebSocket API

Messages are JSON objects. Every successful command returns a current status
object with `"ok": true`; invalid input returns `{"ok":false,"error":"..."}`.

```json
{"command":"start"}
{"command":"stop"}
{"command":"locate","timecode":"01:02:03:12"}
{"command":"status"}
{"command":"config","rate":"29.97df","sampleRate":48000,"ltcAmplitude":0.8,"mappingPolicy":"strict"}
{"command":"midi","bytes":[241,16]}
{"command":"plugin","pluginId":"...","action":"locate","timecode":"01:02:03:12"}
```

Supported rates are `23.976`, `24`, `25`, `29.97ndf`, `29.97df`, and `30`.
Mapping policies are `strict`, `pullDown24`, and `pullDown30`. Configuration
stops and resets the generator, matching `SynchronizedGenerator::configure`.

## Plug-in protocol

The shared ABI is in `include/timecode/ipc/protocol.hpp`. Each stream message is
a fixed `Header` followed by `payloadSize` bytes. Version 1 supports register,
unregister, heartbeat, status, bounded command, and MIDI messages, with
request-correlated Ack/Error responses. Fields are little-endian and clients
must use the exact versioned structures. Payloads over 64 KiB are rejected. A
plug-in must register before other messages; inactive records expire after 15
seconds.

`plugin/ipc_plugin_client.*` owns reconnecting socket I/O on a worker thread.
The AU/VST audio callback communicates with it only through fixed-capacity SPSC
queues and drops telemetry on overflow instead of blocking.

For a complete plugin build, install, browser selection, and troubleshooting
walkthrough, see the [Local Bridge runbook](../../docs/LOCAL_BRIDGE_RUNBOOK.md).

## LaunchAgent packaging

`packaging/com.remoto.timecode-local-bridge.plist.in` is a LaunchAgent template.
Replace `@EXECUTABLE_PATH@` and optionally `@WEB_ROOT@`, then install it under
`~/Library/LaunchAgents`. `packaging/Info.plist.in` is a bundle metadata
template for downstream app packaging. Production distribution still requires
bundle assembly, signing, notarization, and installer validation.
