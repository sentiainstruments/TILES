import type { Dispatch, SetStateAction } from "react";
import {
  DESTINATIONS,
  ROUTES,
  SOURCES,
  feeds,
  getRoutes,
  reaches,
  setRoutes,
} from "./routes";
import type { SoundRoute } from "./routes";

const destination = (id: number) => DESTINATIONS[id - 1];

/** The sound's own routes, up to 16: any source to any destination. */
export function RouteEditor({
  p,
  setP,
}: {
  p: Uint8Array;
  setP: Dispatch<SetStateAction<Uint8Array>>;
}) {
  const routes = getRoutes(p);
  const edit = (change: (routes: SoundRoute[]) => SoundRoute[]) =>
    setP((old) => setRoutes(old, change(getRoutes(old))));
  const update = (index: number, next: Partial<SoundRoute>) =>
    edit((all) =>
      all.map((r, i) => {
        if (i !== index) return r;
        const route = { ...r, ...next };
        const { min, max } = destination(route.dst);
        route.amount = Math.min(max, Math.max(min, route.amount));
        if (next.dst && !feeds(p, route.src, route.dst))
          route.src = SOURCES.find((s) => feeds(p, s.id, route.dst))!.id;
        return route;
      }),
    );
  return (
    <div className="sw-routes">
      <header>
        <h4>Routes</h4>
        <small>
          {routes.length} of {ROUTES}
        </small>
      </header>
      {routes.length > 0 && (
        <div className="sw-expression-scroll">
          <table>
            <thead>
              <tr>
                <th>Source</th>
                <th>Destination</th>
                <th>Depth</th>
                <th>Remove</th>
              </tr>
            </thead>
            <tbody>
              {routes.map((r, i) => {
                const { label, min, max, unit } = destination(r.dst);
                const name = `Route ${i + 1}`;
                const plays = reaches(p, r.dst) && feeds(p, r.src, r.dst);
                return (
                  <tr key={i}>
                    <td>
                      <select
                        aria-label={`${name} source`}
                        value={r.src}
                        onChange={(e) =>
                          update(i, { src: Number(e.currentTarget.value) })
                        }
                      >
                        {SOURCES.filter(
                          (s) => s.id === r.src || feeds(p, s.id, r.dst),
                        ).map((s) => (
                          <option key={s.id} value={s.id}>
                            {s.label}
                          </option>
                        ))}
                      </select>
                    </td>
                    <td>
                      <select
                        aria-label={`${name} destination`}
                        value={r.dst}
                        onChange={(e) =>
                          update(i, { dst: Number(e.currentTarget.value) })
                        }
                      >
                        {DESTINATIONS.filter(
                          (d) => d.id === r.dst || reaches(p, d.id),
                        ).map((d) => (
                          <option key={d.id} value={d.id}>
                            {d.label}
                          </option>
                        ))}
                      </select>
                      {!plays && (
                        <small className="sw-muted">Silent on this sound</small>
                      )}
                    </td>
                    <td>
                      <input
                        aria-label={`${name} depth, ${label}`}
                        type="range"
                        min={min}
                        max={max}
                        step={0.01}
                        value={r.amount}
                        onChange={(e) =>
                          update(i, { amount: e.currentTarget.valueAsNumber })
                        }
                      />
                      <span>
                        {Number(r.amount.toFixed(2))} {unit}
                      </span>
                    </td>
                    <td>
                      <button
                        type="button"
                        aria-label={`Remove ${name.toLowerCase()}`}
                        onClick={() =>
                          edit((all) => all.filter((_, at) => at !== i))
                        }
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
      )}
      <button
        type="button"
        disabled={routes.length >= ROUTES}
        onClick={() =>
          edit((all) => [...all, { src: 2, dst: 3, amount: 0 }])
        }
      >
        Add route
      </button>
    </div>
  );
}
