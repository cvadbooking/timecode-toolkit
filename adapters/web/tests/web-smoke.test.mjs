import test from "node:test";
import assert from "node:assert/strict";

import {
  isMtcMessage,
  midiReceivedTimeToAudioTime,
} from "../web-midi.js";

test("accepts MTC quarter-frame and Full Frame messages", () => {
  assert.equal(isMtcMessage(Uint8Array.of(0xf1, 0x70)), true);
  assert.equal(
    isMtcMessage(Uint8Array.of(0xf0, 0x7f, 0x7f, 0x01, 0x01, 0x60, 1, 2, 3, 0xf7)),
    true,
  );
});

test("rejects unrelated MIDI and malformed SysEx", () => {
  assert.equal(isMtcMessage(Uint8Array.of(0x90, 60, 127)), false);
  assert.equal(isMtcMessage(Uint8Array.of(0xf0, 0x7f, 0x7f, 0x01, 0x01, 0xf7)), false);
});

test("maps Web MIDI timestamps onto the audio clock", () => {
  assert.equal(midiReceivedTimeToAudioTime(1020, 1000, 4.5), 4.52);
  assert.equal(midiReceivedTimeToAudioTime(990, 1000, 4.5), 4.5);
});
