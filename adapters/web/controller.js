import { WebMidi, midiReceivedTimeToAudioTime } from "./web-midi.js";
import { LocalBridge } from "./local-bridge.js";

export const TRANSPORTS = Object.freeze({
  BROWSER: "browser",
  LOCAL_BRIDGE: "local-bridge",
});

// Public UI mode IDs. Keep these numeric values aligned with the adapter contract.
export const MODES = Object.freeze({
  LTC_TO_MTC: 0,
  MTC_TO_LTC: 1,
  GENERATOR: 2,
  MTC_MONITOR: 3,
});

export const MODE_OPTIONS = Object.freeze([
  { value: MODES.LTC_TO_MTC, label: "LTC monitor · convert to MTC" },
  { value: MODES.MTC_TO_LTC, label: "MTC monitor · convert to LTC" },
  { value: MODES.GENERATOR, label: "Synchronized LTC + MTC generator" },
  { value: MODES.MTC_MONITOR, label: "MTC monitor · readout only" },
]);

export function routingForMode(mode, transport = TRANSPORTS.BROWSER) {
  if (transport === TRANSPORTS.LOCAL_BRIDGE) {
    if (!Object.values(MODES).includes(Number(mode))) throw new RangeError(`Unknown timecode mode: ${mode}`);
    return {
      audioInput: false,
      audioOutput: false,
      midiInput: false,
      midiOutput: false,
      generator: Number(mode) === MODES.GENERATOR,
      processorMode: null,
    };
  }
  switch (Number(mode)) {
    case MODES.LTC_TO_MTC:
      return { audioInput: true, audioOutput: false, midiInput: false, midiOutput: true, generator: false, processorMode: 0 };
    case MODES.MTC_TO_LTC:
      return { audioInput: false, audioOutput: true, midiInput: true, midiOutput: false, generator: false, processorMode: 1 };
    case MODES.GENERATOR:
      return { audioInput: false, audioOutput: true, midiInput: false, midiOutput: true, generator: true, processorMode: 2 };
    case MODES.MTC_MONITOR:
      return { audioInput: false, audioOutput: false, midiInput: true, midiOutput: false, generator: false, processorMode: 1 };
    default:
      throw new RangeError(`Unknown timecode mode: ${mode}`);
  }
}

export function routingWarnings(mode, selection = {}, capabilities = {}) {
  const route = routingForMode(mode, selection.transport);
  const warnings = [];
  if (selection.transport === TRANSPORTS.LOCAL_BRIDGE) {
    if (!selection.bridgeUrl) warnings.push("Enter a Local Bridge WebSocket URL.");
    return warnings;
  }
  if (selection.midiInputId && selection.midiInputId === selection.midiOutputId) {
    warnings.push("MIDI input and output cannot use the same device ID.");
  }
  if (route.audioOutput && selection.audioOutputId && !capabilities.audioOutputSelection) {
    warnings.push("This browser cannot route Web Audio to a selected output.");
  }
  if (route.midiInput && !selection.midiInputId) warnings.push("Select a MIDI input for this mode.");
  if (route.midiOutput && !selection.midiOutputId) warnings.push("Select a MIDI output for this mode.");
  return warnings;
}

export function microphoneConstraints(deviceId = "") {
  return {
    audio: {
      ...(deviceId ? { deviceId: { exact: deviceId } } : {}),
      channelCount: { ideal: 1 },
      echoCancellation: false,
      noiseSuppression: false,
      autoGainControl: false,
      voiceIsolation: false,
    },
  };
}

export function detectCapabilities(scope = globalThis) {
  const navigator = scope.navigator ?? {};
  return {
    secureContext: Boolean(scope.isSecureContext),
    webAssembly: typeof scope.WebAssembly === "object",
    audioContext: Boolean(scope.AudioContext || scope.webkitAudioContext),
    audioWorklet: "AudioWorkletNode" in scope,
    webSocket: typeof scope.WebSocket === "function",
    getUserMedia: Boolean(navigator.mediaDevices?.getUserMedia),
    webMidi: typeof navigator.requestMIDIAccess === "function",
    sharedArrayBuffer: typeof scope.SharedArrayBuffer === "function",
    audioOutputSelection: typeof (scope.AudioContext || scope.webkitAudioContext)?.prototype?.setSinkId === "function",
  };
}

