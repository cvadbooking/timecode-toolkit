export const LOCAL_BRIDGE_SCHEMA = "timecode-toolkit.local-bridge";
export const LOCAL_BRIDGE_VERSION = 1;

export function defaultLocalBridgeUrl(location = globalThis.location) {
  if (!location?.host) return "ws://127.0.0.1:47653/ws";
  const protocol = location.protocol === "https:" ? "wss:" : "ws:";
  return `${protocol}//${location.host}/ws`;
}

export function validateBridgeMessage(message) {
  if (!message || typeof message !== "object" || Array.isArray(message)) {
    throw new TypeError("Local Bridge message must be a JSON object.");
  }
  const schema = message.schema ?? LOCAL_BRIDGE_SCHEMA;
  const version = message.version ?? message.schemaVersion;
  if (schema !== LOCAL_BRIDGE_SCHEMA) {
    throw new Error(`Unsupported Local Bridge schema: ${String(message.schema)}`);
  }
  if (version !== LOCAL_BRIDGE_VERSION) {
    throw new Error(`Unsupported Local Bridge protocol version: ${String(version)}`);
  }
  if (typeof message.type !== "string" || !message.type) {
    throw new TypeError("Local Bridge message is missing a type.");
  }
  return message;
}

const envelope = (type, payload = {}) => ({
  schema: LOCAL_BRIDGE_SCHEMA,
  version: LOCAL_BRIDGE_VERSION,
  type,
  ...payload,
});

export class LocalBridge {
  constructor({
    url = defaultLocalBridgeUrl(),
    onEvent = () => {},
    WebSocketClass = globalThis.WebSocket,
    setTimeoutFn = (...args) => globalThis.setTimeout(...args),
    clearTimeoutFn = (...args) => globalThis.clearTimeout(...args),
    random = Math.random,
    reconnect = {},
  } = {}) {
    this.url = url;
    this.onEvent = onEvent;
    this.WebSocketClass = WebSocketClass;
    this.setTimeoutFn = setTimeoutFn;
    this.clearTimeoutFn = clearTimeoutFn;
    this.random = random;
    this.baseDelay = reconnect.baseDelay ?? 250;
    this.maxDelay = reconnect.maxDelay ?? 8000;
    this.socket = null;
    this.timer = null;
    this.attempt = 0;
    this.closed = true;
    this.selectedSourceId = "";
    this.lastMidiInputCount = 0;
  }

  emit(type, payload = {}) {
    this.onEvent({ type, ...payload });
  }

  connect() {
    if (!this.WebSocketClass) {
      return Promise.reject(new Error("WebSocket is not supported by this browser."));
    }
    this.closed = false;
    this.clearTimeoutFn(this.timer);
    this.timer = null;
    if (this.socket?.readyState === this.WebSocketClass.OPEN) return Promise.resolve();

    return new Promise((resolve, reject) => {
      let settled = false;
      const socket = new this.WebSocketClass(this.url);
      this.socket = socket;
      this.emit("bridge-connection", { state: "connecting", url: this.url, attempt: this.attempt });

      socket.onopen = () => {
        if (socket !== this.socket) return;
        settled = true;
        this.attempt = 0;
        this.emit("bridge-connection", { state: "connected", url: this.url });
        this.send("status");
        resolve();
      };
      socket.onmessage = ({ data }) => this.handleMessage(data);
      socket.onerror = () => {
        this.emit("bridge-connection", { state: "error", url: this.url });
        if (!settled) {
          settled = true;
          reject(new Error(`Unable to connect to Local Bridge at ${this.url}`));
        }
      };
      socket.onclose = ({ code = 1006, reason = "" } = {}) => {
        if (socket !== this.socket) return;
        this.socket = null;
        this.emit("bridge-connection", { state: "disconnected", url: this.url, code, reason });
        if (!settled) {
          settled = true;
          reject(new Error(`Local Bridge closed before connecting (${code}).`));
        }
        if (!this.closed) this.scheduleReconnect();
      };
    });
  }

  scheduleReconnect() {
    if (this.timer || this.closed) return;
    const exponential = Math.min(this.maxDelay, this.baseDelay * (2 ** this.attempt));
    const delay = Math.round(exponential * (0.8 + this.random() * 0.4));
    this.attempt += 1;
    this.emit("bridge-connection", { state: "reconnecting", url: this.url, delay, attempt: this.attempt });
    this.timer = this.setTimeoutFn(() => {
      this.timer = null;
      this.connect().catch(() => {});
    }, delay);
  }

