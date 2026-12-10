const workletLoads = new WeakMap();

export async function createTimecodeNode(context, {
  workletUrl,
  mode,
  rateId,
  mappingPolicy = 0,
  freewheelFrames = 0,
  amplitude = 0.8,
  onMessage,
}) {
  const url = new URL(workletUrl, document.baseURI).href;
  let load = workletLoads.get(context);
  if (load && load.url !== url) {
    throw new Error("This audio context already uses a different Timecode Toolkit worklet URL.");
  }
  if (!load) {
    const ready = context.audioWorklet.addModule(url).catch((error) => {
      workletLoads.delete(context);
      throw error;
    });
    load = { url, ready };
    workletLoads.set(context, load);
  }
  await load.ready;

  const node = new AudioWorkletNode(context, "timecode-processor", {
    numberOfInputs: 1,
    numberOfOutputs: 1,
    outputChannelCount: [1],
    processorOptions: { mode, rateId, mappingPolicy, freewheelFrames, amplitude },
  });
  if (onMessage) {
    node.port.onmessage = ({ data }) => onMessage(data);
  }

  let disposed = false;
  return {
    node,
    command(action, timecode) {
      if (!disposed) node.port.postMessage({ type: "command", action, timecode });
    },
    sendMidi(bytes, audioTime = context.currentTime) {
      if (!disposed) node.port.postMessage({ type: "midi", bytes: Array.from(bytes), audioTime });
    },
    dispose() {
      if (disposed) return;
      disposed = true;
      node.port.postMessage({ type: "stop" });
      node.port.onmessage = null;
      node.disconnect();
    },
  };
}
