# Compatibility and validation matrix

The entries below distinguish implemented interfaces from environments that
still require release-hardware testing.

## Frame rates

| Rate | LTC | MTC wire code | Conversion behavior |
| --- | --- | --- | --- |
| 23.976 | Yes | None | Requires explicit `PullDown24` policy |
| 24 | Yes | 24 | Native |
| 25 | Yes | 25 | Native |
| 29.97 non-drop | Yes | None | Requires explicit `PullDown30` policy |
| 29.97 drop-frame | Yes | 29.97 DF | Native |
| 30 | Yes | 30 | Native |

## Desktop targets

| Target | Build integration | Required release validation |
| --- | --- | --- |
| macOS arm64/x86_64 core | CMake | Sanitizers and long-run audio interface loopback |
| Windows x64 core | CMake | MSVC build, WASAPI/ASIO device loopback |
| AUv2 | iPlug2 commit `533d99d`, optional; macOS compile validated | `auval`, Logic editor and routing |
| VST3 | iPlug2 commit `533d99d`, optional; SDK not installed in current validation | REAPER and one additional DAW per OS |
| Qt desktop | Qt 6 Multimedia + RtMidi | Device hot-plug, permissions, buffer underrun |

DAWs differ in MIDI-output and SysEx routing. A host that suppresses VST3 SysEx
can still carry quarter-frame messages, but Full Frame locate output must be
reported as unavailable.

## Browser targets

Chromium is the primary supported browser because Web MIDI is available there.
AudioWorklet/WebAssembly operation is independent of Web MIDI, so LTC-only
generation and decoding remain available when MIDI is absent. SysEx requires a
separate permission and may be denied by policy. Safari and Firefox must be
treated as LTC-only unless current platform testing confirms Web MIDI support.

Production validation must record:

1. browser and OS version;
2. actual `AudioContext.sampleRate`;
3. microphone processing constraints accepted by the browser;
4. MIDI and SysEx permission state;
5. lock time, dropout count, and round-trip frame offset.

## Packaging

Code signing, notarization, Windows signing, installers, and update mechanisms
are intentionally outside the codec implementation. Perform those only after
the host/device matrix passes and use CI-managed signing identities rather than
repository secrets.
