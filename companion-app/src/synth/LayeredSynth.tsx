import { SentiaLfoView, normalizeSentiaLfoShape } from './SentiaLfoView'
import { SynthToolbarActions } from './SynthToolbarLayout'
import { useEffect, useRef, useState } from "react";
import type { ReactNode } from "react";
import processorSource from "./layeredProcessor.js?raw";
import { connectTilesMidi, midiVoiceId } from "./midiInput";
import "./LayeredSynth.css";

const kinds = ["Wavetable", "FM", "Granular", "Bowed"] as const;
type Engine = (typeof kinds)[number];
const labels: Record<Engine, string[]> = {
  Wavetable: ["Position", "Unison", "Detune", "Drive"],
  FM: ["Ratio", "Index", "Feedback", "Harmonics"],
  Granular: ["Size", "Density", "Position", "Spread"],
  Bowed: ["Pressure", "Speed", "Brightness", "Damping"],
};
const defaults: Record<Engine, number[]> = {
  Wavetable: [0.62, 0, 0.15, 0.05],
  FM: [0.2, 0.34, 0.08, 0],
  Granular: [0.35, 0.45, 0.3, 0.2],
  Bowed: [0.55, 0.42, 0.5, 0.25],
};
type Layer = {
  id: string;
  engine: Engine;
  enabled: boolean;
  level: number;
  pan: number;
  mute: boolean;
  solo: boolean;
  transpose: number;
  detune: number;
  params: Record<Engine, number[]>;
};
type Env = {
  enabled: boolean;
  attack: number;
  decay: number;
  sustain: number;
  release: number;
  amount: number;
};
type Lfo = { enabled: boolean; wave: string; rate: number };
type Route = {
  id: string;
  enabled: boolean;
  source: string;
  target: string;
  amount: number;
};
type Filter = {
  enabled: boolean;
  mode: string;
  cutoff: number;
  resonance: number;
  drive: number;
  voice1: number;
  voice2: number;
};
type Seq = {
  enabled: boolean;
  mode: "Arp" | "Sequence";
  bpm: number;
  gate: number;
  steps: number[];
  pattern: boolean[];
};
const algorithmKinds = [
  "Bloom",
  "Prism",
  "Resonance",
  "Pulse",
  "Fracture",
] as const;
type AlgorithmKind = (typeof algorithmKinds)[number];
type Algorithm = {
  enabled: boolean;
  kind: AlgorithmKind;
  voice1: number;
  voice2: number;
};
const algorithmInfo: Record<
  AlgorithmKind,
  { description: string; stages: string[] }
> = {
  Bloom: {
    description:
      "Slowly unfolding layers with drifting delay taps and a soft swell.",
    stages: ["Source", "Drift + swell", "Layered taps"],
  },
  Prism: {
    description:
      "Pitch-related ring modulation and folding create animated metallic harmonics.",
    stages: ["Source", "Ring modulation", "Harmonic fold"],
  },
  Resonance: {
    description:
      "Two tuned feedback resonators add a ringing, physical character.",
    stages: ["Source", "Tuned combs", "Resonant blend"],
  },
  Pulse: {
    description:
      "Interlocking pulses and a short echo turn a sustained note into a pattern.",
    stages: ["Source", "Rhythmic gates", "Pattern echo"],
  },
  Fracture: {
    description:
      "Stepped sampling, quantization and irregular gates create broken textures.",
    stages: ["Source", "Sample + hold", "Fragment gates"],
  },
};
type Patch = {
  version: 1;
  name: string;
  voices: Layer[];
  mixer: { enabled: boolean; noise: number };
  algorithm: Algorithm;
  filter: Filter;
  filter2: Filter;
  seq: Seq;
  amp: Env;
  env: Env;
  lfos: Lfo[];
  matrix: { enabled: boolean };
  routes: Route[];
  fx: {
    enabled: boolean;
    time: number;
    feedback: number;
    mix: number;
    reverb: number;
    ensemble: number;
  };
  master: number;
};
const uid = () =>
  `${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 9)}`;
