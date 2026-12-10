import { copyFile, mkdir } from "node:fs/promises";

const assets = new URL("./public/timecode/", import.meta.url);
await mkdir(assets, { recursive: true });
for (const name of ["audio-worklet.js", "timecode_wasm.js"]) {
  const source = new URL(import.meta.resolve(`timecode-toolkit/${name}`));
  await copyFile(source, new URL(name, assets));
}
