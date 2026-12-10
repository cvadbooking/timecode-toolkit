import createTimecodeModule from "./timecode_wasm.js";

const QUANTUM = 128;
const MIDI_CAPACITY = 10;
const STATUS_BYTES = 48;

class TimecodeProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.config = options.processorOptions;
    this.samplePosition = 0;
    this.handle = 0;
    this.midiQueue = [];
    this.statusCountdown = 0;
    this.stopped = false;
    this.inputPeak = 0;
    this.midiInCount = 0;
    this.midiOutCount = 0;
    this.pendingCommands = [];
    this.port.onmessage = ({ data }) => this.onMessage(data);
    this.initialize();
  }

  async initialize() {
    try {
      this.module = await createTimecodeModule({
        locateFile: (file) => new URL(file, import.meta.url).href,
      });
      if (this.stopped) return;
      this.inputPtr = this.module._malloc(QUANTUM * Float32Array.BYTES_PER_ELEMENT);
      this.outputPtr = this.module._malloc(QUANTUM * Float32Array.BYTES_PER_ELEMENT);
      this.midiPtr = this.module._malloc(MIDI_CAPACITY);
      this.offsetPtr = this.module._malloc(Uint32Array.BYTES_PER_ELEMENT);
      this.statusPtr = this.module._malloc(STATUS_BYTES);
      this.handle = this.module._tc_create(
        this.config.mode,
        sampleRate,
        this.config.rateId,
        this.config.mappingPolicy,
        this.config.freewheelFrames,
        this.config.amplitude,
      );
      if (!this.handle) {
        throw new Error("The WebAssembly bridge rejected its configuration.");
      }
      for (const command of this.pendingCommands) this.handleCommand(command);
      this.pendingCommands.length = 0;
      this.port.postMessage({ type: "ready", sampleRate });
    } catch (error) {
      this.port.postMessage({ type: "error", message: String(error?.message ?? error) });
    }
  }

  onMessage(message) {
    if (message.type === "midi" && this.config.mode === 1) {
      const bytes = Array.from(message.bytes ?? []);
      if (bytes.length === 2 || bytes.length === 10) {
        const delay = Math.max(0, (message.audioTime - currentTime) * sampleRate);
        this.midiQueue.push({
          bytes,
          sample: this.samplePosition + Math.round(delay),
        });
        this.midiQueue.sort((a, b) => a.sample - b.sample);
        this.midiInCount += 1;
      }
    } else if (message.type === "command" && this.config.mode === 2) {
      if (this.handle) this.handleCommand(message);
      else this.pendingCommands.push(message);
    } else if (message.type === "stop") {
      this.dispose();
    }
  }

  handleCommand(message) {
    switch (message.action) {
      case "start":
        if (message.timecode) {
          const [hours = 0, minutes = 0, seconds = 0, frames = 0] =
            message.timecode;
          this.module._tc_generator_locate(
            this.handle,
            hours,
            minutes,
            seconds,
            frames,
          );
        }
        this.module._tc_generator_start(this.handle);
        break;
      case "stop":
        this.module._tc_generator_stop(this.handle);
        break;
      case "locate": {
        const [hours = 0, minutes = 0, seconds = 0, frames = 0] =
          message.timecode ?? [];
        const valid = this.module._tc_generator_locate(
          this.handle,
          hours,
          minutes,
          seconds,
          frames,
        );
        if (!valid) {
          this.port.postMessage({
            type: "error",
            message: "The generator rejected the requested timecode.",
          });
        }
        break;
      }
    }
  }

  views() {
    return {
      input: new Float32Array(this.module.HEAPF32.buffer, this.inputPtr, QUANTUM),
      output: new Float32Array(this.module.HEAPF32.buffer, this.outputPtr, QUANTUM),
      midi: new Uint8Array(this.module.HEAPU8.buffer, this.midiPtr, MIDI_CAPACITY),
      offset: new Uint32Array(this.module.HEAPU32.buffer, this.offsetPtr, 1),
      statusU32: new Uint32Array(this.module.HEAPU32.buffer, this.statusPtr, 10),
      statusF64: new Float64Array(this.module.HEAPF64.buffer, this.statusPtr + 40, 1),
    };
  }

  renderMtcToLtc(output) {
    let cursor = 0;
    const blockEnd = this.samplePosition + QUANTUM;
    while (this.midiQueue.length && this.midiQueue[0].sample < blockEnd) {
      const event = this.midiQueue.shift();
      const offset = Math.max(cursor, event.sample - this.samplePosition);
      this.renderSegment(output, cursor, offset);
      const views = this.views();
      views.midi.set(event.bytes);
      const timestamp = this.samplePosition + offset;
      this.module._tc_process_midi(
        this.handle,
        this.midiPtr,
        event.bytes.length,
        timestamp >>> 0,
        Math.floor(timestamp / 0x100000000) >>> 0,
      );
      cursor = offset;
    }
    this.renderSegment(output, cursor, QUANTUM);
  }

  renderSegment(output, start, end) {
    const frames = end - start;
    if (frames <= 0) return;
    this.module._tc_render_output(this.handle, this.outputPtr, frames);
    output.set(this.views().output.subarray(0, frames), start);
  }

  drainMidi() {
    const views = this.views();
    for (;;) {
      const size = this.module._tc_pop_midi(
        this.handle,
        this.midiPtr,
        MIDI_CAPACITY,
        this.offsetPtr,
      );
      if (!size) break;
      this.port.postMessage({
        type: "midi",
        bytes: Array.from(views.midi.subarray(0, size)),
        audioTime: currentTime + views.offset[0] / sampleRate,
      });
      this.midiOutCount += 1;
    }
  }

  postStatus() {
    this.module._tc_get_status(this.handle, this.statusPtr);
    const { statusU32, statusF64 } = this.views();
    this.port.postMessage({
      type: "status",
      state: statusU32[0],
      timecode: [statusU32[1], statusU32[2], statusU32[3], statusU32[4]],
      direction: new Int32Array(statusU32.buffer, this.statusPtr + 20, 1)[0],
      samplePosition: statusU32[6] + statusU32[7] * 0x100000000,
      droppedEvents: statusU32[8] + statusU32[9] * 0x100000000,
      latencyFrames: statusF64[0],
      inputPeak: this.inputPeak,
      midiInCount: this.midiInCount,
      midiOutCount: this.midiOutCount,
    });
  }

  process(inputs, outputs) {
    try {
      return this.processQuantum(inputs, outputs);
    } catch (error) {
      this.stopped = true;
      this.port.postMessage({
        type: "error",
        message: `AudioWorklet processing failed: ${String(error?.stack ?? error)}`,
      });
      return false;
    }
  }

  processQuantum(inputs, outputs) {
    const channels = outputs[0] ?? [];
    const output = channels[0];
    if (!output) return !this.stopped;
    if (!this.handle || this.stopped) {
      for (const channel of channels) channel.fill(0);
      return !this.stopped;
    }
    if (output.length !== QUANTUM) {
      this.port.postMessage({ type: "error", message: `Unexpected render quantum: ${output.length}` });
      return false;
    }

    if (this.config.mode === 0) {
      const inputChannels = inputs[0] ?? [];
      let input;
      let peak = 0;
      for (const channel of inputChannels) {
        let channelPeak = 0;
        for (let index = 0; index < channel.length; index++) {
          channelPeak = Math.max(channelPeak, Math.abs(channel[index]));
        }
        if (!input || channelPeak > peak) {
          input = channel;
          peak = channelPeak;
        }
      }
      const views = this.views();
      views.input.fill(0);
      if (input) views.input.set(input.subarray(0, QUANTUM));
      output.fill(0);
      this.inputPeak = input ? Math.max(peak, this.inputPeak * 0.9) : -1;
      this.module._tc_process_input(this.handle, this.inputPtr, QUANTUM);
      this.drainMidi();
    } else if (this.config.mode === 1) {
      this.renderMtcToLtc(output);
    } else {
      this.module._tc_render_output(this.handle, this.outputPtr, QUANTUM);
      output.set(this.views().output);
      this.drainMidi();
    }
    for (let channel = 1; channel < channels.length; channel++) channels[channel].set(output);
    this.samplePosition += QUANTUM;
    if (this.statusCountdown-- <= 0) {
      this.postStatus();
      this.statusCountdown = 7;
    }
    return true;
  }

  dispose() {
    if (this.stopped) return;
    this.stopped = true;
    this.pendingCommands.length = 0;
    this.midiQueue.length = 0;
    if (!this.module) return;
    if (this.handle) this.module._tc_destroy(this.handle);
    for (const pointer of [
      this.inputPtr,
      this.outputPtr,
      this.midiPtr,
      this.offsetPtr,
      this.statusPtr,
    ]) {
      if (pointer) this.module._free(pointer);
    }
    this.handle = 0;
  }
}

registerProcessor("timecode-processor", TimecodeProcessor);
