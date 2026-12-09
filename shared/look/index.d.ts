/* Types for index.js (README.md). */

/** Each engine's picture: what display.js draws for a sound. */
export interface Picture {
  /** 0-95 for a factory slot, -1 from a record. */
  slot: number;
  /** 0 wavetable, 1 FM, 2 granular, 3 bowed. */
  engine: number;
  /** The wavetable's 8 frames, 96 points each, -1..1. */
  frames: number[];
  wave: number;
  wavePressure: number;
  /** FM: six operators' {ratio, level}, operator 6 first. */
  ops: number[];
  /** Granular: size_ms, density, spray, scan, jitter, size/density/spray pressure. */
  grain: number[];
  /** Bowed: material (0 string, 1 bar, 2 glass), modes, bow position, brightness, decay_s. */
  bowed: number[];
}

/** The engine's exports (tools/web_engine/README.md has every call). */
export interface TilesEngine {
  memory: WebAssembly.Memory;
  te_init(): void;
  te_slots(): number;
  te_name(slot: number): number;
  te_engine(slot: number): number;
  te_frames(slot: number): number;
  te_bank_frames?(bank: number): number;
  te_wave(slot: number): number;
  te_fm_ops(slot: number): number;
  te_grain(slot: number): number;
  te_bowed?(slot: number): number;
  te_set_patch(track: number, slot: number): void;
  te_midi(status: number, d1: number, d2: number): void;
  te_render(frames: number): number;
}

export interface Display {
  setPicture(picture: Picture): void;
  /** A note starts: any id (a pad, a MIDI channel), pressure 0-1. */
  press(id: string | number, pressure: number): void;
  move(id: string | number, pressure: number): void;
  release(id: string | number): void;
  releaseAll(): void;
  /** The sound itself for the line in front: TILES's USB audio through an AnalyserNode. */
  setAnalyser(node: AnalyserNode | null): void;
  /** Or its latest samples, if they come another way. */
  setOutput(samples: Float32Array | null): void;
  setReducedMotion(on: boolean): void;
  start(): void;
  stop(): void;
  drawOnce(now?: number): void;
}
export function createDisplay(canvas: HTMLCanvasElement, options?: { reducedMotion?: boolean }): Display;

export function loadEngine(source: string | URL | ArrayBuffer): Promise<TilesEngine>;
export function factorySounds(lib: TilesEngine): { slot: number; name: string; engine: number }[];
export function pictureFromEngine(lib: TilesEngine, slot: number): Picture;
/** Any sound from its 508-byte preset record (PRESET GET). */
export function pictureFromRecord(lib: TilesEngine, record: Uint8Array): Picture;
/** A wavetable's picture: a factory one (0-10) from the engine, an imported one from its 16,384 bytes. */
export function pictureOfWavetable(lib: TilesEngine, bank: number, bytes?: Uint8Array): Picture;
export function recordFromHex(hex: string): Uint8Array;
/** Notes played in the engine on this thread, for the front line in a demo. */
export function engineScope(lib: TilesEngine): {
  setSlot(slot: number): void;
  noteOn(channel: number, note: number, velocity: number): void;
  pressure(channel: number, pressure: number): void;
  noteOff(channel: number, note: number): void;
  render(): Float32Array;
};

export interface Mirror {
  mode: string;
  view: string;
  octave: number;
  key: number;
  scale: number;
  /** Bit n = pad n + 1 touched. */
  touched: number;
  /** Each pad's MIDI note, null for none. */
  notes: (number | null)[];
  quarter: number;
  /** 24 letters: r root, f fifth, t third, a accidental, n other. */
  roles: string;
  /** MIRROR KEYS only: bits 0-5 the six keys held, bit 6 the wheel's click. */
  held: number | null;
  /** MIRROR KEYS only: the six keys' lights, 0-1. */
  lights: number[] | null;
}
export function parseMirror(line: string): Mirror | null;

export interface TouchShape { pressure: number; bend: number }
export interface Face {
  setRoles(roles: string): void;
  setTouched(mask: number): void;
  setKeys(held: number, lights?: number[] | null): void;
  applyMirror(line: string): Mirror | null;
  flash(pad: number): void;
  pads: SVGRectElement[];
  keys: SVGPathElement[];
  keyNames: string[];
  destroy(): void;
}
export function createFace(svg: SVGSVGElement, options?: {
  keys?: boolean;
  reducedMotion?: boolean;
  onPress?: (pad: number, touch: TouchShape) => void;
  onMove?: (pad: number, touch: TouchShape) => void;
  onRelease?: (pad: number) => void;
}): Face;

export interface Knob {
  el: HTMLElement;
  get(): number;
  /** From outside (TILES, MIDI): moves and lights, no onInput. */
  set(value: number): void;
  setLearning(on: boolean): void;
  destroy(): void;
}
export function createKnob(host: HTMLElement, options: {
  label: string;
  sub?: string;
  value?: number;
  def?: number;
  format?: (value: number) => string;
  onInput?: (value: number) => void;
}): Knob;

/** The synth's pictures (lfo.js, envelope.js, filter.js, curve.js): each draws while started. */
interface Picturing { start(): void; stop(): void; }
export const LFO_SHAPES: readonly ["sine", "triangle", "saw", "square", "random"];
export interface Lfo extends Picturing {
  set(changes: Partial<LfoOptions>): void;
  /** A note starts: the cycle from its top, the delay from now. */
  retrigger(): void;
  /** Its value now, -1..1. */
  value(): number;
}
export interface LfoOptions {
  shape: number | string; rate: number; synced: boolean; bpm: number; delay: number; depth: number; reducedMotion: boolean;
}
export function createLfo(canvas: HTMLCanvasElement, options?: Partial<LfoOptions>): Lfo;

export interface EnvelopeOptions { attack: number; hold: number; decay: number; sustain: number; release: number; reducedMotion: boolean; }
export interface Envelope extends Picturing { set(changes: Partial<EnvelopeOptions>): void; noteOn(): void; noteOff(): void; }
export function createEnvelope(canvas: HTMLCanvasElement, options?: Partial<EnvelopeOptions>): Envelope;

export const FILTER_TYPES: readonly ["low-pass", "band-pass", "high-pass", "ladder"];
export interface FilterOptions { type: number | string; cutoff: number; resonance: number; reducedMotion: boolean; }
export interface Filter extends Picturing {
  set(changes: Partial<FilterOptions>): void;
  /** Moves the cutoff by this many octaves now (pressure, a strike, an LFO). */
  moveBy(octaves: number): void;
  cutoff(): number;
}
export function createFilter(canvas: HTMLCanvasElement, options?: Partial<FilterOptions>): Filter;
/** TILES's filters' gain in dB at f Hz (type: FILTER_TYPES' index). */
export function filterGainDb(type: number, cutoff: number, resonance: number, f: number): number;

export interface Curve extends Picturing {
  set(changes: { low?: number; high?: number }): void;
  /** A strike at input x (0-1). */
  strike(x: number): void;
  /** A held input at x (0-1), called as it moves. */
  follow(x: number): void;
  get(): { low: number; high: number };
}
export function createCurve(canvas: HTMLCanvasElement, options?: {
  low?: number; high?: number; onInput?: (low: number, high: number) => void; reducedMotion?: boolean;
}): Curve;
/** TILES's response curve: output 0-1 for input x 0-1. */
export function curveAt(low: number, high: number, x: number): number;
