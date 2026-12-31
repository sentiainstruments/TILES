import { useState } from "react";
import type { Dispatch, SetStateAction } from "react";
import { RouteEditor } from "./RouteEditor";
import "./ExpressionMapping.css";

type Route = {
  source: string;
  target: string;
  offset: number;
  min: number;
  max: number;
  unit: string;
  preview: boolean;
  byte?: boolean;
};
const route = (
  source: string,
  target: string,
  offset: number,
  min: number,
  max: number,
  unit = "",
  preview = false,
  byte = false,
): Route => ({ source, target, offset, min, max, unit, preview, byte });
const velocity = route("Velocity", "Level", 148, 0, 1, "", true);
const pressure = route("Pressure", "Level", 152, 0, 2, "", true);
const filter = [
  route("Velocity", "Filter cutoff", 72, -8, 8, "oct", true),
  route("Pressure", "Filter cutoff", 76, -8, 8, "oct", true),
  route("Slide / CC74", "Filter cutoff", 80, -8, 8, "oct", true),
  route("LFO 1", "Filter cutoff", 84, -8, 8, "oct"),
  route("Pressure", "Resonance", 492, -1, 1, "", true),
];
const wave = [
  route("Pressure", "Wavetable position", 24, -2, 2, "", true),
  route("Slide / CC74", "Wavetable position", 28, -2, 2, "", true),
  route("LFO 1", "Wavetable position", 36, -2, 2),
  route("LFO 2", "Wavetable position", 444, -2, 2),
  route("LFO 2", "Filter cutoff", 440, -8, 8, "oct"),
  route("LFO 2", "Level", 452, 0, 1),
  route("LFO 1", "Pitch", 128, 0, 1200, "cents"),
  route("LFO 2", "Pitch", 448, -1200, 1200, "cents"),
  route("Pressure", "Drive", 496, -8, 8),
  route("Pressure", "Fold", 500, -1, 1),
];
const grain = [
  route("Pressure", "Grain position", 24, -2, 2),
  route("Slide / CC74", "Grain position", 28, -2, 2),
  route("LFO 1", "Grain position", 36, -2, 2),
  route("LFO 1", "Pitch", 128, 0, 1200, "cents"),
  route("Pressure", "Grain size", 240, -4, 4, "oct"),
  route("Pressure", "Grain density", 244, -4, 4, "oct"),
  route("Pressure", "Spray", 248, -1, 1),
  route("Slide / CC74", "Spray", 252, -1, 1),
  route("Slide / CC74", "Scatter", 256, -2400, 2400, "cents"),
];
const fm = [
  route("Pressure", "FM intensity", 344, 0, 24, "dB"),
  route("Slide / CC74", "FM intensity", 348, 0, 24, "dB"),
  route("FM LFO", "Pitch", 327, 0, 99, "", false, true),
  route("FM LFO", "FM operator amplitude", 328, 0, 99, "", false, true),
];
const bowed = [
  route("Vibrato", "Pitch", 128, 0, 1200, "cents"),
  route("Slide / CC74", "Bow position", 200, -0.5, 0.5),
  route("Pressure", "Bow position", 204, -0.5, 0.5),
  route("Pressure", "Bow force", 220, -1, 1),
  route("Slide / CC74", "Bow force", 268, -1, 1),
  route("Pressure", "Bow speed", 228, -1, 1),
  route("Pressure", "Pulse", 252, 0, 16),
  route("Slide / CC74", "Pulse", 256, 0, 16),
];
const read = (p: Uint8Array, r: Route) =>
  r.byte
    ? p[r.offset]
    : new DataView(p.buffer, p.byteOffset, p.byteLength).getFloat32(
        r.offset,
        true,
      );
export function ExpressionMapping({
  p,
  setP,
}: {
  p: Uint8Array;
  setP: Dispatch<SetStateAction<Uint8Array>>;
}) {
  const [selected, setSelected] = useState<Record<string, number>>({});
  const routes =
    p[3] >= 4
      ? [{ ...velocity, preview: false }, { ...pressure, preview: false }]
      : p[3] === 3
      ? [{ ...velocity, preview: false }, ...bowed]
      : p[3] === 1
        ? [velocity, pressure, ...fm]
        : p[3] === 2
          ? [
              velocity,
              pressure,
              ...filter.map((r) => ({ ...r, preview: false })),
              ...grain,
            ]
          : [velocity, pressure, ...filter, ...wave];
  const targets = Array.from(new Set(routes.map((r) => r.target)));
  const update = (r: Route, value: number) => {
    if (!Number.isFinite(value)) return;
    setP((old) => {
      if (old[3] !== p[3] || old.length !== 508) return old;
      const q = old.slice(),
        v = Math.min(r.max, Math.max(r.min, value));
      if (r.byte) q[r.offset] = Math.round(v);
      else
        new DataView(q.buffer, q.byteOffset, q.byteLength).setFloat32(
          r.offset,
          v,
          true,
        );
      return q;
    });
  };
  return (
    <section className="sw-panel sw-expression-map">
      <header>
        <h3>Modulation Matrix</h3>
      </header>
      <div className="sw-expression-scroll">
        <table>
          <thead>
            <tr>
              <th>Destination</th>
              <th>Source</th>
              <th>Depth</th>
              <th>Reset</th>
            </tr>
          </thead>
          <tbody>
            {targets.map((target) => {
              const options = routes.filter((r) => r.target === target),
                key = `${p[3]}:${target}`;
              const r =
                options.find((r) => r.offset === selected[key]) ??
                options.find((r) => read(p, r) !== 0) ??
                options[0];
              const active = options.filter((r) => read(p, r) !== 0).length;
              return (
                <tr key={key}>
                  <td>
                    {target}
                    {active > 1 && (
                      <small className="sw-muted" style={{ display: "block" }}>
                        {active} active sources
                      </small>
                    )}
                  </td>
                  <td>
                    <select
                      aria-label={`Source for ${target}`}
                      value={r.offset}
                      onChange={(e) => {
                        const offset = Number(e.currentTarget.value);
                        setSelected((old) => ({ ...old, [key]: offset }));
                      }}
                      style={{ width: "100%" }}
                    >
                      {options.map((o) => (
                        <option key={o.offset} value={o.offset}>
                          {o.source}
                          {read(p, o) !== 0 ? " •" : ""}
                        </option>
                      ))}
                    </select>
                  </td>
                  <td>
                    <input
                      aria-label={`${r.source} to ${target}`}
                      title={
                        r.preview
                          ? "Local preview supported (may be approximate)"
                          : "Native firmware route; not reproduced in local preview"
                      }
                      type="range"
                      min={r.min}
                      max={r.max}
                      step={r.byte || r.unit === "cents" ? 1 : 0.01}
                      value={read(p, r)}
                      onChange={(e) => update(r, e.currentTarget.valueAsNumber)}
                    />
                    <span>
                      {Number(read(p, r).toFixed(2))} {r.unit}
                    </span>
                  </td>
                  <td>
                    <button
                      type="button"
                      aria-label={`Reset ${r.source} to ${target}`}
                      onClick={() => update(r, 0)}
                    >
                      ×
                    </button>
                  </td>
                </tr>
              );
            })}
          </tbody>
        </table>
      </div>
      <RouteEditor p={p} setP={setP} />
    </section>
  );
}