export async function enumerateAudioDevices(scope = globalThis) {
  if (!scope.navigator?.mediaDevices?.enumerateDevices) return { inputs: [], outputs: [] };
  const devices = await scope.navigator.mediaDevices.enumerateDevices();
  return {
    inputs: devices.filter(({ kind }) => kind === "audioinput"),
    outputs: devices.filter(({ kind }) => kind === "audiooutput"),
  };
}

export async function authorizeAudioDevices(scope = globalThis) {
  if (!scope.navigator?.mediaDevices?.getUserMedia) {
    throw new Error("Audio device authorization is not supported by this browser.");
  }
  const stream = await scope.navigator.mediaDevices.getUserMedia(
    microphoneConstraints(),
  );
  for (const track of stream.getTracks()) track.stop();
  return enumerateAudioDevices(scope);
}

export async function queryPermissions(scope = globalThis) {
  const result = { microphone: "unknown", midi: "unknown" };
  if (!scope.navigator?.permissions?.query) return result;
  for (const name of Object.keys(result)) {
    try {
      result[name] = (await scope.navigator.permissions.query({ name })).state;
    } catch {
      result[name] = "unsupported";
    }
  }
  return result;
}

function validateStart(config, capabilities) {
  const warnings = routingWarnings(config.mode, config, capabilities);
  const blocking = warnings.find((warning) => warning.includes("same device ID"));
  if (blocking) throw new Error(blocking);
  if (config.transport === TRANSPORTS.LOCAL_BRIDGE) {
    if (!capabilities.webSocket) throw new Error("WebSocket is not supported by this browser.");
    return;
  }
  const required = ["secureContext", "webAssembly", "audioContext", "audioWorklet"];
  const missing = required.filter((name) => !capabilities[name]);
  if (missing.length) throw new Error(`Missing required browser capabilities: ${missing.join(", ")}`);
}

export class TimecodeController {
  constructor({ onEvent = () => {}, LocalBridgeClass = LocalBridge } = {}) {
    this.onEvent = onEvent;
    this.LocalBridgeClass = LocalBridgeClass;
    this.context = null;
    this.node = null;
    this.stream = null;
    this.source = null;
    this.analyser = null;
    this.silentGain = null;
    this.levelTimer = null;
    this.midi = null;
    this.bridge = null;
    this.transport = TRANSPORTS.BROWSER;
    this.running = false;
  }

  emit(type, payload = {}) {
    this.onEvent({ type, ...payload });
  }

  async openMidi() {
    if (this.midi) return this.midi;
    this.midi = new WebMidi((message, kind = "error") => this.emit("notice", { message, kind }));
    const devices = await this.midi.open();
    this.emit("midi-devices", devices);
    return this.midi;
  }

  async startBridge(config) {
    try {
      this.bridge = new this.LocalBridgeClass({
        url: config.bridgeUrl,
        onEvent: (event) => {
          this.emit(event.type, event);
          if (event.type === "bridge-midi") {
            this.emit(event.direction === "output" ? "midi-output" : "midi-input", { bytes: event.bytes });
          }
        },
      });
      await this.bridge.connect();
      this.bridge.configure?.(config);
      if (config.bridgeSourceId) this.bridge.selectSource(config.bridgeSourceId);
      this.running = true;
      this.emit("running", { running: true, transport: this.transport });
    } catch (error) {
      await this.stop();
      throw error;
    }
  }

  async start(config) {
    const capabilities = detectCapabilities();
    const route = routingForMode(config.mode, config.transport);
    validateStart(config, capabilities);
    this.transport = config.transport ?? TRANSPORTS.BROWSER;

    if (this.transport === TRANSPORTS.LOCAL_BRIDGE) {
      await this.startBridge(config);
      return;
    }
    await this.startBrowser(config, capabilities, route);
  }

