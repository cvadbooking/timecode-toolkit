import React, { cloneElement, useEffect, useId, useMemo, useRef, useState } from "react";
import {
  authorizeAudioDevices,
  detectCapabilities,
  enumerateAudioDevices,
  MODE_OPTIONS,
  MODES,
  queryPermissions,
  routingForMode,
  routingWarnings,
  TimecodeController,
  TRANSPORTS,
} from "../controller.js";
import { defaultLocalBridgeUrl } from "../local-bridge.js";

const initialConfig = {
  transport: globalThis.location?.port === "47653"
    ? TRANSPORTS.LOCAL_BRIDGE
    : TRANSPORTS.BROWSER,
  bridgeUrl: defaultLocalBridgeUrl(),
  bridgeSourceId: "",
  mode: 0,
  sampleRate: 48000,
  rateId: 5,
  mappingPolicy: 0,
  freewheelFrames: 8,
  amplitude: 0.8,
  audioInputId: "",
  audioOutputId: "",
  midiInputId: "",
  midiOutputId: "",
  startTime: [0, 0, 0, 0],
};

const rates = ["23.976", "24", "25", "29.97 NDF", "29.97 DF", "30"];
const stateNames = ["Unlocked", "Locked", "Freewheel", "Unsupported rate"];
const nominalFrames = [24, 24, 25, 30, 30, 30];
const formatTimecode = (parts = [0, 0, 0, 0], dropFrame = false) => {
  const padded = parts.map((part) => String(part).padStart(2, "0"));
  return `${padded[0]}:${padded[1]}:${padded[2]}${dropFrame ? ";" : ":"}${padded[3]}`;
};
const maxStartValue = (index, rateId) => {
  if (index === 0) return 23;
  if (index < 3) return 59;
  return nominalFrames[rateId] - 1;
};
const selectOptions = (devices, fallback) => [
  <option value="" key="__fallback">{fallback}</option>,
  ...devices.map((device, index) => {
    const id = device.id ?? device.deviceId;
    return <option value={id} key={id}>{device.name || device.label || `Device ${index + 1}`}</option>;
  }),
];

function Field({ label, children, hidden = false }) {
  const id = useId();
  if (hidden) return null;
  return <label htmlFor={id}><span>{label}</span>{cloneElement(children, { id, name: children.props.name ?? id })}</label>;
}

function handleBridgeEvent(event, { setBridge, setConfig, setNotice }) {
  if (event.type === "bridge-connection") {
    setBridge((current) => ({ ...current, connection: event.state }));
    const retry = event.delay ? ` · retry in ${event.delay} ms` : "";
    setNotice(`Local Bridge ${event.state}${retry}`);
  } else if (event.type === "bridge-sources") {
    setBridge((current) => ({ ...current, sources: event.sources }));
    if (event.selectedSourceId) {
      setConfig((current) => current.bridgeSourceId
        ? current
        : { ...current, bridgeSourceId: event.selectedSourceId });
    }
  } else if (event.type === "bridge-diagnostics") {
    setBridge((current) => ({
      ...current, plugin: event.plugin, coreMidi: event.coreMidi, details: event.details,
    }));
  } else if (event.type === "bridge-midi") {
    setNotice(`Local Bridge MIDI ${event.direction} · ${event.bytes.length} bytes`);
  }
}

