import { createTimecodeNode, type TimecodeMessage } from "timecode-toolkit";

const sampleRate = 48_000;
const workletUrl = `${import.meta.env.BASE_URL}timecode/audio-worklet.js`;

async function renderRoundTrip() {
  const context = new OfflineAudioContext(1, sampleRate, sampleRate);
  const frames = new Set<number>();
  let ready = 0;
  let failure: string | undefined;
  const onMessage = (message: TimecodeMessage) => {
    if (message.type === "ready") ready++;
    if (message.type === "error") failure = message.message;
    if (message.type === "status" && message.state === 1) {
      const [hours, minutes, seconds, frame] = message.timecode;
      if (hours === 1 && minutes === 0 && seconds === 0) frames.add(frame);
    }
  };

  const generator = await createTimecodeNode(context, { workletUrl, mode: 2, rateId: 2, onMessage });
  const decoder = await createTimecodeNode(context, { workletUrl, mode: 0, rateId: 2, onMessage });
  const level = context.createGain();
  level.gain.value = 0.5;
  generator.node.connect(level).connect(context.destination);
  generator.node.connect(decoder.node).connect(context.destination);
  const paused = context.suspend(512 / sampleRate);
  const render = context.startRendering();
  try {
    await paused;
    for (let attempt = 0; ready !== 2 && !failure && attempt < 100; attempt++) {
      await new Promise((resolve) => setTimeout(resolve, 20));
    }
    if (failure || ready !== 2) throw new Error(failure ?? "Worklets refused to initialize");

    generator.command("start", [1, 0, 0, 0]);
    await context.resume();
    const audio = await render;
    for (let attempt = 0; frames.size < 15 && !failure && attempt < 100; attempt++) {
      await new Promise((resolve) => setTimeout(resolve, 20));
    }
    if (failure) throw new Error(failure);
    if (!audio.getChannelData(0).some((sample) => Math.abs(sample) > 0.1) || frames.size < 15) {
      throw new Error(`Expected generated audio and locked LTC frames, got ${frames.size} frames`);
    }
    return `Decoded ${frames.size} LTC frames at 25 fps`;
  } finally {
    if (context.state === "suspended") await context.resume();
    generator.dispose();
    decoder.dispose();
  }
}

const button = document.querySelector("button")!;
const output = document.querySelector("output")!;
button.addEventListener("click", async () => {
  button.disabled = true;
  try {
    output.value = await renderRoundTrip();
  } catch (error) {
    output.value = String(error);
  } finally {
    button.disabled = false;
  }
});