  async startBrowser(config, capabilities, route) {
    try {
      const AudioContextClass = globalThis.AudioContext || globalThis.webkitAudioContext;
      this.context = new AudioContextClass({ sampleRate: Number(config.sampleRate), latencyHint: "interactive" });
      this.emit("sample-rate", { sampleRate: this.context.sampleRate });
      if (config.audioOutputId && route.audioOutput && typeof this.context.setSinkId === "function") {
        await this.context.setSinkId(config.audioOutputId);
      }
      await this.context.audioWorklet.addModule(
        "./audio-worklet.js?v=20260807-4",
      );
      this.node = new AudioWorkletNode(this.context, "timecode-processor", {
        numberOfInputs: 1,
        numberOfOutputs: 1,
        outputChannelCount: [1],
        processorOptions: {
          mode: route.processorMode,
          rateId: Number(config.rateId),
          mappingPolicy: Number(config.mappingPolicy),
          freewheelFrames: Number(config.freewheelFrames),
          amplitude: Number(config.amplitude),
        },
      });
      this.workletErrorReported = false;
      this.node.onprocessorerror = () => {
        setTimeout(() => {
          if (this.workletErrorReported) return;
          this.emit("notice", {
            message: "The AudioWorklet processor stopped after an internal error.",
            kind: "error",
          });
        }, 0);
      };
      this.node.port.onmessage = ({ data }) => {
        if (data.type === "error") this.workletErrorReported = true;
        this.emit(data.type, data);
        if (data.type === "midi") {
          if (this.midi?.send(data.bytes, data.audioTime, this.context)) {
            this.emit("midi-output", { bytes: data.bytes });
          }
        }
      };

      this.analyser = this.context.createAnalyser();
      this.analyser.fftSize = 256;
      if (route.audioOutput) {
        this.node.connect(this.analyser);
        this.analyser.connect(this.context.destination);
      } else if (route.audioInput) {
        // LTC-monitor output is explicitly zeroed by the processor. A direct
        // destination connection keeps Chromium pulling its capture input.
        this.node.connect(this.context.destination);
      } else {
        this.silentGain = this.context.createGain();
        // Keep MIDI-only processing pull-connected without audible output.
        this.silentGain.gain.value = 1e-10;
        this.node.connect(this.silentGain);
        this.silentGain.connect(this.context.destination);
      }
      if (route.audioInput) {
        if (!capabilities.getUserMedia) throw new Error("Microphone capture is not supported.");
        this.stream = await navigator.mediaDevices.getUserMedia(microphoneConstraints(config.audioInputId));
        this.source = this.context.createMediaStreamSource(this.stream);
        this.source.connect(this.analyser);
        this.source.connect(this.node);
      }

      if ((route.midiInput || (route.midiOutput && config.midiOutputId)) && capabilities.webMidi) {
        const midi = await this.openMidi();
        midi.selectInput(route.midiInput ? config.midiInputId : "");
        midi.selectOutput(route.midiOutput ? config.midiOutputId : "");
        midi.onMessage = (event) => {
          this.node?.port.postMessage({
            type: "midi",
            bytes: Array.from(event.data),
            audioTime: midiReceivedTimeToAudioTime(event.receivedTime, performance.now(), this.context.currentTime),
          });
          this.emit("midi-input", { bytes: Array.from(event.data) });
        };
      }

      await this.context.resume();
      const samples = new Float32Array(this.analyser.fftSize);
      this.levelTimer = setInterval(() => {
        this.analyser?.getFloatTimeDomainData(samples);
        const rms = Math.sqrt(samples.reduce((sum, sample) => sum + sample * sample, 0) / samples.length);
        this.emit("audio-level", { audioLevel: Math.min(1, rms * 2) });
      }, 100);
      this.running = true;
      this.emit("running", { running: true });
    } catch (error) {
      await this.stop();
      throw error;
    }
  }

  command(action, timecode) {
    if (!["start", "stop", "locate"].includes(action)) throw new RangeError(`Unknown generator command: ${action}`);
    if (this.transport === TRANSPORTS.LOCAL_BRIDGE) {
      this.bridge?.command(action, timecode);
      return;
    }
    this.node?.port.postMessage({ type: "command", action, timecode: timecode.map(Number) });
  }

  selectBridgeSource(sourceId) {
    return this.bridge?.selectSource(sourceId) ?? false;
  }

  refreshBridgeSources() {
    return this.bridge?.refreshSources() ?? false;
  }

  async stop() {
    this.bridge?.close();
    this.node?.port.postMessage({ type: "stop" });
    clearInterval(this.levelTimer);
    this.source?.disconnect();
    this.analyser?.disconnect();
    this.silentGain?.disconnect();
    this.node?.disconnect();
    for (const track of this.stream?.getTracks() ?? []) track.stop();
    this.midi?.close();
    await this.context?.close().catch(() => {});
    this.context = this.node = this.stream = this.source = this.analyser = this.silentGain = this.midi = this.bridge = null;
    this.levelTimer = null;
    this.running = false;
    this.transport = TRANSPORTS.BROWSER;
    this.emit("running", { running: false });
  }
}
