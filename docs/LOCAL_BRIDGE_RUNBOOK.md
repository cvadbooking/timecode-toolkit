# Local Bridge runbook: AU/VST to browser

This guide connects a Timecode Toolkit AU or VST3 instance in a DAW to the
browser UI served by the native macOS Local Bridge. The bridge carries
timecode status and control; it does not route or stream plugin audio.

## 1. Build the bridge-enabled plugin and service

Requirements: macOS, CMake 3.21+, Xcode Command Line Tools, Boost 1.75+, and
the iPlug2/VST3 dependencies described in the [plugin build guide](../adapters/vst3/README.md).
Install Boost and fetch the repository-pinned iPlug2 checkout:

```sh
brew install boost
./scripts/bootstrap-iplug2.sh
```

Install the VST3 SDK required by the pinned iPlug2 revision by following its
`Dependencies/IPlug/download-vst3-sdk.sh` instructions. Install the browser
dependencies if you want the daemon to serve the full React UI:

```sh
npm --prefix adapters/web ci
```

Configure and build the bridge and both plugin formats together. Building them
in one CMake tree is what links the plugin's local IPC client to the bridge
protocol library:

```sh
cmake -S . -B build-bridge \
  -DCMAKE_BUILD_TYPE=Release \
  -DTIMECODE_BUILD_LOCAL_BRIDGE=ON \
  -DTIMECODE_BUILD_VST3=ON \
  -DIPLUG2_DIR="$PWD/.deps/iPlug2" \
  -DIPLUG_DEPLOY_PLUGINS=ON
cmake --build build-bridge --config Release --parallel
```

The service executable is:

```text
build-bridge/adapters/local-bridge/timecode-local-bridge
```

On macOS, iPlug2 deployment places the AU and VST3 in the standard user plugin
folders. If deployment is disabled, copy the built `.component` to
`~/Library/Audio/Plug-Ins/Components/` and the `.vst3` bundle to
`~/Library/Audio/Plug-Ins/VST3/`. Use the actual bundle names in the build
output. The plugin must come from this bridge-enabled build; a plugin built
with only `TIMECODE_BUILD_VST3=ON` does not register with the daemon.

## 2. Start the daemon

From the repository root, start the integrated build and leave its terminal
open:

```sh
./build-bridge/adapters/local-bridge/timecode-local-bridge
```

It listens on `http://127.0.0.1:47653`, serves the browser UI there, and
accepts browser WebSocket connections at `ws://127.0.0.1:47653/ws`. Its
default plugin socket is:

```text
~/Library/Application Support/TimecodeToolkit/bridge.sock
```

The daemon and DAW/plugin should run as the same macOS user. If you override
the socket with `TIMECODE_BRIDGE_SOCKET` or `--socket`, configure the plugin's
`TIMECODE_BRIDGE_SOCKET` environment to that same path.

## 3. Load the plugin in the DAW

Fully quit and reopen the DAW after installing or replacing the plugin so it
rescans the bundle. Insert Timecode Toolkit on a track. The plugin IPC client
registers when the instance is created and reconnects to the daemon socket.
For a DAW-playhead-following signal, choose **DAW Sync LTC + MTC** in the
plugin. Match frame rate and SMPTE start to the DAW project. The browser can
also select the plugin as its status source in other plugin modes.

## 4. Select the plugin in the web app

Open `http://127.0.0.1:47653`. In the app:

1. Set **Transport** to **Local Bridge**.
2. Click **Start adapter**. The browser WebSocket should connect to the local
   daemon; it does not need microphone or MIDI permission.
3. Select the plugin instance under **Bridge source**. Its source name is
   **Timecode Toolkit**. **Native bridge generator** is the daemon's own
   generator, not the DAW plugin. **Automatic source** means no specific
   source is selected.
4. If the source list was already open, click **Refresh bridge sources**.

The **Plugin** diagnostic should report a connected instance and the **Sources**
count should include it. Start or play the DAW to see its status/timecode
update. The web **Mode** controls how the browser displays/interprets status;
the plugin's DAW-sync mode is selected in the DAW plugin UI.

## Troubleshooting

### I only see “Native bridge generator” and “Automatic source”

The browser is reaching the daemon, but the daemon has not registered a plugin.
Check these in order:

1. Confirm the DAW has the Timecode Toolkit instance loaded, then fully restart
   the DAW after installing the bridge-enabled build.
2. Confirm the plugin was built in the same CMake configuration as the bridge
   using both `-DTIMECODE_BUILD_LOCAL_BRIDGE=ON` and
   `-DTIMECODE_BUILD_VST3=ON` (or inspect the configured build command above).
3. Confirm the daemon and DAW run as the same macOS user and use the same
   socket path. With the default path, check:

   ```sh
   ls -l "$HOME/Library/Application Support/TimecodeToolkit/bridge.sock"
   ```

   The socket should exist while the daemon is running. A missing socket means
   the daemon did not create it or is using a custom path. A present socket
   alone does not prove the plugin connected; use the web app's **Plugin**
   diagnostic and source count to confirm registration.
4. Click **Refresh bridge sources**. If the plugin remains absent, check the
   daemon terminal for socket errors and verify the DAW loaded the newly built
   bundle, not a second copy from another plugin folder.

### The browser cannot connect

Keep the daemon running and open the UI from the same local address it serves:
`http://127.0.0.1:47653`. If using a separately hosted UI, set **Bridge URL**
to `ws://127.0.0.1:47653/ws`. A web page opened on another computer cannot use
that loopback URL to reach this Mac.

### The plugin appears but its timecode does not advance

Select the plugin as **Bridge source**, set the plugin to **DAW Sync LTC +
MTC**, and start the DAW transport. Confirm the project's frame rate and SMPTE
start match the plugin settings. The bridge reports plugin telemetry; it does
not read the DAW's audio output.

## Data paths and ports

| Connection | Path |
| --- | --- |
| Browser UI | `http://127.0.0.1:47653` |
| Browser to daemon WebSocket | `ws://127.0.0.1:47653/ws` |
| AU/VST plugin to daemon | `~/Library/Application Support/TimecodeToolkit/bridge.sock` (Unix socket) |
| MIDI to DAW | CoreMIDI source `Timecode Toolkit To DAW` |
| MIDI from DAW | CoreMIDI destination `Timecode Toolkit From DAW` |

The plugin-to-daemon connection is not a WebSocket and does not use a TCP
port. For protocol details and service packaging, see the [Local Bridge
README](../adapters/local-bridge/README.md). For Logic routing beyond the
plugin-status path, see [Logic loopback](LOGIC_LOOPBACK.md).