function App() {
  const capabilities = useMemo(() => detectCapabilities(), []);
  const controller = useRef(null);
  const [config, setConfig] = useState(initialConfig);
  const [running, setRunning] = useState(false);
  const [devices, setDevices] = useState({ inputs: [], outputs: [], midiInputs: [], midiOutputs: [] });
  const [permissions, setPermissions] = useState({ microphone: "unknown", midi: "unknown" });
  const [status, setStatus] = useState({
    timecode: [0, 0, 0, 0], state: 0, latencyFrames: 0, droppedEvents: 0, audioLevel: 0,
  });
  const [actualRate, setActualRate] = useState(null);
  const [counts, setCounts] = useState({ midiIn: 0, midiOut: 0, status: 0 });
  const [lastError, setLastError] = useState("None");
  const [notice, setNotice] = useState("Ready");
  const [bridge, setBridge] = useState({
    connection: "disconnected", sources: [], plugin: "unknown", coreMidi: "unknown", details: null,
  });
  const route = routingForMode(config.mode, config.transport);
  const warnings = routingWarnings(config.mode, config, capabilities);

  const update = (key, value) => setConfig((current) => ({ ...current, [key]: value }));

  async function refreshDevices(requestMidi = false) {
    let audio;
    try {
      audio = requestMidi && capabilities.getUserMedia
        ? await authorizeAudioDevices()
        : await enumerateAudioDevices();
      setDevices((current) => ({ ...current, inputs: audio.inputs, outputs: audio.outputs }));
      setPermissions(await queryPermissions());
    } catch (error) {
      setLastError(error.message);
    }
    if (requestMidi && capabilities.webMidi) {
      try {
        await controller.current.openMidi();
      } catch (error) {
        setLastError(error.message);
      }
    }
  }

  useEffect(() => {
    controller.current = new TimecodeController({
      onEvent(event) {
        if (event.type.startsWith("bridge-")) {
          handleBridgeEvent(event, { setBridge, setConfig, setNotice });
        } else if (event.type === "status") {
          setStatus((current) => ({ ...current, ...event }));
          setCounts((current) => ({ ...current, status: current.status + 1 }));
        } else if (event.type === "audio-level") {
          setStatus((current) => ({ ...current, audioLevel: event.audioLevel }));
        } else if (event.type === "ready") {
          setNotice(`AudioWorklet ready at ${event.sampleRate} Hz`);
        } else if (event.type === "error") {
          setLastError(event.message);
        } else if (event.type === "running") {
          setRunning(event.running);
        } else if (event.type === "sample-rate") {
          setActualRate(event.sampleRate);
        } else if (event.type === "midi-input") {
          setCounts((current) => ({ ...current, midiIn: current.midiIn + 1 }));
        } else if (event.type === "midi-output") {
          setCounts((current) => ({ ...current, midiOut: current.midiOut + 1 }));
        } else if (event.type === "midi-devices") {
          setDevices((current) => ({
            ...current, midiInputs: event.inputs, midiOutputs: event.outputs,
          }));
          setNotice(`MIDI ready · SysEx ${event.sysex ? "enabled" : "disabled"}`);
        } else if (event.type === "notice") {
          setNotice(event.message);
          if (event.kind === "error") setLastError(event.message);
        }
      },
    });
    refreshDevices();
    const stop = () => controller.current?.stop();
    window.addEventListener("beforeunload", stop);
    return () => {
      window.removeEventListener("beforeunload", stop);
      stop();
    };
  }, []);

  async function startAdapter() {
    setLastError("None");
    try {
      await controller.current.start(config);
      if (config.transport === TRANSPORTS.BROWSER) await refreshDevices();
    } catch (error) {
      setLastError(error.message);
    }
  }

  const setStartPart = (index, value) => {
    const next = [...config.startTime];
    next[index] = Math.max(0, Number(value));
    update("startTime", next);
  };

  return (
    <main>
      <header>
        <div><p className="eyebrow">WebAssembly · AudioWorklet · Local Bridge</p><h1>Timecode</h1></div>
        <span className={`pill ${running ? "live" : ""}`}>{running ? "Running" : "Stopped"}</span>
      </header>

      <section className="readout" aria-live="polite">
        <div className="timecode">{formatTimecode(status.timecode, config.rateId === 4)}</div>
        <div className="readout-meta"><b>{rates[config.rateId]} fps</b><span>{stateNames[status.state] ?? "Unknown"}</span></div>
      </section>

      <section className="panel controls">
        <h2>Route</h2>
        <div className="grid">
          <Field label="Transport">
            <select disabled={running} value={config.transport} onChange={(event) => update("transport", event.target.value)}>
              <option value={TRANSPORTS.BROWSER}>Browser audio / Web MIDI</option>
              <option value={TRANSPORTS.LOCAL_BRIDGE}>Local Bridge</option>
            </select>
          </Field>
          <Field label="Mode">
            <select disabled={running} value={config.mode} onChange={(event) => update("mode", Number(event.target.value))}>
              {MODE_OPTIONS.map((mode) => <option key={mode.value} value={mode.value}>{mode.value} · {mode.label}</option>)}
            </select>
          </Field>
          <Field label="Bridge URL" hidden={config.transport !== TRANSPORTS.LOCAL_BRIDGE}>
            <input disabled={running} type="url" value={config.bridgeUrl} onChange={(event) => update("bridgeUrl", event.target.value)} />
          </Field>
          <Field label="Bridge source" hidden={config.transport !== TRANSPORTS.LOCAL_BRIDGE}>
            <select
              disabled={!running}
              value={config.bridgeSourceId}
              onChange={(event) => {
                update("bridgeSourceId", event.target.value);
                controller.current?.selectBridgeSource(event.target.value);
              }}
            >
              {selectOptions(bridge.sources, "Automatic source")}
            </select>
          </Field>
          <Field label="Frame rate">
            <select disabled={running} value={config.rateId} onChange={(event) => update("rateId", Number(event.target.value))}>
              {rates.map((rate, index) => <option value={index} key={rate}>{rate} fps</option>)}
            </select>
          </Field>
          <Field label="Audio input" hidden={!route.audioInput}>
            <select disabled={running} value={config.audioInputId} onChange={(event) => update("audioInputId", event.target.value)}>
              {selectOptions(devices.inputs, "System default")}
            </select>
          </Field>
          <Field label="Audio output" hidden={!route.audioOutput}>
            <select disabled={running || !capabilities.audioOutputSelection} value={config.audioOutputId} onChange={(event) => update("audioOutputId", event.target.value)}>
              {selectOptions(devices.outputs, capabilities.audioOutputSelection ? "System default" : "System default (selection unsupported)")}
            </select>
          </Field>
          <Field label="MIDI input" hidden={!route.midiInput}>
            <select disabled={running} value={config.midiInputId} onChange={(event) => update("midiInputId", event.target.value)}>
              {selectOptions(devices.midiInputs, "No MIDI input")}
            </select>
          </Field>
          <Field label="MIDI output" hidden={!route.midiOutput}>
            <select disabled={running} value={config.midiOutputId} onChange={(event) => update("midiOutputId", event.target.value)}>
              {selectOptions(devices.midiOutputs, "No MIDI output")}
            </select>
          </Field>
          <Field label="Requested sample rate" hidden={config.transport === TRANSPORTS.LOCAL_BRIDGE}>
            <select disabled={running} value={config.sampleRate} onChange={(event) => update("sampleRate", Number(event.target.value))}>
              {[44100, 48000, 96000].map((rate) => <option key={rate} value={rate}>{rate.toLocaleString()} Hz</option>)}
            </select>
          </Field>
          <Field label="Freewheel frames" hidden={config.transport === TRANSPORTS.LOCAL_BRIDGE}>
            <input disabled={running} type="number" min="0" max="120" value={config.freewheelFrames} onChange={(event) => update("freewheelFrames", Number(event.target.value))} />
          </Field>
          <Field label="MTC mapping" hidden={config.transport === TRANSPORTS.LOCAL_BRIDGE}>
            <select disabled={running} value={config.mappingPolicy} onChange={(event) => update("mappingPolicy", Number(event.target.value))}>
              <option value="0">Strict</option><option value="1">23.976 as 24</option><option value="2">29.97 NDF as 30</option>
            </select>
          </Field>
          <Field label="LTC amplitude" hidden={!route.audioOutput}>
            <input disabled={running} type="number" min="0" max="1" step="0.05" value={config.amplitude} onChange={(event) => update("amplitude", Number(event.target.value))} />
          </Field>
        </div>
        {warnings.length > 0 && <div className="warnings">{warnings.map((warning) => <p key={warning}>⚠ {warning}</p>)}</div>}
        <div className="actions">
          {config.transport === TRANSPORTS.BROWSER && (
            <button className="secondary" disabled={running} onClick={() => refreshDevices(true)}>Authorize / refresh devices</button>
          )}
          {config.transport === TRANSPORTS.LOCAL_BRIDGE && (
            <button className="secondary" disabled={!running} onClick={() => controller.current.refreshBridgeSources()}>Refresh bridge sources</button>
          )}
          <button disabled={running || warnings.some((warning) => warning.includes("same device ID"))} onClick={startAdapter}>Start adapter</button>
          <button className="danger" disabled={!running} onClick={() => controller.current.stop()}>Stop adapter</button>
        </div>
      </section>

      {config.mode === MODES.GENERATOR && (
        <section className="panel generator">
          <h2>Generator</h2>
          <div className="start-time">
            {["HH", "MM", "SS", "FF"].map((label, index) => (
              <Field label={label} key={label}>
                <input
                  type="number"
                  min="0"
                  max={maxStartValue(index, config.rateId)}
                  value={config.startTime[index]}
                  onChange={(event) => setStartPart(index, event.target.value)}
                />
              </Field>
            ))}
          </div>
          <div className="actions">
            <button disabled={!running} onClick={() => controller.current.command("start", config.startTime)}>Start</button>
            <button className="secondary" disabled={!running} onClick={() => controller.current.command("locate", config.startTime)}>Locate</button>
            <button className="danger" disabled={!running} onClick={() => controller.current.command("stop", config.startTime)}>Stop</button>
          </div>
        </section>
      )}

      <section className="panel diagnostics">
        <h2>Signal & diagnostics</h2>
        <dl>
          <div><dt>Actual sample rate</dt><dd>{actualRate ? `${actualRate.toLocaleString()} Hz` : "—"}</dd></div>
          <div><dt>Lock / freewheel</dt><dd>{stateNames[status.state] ?? "Unknown"}</dd></div>
          <div><dt>Latency</dt><dd>{Number(status.latencyFrames || 0).toFixed(2)} frames</dd></div>
          <div><dt>Drops</dt><dd>{status.droppedEvents || 0}</dd></div>
          <div><dt>Audio level</dt><dd><meter min="0" max="1" value={status.audioLevel || 0} /> {Math.round((status.audioLevel || 0) * 100)}%</dd></div>
          <div><dt>Worklet input peak</dt><dd>{Number(status.inputPeak || 0).toFixed(3)}</dd></div>
          <div><dt>Events</dt><dd>MIDI in {counts.midiIn} · out {counts.midiOut} · status {counts.status}</dd></div>
          <div><dt>Transport</dt><dd>{config.transport === TRANSPORTS.LOCAL_BRIDGE ? "Local Bridge" : "Browser"}</dd></div>
          {config.transport === TRANSPORTS.LOCAL_BRIDGE && (
            <>
              <div><dt>Bridge connection</dt><dd>{bridge.connection}</dd></div>
              <div><dt>Plugin</dt><dd>{String(bridge.plugin)}</dd></div>
              <div><dt>CoreMIDI</dt><dd>{String(bridge.coreMidi)}</dd></div>
              <div><dt>Sources</dt><dd>{bridge.sources.length}</dd></div>
            </>
          )}
        </dl>
      </section>

      <section className="panel environment">
        <h2>Permissions & capabilities</h2>
        <p>Microphone <b>{permissions.microphone}</b> · MIDI <b>{permissions.midi}</b></p>
        <div className="chips">
          {Object.entries(capabilities).map(([name, available]) => <span className={available ? "ok" : "off"} key={name}>{name}</span>)}
        </div>
        <p className="notice">{notice}</p>
        <p className={lastError === "None" ? "last-error muted" : "last-error"}><b>Last error:</b> {lastError}</p>
      </section>
    </main>
  );
}

export default App;
