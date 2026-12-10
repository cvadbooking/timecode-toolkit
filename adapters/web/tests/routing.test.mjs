import test from "node:test";
import assert from "node:assert/strict";

import {
  MODES,
  microphoneConstraints,
  routingForMode,
  routingWarnings,
  TimecodeController,
  TRANSPORTS,
} from "../controller.js";

test("maps all four public mode IDs to their required routes", () => {
  assert.deepEqual(routingForMode(MODES.LTC_TO_MTC), {
    audioInput: true, audioOutput: false, midiInput: false, midiOutput: true, generator: false, processorMode: 0,
  });
  assert.deepEqual(routingForMode(MODES.MTC_TO_LTC), {
    audioInput: false, audioOutput: true, midiInput: true, midiOutput: false, generator: false, processorMode: 1,
  });
  assert.deepEqual(routingForMode(MODES.GENERATOR), {
    audioInput: false, audioOutput: true, midiInput: false, midiOutput: true, generator: true, processorMode: 2,
  });
  assert.deepEqual(routingForMode(MODES.MTC_MONITOR), {
    audioInput: false, audioOutput: false, midiInput: true, midiOutput: false, generator: false, processorMode: 1,
  });
});

test("rejects unknown mode IDs", () => {
  assert.throws(() => routingForMode(4), /Unknown timecode mode/);
});

test("Local Bridge is an orthogonal structured transport with no browser devices", () => {
  assert.deepEqual(routingForMode(MODES.LTC_TO_MTC, TRANSPORTS.LOCAL_BRIDGE), {
    audioInput: false,
    audioOutput: false,
    midiInput: false,
    midiOutput: false,
    generator: false,
    processorMode: null,
  });
  assert.deepEqual(routingForMode(MODES.GENERATOR, TRANSPORTS.LOCAL_BRIDGE), {
    audioInput: false,
    audioOutput: false,
    midiInput: false,
    midiOutput: false,
    generator: true,
    processorMode: null,
  });
  assert.deepEqual(
    routingWarnings(MODES.LTC_TO_MTC, {
      transport: TRANSPORTS.LOCAL_BRIDGE,
      bridgeUrl: "ws://127.0.0.1:47653/ws",
    }),
    [],
  );
});

test("controller starts bridge transport without audio, microphone, or Web MIDI", async () => {
  const originalWebSocket = globalThis.WebSocket;
  globalThis.WebSocket = function WebSocket() {};
  const calls = [];
  class FakeBridge {
    constructor(options) {
      calls.push(["construct", options.url]);
    }
    async connect() { calls.push(["connect"]); }
    selectSource(id) { calls.push(["select", id]); return true; }
    command(action, timecode) { calls.push(["command", action, timecode]); }
    close() { calls.push(["close"]); }
  }

  try {
    const controller = new TimecodeController({ LocalBridgeClass: FakeBridge });
    await controller.start({
      transport: TRANSPORTS.LOCAL_BRIDGE,
      bridgeUrl: "ws://127.0.0.1:47653/ws",
      bridgeSourceId: "plugin-1",
      mode: MODES.GENERATOR,
    });
    controller.command("locate", [1, 2, 3, 4]);
    await controller.stop();
    assert.deepEqual(calls, [
      ["construct", "ws://127.0.0.1:47653/ws"],
      ["connect"],
      ["select", "plugin-1"],
      ["command", "locate", [1, 2, 3, 4]],
      ["close"],
    ]);
  } finally {
    globalThis.WebSocket = originalWebSocket;
  }
});

test("warns about MIDI feedback and unsupported output selection", () => {
  const warnings = routingWarnings(
    MODES.GENERATOR,
    { midiInputId: "loop", midiOutputId: "loop", audioOutputId: "speakers" },
    { audioOutputSelection: false },
  );
  assert.equal(warnings.some((warning) => warning.includes("same device ID")), true);
  assert.equal(warnings.some((warning) => warning.includes("cannot route Web Audio")), true);
});

test("microphone constraints disable voice processing", () => {
  assert.deepEqual(microphoneConstraints("mic-1").audio, {
    deviceId: { exact: "mic-1" },
    channelCount: { ideal: 1 },
    echoCancellation: false,
    noiseSuppression: false,
    autoGainControl: false,
    voiceIsolation: false,
  });
});