  handleMessage(raw) {
    try {
      const message = validateBridgeMessage(typeof raw === "string" ? JSON.parse(raw) : raw);
      const payload = message.payload && typeof message.payload === "object"
        ? { ...message, ...message.payload }
        : message;
      switch (message.type) {
        case "server.hello":
        case "diagnostics":
          this.emit("bridge-diagnostics", {
            bridge: payload.bridge ?? payload.status ?? "connected",
            plugin: payload.plugin ?? payload.pluginStatus ?? "unknown",
            coreMidi: payload.coreMidi ?? payload.midiStatus ?? "unknown",
            details: payload,
          });
          break;
        case "sources":
        case "sources.snapshot":
          this.emit("bridge-sources", {
            sources: Array.isArray(payload.sources) ? payload.sources : [],
            selectedSourceId: payload.selectedSourceId ?? this.selectedSourceId,
          });
          break;
        case "status":
          this.handleStatus(payload.status && typeof payload.status === "object" ? payload.status : payload);
          break;
        case "midi":
          if (!Array.isArray(payload.bytes) || payload.bytes.some((byte) => !Number.isInteger(byte) || byte < 0 || byte > 255)) {
            throw new TypeError("Local Bridge MIDI payload must contain byte values.");
          }
          this.emit("bridge-midi", { bytes: payload.bytes, direction: payload.direction ?? "input", timestamp: payload.timestamp });
          break;
        case "error":
          this.emit("error", { message: payload.message ?? "Local Bridge reported an error.", code: payload.code });
          break;
        default:
          this.emit("bridge-message", { message });
      }
    } catch (error) {
      this.emit("error", { message: error.message, protocol: true });
    }
  }

  handleStatus(status) {
    if (Number(status.midiInputCount) > this.lastMidiInputCount &&
        Array.isArray(status.lastMidi) && status.lastMidi.length) {
      this.emit("bridge-midi", {
        bytes: status.lastMidi,
        direction: "input",
      });
    }
    this.lastMidiInputCount = Number(status.midiInputCount) || 0;
    const plugins = Array.isArray(status.plugins) ? status.plugins : [];
    const sources = [
      { id: "bridge", name: "Native bridge generator", kind: "generator" },
      ...plugins.map((plugin) => ({
        id: plugin.id,
        name: plugin.name || plugin.id,
        kind: "plugin",
        ...plugin,
      })),
    ];
    if (!this.selectedSourceId ||
        !sources.some(({ id }) => id === this.selectedSourceId)) {
      this.selectedSourceId = "bridge";
    }
    this.emit("bridge-sources", {
      sources,
      selectedSourceId: this.selectedSourceId,
    });
    this.emit("bridge-diagnostics", {
      bridge: "connected",
      plugin: plugins.length ? `${plugins.length} connected` : "none",
      coreMidi: status.midiEndpoints ? "ready" : "unknown",
      details: status,
    });

    const selected = plugins.find(({ id }) => id === this.selectedSourceId);
    if (selected) {
      this.emit("status", {
        state: (selected.flags & 4) !== 0 ? 1 : 0,
        timecode: selected.timecode ?? [0, 0, 0, 0],
        direction: selected.direction ?? 0,
        samplePosition: selected.samplePosition ?? 0,
        droppedEvents: selected.droppedEvents ?? 0,
      });
      return;
    }
    const timecode = Array.isArray(status.timecode)
      ? status.timecode
      : String(status.timecode ?? "00:00:00:00").split(/[:;]/).map(Number);
    this.emit("status", {
      ...status,
      state: status.running ? 1 : 0,
      timecode,
    });
  }

  send(type, payload = {}) {
    if (this.socket?.readyState !== this.WebSocketClass.OPEN) return false;
    let message;
    if (type === "generator.command") {
      message = {
        ...envelope(type),
        command: payload.action,
        ...(payload.action === "locate"
          ? { timecode: payload.timecode.map((part) => String(part).padStart(2, "0")).join(":") }
          : {}),
      };
    } else if (type === "generator.config") {
      message = { ...envelope(type), command: "config", ...payload };
    } else if (type === "midi") {
      message = { ...envelope(type), command: "midi", bytes: payload.bytes };
    } else {
      message = { ...envelope(type), command: "status" };
    }
    this.socket.send(JSON.stringify(message));
    return true;
  }

  selectSource(sourceId) {
    this.selectedSourceId = sourceId ?? "";
    return true;
  }

  refreshSources() {
    return this.send("status");
  }

  command(action, timecode) {
    if (!["start", "stop", "locate"].includes(action)) {
      throw new RangeError(`Unknown native generator command: ${action}`);
    }
    if (!Array.isArray(timecode) || timecode.length !== 4) {
      throw new TypeError("Generator timecode must contain HH, MM, SS, and FF.");
    }
    if (!this.send("generator.command", { action, timecode: timecode.map(Number) })) {
      throw new Error("Local Bridge is not connected.");
    }
  }

  configure({ sampleRate = 48000, rateId = 5, mappingPolicy = 0, amplitude = 0.8 } = {}) {
    const rates = ["23.976", "24", "25", "29.97ndf", "29.97df", "30"];
    const mappings = ["strict", "pullDown24", "pullDown30"];
    return this.send("generator.config", {
      sampleRate: Number(sampleRate),
      rate: rates[Number(rateId)] ?? "30",
      mappingPolicy: mappings[Number(mappingPolicy)] ?? "strict",
      ltcAmplitude: Number(amplitude),
    });
  }

  close() {
    this.closed = true;
    this.clearTimeoutFn(this.timer);
    this.timer = null;
    const socket = this.socket;
    this.socket = null;
    if (socket && socket.readyState < this.WebSocketClass.CLOSING) socket.close(1000, "Client stopped");
    this.emit("bridge-connection", { state: "disconnected", url: this.url, intentional: true });
  }
}
