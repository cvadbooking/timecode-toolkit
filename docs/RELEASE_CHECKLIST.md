# Release checklist

## First public SDK and demo release

1. On private `main`, review the tracked tree, Git history, project attribution,
   and third-party notices. Run the CI workflow on the release candidate and
   review the native, consumer, fuzz, and Chromium results.
2. Download the CI artifacts. Open the browser ZIP over localhost and run the
   CLI from an extracted platform archive outside its build directory. Follow
   the README's CMake integration instructions from a clean checkout.
3. Once the release candidate passes review, change the repository visibility
   to public. In GitHub Settings → Pages, select **GitHub Actions** as the
   publishing source. If the `github-pages` deployment environment restricts
   deployments, allow the version tag used for the release.
4. Tag the tested commit `v0.1.0` and push the tag. CI builds the archives
   again, publishes the verified downloads and `SHA256SUMS`, and deploys the
   same web bundle to Pages when all release checks pass.
5. From an unauthenticated session, open the repository, download and check
   the release assets, and run the hosted browser generator. Repeat the
   installed and pinned-source SDK quickstarts using the public tag.

The following hardware and distribution checks apply when validating and
shipping the corresponding optional adapters.

## Automated

- Debug and Release builds pass on macOS, Windows, and Linux.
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
