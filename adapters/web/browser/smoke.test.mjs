import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, resolve } from "node:path";
import { test } from "node:test";
import { chromium } from "playwright-core";

const bundle = resolve(
  process.env.TIMECODE_WEB_DIST ?? "../../build-web/adapters/web/dist",
);
const mime = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css" };

async function serveBundle(prefix, directory = bundle) {
  const assets = new Set();
  const server = createServer(async (request, response) => {
    const path = new URL(request.url, "http://localhost").pathname;
    const asset = path.slice(prefix.length) || "index.html";
    // Serve only the requested mount, without an SPA fallback for missing assets.
    if (path.startsWith(prefix) && /^(?:(?:assets|timecode)\/)?[\w.-]+$/.test(asset) &&
        asset !== "." && asset !== "..") {
      try {
        const content = await readFile(resolve(directory, asset));
        assets.add(path);
        response.writeHead(200, { "Content-Type": mime[extname(asset)] ?? "application/octet-stream" });
        response.end(content);
        return;
      } catch (error) {
        if (error.code !== "ENOENT") {
          response.writeHead(500).end(error.message);
          return;
        }
      }
    }
    response.writeHead(404).end();
  });
  await new Promise((done, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", done);
  });
  return { server, assets };
}

const consumer = process.env.TIMECODE_CONSUMER_DIST;
if (consumer) {
  test("packed TypeScript SDK generates and decodes LTC at a production subpath",
    { timeout: 20_000 }, async (t) => {
      const prefix = "/consumer/";
      const { server } = await serveBundle(prefix, resolve(consumer));
      t.after(() => {
        server.closeAllConnections();
        return new Promise((done) => server.close(done));
      });
      const browser = await chromium.launch({
        executablePath: process.env.TIMECODE_CHROMIUM_EXECUTABLE,
      });
      t.after(() => browser.close());
      const page = await browser.newPage();
      await page.goto(`http://127.0.0.1:${server.address().port}${prefix}`);
      await page.getByRole("button", { name: "Run LTC round trip" }).click();
      await page.waitForFunction(() => document.querySelector("output").value !== "",
        null, { timeout: 10_000 });
      assert.match(await page.locator("output").textContent(), /^Decoded \d+ LTC frames at 25 fps$/);
    });
}

function installAudioCapture() {
  window.deviceRequests = [];
  for (const [target, method] of [
    [navigator, "requestMIDIAccess"],
    [navigator.mediaDevices, "getUserMedia"],
  ]) {
    Object.defineProperty(target, method, { value: () => {
      window.deviceRequests.push(method);
      return Promise.reject(new Error(`Unexpected device request: ${method}`));
    } });
  }

  // Use Chromium's silent sink so its audio clock runs without an OS output device.
  window.AudioContext = class extends AudioContext {
    constructor(options) {
      super({ ...options, sinkId: { type: "none" } });
    }
  };

  // Tap the actual UI-created node without replacing its worklet or its output route.
  window.AudioWorkletNode = class extends AudioWorkletNode {
    constructor(context, name, options) {
      super(context, name, options);
      if (options?.processorOptions?.mode !== 2) return;

      const tap = context.createScriptProcessor(1024, 1, 1);
      const samples = new Float32Array(context.sampleRate);
      let length = 0;
      this.connect(tap);
      tap.connect(context.destination); // The tap's output remains silent.
      tap.onaudioprocess = ({ inputBuffer }) => {
        const block = inputBuffer.getChannelData(0);
        if (length === 0 && !block.some((sample) => Math.abs(sample) > 0.1)) return;
        const chunk = block.subarray(0, samples.length - length);
        samples.set(chunk, length);
        length += chunk.length;
        if (length === samples.length) {
          window.capturedLtc = { samples, sampleRate: context.sampleRate };
          this.disconnect(tap);
          tap.disconnect();
        }
      };
    }
  };
}

async function decodeCapturedAudio(workletUrl) {
  const { samples, sampleRate } = window.capturedLtc;
  const context = new OfflineAudioContext(1, samples.length + 2048, sampleRate);
  await context.audioWorklet.addModule(workletUrl);
  const decoder = new AudioWorkletNode(context, "timecode-processor", {
    processorOptions: { mode: 0, rateId: 2, mappingPolicy: 0, freewheelFrames: 0, amplitude: 0.8 },
  });
  const decoded = [];
  const ready = new Promise((resolve, reject) => {
    const timeout = setTimeout(() => reject(new Error("Offline decoder did not initialize")), 4_000);
    decoder.port.onmessage = ({ data }) => {
      if (data.type === "ready") {
        clearTimeout(timeout);
        resolve();
      } else if (data.type === "error") {
        clearTimeout(timeout);
        reject(new Error(data.message));
      } else if (data.type === "status" && data.state === 1) {
        decoded.push(data.timecode);
      }
    };
  });
  const source = context.createBufferSource();
  source.buffer = context.createBuffer(1, samples.length, sampleRate);
  source.buffer.copyToChannel(samples, 0);
  source.connect(decoder).connect(context.destination);
  source.start(1024 / sampleRate);
  // Let the processor construct, then pause the render clock until WASM is ready.
  const suspended = context.suspend(512 / sampleRate);
  const rendered = context.startRendering();
  await Promise.all([suspended, ready]);
  await context.resume();
  await rendered;
  return decoded;
}

