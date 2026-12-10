# Timecode Toolkit open-source release plan

Publish the current work as `cvadbooking/timecode-toolkit` on GitHub. Use one versioned source repository for the C++20 SDK, the standalone demos, and the optional adapters. For the first release, support native C++ integration through CMake, a downloadable and hosted browser demo, and a headless CLI runner.

## Repository audit

| Area | Current state | Release work |
| --- | --- | --- |
| Git and licensing | Unborn local `master` branch, untracked source, and no remote. Charles Van Alst Danner holds the project rights and is credited in the MIT license. | Review third-party rights and notices before pushing. Review exactly what enters the initial commit. |
| Native SDK | Six public headers and a dependency-free C++20 core. The build already exports `timecode::core` and installs a `timecode` CMake package. | Document both consumption paths, fix install layout and version semantics, and exercise them in CI. |
| CLI | `timecode_cli generate` writes an LTC WAV. The executable builds by default and has no install rule. | Install it when tools are enabled and ship a runner with a documented sample command. |
| Browser demo | React/Vite app plus an Emscripten module and AudioWorklet. The full bundle builds via `timecode_web_bundle`. The npm manifest is private and builds the app UI. | Package and host the full bundle and test behavior in a real browser. |
| Optional adapters | Qt/RtMidi desktop, iPlug2 AUv2/VST3, and a macOS CoreMIDI Local Bridge. The bridge installation ships web data when built, while its default web root is compiled from the build directory. | Document source builds and verified support. Gate binary distribution on adapter-specific packaging and host validation. |
| CI | Existing workflows define macOS and Windows native tests, macOS sanitizers, and bridge/web transport tests. | Add Linux, downstream consumer checks, CLI artifact tests, and full browser build and runtime checks. |

Local audit results on macOS with AppleClang 17 and CMake 4.5: the Release core test suite passed, and the CLI generated a two-second mono 48 kHz PCM WAV. An independent project found the installed SDK after its prefix was moved, linked `timecode::core`, and generated a byte-identical WAV. All 16 Node tests passed. The complete web bundle built with Emscripten 6.0.6 and Node 22 using a writable toolchain cache. Browser execution, other platforms, and live DAW routing remain to be verified.

## 1. Prepare the first public commit

- Release the project under MIT with copyright attributed to Charles Van Alst Danner. Preserve the existing bundle IDs, AU manufacturer code, and LaunchAgent identifier for compatibility. Verify rights and notices for any third-party source, screenshots, fixtures, and bundled dependencies.
- Review the proposed source tree for credentials, proprietary material, signed binaries, machine-specific paths, and generated files. Inspect ignored build directories when checking what packaging scripts might collect. Keep build products and installed dependency trees out of Git.
- Create the first commit on `main` after reviewing the staged file list. Verify the authenticated GitHub identity has permission to create and push to `cvadbooking/timecode-toolkit` and check whether that slug already exists. Use an empty private repository for release preparation if available, then switch it to public after release review. If the slug already contains work, inspect it before choosing how to import the source. Enable PR checks on `main` and document contribution and issue reporting.

## 2. Make the native library consumable

- Document `cmake --install` into a chosen prefix and `find_package(timecode CONFIG REQUIRED)` with `target_link_libraries(app PRIVATE timecode::core)`. Provide a small standalone example using public headers and caller-owned audio buffers. Explain sample offsets, real-time constraints, and explicit MTC pull-rate mapping.
- Support pinned source embedding with CMake `FetchContent` and the same target name. Default tests and tools on for top-level developer builds and off when embedded, with all adapter dependencies opt-in. Exercise the installed and embedded paths from independent projects.
- Make the exported include path agree with `CMAKE_INSTALL_INCLUDEDIR`. Verify relocation with both the default layout and a custom include directory. Align the preset schema's CMake requirement with the README or document separate minimums for direct builds and presets.
- Treat the six public C++ headers as the initial SDK surface. Prefer static linkage for the first release and verify Windows linkage before promising shared-library support. Replace the current `SameMajorVersion` rule with a pre-1.0 compatibility policy that matches the API promise, and document compiler and runtime constraints for any native binaries. Use tagged CMake sources as the portable SDK delivery path.