const clamp = (n: number, a = 0, b = 1) => Math.max(a, Math.min(b, n));
const copy = <T,>(v: T): T => JSON.parse(JSON.stringify(v)) as T;
const newLayer = (engine: Engine = "Wavetable"): Layer => ({
  id: uid(),
  engine,
  enabled: true,
  level: 0.65,
  pan: 0,
  mute: false,
  solo: false,
  transpose: 0,
  detune: 0,
  params: copy(defaults),
});
const initial = (): Patch => ({
  version: 1,
  name: "New layered sound",
  voices: [newLayer(), { ...newLayer("FM"), enabled: false }],
  mixer: { enabled: true, noise: 0 },
  algorithm: { enabled: false, kind: "Bloom", voice1: 0.5, voice2: 0.5 },
  filter: {
    enabled: true,
    mode: "Lowpass",
    cutoff: 3500,
    resonance: 0.15,
    drive: 0,
    voice1: 1,
    voice2: 1,
  },
  filter2: {
    enabled: false,
    mode: "Lowpass",
    cutoff: 6000,
    resonance: 0.15,
    drive: 0,
    voice1: 1,
    voice2: 1,
  },
  seq: {
    enabled: false,
    mode: "Arp",
    bpm: 120,
    gate: 0.65,
    steps: [0, 0, 7, 0, 12, 0, 7, 0],
    pattern: Array(8).fill(true),
  },
  amp: {
    enabled: true,
    attack: 0.06,
    decay: 0.35,
    sustain: 0.75,
    release: 0.5,
    amount: 1,
  },
  env: {
    enabled: true,
    attack: 0.1,
    decay: 0.45,
    sustain: 0.25,
    release: 0.4,
    amount: 0.15,
  },
  lfos: [
    { enabled: true, wave: "Sine", rate: 1.1 },
    { enabled: false, wave: "Triangle", rate: 0.24 },
  ],
  matrix: { enabled: true },
  routes: [],
  fx: {
    enabled: false,
    time: 0.32,
    feedback: 0.35,
    mix: 0.25,
    reverb: 0,
    ensemble: 0,
  },
  master: 0.6,
});
const sources = [
  "LFO 1",
  "LFO 2",
  "Filter Env",
  "Amp Env",
  "Velocity",
  "Pressure",
];
const waves = ["Sine", "Triangle", "Square", "Saw"];
const modes = ["Lowpass", "Highpass", "Bandpass"];
const targets = (p: Patch) => [
  { value: "cutoff", label: "Filter 1 · Cutoff" },
  { value: "resonance", label: "Filter 1 · Resonance" },
  { value: "cutoff2", label: "Filter 2 · Cutoff" },
  { value: "resonance2", label: "Filter 2 · Resonance" },
  { value: "noise", label: "Mixer · Noise" },
  { value: "algorithm1", label: "Algorithms · Voice 1 Amount" },
  { value: "algorithm2", label: "Algorithms · Voice 2 Amount" },
  { value: "amp", label: "Amp · Level" },
  ...p.voices.flatMap((v, i) => {
    const prefix = `${v.id}:`,
      name = `Voice ${i + 1} · `;
    return [
      ...labels[v.engine].map((l, j) => ({
        value: prefix + "p" + j,
        label: name + l,
      })),
      ...["Pitch", "Level", "Pan"].map((l) => ({
        value: prefix + l.toLowerCase(),
        label: name + l,
      })),
    ];
  }),
];
// JSON imports are reconstructed from an allowlist; no arbitrary objects reach the processor.
function loadPatch(input: unknown): Patch {
  if (!input || typeof input !== "object") throw Error("Not a layered preset");
  const o = input as Record<string, unknown>;
  if (
    o.version !== 1 ||
    !Array.isArray(o.voices) ||
    o.voices.length > 4 ||
    o.voices.length < 1
  )
    throw Error("Unsupported layered preset");
  if (o.voices.length > 2)
    throw Error(
      "This two-voice layout cannot load a preset with more than two voices. Your file has not been changed.",
    );
  const obj = (v: unknown) =>
    v && typeof v === "object" ? (v as Record<string, unknown>) : {};
  const n = (v: unknown, d: number, a = 0, b = 1) =>
    typeof v === "number" && Number.isFinite(v) ? clamp(v, a, b) : d;
  const b = (v: unknown, d: boolean) => (typeof v === "boolean" ? v : d);
  const option = <T extends string>(v: unknown, opts: readonly T[], d: T): T =>
    opts.includes(v as T) ? (v as T) : d;
  const p = initial();
  p.name = typeof o.name === "string" ? o.name.slice(0, 80) : p.name;
  p.master = n(o.master, p.master);
  const ids = new Map<string, string>();
  p.voices = o.voices.map((raw) => {
    const v = obj(raw),
      l = newLayer(option(v.engine, kinds, "Wavetable"));
    if (typeof v.id === "string" && !ids.has(v.id)) ids.set(v.id, l.id);
    l.enabled = b(v.enabled, true);
    l.level = n(v.level, 0.65);
    l.pan = n(v.pan, 0, -1, 1);
    l.mute = b(v.mute, false);
    l.solo = b(v.solo, false);
    l.transpose = Math.round(n(v.transpose, 0, -24, 24));
    l.detune = n(v.detune, 0, -50, 50);
    const par = obj(v.params);
    for (const k of kinds) {
      const arr = par[k];
      if (Array.isArray(arr))
        l.params[k] = defaults[k].map((d, i) => n(arr[i], d));
    }
    return l;
  });
  if (p.voices.length === 1)
    p.voices.push({ ...newLayer("FM"), enabled: false });
  const envelope = (raw: unknown, d: Env): Env => {
    const e = obj(raw);
    return {
      enabled: b(e.enabled, d.enabled),
      attack: n(e.attack, d.attack, 0.005, 5),
      decay: n(e.decay, d.decay, 0.005, 5),
      sustain: n(e.sustain, d.sustain),
      release: n(e.release, d.release, 0.005, 8),
      amount: n(e.amount, d.amount, -1, 1),
    };
  };
  p.amp = envelope(o.amp, p.amp);
  p.env = envelope(o.env, p.env);
  const filter = (raw: unknown, d: Filter): Filter => {
    const f = obj(raw);
    return {
      enabled: b(f.enabled, d.enabled),
      mode: option(f.mode, modes, d.mode),
      cutoff: n(f.cutoff, d.cutoff, 30, 12000),
      resonance: n(f.resonance, d.resonance),
      drive: n(f.drive, d.drive),
      voice1: n(f.voice1, d.voice1),
      voice2: n(f.voice2, d.voice2),
    };
  };
  p.filter = filter(o.filter, p.filter);
  p.filter2 = filter(o.filter2, p.filter2);
  p.mixer.enabled = b(obj(o.mixer).enabled, true);
  p.mixer.noise = n(obj(o.mixer).noise, 0);
  p.matrix.enabled = b(obj(o.matrix).enabled, true);
  const fx = obj(o.fx);
  p.fx = {
    enabled: b(fx.enabled, false),
    time: n(fx.time, 0.32, 0.03, 1.2),
    feedback: n(fx.feedback, 0.35, 0, 0.85),
    mix: n(fx.mix, 0.25),
    reverb: n(fx.reverb, 0),
    ensemble: n(fx.ensemble, 0),
  };
  const alg = obj(o.algorithm);
  p.algorithm = {
    enabled: b(alg.enabled, false),
    kind: option(alg.kind, algorithmKinds, "Bloom"),
    voice1: n(alg.voice1, 0.5),
    voice2: n(alg.voice2, 0.5),
  };
  const seq = obj(o.seq),
    steps = seq.steps,
    pattern = seq.pattern;
  p.seq = {
    enabled: b(seq.enabled, false),
    mode: option(seq.mode, ["Arp", "Sequence"] as const, "Arp"),
    bpm: n(seq.bpm, 120, 40, 240),
    gate: n(seq.gate, 0.65, 0.1, 0.95),
    steps: p.seq.steps.map((d, i) =>
      Array.isArray(steps) ? Math.round(n(steps[i], d, -24, 24)) : d,
    ),
    pattern: p.seq.pattern.map((d, i) =>
      Array.isArray(pattern) ? b(pattern[i], d) : d,
    ),
  };
  const lfos = Array.isArray(o.lfos) ? o.lfos : [];
  p.lfos = p.lfos.map((d, i) => {
    const l = obj(lfos[i]);
    return {
      enabled: b(l.enabled, d.enabled),
      wave: option(l.wave, waves, d.wave),
      rate: n(l.rate, d.rate, 0.03, 20),
    };
  });
  const valid = new Set(targets(p).map((t) => t.value));
  p.routes = (Array.isArray(o.routes) ? o.routes.slice(0, 24) : []).flatMap(
    (raw) => {
      const r = obj(raw);
      let target = typeof r.target === "string" ? r.target : "";
      if (target.includes(":")) {
        const [id, key] = target.split(":");
        target = `${ids.get(id) ?? ""}:${key}`;
      }
      if (!valid.has(target)) return [];
      return [
        {
          id: uid(),
          enabled: b(r.enabled, true),
          source: option(r.source, sources, "LFO 1"),
          target,
          amount: n(r.amount, 0.25, -1, 1),
        },
      ];
    },
  );
  return p;
}
function Power({
  on,
  change,
  label,
}: {
  on: boolean;
  change: () => void;
  label: string;
}) {
  return (
    <button
      className="ls-power"
      type="button"
      aria-label={`${label} power`}
      aria-pressed={on}
      title={on ? "Disable " + label : "Enable " + label}
      onClick={change}
    >
      <svg
        viewBox="0 0 20 20"
        width="15"
        height="15"
        fill="none"
        stroke="currentColor"
        strokeWidth="1.7"
        strokeLinecap="round"
      >
        <path d="M10 2.5v7M5 5a7 7 0 1 0 10 0" />
      </svg>
    </button>
  );
}
function Panel({
  title,
  on,
  toggle,
  extra,
  children,
  cls = "",
}: {
  title: string;
  on: boolean;
  toggle: () => void;
  extra?: ReactNode;
  children: ReactNode;
  cls?: string;
}) {
  return (
    <section className={`ls-panel ${cls}`}>
      <header>
        <h3>{title}</h3>
        <div>
          {extra}
          <Power on={on} change={toggle} label={title} />
        </div>
      </header>
      <div className={`ls-body ${on ? "" : "ls-off"}`}>
        <fieldset disabled={!on}>{children}</fieldset>
      </div>
    </section>
  );
}
function Dial({
  label,
  value,
  min = 0,
  max = 1,
  step = 0.01,
  change,
  format,
}: {
  label: string;
  value: number;
  min?: number;
  max?: number;
  step?: number;
  change: (v: number) => void;
  format?: (v: number) => string;
}) {
  const drag = useRef<{ y: number; v: number } | null>(null);
  const q = clamp((value - min) / (max - min));
  return (
    <label
      className="ls-dial"
      title={`${label}: ${format ? format(value) : value.toFixed(2)}`}
    >
      <svg
        viewBox="0 0 40 40"
        onPointerDown={(e) => {
          drag.current = { y: e.clientY, v: value };
          e.currentTarget.setPointerCapture(e.pointerId);
        }}
        onPointerMove={(e) => {
          if (drag.current) {
            const n =
              drag.current.v +
              ((drag.current.y - e.clientY) * (max - min)) / 120;
            change(clamp(Math.round(n / step) * step, min, max));
          }
        }}
        onPointerUp={() => {
          drag.current = null;
        }}
        onPointerCancel={() => {
          drag.current = null;
        }}
      >
        <path
          d="M7 32 A17 17 0 1 1 33 32"
          fill="none"
          stroke="var(--sentia-line)"
          strokeWidth="2"
        />
        <path
          d="M7 32 A17 17 0 1 1 33 32"
          pathLength="100"
          strokeDasharray={`${q * 100} 100`}
          fill="none"
          stroke="var(--sentia-control)"
          strokeWidth="2"
        />
        <circle
          cx="20"
          cy="20"
          r="12"
          fill="var(--sentia-recess)"
          stroke="var(--sentia-line)"
        />
        <path
          d="M20 9v6"
          transform={`rotate(${q * 270 - 135} 20 20)`}
          stroke="var(--sentia-ice)"
          strokeWidth="2"
          strokeLinecap="round"
        />
      </svg>
      <span>{label}</span>
      <input
        aria-label={label}
        type="range"
        value={value}
        min={min}
        max={max}
        step={step}
        onChange={(e) => change(+e.target.value)}
      />
    </label>
  );
}
function Visual({ layer }: { layer: Layer }) {
  const [a, b, c, d] = layer.params[layer.engine];
  const path = Array.from({ length: 128 }, (_, i) => {
    const t = (i / 127) * Math.PI * 6;
    let y = 0;
    if (layer.engine === "Wavetable") {
      const k = a * 3;
      const shapes = [
        Math.sin(t),
        (2 / Math.PI) * Math.asin(Math.sin(t)),
        2 * (t / (2 * Math.PI) - Math.floor(t / (2 * Math.PI) + 0.5)),
        Math.sin(t) > 0 ? 1 : -1,
      ];
      const j = Math.min(2, Math.floor(k));
      y = shapes[j] * (1 - k + j) + shapes[j + 1] * (k - j);
      y = Math.tanh(y * (1 + d * 5));
    } else if (layer.engine === "FM")
      y = Math.sin(t + b * 5 * Math.sin(t * (0.5 + Math.round(a * 15) / 2)));
    else if (layer.engine === "Granular")
      y =
        Math.sin(t * 4 + c * 6) *
        Math.pow(Math.sin(t * (0.35 + b)), 2) *
        (1 - a * 0.4);
    else
      y =
        Math.tanh(Math.sin(t) * (0.6 + a * 3)) * (0.8 - d * 0.4) +
        Math.sin(t * 3) * c * 0.12;
    return `${i ? "L" : "M"}${i * 1.57} ${35 - y * 26}`;
  }).join(" ");
  return (
    <svg
      className="ls-visual"
      viewBox="0 0 200 70"
      role="img"
      aria-label={`${layer.engine} illustrative waveform`}
    >
      <path
        d="M0 35H200 M50 0V70 M100 0V70 M150 0V70"
        stroke="var(--sentia-line)"
        strokeWidth=".6"
      />
      <path
        d={path}
        fill="none"
        stroke="var(--sentia-control)"
        strokeWidth="1.3"
      />
    </svg>
  );
}
function Envelope({
  value,
  change,
  filter = false,
}: {
  value: Env;
  change: (v: Partial<Env>) => void;
  filter?: boolean;
}) {
  const a = value.attack,
    d = value.decay,
    r = value.release,
    t = a + d + r + 0.5,
    x = (n: number) => 5 + (190 * n) / t,
    y = 56 - 48 * value.sustain;
  return (
    <>
      <svg viewBox="0 0 200 60" className="ls-visual">
        <path
          d={`M5 56 L${x(a)} 8 L${x(a + d)} ${y} L${x(a + d + 0.5)} ${y} L195 56 Z`}
          fill="var(--sentia-surface)"
          stroke="var(--sentia-control)"
        />
      </svg>
      <div className="ls-dials">
        {(["attack", "decay", "sustain", "release"] as const).map((k) => (
          <Dial
            key={k}
            label={k[0].toUpperCase() + k.slice(1)}
            value={value[k]}
            min={k === "sustain" ? 0 : 0.005}
            max={k === "sustain" ? 1 : k === "release" ? 8 : 5}
            change={(v) => change({ [k]: v })}
          />
        ))}
        {filter && (
          <Dial
            label="Amount"
            value={value.amount}
            min={-1}
            change={(v) => change({ amount: v })}
          />
        )}
      </div>
    </>
  );
}
function FilterModule({
  title,
  cls,
  value,
  change,
}: {
  title: string;
  cls: string;
  value: Filter;
  change: (v: Partial<Filter>) => void;
}) {
  return (
    <Panel
      title={title}
      cls={cls}
      on={value.enabled}
      toggle={() => change({ enabled: !value.enabled })}
    >
      <select
        aria-label={`${title} type`}
        value={value.mode}
        onChange={(e) => change({ mode: e.target.value })}
      >
        {modes.map((m) => (
          <option key={m}>{m}</option>
        ))}
      </select>
      <svg
        viewBox="0 0 200 70"
        className="ls-visual"
        role="img"
        aria-label={`${title} illustrative response`}
      >
        <path
          d="M0 35H200 M50 0V70 M100 0V70 M150 0V70"
          stroke="var(--sentia-line)"
          strokeWidth=".6"
        />
        <path
          d={Array.from({ length: 101 }, (_, i) => {
            const f = 30 * 400 ** (i / 100),
              r = f / value.cutoff,
              q = 0.5 + value.resonance * 5,
              den = Math.sqrt((1 - r * r) ** 2 + (r / q) ** 2),
              y =
                value.mode === "Highpass"
                  ? (r * r) / den
                  : value.mode === "Bandpass"
                    ? r / q / den
                    : 1 / den;
            return `${i ? "L" : "M"}${i * 2} ${65 - 55 * clamp(y)}`;
          }).join(" ")}
          stroke="var(--sentia-control)"
          fill="none"
        />
      </svg>
      <div className="ls-dials">
        <Dial
          label="Cutoff"
          min={Math.log(30)}
          max={Math.log(12000)}
          step={0.01}
          value={Math.log(value.cutoff)}
          format={(v) => `${Math.round(Math.exp(v))} Hz`}
          change={(v) => change({ cutoff: Math.exp(v) })}
        />
        <Dial
          label="Resonance"
          value={value.resonance}
          change={(v) => change({ resonance: v })}
        />
        <Dial
          label="Drive"
          value={value.drive}
          change={(v) => change({ drive: v })}
        />
        <Dial
          label="Voice 1"
          value={value.voice1}
          format={(v) => `${Math.round(v * 100)}%`}
          change={(v) => change({ voice1: v })}
        />
        <Dial
          label="Voice 2"
          value={value.voice2}
          format={(v) => `${Math.round(v * 100)}%`}
          change={(v) => change({ voice2: v })}
        />
      </div>
    </Panel>
  );
}
const keyboard = [
  "a",
  "w",
  "s",
  "e",
  "d",
  "f",
  "t",
  "g",
  "y",
  "h",
  "u",
  "j",
  "k",
];
const names = [
  "C",
  "C♯",
  "D",
  "D♯",
  "E",
  "F",
  "F♯",
  "G",
  "G♯",
  "A",
  "A♯",
  "B",
  "C",
];
type Props = {
  active: boolean;
  deviceMidiPreview?: boolean;
  deviceMidiPortId?: string;
};
export function LayeredSynth({
  active,
  deviceMidiPreview = false,
  deviceMidiPortId = "",
}: Props) {
  const [patch, setPatch] = useState<Patch>(initial),
    [ready, setReady] = useState(false),
    [status, setStatus] = useState("Enable audio to audition"),
    [midiStatus, setMidiStatus] = useState("MIDI preview disabled"),
    [octave, setOctave] = useState(4),
    [velocity, setVelocity] = useState(0.8),
    [held, setHeld] = useState<number[]>([]),
    [meter, setMeter] = useState(0),
    [noteCount, setNoteCount] = useState(0),
    [sampleName, setSampleName] = useState("Built-in texture");
  const ctx = useRef<AudioContext | null>(null),
    node = useRef<AudioWorkletNode | null>(null),
    starting = useRef(false),
    disposed = useRef(false),
    patchRef = useRef(patch),
    control = useRef({ active, ready, octave, velocity }),
    pressed = useRef(new Map<number, number>()),
    midi = useRef(new Map<number, { channel: number; note: number }>()),
    importFile = useRef<HTMLInputElement>(null),
    sampleFile = useRef<HTMLInputElement>(null);
  patchRef.current = patch;
  control.current = { active, ready, octave, velocity };
  const send = (msg: object) => node.current?.port.postMessage(msg);
  const redrawHeld = () => setHeld([...new Set(pressed.current.values())]);
  function noteOn(id: number, note: number, vel: number) {
    if (!control.current.active || !control.current.ready) return;
    pressed.current.set(id, note);
    send({ type: "on", id, note, vel });
    redrawHeld();
  }
  function noteOff(id: number) {
    if (!pressed.current.delete(id)) return;
    send({ type: "off", id });
    redrawHeld();
  }
  function panic() {
    send({ type: "panic" });
    pressed.current.clear();
    midi.current.clear();
    setHeld([]);
    setMeter(0);
    setNoteCount(0);
  }
  async function start() {
    if (starting.current) return;
    starting.current = true;
    try {
      if (!ctx.current) {
        const c = new AudioContext();
        ctx.current = c;
        const url = URL.createObjectURL(
          new Blob([processorSource], { type: "text/javascript" }),
        );
        try {
          await c.audioWorklet.addModule(url);
        } finally {
          URL.revokeObjectURL(url);
        }
        if (disposed.current) return;
        const n = new AudioWorkletNode(c, "sentia-layered", {
          numberOfInputs: 0,
          numberOfOutputs: 1,
          outputChannelCount: [2],
        });
        node.current = n;
        n.port.onmessage = ({ data }) => {
          if (data.type === "meter") {
            setMeter(data.level);
            setNoteCount(data.notes);
          }
        };
        n.connect(c.destination);
        n.port.postMessage({ type: "patch", patch: patchRef.current });
      }
      await ctx.current.resume();
      if (disposed.current) return;
      if (!control.current.active) {
        await ctx.current.suspend();
        setReady(false);
        return;
      }
      setReady(true);
      setStatus("Local stereo audio ready");
    } catch (e) {
      setStatus(String(e));
      node.current?.disconnect();
      node.current = null;
      const c = ctx.current;
      ctx.current = null;
      if (c) void c.close().catch(() => {});
      setReady(false);
    } finally {
      starting.current = false;
    }
  }
  function stop() {
    panic();
    setReady(false);
    void ctx.current?.suspend();
    setStatus("Audio disabled");
  }
  useEffect(() => {
    send({ type: "patch", patch });
  }, [patch]);
  useEffect(() => {
    if (!active) {
      panic();
      setReady(false);
      void ctx.current?.suspend();
      setStatus("Enable audio to audition");
    }
  }, [active]);
  useEffect(() => {
    disposed.current = false;
    return () => {
      disposed.current = true;
      node.current?.disconnect();
      node.current = null;
      const c = ctx.current;
      ctx.current = null;
      if (c) void c.close().catch(() => {});
    };
  }, []);
  useEffect(() => {
    const keys = new Map<string, number>();
    const down = (e: KeyboardEvent) => {
      const c = control.current,
        k = e.key.toLowerCase(),
        i = keyboard.indexOf(k);
      if (
        !c.active ||
        !c.ready ||
        e.repeat ||
        i < 0 ||
        e.ctrlKey ||
        e.metaKey ||
        e.altKey ||
        /INPUT|SELECT|TEXTAREA|BUTTON/.test((e.target as HTMLElement)?.tagName)
      )
        return;
      e.preventDefault();
      const n = (c.octave + 1) * 12 + i;
      keys.set(k, n);
      noteOn(n, n, c.velocity);
    };
    const up = (e: KeyboardEvent) => {
      const k = e.key.toLowerCase(),
        n = keys.get(k);
      if (n !== undefined) {
        keys.delete(k);
        noteOff(n);
      }
    };
    const blur = () => {
      keys.clear();
      panic();
    };
    window.addEventListener("keydown", down);
    window.addEventListener("keyup", up);
    window.addEventListener("blur", blur);
    return () => {
      window.removeEventListener("keydown", down);
      window.removeEventListener("keyup", up);
      window.removeEventListener("blur", blur);
    };
  }, []);
  useEffect(() => {
    if (!active || !deviceMidiPreview) {
      setMidiStatus("MIDI preview disabled");
      return;
    }
    const release = (ch: number, n: number) => {
      const id = midiVoiceId(ch, n);
      midi.current.delete(id);
      noteOff(id);
    };
    return connectTilesMidi(
      {
        status: setMidiStatus,
        reset: () => {
          for (const id of midi.current.keys()) noteOff(id);
          midi.current.clear();
        },
        noteOn: (ch, n, vel) => {
          if (!control.current.ready) return;
          const id = midiVoiceId(ch, n);
          midi.current.set(id, { channel: ch, note: n });
          noteOn(id, n, vel);
        },
        noteOff: release,
        pressure: (ch, value) => {
          for (const [id, v] of midi.current)
            if (v.channel === ch) send({ type: "pressure", id, value });
        },
        allNotesOff: (ch) => {
          for (const v of [...midi.current.values()])
            if (v.channel === ch) release(ch, v.note);
        },
      },
      deviceMidiPortId,
    );
  }, [active, deviceMidiPreview, deviceMidiPortId]);
  function layer(id: string, v: Partial<Layer>) {
    setPatch((p) => ({
      ...p,
      voices: p.voices.map((l) => (l.id === id ? { ...l, ...v } : l)),
    }));
  }
  function engineParam(id: string, k: Engine, index: number, value: number) {
    setPatch((p) => ({
      ...p,
      voices: p.voices.map((l) =>
        l.id === id
          ? {
              ...l,
              params: {
                ...l.params,
                [k]: l.params[k].map((v, i) => (i === index ? value : v)),
              },
            }
          : l,
      ),
    }));
  }
  function changeEngine(id: string, engine: Engine) {
    setPatch((p) => ({
      ...p,
      voices: p.voices.map((v) => (v.id === id ? { ...v, engine } : v)),
      routes: p.routes.filter((r) => !r.target.startsWith(id + ":p")),
    }));
  }
  function route(id: string, v: Partial<Route>) {
    setPatch((p) => ({
      ...p,
      routes: p.routes.map((r) => (r.id === id ? { ...r, ...v } : r)),
    }));
  }
  function save() {
    const url = URL.createObjectURL(
      new Blob([JSON.stringify(patch, null, 2)], { type: "application/json" }),
    );
    const a = document.createElement("a");
    a.href = url;
    a.download =
      (patch.name.replace(/[^a-z0-9 _-]/gi, "").trim() || "layered-sound") +
      ".tileslayer.json";
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    setStatus("Preset exported; external samples are not embedded");
  }
  async function load(file?: File) {
    if (!file) return;
    try {
      const p = loadPatch(JSON.parse(await file.text()));
      panic();
      setPatch(p);
      send({ type: "sample" });
      setSampleName("Built-in texture");
      setStatus("Layered preset loaded");
    } catch (e) {
      setStatus(String(e));
    }
  }
  async function loadSample(file?: File) {
    if (!file) return;
    if (!ctx.current || !node.current) {
      setStatus("Enable audio before importing a sample");
      return;
    }
    try {
      if (file.size > 30 * 1024 * 1024)
        throw Error("Choose a sample smaller than 30 MB");
      const audio = await ctx.current.decodeAudioData(await file.arrayBuffer());
      const size = Math.min(audio.length, audio.sampleRate * 10);
      const data = new Float32Array(size);
      for (let c = 0; c < audio.numberOfChannels; c++) {
        const channel = audio.getChannelData(c);
        for (let i = 0; i < size; i++)
          data[i] += channel[i] / audio.numberOfChannels;
      }
      node.current?.port.postMessage({ type: "sample", sample: data }, [
        data.buffer,
      ]);
      setSampleName(file.name);
      setStatus("Sample loaded (first 10 seconds, mono)");
    } catch (e) {
      setStatus(String(e));
    }
  }
  const dial = (
    label: string,
    value: number,
    change: (v: number) => void,
    min = 0,
    max = 1,
    step = 0.01,
  ) => <Dial {...{ label, value, change, min, max, step }} />;
  const addRoute = (source: string) =>
    setPatch((p) =>
      p.routes.length >= 24
        ? p
        : {
            ...p,
            routes: [
              ...p.routes,
              {
                id: uid(),
                enabled: true,
                source,
                target: "cutoff",
                amount: 0.25,
              },
            ],
          },
    );
  const routeRows = (group: string[]) =>
    patch.routes
      .filter((r) => group.includes(r.source))
      .map((r) => (
        <div className="ls-route" key={r.id}>
          <Power
            on={r.enabled}
            label="Route"
            change={() => route(r.id, { enabled: !r.enabled })}
          />
          <select
            aria-label="Modulation source"
            value={r.source}
            onChange={(e) => route(r.id, { source: e.target.value })}
          >
            {sources.map((s) => (
              <option key={s}>{s}</option>
            ))}
          </select>
          <select
            aria-label="Modulation destination"
            value={r.target}
            onChange={(e) => route(r.id, { target: e.target.value })}
          >
            {targets(patch).map((t) => (
              <option key={t.value} value={t.value}>
                {t.label}
              </option>
            ))}
          </select>
          <input
            aria-label="Modulation amount"
            type="range"
            min="-1"
            max="1"
            step=".01"
            value={r.amount}
            onChange={(e) => route(r.id, { amount: +e.target.value })}
          />
          <small>{Math.round(r.amount * 100)}%</small>
          <button
            aria-label="Remove route"
            onClick={() =>
              setPatch((p) => ({
                ...p,
                routes: p.routes.filter((x) => x.id !== r.id),
              }))
            }
          >
            ×
          </button>
        </div>
      ));
  const updateSeq = (v: Partial<Seq>) =>
    setPatch((p) => ({ ...p, seq: { ...p.seq, ...v } }));
  const updateFx = (v: Partial<Patch["fx"]>) =>
    setPatch((p) => ({ ...p, fx: { ...p.fx, ...v } }));
  return (
    <div className="ls-root">
      <div className="ls-top">
        <div></div>
        <SynthToolbarActions><div className="ls-actions">
          <input
            aria-label="Preset name"
            value={patch.name}
            onChange={(e) => setPatch((p) => ({ ...p, name: e.target.value }))}
          />
          <button
            onClick={() => {
              if (window.confirm("Reset the layered sound?")) {
                panic();
                setPatch(initial());
                send({ type: "sample" });
                setSampleName("Built-in texture");
              }
            }}
          >
            New Preset
          </button>
          <button onClick={save}>Save Sound</button>
          <button onClick={() => importFile.current?.click()}>Open</button>
          <button
            className="ls-audio"
            aria-pressed={ready}
            onClick={() => (ready ? stop() : void start())}
          >
            {ready ? "Audio On" : "Enable Audio"}
          </button>
          <button onClick={panic}>Panic</button>
          <input
            hidden
            ref={importFile}
            type="file"
            accept=".json"
            onChange={(e) => {
              void load(e.target.files?.[0]);
              e.target.value = "";
            }}
          />
        </div></SynthToolbarActions>
      </div>
      <div className="ls-rack ls-blueprint">
        <div className="ls-voice-pair">
          {patch.voices.map((v, i) => (
            <Panel
              key={v.id}
              title={`Voice ${i + 1}`}
              on={v.enabled}
              toggle={() => layer(v.id, { enabled: !v.enabled })}
              cls={`ls-voice ls-voice-${i + 1}`}
            >
              <select
                aria-label={`Voice ${i + 1} engine`}
                value={v.engine}
                onChange={(e) => changeEngine(v.id, e.target.value as Engine)}
              >
                {kinds.map((k) => (
                  <option key={k}>{k}</option>
                ))}
              </select>
              <div className="ls-voicebody">
                <Visual layer={v} />
                <div className="ls-dials">
                  {labels[v.engine].map((l, j) => (
                    <Dial
                      key={l}
                      label={l}
                      value={v.params[v.engine][j]}
                      change={(n) => engineParam(v.id, v.engine, j, n)}
                    />
                  ))}
                  {dial(
                    "Pitch",
                    v.transpose,
                    (n) => layer(v.id, { transpose: n }),
                    -24,
                    24,
                    1,
                  )}
                  {dial(
                    "Fine",
                    v.detune,
                    (n) => layer(v.id, { detune: n }),
                    -50,
                    50,
                    1,
                  )}
                </div>
              </div>
              {v.engine === "Granular" && (
                <div className="ls-sample">
                  <span title={sampleName}>{sampleName}</span>
                  <button
                    disabled={!ready}
                    onClick={() => sampleFile.current?.click()}
                  >
                    Load sample
                  </button>
                  <button
                    onClick={() => {
                      send({ type: "sample" });
                      setSampleName("Built-in texture");
                    }}
                  >
                    Reset
                  </button>
                </div>
              )}
            </Panel>
          ))}
          <input
            hidden
            ref={sampleFile}
            type="file"
            accept="audio/*"
            onChange={(e) => {
              void loadSample(e.target.files?.[0]);
              e.target.value = "";
            }}
          />
          <Panel
            title="Mixer"
            cls="ls-mixer"
            on={patch.mixer.enabled}
            toggle={() =>
              setPatch((p) => ({
                ...p,
                mixer: { ...p.mixer, enabled: !p.mixer.enabled },
              }))
            }
          >
            <div className="ls-mix-grid">
              {[patch.voices[0], null, patch.voices[1]].map((v, i) =>
                v ? (
                  <div className="ls-mix-voice" key={v.id}>
                    {dial(`Voice ${i === 0 ? 1 : 2}`, v.level, (n) =>
                      layer(v.id, { level: n }),
                    )}
                    <div className="ls-mix-extra">
                      <Dial
                        label="Pan"
                        min={-1}
                        value={v.pan}
                        change={(pan) => layer(v.id, { pan })}
                      />
                      <div>
                        <button
                          aria-label={`Mute voice ${i === 0 ? 1 : 2}`}
                          aria-pressed={v.mute}
                          onClick={() => layer(v.id, { mute: !v.mute })}
                        >
                          M
                        </button>
                        <button
                          aria-label={`Solo voice ${i === 0 ? 1 : 2}`}
                          aria-pressed={v.solo}
                          onClick={() => layer(v.id, { solo: !v.solo })}
                        >
                          S
                        </button>
                      </div>
                    </div>
                  </div>
                ) : (
                  <div key="noise" className="ls-mix-noise">
                    {dial("Noise", patch.mixer.noise, (noise) =>
                      setPatch((p) => ({ ...p, mixer: { ...p.mixer, noise } })),
                    )}
                  </div>
                ),
              )}
            </div>
          </Panel>
        </div>
        <Panel
          title="Algorithms"
          cls="ls-algorithms"
          on={patch.algorithm.enabled}
          toggle={() =>
            setPatch((p) => ({
              ...p,
              algorithm: { ...p.algorithm, enabled: !p.algorithm.enabled },
            }))
          }
        >
          <select
            aria-label="Algorithm"
            value={patch.algorithm.kind}
            onChange={(e) => {
              const kind = e.target.value as AlgorithmKind;
              setPatch((p) => ({ ...p, algorithm: { ...p.algorithm, kind } }));
            }}
          >
            {algorithmKinds.map((k) => (
              <option key={k}>{k}</option>
            ))}
          </select>
          <div
            className="ls-algorithm-flow"
            aria-label="Algorithm processing stages"
          >
            {algorithmInfo[patch.algorithm.kind].stages.map((stage, i) => (
              <div key={stage}>
                {i > 0 && <span aria-hidden="true">↓</span>}
                <small>{stage}</small>
              </div>
            ))}
          </div>
          <div className="ls-dials ls-algorithm-amounts">
            {(["voice1", "voice2"] as const).map((key, i) => (
              <Dial
                key={key}
                label={`Voice ${i + 1} Amount`}
                value={patch.algorithm[key]}
                format={(v) => `${Math.round(v * 100)}%`}
                change={(v) =>
                  setPatch((p) => ({
                    ...p,
                    algorithm: { ...p.algorithm, [key]: v },
                  }))
                }
              />
            ))}
          </div>
          <small className="ls-algorithm-description">
            {algorithmInfo[patch.algorithm.kind].description}
          </small>
        </Panel>
        <FilterModule
          title="Filter 1"
          cls="ls-filter-1"
          value={patch.filter}
          change={(v) =>
            setPatch((p) => ({ ...p, filter: { ...p.filter, ...v } }))
          }
        />
        <FilterModule
          title="Filter 2"
          cls="ls-filter-2"
          value={patch.filter2}
          change={(v) =>
            setPatch((p) => ({ ...p, filter2: { ...p.filter2, ...v } }))
          }
        />
        <Panel
          title="Amp Env"
          cls="ls-amp"
          on={patch.amp.enabled}
          toggle={() =>
            setPatch((p) => ({
              ...p,
              amp: { ...p.amp, enabled: !p.amp.enabled },
            }))
          }
        >
          <Envelope
            value={patch.amp}
            change={(v) => setPatch((p) => ({ ...p, amp: { ...p.amp, ...v } }))}
          />
        </Panel>
        <Panel
          title="Filter Env"
          cls="ls-env"
          on={patch.env.enabled}
          toggle={() =>
            setPatch((p) => ({
              ...p,
              env: { ...p.env, enabled: !p.env.enabled },
            }))
          }
        >
          <Envelope
            value={patch.env}
            filter
            change={(v) => setPatch((p) => ({ ...p, env: { ...p.env, ...v } }))}
          />
        </Panel>
        <Panel
          title="Utilities"
          cls="ls-utilities"
          on={patch.matrix.enabled}
          toggle={() =>
            setPatch((p) => ({ ...p, matrix: { enabled: !p.matrix.enabled } }))
          }
        >
          <div className="ls-utility-lfos">
            {patch.lfos.map((l, i) => {
              const update = (v: Partial<Lfo>) =>
                setPatch((p) => ({
                  ...p,
                  lfos: p.lfos.map((x, j) => (j === i ? { ...x, ...v } : x)),
                }));
              return (
                <Panel
                  key={i}
                  title={`LFO ${i + 1}`}
                  on={l.enabled}
                  toggle={() => update({ enabled: !l.enabled })}
                >
                  <><SentiaLfoView shape={normalizeSentiaLfoShape(l.wave)} rate={Number(clamp(
                        Math.log(l.rate / 0.03) / Math.log(20 / 0.03),
                      ))} /><select
                    aria-label={`LFO ${i + 1} waveform`}
                    value={l.wave}
                    onChange={(e) => update({ wave: e.target.value })}
                  >
                    {waves.map((w) => (
                      <option key={w}>{w}</option>
                    ))}
                  </select></>
                  <div className="ls-dials">
                    <Dial
                      label="Rate Hz"
                      value={clamp(
                        Math.log(l.rate / 0.03) / Math.log(20 / 0.03),
                      )}
                      step={0.001}
                      format={(v) =>
                        `${(0.03 * (20 / 0.03) ** v).toFixed(3)} Hz`
                      }
                      change={(v) => update({ rate: 0.03 * (20 / 0.03) ** v })}
                    />
                  </div>
                </Panel>
              );
            })}
          </div>
          <div className="ls-utility-map">
            <div className="ls-map-heading">
              <strong>LFO / Envelope Routing</strong>
              <button
                disabled={patch.routes.length >= 24}
                onClick={() => addRoute("LFO 1")}
              >
                + Route
              </button>
            </div>
            {routeRows(["LFO 1", "LFO 2", "Filter Env", "Amp Env"])}
            <div className="ls-map-heading">
              <strong>Pressure Mapping</strong>
              <button
                disabled={patch.routes.length >= 24}
                onClick={() => addRoute("Pressure")}
              >
                + Route
              </button>
            </div>
            {routeRows(["Pressure"])}
            <div className="ls-map-heading">
              <strong>Velocity Mapping</strong>
              <button
                disabled={patch.routes.length >= 24}
                onClick={() => addRoute("Velocity")}
              >
                + Route
              </button>
            </div>
            {routeRows(["Velocity"])}
          </div>
        </Panel>
        <Panel
          title="Seq + Arp"
          cls="ls-seq"
          on={patch.seq.enabled}
          toggle={() => updateSeq({ enabled: !patch.seq.enabled })}
        >
          <select
            aria-label="Sequencer mode"
            value={patch.seq.mode}
            onChange={(e) => updateSeq({ mode: e.target.value as Seq["mode"] })}
          >
            <option value="Arp">Arpeggiator · Up</option>
            <option value="Sequence">Step sequencer</option>
          </select>
          <div className="ls-dials">
            {dial(
              "BPM",
              patch.seq.bpm,
              (bpm) => updateSeq({ bpm }),
              40,
              240,
              1,
            )}
            {dial(
              "Gate",
              patch.seq.gate,
              (gate) => updateSeq({ gate }),
              0.1,
              0.95,
            )}
          </div>
          {patch.seq.mode === "Sequence" && (
            <div className="ls-steps">
              {patch.seq.steps.map((pitch, i) => (
                <div key={i}>
                  <button
                    aria-label={`Step ${i + 1}`}
                    aria-pressed={patch.seq.pattern[i]}
                    onClick={() =>
                      updateSeq({
                        pattern: patch.seq.pattern.map((x, j) =>
                          i === j ? !x : x,
                        ),
                      })
                    }
                  >
                    {i + 1}
                  </button>
                  <input
                    type="number"
                    aria-label={`Step ${i + 1} semitones`}
                    min={-24}
                    max={24}
                    step={1}
                    value={pitch}
                    onChange={(e) =>
                      updateSeq({
                        steps: patch.seq.steps.map((x, j) =>
                          i === j
                            ? clamp(
                                Math.round(Number(e.target.value) || 0),
                                -24,
                                24,
                              )
                            : x,
                        ),
                      })
                    }
                  />
                </div>
              ))}
            </div>
          )}
        </Panel>
        <Panel
          title="Effects"
          cls="ls-effects"
          on={patch.fx.enabled}
          toggle={() => updateFx({ enabled: !patch.fx.enabled })}
        >
          <div className="ls-fx-group">
            <strong>Ping-pong Delay</strong>
            <div className="ls-dials">
              {dial(
                "Time",
                patch.fx.time,
                (time) => updateFx({ time }),
                0.03,
                1.2,
              )}
              {dial(
                "Feedback",
                patch.fx.feedback,
                (feedback) => updateFx({ feedback }),
                0,
                0.85,
              )}
              {dial("Mix", patch.fx.mix, (mix) => updateFx({ mix }))}
            </div>
          </div>
          <div className="ls-fx-group">
            <strong>Space + Ensemble</strong>
            <div className="ls-dials">
              {dial("Reverb", patch.fx.reverb, (reverb) =>
                updateFx({ reverb }),
              )}
              {dial("Ensemble", patch.fx.ensemble, (ensemble) =>
                updateFx({ ensemble }),
              )}
            </div>
          </div>
        </Panel>
      </div>
      <section className="ls-panel ls-play">
        <header>
          <h3>Audition</h3>
          <div>
            <small>Octave</small>
            <button onClick={() => setOctave((o) => Math.max(1, o - 1))}>
              −
            </button>
            <strong>{octave}</strong>
            <button onClick={() => setOctave((o) => Math.min(7, o + 1))}>
              +
            </button>
            <small>Master</small>
            <input
              aria-label="Master volume"
              type="range"
              min="0"
              max="1"
              step=".01"
              value={patch.master}
              onChange={(e) =>
                setPatch((p) => ({ ...p, master: +e.target.value }))
              }
            />
            <small>Velocity</small>
            <input
              aria-label="Velocity"
              type="range"
              min=".05"
              max="1"
              step=".01"
              value={velocity}
              onChange={(e) => setVelocity(+e.target.value)}
            />
          </div>
        </header>
        <div className="ls-keys">
          {names.map((name, i) => {
            const n = (octave + 1) * 12 + i;
            return (
              <button
                key={i}
                disabled={!ready}
                className={`${name.includes("♯") ? "black" : ""} ${held.includes(n) ? "held" : ""}`}
                onPointerDown={(e) => {
                  e.preventDefault();
                  e.currentTarget.setPointerCapture(e.pointerId);
                  noteOn(4096 + e.pointerId, n, velocity);
                }}
                onPointerUp={(e) => noteOff(4096 + e.pointerId)}
                onPointerCancel={(e) => noteOff(4096 + e.pointerId)}
                onLostPointerCapture={(e) => noteOff(4096 + e.pointerId)}
              >
                {name}
                <small>{keyboard[i].toUpperCase()}</small>
              </button>
            );
          })}
        </div>
        <div className="ls-status">
          <span>
            {status} · {midiStatus}
          </span>
          <meter min="0" max="1" value={meter} />
          <small>{noteCount} notes / 12</small>
        </div>
      </section>
    </div>
  );
}