for (const prefix of ["/", "/timecode-toolkit/"]) {
  test(`standalone generator at ${prefix}`, { timeout: 40_000 }, async (t) => {
    const { server, assets } = await serveBundle(prefix);
    t.after(() => {
      server.closeAllConnections();
      return new Promise((done) => server.close(done));
    });
    const browser = await chromium.launch({
      executablePath: process.env.TIMECODE_CHROMIUM_EXECUTABLE,
    });
    t.diagnostic(`Chromium ${browser.version()}`);
    const context = await browser.newContext();
    await context.addInitScript(installAudioCapture);
    const page = await context.newPage();
    page.setDefaultTimeout(8_000);
    const origin = `http://127.0.0.1:${server.address().port}`;
    const errors = [];
    page.on("pageerror", (error) => errors.push(error.message));
    page.on("websocket", (socket) => errors.push(`Unexpected WebSocket: ${socket.url()}`));
    page.on("requestfailed", (request) => errors.push(`Failed request: ${request.url()}`));
    page.on("response", (response) => {
      if (!response.ok()) errors.push(`HTTP ${response.status()}: ${response.url()}`);
    });
    t.after(async () => {
      if (!page.isClosed() && t.passed === false) {
        t.diagnostic(await page.locator("body").innerText({ timeout: 1_000 }));
      }
      if (errors.length) t.diagnostic(errors.join("\n"));
      await browser.close();
    });

    await page.goto(origin + prefix);
    await page.locator("label").filter({ has: page.getByText("Mode", { exact: true }) })
      .locator("select").selectOption("2");
    await page.locator("label").filter({ has: page.getByText("Frame rate", { exact: true }) })
      .locator("select").selectOption("2");
    await page.getByLabel("HH", { exact: true }).fill("1");
    await page.getByRole("button", { name: "Start adapter", exact: true }).click();
    await page.getByText(/AudioWorklet ready at 48000 Hz/).waitFor();
    await page.getByRole("button", { name: "Start", exact: true }).click();
    await page.waitForFunction(() => /^01:00:0[1-9]:\d{2}$/.test(
      document.querySelector(".timecode").textContent,
    ), null, { polling: 50 });
    await page.waitForFunction(() => document.querySelector("meter").value > 0.1);
    await page.waitForFunction(() => Boolean(window.capturedLtc));

    const decoded = await page.evaluate(decodeCapturedAudio, `${prefix}audio-worklet.js`);
    // Lock acquisition can report an isolated candidate before the steady sequence.
    const frames = [];
    for (const [hours, minutes, seconds, frame] of decoded) {
      if (hours === 1 && minutes === 0 && seconds === 0 && frame < 25 &&
          frame > (frames.at(-1) ?? -1)) {
        frames.push(frame);
      }
    }
    assert.ok(frames.length >= 15 && frames[0] <= 5,
      `Expected advancing locked LTC near 01:00:00:00, decoded ${JSON.stringify(decoded)}`);

    await page.getByRole("button", { name: "Stop", exact: true }).click();
    await page.getByText("Unlocked", { exact: true }).first().waitFor();
    await page.waitForFunction(() => document.querySelector("meter").value === 0);
    await page.getByRole("button", { name: "Stop adapter", exact: true }).click();
    await page.getByText("Stopped", { exact: true }).waitFor();
    assert.deepEqual(await page.evaluate(() => window.deviceRequests), []);
    assert.match(await page.locator(".last-error").innerText(), /None$/);
    assert.ok(assets.has(`${prefix}audio-worklet.js`));
    assert.ok(assets.has(`${prefix}timecode_wasm.js`));
    assert.ok([...assets].some((asset) => asset.startsWith(`${prefix}assets/`) && asset.endsWith(".js")));
    assert.ok([...assets].some((asset) => asset.startsWith(`${prefix}assets/`) && asset.endsWith(".css")));
    assert.deepEqual(errors, []);
  });
}