## 3. Ship two standalone demo paths

| Deliverable | User workflow | Acceptance check |
| --- | --- | --- |
| Browser demo | Open the HTTPS project demo or download the release ZIP and serve it on localhost with `python3 -m http.server 8000 --directory path/to/demo`. | From a clean browser context, start the generator, observe advancing timecode, verify nonzero LTC audio and an offline decode round trip, then stop it. The basic flow needs no microphone, MIDI device, or companion daemon. |
| CLI runner | Install or unpack the platform runner and run `timecode_cli generate demo.wav 25 01:00:00:00 2`. | From outside the build tree, generate a two-second 48 kHz WAV and verify its format and timecode. |

- Add a CLI install rule under the existing tools option. Package runner archives for the platforms validated by CI, include the license, and publish checksums. A platform can offer the documented source-build runner until a downloadable binary passes its packaging checks.
- Pin the tested web build toolchain and use the existing npm lockfile. Package the full CMake bundle, including `audio-worklet.js` and `timecode_wasm.js`, and check asset loading under the project site subpath as well as localhost. Deploy the tested bundle to GitHub Pages and attach the same bundle to the release. Document browser permissions and which workflows use microphones, Web MIDI, or SysEx.
- Keep Qt, AUv2/VST3, and Local Bridge available as optional source adapters. Before shipping their binaries, validate the appropriate runtime dependencies and signing, reconcile the bridge protocol docs with the implemented browser and native transports, and test daemon web-root discovery from an installed tree. Verify DAW routing and host timing against [the release checklist](RELEASE_CHECKLIST.md).

## 4. Verify and publish `v0.1.0`

1. Require clean Debug and Release core tests on macOS, Windows, and Linux before listing those platforms as supported. Run sanitizer checks and add a bounded parser fuzz CI run if the release checklist makes it a required gate. Test the relocated CMake install, embedded consumer, and CLI from release staging.
2. Build the full web artifact in CI and smoke-test it in Chromium, including a project-subpath deployment and no-device generation. Keep hardware and permission tests in the compatibility matrix as separately recorded evidence.
3. Update the README with Install, Integrate, and Run the Demo entry points. Publish supported platforms, example commands, known limits, license notices, and release notes. Confirm audited source and dependency notices accompany the artifacts.
4. Review the prospective public tree and repository settings, publish the repository under the verified account, then tag the tested commit `v0.1.0`. Publish the demo ZIP, validated CLI runner archives, and checksums through GitHub Releases. Open the public demo and follow both the integration and standalone quickstarts from a fresh public clone before calling the release complete.

## 5. Publish a browser npm package

1. Package the existing WebAssembly codecs, generator, and AudioWorklet for JavaScript and TypeScript websites. Define a small ESM API with TypeScript declarations, including a factory that creates a timecode node from a caller-supplied `AudioContext`. Document the supported controls, timecode events, and cleanup. Host applications control device permissions, audio routing, and UI.
2. Ship the worklet and WASM module together. Document how to serve both assets from a production build, including sites deployed under a subpath. Update the standalone demo to use the package's public API so it tests the same integration downstream sites use.
3. Run `npm pack` and install that tarball in a fresh TypeScript site. Verify type checking, a production build served from a subpath, and LTC generation and decode in Chromium. Verify the packed files include the declarations, runtime assets, and license notices.
4. Confirm the npm package name and publishing account, then publish a versioned release. Repeat the consumer smoke test using the published version and link the npm quickstart from the repository README.

Build the candidate with the `timecode_npm_package` CMake target in a web
configuration, then run `npm pack ./build-web/adapters/web/npm`. CI installs
the tarball in the independent [TypeScript example](../examples/web-consumer)
and uploads it as the `npm-sdk-preview` artifact.
