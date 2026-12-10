# Logic Pro ↔ browser loopback

The macOS Local Bridge is the preferred route. It removes the IAC and virtual
audio-device requirements; the legacy browser-only routes remain available as
fallbacks.

## Local Bridge route (recommended)

Build and start the service:

```sh
brew install boost
./scripts/bootstrap-iplug2.sh
cmake -S . -B build-bridge \
  -DTIMECODE_BUILD_LOCAL_BRIDGE=ON \
  -DTIMECODE_BUILD_VST3=ON \
  -DIPLUG2_DIR="$PWD/.deps/iPlug2"
cmake --build build-bridge --parallel
./build-bridge/adapters/local-bridge/timecode-local-bridge
```

Open `http://127.0.0.1:47653`. The executable serves the production React
bundle, listens for AU/VST instances on a user-only Unix socket, and creates:

- `Timecode Toolkit To DAW`: CoreMIDI source selected by Logic for chase.
- `Timecode Toolkit From DAW`: CoreMIDI destination selected in Logic's MTC
  transmit settings.

The plug-in socket has no TCP port setting. The browser service defaults to
`127.0.0.1:47653`; use `--port` or `TIMECODE_BRIDGE_PORT` to change it and open
the UI from that same address.

### Browser generator → Logic chase

1. In Logic's synchronization settings, choose external MTC from
   `Timecode Toolkit To DAW` and enable external sync.
2. In the served web app select **Local Bridge** and
   **Synchronized LTC + MTC generator**.
3. Start the adapter, locate if needed, then start the generator.
4. Logic receives timestamped CoreMIDI Full Frame/quarter-frame messages. No
   IAC port or audio output channel is involved.

### Logic/plugin → browser

1. Insert the Timecode Toolkit AU and select **DAW Sync LTC + MTC**.
2. Match the project frame rate and SMPTE start.
3. In the web app select **Local Bridge**, start the adapter, and choose the
   connected plug-in instance under **Bridge source**.
4. Start, seek, or loop Logic. The plug-in publishes bounded status snapshots
   from its worker thread; socket I/O never occurs in `ProcessBlock()`.

To monitor MTC sent directly by Logic, select
`Timecode Toolkit From DAW` as Logic's MTC output. The bridge forwards those
packets to browser clients and MTC-to-LTC plug-in instances.

Logic still chases MTC internally; the bridge replaces the IAC bus, not Logic's
synchronization protocol. The bridge does not stream PCM in v1, so bridge mode
does not consume or expose an audible interface channel.

## Virtual routes (fallback)

This procedure validates each direction independently. Using separate virtual
devices is recommended for simultaneous bidirectional operation.

## Virtual routes

1. Open **Audio MIDI Setup → Window → Show MIDI Studio**.
2. Open **IAC Driver**, enable **Device is online**, and add two ports:
   `Logic → Web` and `Web → Logic`.
3. Install BlackHole 2ch:

   ```sh
   brew install blackhole-2ch
   ```

4. Restart Logic and the browser after adding MIDI or audio devices.

An existing bidirectional virtual CoreAudio device can replace BlackHole. For
example, Loopback Audio or Pro Tools Audio Bridge works with the same browser
input/output selectors.

For simultaneous LTC in both directions, install BlackHole 16ch as a second
independent device. Do not use one shared loopback bus in both directions; that
creates an audio feedback path.

## Build the Audio Unit

Follow `adapters/vst3/README.md`, deploy the AU, and run:

```sh
auval -v aumf TcTk Rmto
```

Logic lists the component under its MIDI-controlled Audio Unit effects because
the AU accepts and emits MIDI.

## Logic MTC → web monitor

1. In Logic's project synchronization settings, match the toolkit frame rate.
2. Enable MTC transmission to the `Logic → Web` IAC port.
3. In the web app choose **MTC monitor**, select `Logic → Web`, and start.
4. Start Logic. Confirm the readout advances and reports **Locked**.
5. Locate Logic while stopped. Confirm the browser accepts the Full Frame
   locate; denying SysEx permission intentionally disables this stopped locate.

## Logic LTC → web → MTC

1. Insert Timecode Toolkit AU and select **DAW Sync LTC + MTC**, or route an
   existing LTC track to BlackHole 2ch. Match the frame rate and set Start
   Hours/Minutes/Seconds/Frames to Logic's project SMPTE start.
2. In the web app choose **LTC monitor / convert to MTC**.
3. Select BlackHole 2ch as audio input and `Web → Logic` as MIDI output.
4. In Logic, enable external MTC synchronization from `Web → Logic`.
5. Start the web adapter, then start Logic. Confirm browser lock, advancing
   playhead-matched timecode, MTC output events, and correct realignment after
   a Logic seek or loop.

If Logic also transmits MTC, keep it on `Logic → Web`; never return generated
MTC to the same IAC port.

## Web MTC → Logic chase

1. In the web app choose **Synchronized LTC + MTC generator**.
2. Select `Web → Logic` as MIDI output, choose a valid start time, and start the
   adapter and generator.
3. In Logic, select external MTC synchronization from `Web → Logic` and enable
   external sync.
4. Confirm Logic locates on the Full Frame message and chases quarter-frame
   messages while the generator runs.

Browsers do not provide hard real-time MIDI scheduling. Expect more jitter than
from a native CoreMIDI application; measure it before production use.

## Web MTC → LTC → Logic

1. Choose **MTC monitor / convert to LTC** and select `Logic → Web` as MIDI
   input.
2. Select BlackHole 2ch as browser audio output. Chromium requires
   `AudioContext.setSinkId()` for in-app output selection.
3. In Logic, select BlackHole 2ch as the input of an audio track.
4. Transmit MTC from Logic or another source to `Logic → Web`.
5. Confirm the browser locks and Logic receives clean LTC near full scale
   without clipping.

If output selection is unavailable, set BlackHole as the macOS system output
before starting the browser.

## Record for each validation

- macOS, Logic, browser, iPlug2, and Emscripten versions
- sample rate, frame rate, buffer size, and drop-frame setting
- selected input/output device names
- `auval` result
- browser console errors and failed network requests
- lock time, sustained offset, jitter, drop count, and behavior after locate
- screenshots at stopped, locked, freewheel, and chase checkpoints
