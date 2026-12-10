# Release checklist

## Automated

- Debug and Release builds pass on macOS and Windows.
- Address/undefined-behavior sanitizer jobs pass.
- Parser fuzz target completes the configured CI duration without a finding.
- LTC round trips pass at 44.1, 48, and 96 kHz for every supported rate.
- Long-run clock and drop-frame boundary tests pass.
- WebAssembly module initializes and completes an offline generated-LTC decode.

## Hardware and host

- Record LTC loopback through at least one built-in and one external interface.
- Check both polarities, -18 to 0 dBFS, deliberate clipping, and cable dropout.
- Validate VST3 audio/MIDI input and output in REAPER and another DAW on each OS.
- Confirm whether each DAW transports Full Frame SysEx and document failures.
- Exercise Qt audio/MIDI device removal and reconnection during freewheel.
- Test Chromium microphone, MIDI, and SysEx permissions from a secure origin.

## Measurements

- LTC acquisition time and false-lock count.
- LTC-to-MTC observed frame offset and MIDI event jitter.
- MTC-to-LTC phase offset, freewheel duration, and relock discontinuity.
- CPU use and callback overruns at minimum and maximum supported buffer sizes.
- Multi-hour drift against a reference generator.

## Distribution

- Pin reviewed iPlug2, Qt, RtMidi, Emscripten, and VST3 dependency revisions.
- Preserve all dependency license notices.
- Sign and notarize macOS artifacts; sign Windows binaries/installers.
- Scan packaged binaries and verify no credentials or development paths ship.
- Publish the completed compatibility matrix with known host/browser limits.
