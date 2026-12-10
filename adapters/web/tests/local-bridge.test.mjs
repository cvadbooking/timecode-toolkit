import test from "node:test";
import assert from "node:assert/strict";

import {
  defaultLocalBridgeUrl,
  LOCAL_BRIDGE_SCHEMA,
  LOCAL_BRIDGE_VERSION,
  LocalBridge,
  validateBridgeMessage,
} from "../local-bridge.js";

class FakeWebSocket {
  static CONNECTING = 0;
  static OPEN = 1;
  static CLOSING = 2;
  static CLOSED = 3;
  static instances = [];

  constructor(url) {
    this.url = url;
    this.readyState = FakeWebSocket.CONNECTING;
    this.sent = [];
    FakeWebSocket.instances.push(this);
  }

  open() {
    this.readyState = FakeWebSocket.OPEN;
    this.onopen?.();
  }

  receive(message) {
    this.onmessage?.({ data: JSON.stringify(message) });
  }

  send(message) {
    this.sent.push(JSON.parse(message));
  }

  close(code = 1000, reason = "") {
    this.readyState = FakeWebSocket.CLOSED;
    this.onclose?.({ code, reason });
  }
}

const message = (type, payload = {}) => ({
  schema: LOCAL_BRIDGE_SCHEMA,
  version: LOCAL_BRIDGE_VERSION,
  type,
  ...payload,
});

test("uses the page origin and secure WebSocket scheme by default", () => {
  assert.equal(defaultLocalBridgeUrl({ protocol: "https:", host: "localhost:47653" }), "wss://localhost:47653/ws");
  assert.equal(defaultLocalBridgeUrl(undefined), "ws://127.0.0.1:47653/ws");
});

test("validates schema, version, and message type", () => {
  assert.equal(validateBridgeMessage(message("status")).type, "status");
  assert.equal(validateBridgeMessage({ type: "status", schemaVersion: 1 }).type, "status");
  assert.throws(() => validateBridgeMessage({ ...message("status"), version: 2 }), /protocol version/);
  assert.throws(() => validateBridgeMessage({ ...message("status"), schema: "other" }), /schema/);
  assert.throws(() => validateBridgeMessage(message("")), /missing a type/);
});

test("discovers and selects sources and forwards status and MIDI", async () => {
  FakeWebSocket.instances = [];
  const events = [];
  const bridge = new LocalBridge({
    url: "ws://localhost/ws",
    WebSocketClass: FakeWebSocket,
    onEvent: (event) => events.push(event),
  });
  const connected = bridge.connect();
  const socket = FakeWebSocket.instances.at(-1);
  socket.open();
  await connected;

  assert.deepEqual(socket.sent.map(({ command }) => command), ["status"]);
  socket.receive(message("sources.snapshot", {
    sources: [{ id: "plugin-1", name: "Logic AU" }],
    selectedSourceId: "plugin-1",
  }));
  socket.receive(message("status", { timecode: [1, 2, 3, 4], state: 1 }));
  socket.receive(message("midi", { bytes: [0xf1, 0x10], direction: "input" }));
  bridge.selectSource("plugin-1");

  assert.equal(events.find(({ type }) => type === "bridge-sources").sources[0].id, "plugin-1");
  assert.deepEqual(events.find(({ type }) => type === "status").timecode, [1, 2, 3, 4]);
  assert.deepEqual(events.find(({ type }) => type === "bridge-midi").bytes, [0xf1, 0x10]);
  assert.equal(bridge.selectedSourceId, "plugin-1");
});

test("sends native generator commands with the protocol envelope", async () => {
  FakeWebSocket.instances = [];
  const bridge = new LocalBridge({ WebSocketClass: FakeWebSocket });
  const connected = bridge.connect();
  const socket = FakeWebSocket.instances.at(-1);
  socket.open();
  await connected;

  bridge.command("locate", [1, 2, 3, 4]);
  assert.deepEqual(socket.sent.at(-1), {
    ...message("generator.command"),
    command: "locate",
    timecode: "01:02:03:04",
  });
  assert.throws(() => bridge.command("pause", [0, 0, 0, 0]), /Unknown native generator command/);
});

test("normalizes daemon status, plugin sources, and incoming CoreMIDI", async () => {
  FakeWebSocket.instances = [];
  const events = [];
  const bridge = new LocalBridge({
    WebSocketClass: FakeWebSocket,
    onEvent: (event) => events.push(event),
  });
  const connected = bridge.connect();
  const socket = FakeWebSocket.instances.at(-1);
  socket.open();
  await connected;
  bridge.selectSource("plugin-1");
  socket.receive({
    type: "status",
    schemaVersion: 1,
    running: false,
    timecode: [0, 0, 0, 0],
    midiInputCount: 1,
    lastMidi: [0xf1, 0x10],
    midiEndpoints: { toDaw: "To DAW", fromDaw: "From DAW" },
    plugins: [{
      id: "plugin-1",
      name: "Logic AU",
      flags: 4,
      timecode: [1, 2, 3, 4],
    }],
  });

  assert.deepEqual(events.find(({ type }) => type === "status").timecode, [1, 2, 3, 4]);
  assert.deepEqual(events.find(({ type }) => type === "bridge-midi").bytes, [0xf1, 0x10]);
  assert.equal(events.find(({ type }) => type === "bridge-sources").sources.length, 2);
});

test("reconnects with bounded exponential backoff and restores selection", async () => {
  FakeWebSocket.instances = [];
  const scheduled = [];
  const bridge = new LocalBridge({
    WebSocketClass: FakeWebSocket,
    random: () => 0.5,
    reconnect: { baseDelay: 100, maxDelay: 200 },
    setTimeoutFn: (callback, delay) => {
      scheduled.push({ callback, delay });
      return scheduled.length;
    },
    clearTimeoutFn: () => {},
  });
  bridge.selectedSourceId = "plugin-2";
  const connected = bridge.connect();
  const first = FakeWebSocket.instances.at(-1);
  first.open();
  await connected;
  first.close(1006, "lost");

  assert.equal(scheduled[0].delay, 100);
  scheduled[0].callback();
  const second = FakeWebSocket.instances.at(-1);
  second.open();
  assert.deepEqual(second.sent.map(({ command }) => command), ["status"]);
});

test("reports malformed JSON and MIDI without dispatching data events", async () => {
  FakeWebSocket.instances = [];
  const events = [];
  const bridge = new LocalBridge({ WebSocketClass: FakeWebSocket, onEvent: (event) => events.push(event) });
  const connected = bridge.connect();
  const socket = FakeWebSocket.instances.at(-1);
  socket.open();
  await connected;
  socket.onmessage({ data: "not-json" });
  socket.receive(message("midi", { bytes: [999] }));

  assert.equal(events.filter(({ type }) => type === "error").length, 2);
  assert.equal(events.some(({ type }) => type === "bridge-midi"), false);
});
