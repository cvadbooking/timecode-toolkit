# Timecode Toolkit for Web Audio

Generate and decode Linear Timecode (LTC) and bridge LTC and MIDI Time Code
(MTC) in browser applications. The package uses an AudioWorklet and
WebAssembly. Serve it over HTTPS or localhost.

## Install and serve the worklet

Install the published package with `npm install timecode-toolkit`. To test a
release candidate, install its packed `.tgz` instead.

Copy both runtime files from the package into the same publicly served
directory before building your site. For Vite, run this from the consumer
project root:

```sh
mkdir -p public/timecode
cp node_modules/timecode-toolkit/audio-worklet.js node_modules/timecode-toolkit/timecode_wasm.js public/timecode/
```

The worklet imports the WASM module from beside itself. Supply the worklet
URL with your application's deployment base. The example uses Vite's
`BASE_URL` and works at a site subpath. With another toolchain, supply the URL
of the assets your build serves.

```ts
import { createTimecodeNode } from "timecode-toolkit";

// Call this handler from a user gesture, such as a button click.
async function startGenerator() {
  const context = new AudioContext();
  await context.resume();
  const generator = await createTimecodeNode(context, {
    workletUrl: new URL(
      `${import.meta.env.BASE_URL}timecode/audio-worklet.js`,
      location.origin,
    ),
    mode: 2,
    rateId: 2,
    onMessage(message) {
      if (message.type === "status") console.log(message.timecode);
      if (message.type === "error") console.error(message.message);
    },
  });

  generator.node.connect(context.destination);
  generator.command("start", [1, 0, 0, 0]);
  return async () => {
    generator.dispose();
    await context.close();
  };
}
```

Connecting the node to a destination makes the LTC waveform audible. Use
your own routing when sending LTC to another application or recording it.

## Node API

| Option | Values |
| --- | --- |
| `mode` | `0` LTC decode and conversion to MTC, `1` MTC decode and conversion to LTC, `2` synchronized generator |
| `rateId` | `0` 23.976, `1` 24, `2` 25, `3` 29.97 non-drop, `4` 29.97 drop, `5` 30 |
| `mappingPolicy` | `0` strict (default), `1` 23.976 via the 24 fps wire code, `2` 29.97 non-drop via the 30 fps wire code |
| `freewheelFrames` | Frames to freewheel on loss of lock, default `0` |
| `amplitude` | LTC output amplitude, default `0.8` |

The factory resolves after worklet registration and node construction.
The `ready` event signals that the WASM processor has initialized. Generator
commands sent before initialization are queued.

- For LTC input, connect an audio source to `node`. Its output is silent in
  decoder mode. Connect it to a destination to keep the graph processing.
- For MTC input, call `sendMidi(bytes, audioTime)` with complete quarter-frame
  or Full Frame messages. The timestamp uses the context clock in seconds.
- In generator mode, use `command("start", timecode)`, `command("locate", timecode)`,
  and `command("stop")`. Timecode values are `[hours, minutes, seconds, frames]`.
- The callback receives typed `ready`, `status`, `midi`, and `error` messages.
  Disconnect any upstream sources you own on cleanup, call `dispose()` on the
  node, and close your audio context when the rest of your app is done with it.

The host application handles user permissions, device selection, MIDI routing,
and UI. Use one worklet URL per audio context.
