export function isMtcMessage(data) {
  if (!data) return false;
  if (data.length === 2 && data[0] === 0xf1) return true;
  return (
    data.length === 10 &&
    data[0] === 0xf0 &&
    data[1] === 0x7f &&
    data[3] === 0x01 &&
    data[4] === 0x01 &&
    data[9] === 0xf7
  );
}

export function midiReceivedTimeToAudioTime(receivedTime, now, contextTime) {
  return contextTime + Math.max(0, receivedTime - now) / 1000;
}

export class WebMidi {
  constructor(report) {
    this.report = report;
    this.access = null;
    this.input = null;
    this.output = null;
    this.onMessage = null;
    this.sysex = false;
  }

  async open() {
    if (!navigator.requestMIDIAccess) {
      throw new Error("Web MIDI is not supported by this browser.");
    }
    let sysex = true;
    try {
      this.access = await navigator.requestMIDIAccess({ sysex: true });
    } catch (error) {
      sysex = false;
      this.report(`SysEx unavailable (${error.message}); quarter-frame MIDI remains enabled.`, "warning");
      this.access = await navigator.requestMIDIAccess({ sysex: false });
    }
    this.sysex = sysex;
    this.access.onstatechange = () => this.report("MIDI device list changed.", "info");
    return { sysex, inputs: [...this.access.inputs.values()], outputs: [...this.access.outputs.values()] };
  }

  selectInput(id) {
    if (this.input) this.input.onmidimessage = null;
    this.input = id ? this.access?.inputs.get(id) ?? null : null;
    if (this.input) {
      this.input.onmidimessage = (event) => {
        if (isMtcMessage(event.data)) this.onMessage?.(event);
      };
    }
  }

  selectOutput(id) {
    this.output = id ? this.access?.outputs.get(id) ?? null : null;
  }

  send(bytes, audioTime, context) {
    if (!this.output) return false;
    if (bytes[0] === 0xf0 && !this.sysex) {
      this.report("Full Frame MTC was skipped because SysEx permission is unavailable.", "warning");
      return false;
    }
    const delayMilliseconds = Math.max(0, (audioTime - context.currentTime) * 1000);
    try {
      this.output.send(bytes, performance.now() + delayMilliseconds);
      return true;
    } catch (error) {
      this.report(`MIDI output failed: ${error.message}`, "error");
      return false;
    }
  }

  close() {
    if (!this.access) return;
    if (this.input) this.input.onmidimessage = null;
    this.access.onstatechange = null;
    this.input = null;
    this.output = null;
  }
}
