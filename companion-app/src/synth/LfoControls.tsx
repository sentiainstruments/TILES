import { SentiaLfoView } from './SentiaLfoView'
import { useId } from "react";
import type { Dispatch, SetStateAction } from "react";
import "./Modulation.css";

type Props = { p: Uint8Array; setP: Dispatch<SetStateAction<Uint8Array>> };
const shapes = ["Sine", "Triangle", "Saw down", "Square", "Random"];
const fmShapes = [
  "Triangle",
  "Saw down",
  "Saw up",
  "Square",
  "Sine",
  "Sample & hold",
];
const read = (p: Uint8Array, o: number) =>
  new DataView(p.buffer, p.byteOffset, p.byteLength).getFloat32(o, true);
function Wave({ shape }: { shape: string }) {
  const id = useId();
  const values = [0.3, -0.7, 0.9, -0.2, 0.6, -0.8, 0.2, 0.8];
  const points = Array.from({ length: 241 }, (_, i) => {
    const t = i / 120,
      phase = t % 1;
    const v =
      shape === "Sine"
        ? Math.sin(t * 2 * Math.PI)
        : shape === "Triangle"
          ? 1 - 4 * Math.abs(phase - 0.5)
          : shape === "Saw down"
            ? 1 - 2 * phase
            : shape === "Saw up"
              ? 2 * phase - 1
              : shape === "Square"
                ? phase < 0.5
                  ? 1
                  : -1
                : values[Math.min(7, Math.floor(t * 4))];
    return `${i},${36 - v * 25}`;
  }).join(" ");
  return (
    <svg
      className="sw-lfo-wave"
      viewBox="0 0 240 72"
      role="img"
      aria-label={`${shape} LFO waveform`}
    >
      <defs>
        <linearGradient id={id} x1="0" x2="0" y1="0" y2="1">
          <stop stopColor="var(--tl-pink, #ff00ff)" stopOpacity=".2" />
          <stop
            offset="1"
            stopColor="var(--tl-pink, #ff00ff)"
            stopOpacity="0"
          />
        </linearGradient>
      </defs>
      {Array.from({ length: 9 }, (_, i) => (
        <line
          key={i}
          x1={i * 30}
          x2={i * 30}
          y1="0"
          y2="72"
          className="sw-lfo-gridline"
        />
      ))}
      {[12, 24, 36, 48, 60].map((y) => (
        <line
          key={y}
          x1="0"
          x2="240"
          y1={y}
          y2={y}
          className="sw-lfo-gridline"
        />
      ))}
      <polygon points={`0,72 ${points} 240,72`} fill={`url(#${id})`} />
      <polyline
        points={points}
        fill="none"
        stroke="var(--tl-pink, #ff00ff)"
        strokeWidth="1.5"
        vectorEffect="non-scaling-stroke"
      />
    </svg>
  );
}
export function LfoControls({ p, setP }: Props) {
  const engine = p[3];
  const edit = (
    offset: number,
    value: number,
    kind: "float" | "byte" | "flag" = "float",
    mask = 0,
  ) => {
    if (!Number.isFinite(value)) return;
    setP((old) => {
      if (old[3] !== engine || old.length !== 508) return old;
      const q = old.slice();
      if (kind === "float")
        new DataView(q.buffer, q.byteOffset, q.byteLength).setFloat32(
          offset,
          value,
          true,
        );
      else if (kind === "flag")
        q[offset] = value ? q[offset] | mask : q[offset] & ~mask;
      else q[offset] = Math.round(value);
      return q;
    });
  };
  const slider = (
    label: string,
    value: number,
    min: number,
    max: number,
    step: number,
    unit: string,
    onChange: (v: number) => void,
  ) => (
    <label className="sw-lfo-range">
      <span>{label}</span>
      <output>
        {Number(value.toFixed(3))}
        {unit ? " " + unit : ""}
      </output>
      <input
        aria-label={label}
        type="range"
        min={min}
        max={max}
        step={step}
        value={Math.max(min, Math.min(max, value))}
        onChange={(e) => onChange(e.currentTarget.valueAsNumber)}
      />
    </label>
  );
  const check = (
    label: string,
    checked: boolean,
    onChange: (v: boolean) => void,
  ) => (
    <label className="sw-lfo-check">
      <input
        type="checkbox"
        checked={checked}
        onChange={(e) => onChange(e.currentTarget.checked)}
      />
      {label}
    </label>
  );
  const fm = engine === 1,
    bowed = engine === 3;
  const standard = (i: number) => {
    const rate = i === 0 ? 120 : 436,
      shape = i === 0 ? 19 : 425,
      flags = i === 0 ? 18 : 426;
    const synced = Boolean(p[flags] & 2),
      retrigger = Boolean(p[flags] & 4);
    const name = bowed ? "Vibrato" : `LFO ${i + 1}`;
    return (
      <div className="sw-lfo-card" key={i}>
        <div className="sw-lfo-heading">{name}</div>
        <SentiaLfoView
          shape={p[shape]}
          rate={new DataView(p.buffer, p.byteOffset, p.byteLength).getFloat32(shape === 425 ? 436 : 120, true)}
          synced={Boolean(p[shape === 425 ? 426 : 18] & 2)}
          delay={shape === 425 ? 0 : new DataView(p.buffer, p.byteOffset, p.byteLength).getFloat32(124, true)}
          label={`${name} waveform preview`}
        />
        {!bowed && (
          <label className="sw-lfo-select">
            Shape
            <select
              aria-label={`${name} shape`}
              value={p[shape]}
              onChange={(e) => edit(shape, +e.currentTarget.value, "byte")}
            >
              {shapes.map((s, j) => (
                <option value={j} key={s}>
                  {s}
                </option>
              ))}
            </select>
          </label>
        )}
        {slider(
          `${name} rate`,
          read(p, rate),
          0.01,
          bowed ? 12 : 64,
          0.01,
          synced && !bowed ? "beats/cycle" : "Hz",
          (v) => edit(rate, v),
        )}
        {i === 0 &&
          engine !== 2 &&
          slider(`${name} delay`, read(p, 124), 0, 10000, 10, "ms", (v) =>
            edit(124, v),
          )}
        {!bowed && (
          <div className="sw-lfo-switches">
            {check("Tempo sync", synced, (v) => edit(flags, +v, "flag", 2))}
            {check("Retrigger", retrigger, (v) => edit(flags, +v, "flag", 4))}
          </div>
        )}
        {bowed &&
          check("Fixed nominal rate", synced, (v) =>
            edit(flags, +v, "flag", 2),
          )}
      </div>
    );
  };
  return (
    <div className="sw-lfo-controls">
      <div className="sw-lfo-grid" data-count={engine === 0 ? 2 : 1}>
        {fm ? (
          <div className="sw-lfo-card">
            <div className="sw-lfo-heading">DX7 LFO</div>
            <Wave shape={fmShapes[p[402]] ?? "Triangle"} />
            <label className="sw-lfo-select">
              Shape
              <select
                aria-label="DX7 LFO shape"
                value={p[402]}
                onChange={(e) => edit(402, +e.currentTarget.value, "byte")}
              >
                {fmShapes.map((s, i) => (
                  <option key={s} value={i}>
                    {s}
                  </option>
                ))}
              </select>
            </label>
            {slider("Speed", p[397], 0, 99, 1, "", (v) => edit(397, v, "byte"))}
            {slider("Delay", p[398], 0, 99, 1, "", (v) => edit(398, v, "byte"))}
            {slider("Pitch sensitivity", p[403], 0, 7, 1, "", (v) =>
              edit(403, v, "byte"),
            )}
            {check("Key sync", Boolean(p[401]), (v) => edit(401, +v, "byte"))}
          </div>
        ) : engine === 0 ? (
          [standard(0), standard(1)]
        ) : (
          standard(0)
        )}
      </div>
    </div>
  );
}
