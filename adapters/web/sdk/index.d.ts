export type Timecode = readonly [hours: number, minutes: number, seconds: number, frames: number];
export type TimecodeMode = 0 | 1 | 2;
export type FrameRateId = 0 | 1 | 2 | 3 | 4 | 5;
export type MtcMappingPolicy = 0 | 1 | 2;

export type TimecodeMessage =
  | { type: "ready"; sampleRate: number }
  | { type: "error"; message: string }
  | { type: "midi"; bytes: number[]; audioTime: number }
  | {
      type: "status";
      state: 0 | 1 | 2 | 3;
      timecode: Timecode;
      direction: -1 | 0 | 1;
      samplePosition: number;
      droppedEvents: number;
      latencyFrames: number;
      inputPeak: number;
      midiInCount: number;
      midiOutCount: number;
    };

export interface TimecodeNodeOptions {
  workletUrl: string | URL;
  mode: TimecodeMode;
  rateId: FrameRateId;
  mappingPolicy?: MtcMappingPolicy;
  freewheelFrames?: number;
  amplitude?: number;
  onMessage?: (message: TimecodeMessage) => void;
}

export interface TimecodeNode {
  readonly node: AudioWorkletNode;
  command(action: "start", timecode?: Timecode): void;
  command(action: "locate", timecode: Timecode): void;
  command(action: "stop"): void;
  sendMidi(bytes: ArrayLike<number>, audioTime?: number): void;
  dispose(): void;
}

/** Load the worklet and create its audio node. The ready event signals WASM initialization. */
export function createTimecodeNode(context: BaseAudioContext, options: TimecodeNodeOptions): Promise<TimecodeNode>;
