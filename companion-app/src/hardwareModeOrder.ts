import { useEffect, useState } from "react";
export const MODE_ORDER_CHANGED = "tiles:hardware-mode-order-changed";
const known = new Set("melodic duet bass sequencer drums song prism ableton volca bounce cradle sand ripples orbits deck".split(" "));
export type ModeOrder = string[];
export function parseModeOrder(rows: string[]): ModeOrder {
  if (rows.length !== 4) throw new Error("Expected four mode menu rows");
  return rows.flatMap((line, i) => {
    const [kind, row, ...slots] = line.trim().split(/\s+/);
    if (kind !== "row" || Number(row) !== i + 1 || slots.length !== 6 ||
        slots.some(s => s !== "-" && !/^[a-z][a-z0-9_-]*$/.test(s)))
      throw new Error("Invalid mode menu row: " + line);
    return slots;
  });
}
export async function readModeOrder(): Promise<ModeOrder> {
  return parseModeOrder(await window.tiles.usb.command("MENU MODES", true));
}
export function useModeOrder(enabled = true) {
  const [order, setOrder] = useState<ModeOrder | null>(null);
  useEffect(() => {
    let cancelled = false;
    if (!enabled) { setOrder(null); return; }
    const refresh = async () => {
      try { const next = await readModeOrder(); if (!cancelled) setOrder(next); }
      catch { if (!cancelled) setOrder(null); }
    };
    const changed = (event: Event) => {
      if (!cancelled) setOrder((event as CustomEvent<ModeOrder>).detail);
    };
    window.addEventListener(MODE_ORDER_CHANGED, changed);
    void refresh();
    return () => { cancelled = true; window.removeEventListener(MODE_ORDER_CHANGED, changed); };
  }, [enabled]);
  return enabled ? order : null;
}
let queue: Promise<unknown> = Promise.resolve();
export function changeModeOrder(name: string, add: boolean, target?: number): Promise<void> {
  const task = queue.then(async () => {
    if (!known.has(name) || name === "melodic") throw new Error("This mode cannot be moved or removed");
    const order = await readModeOrder();
    const previous = order.indexOf(name);
    if (!add && previous < 0) return;
    if (add && target === undefined && previous >= 0) return;
    const pad = add ? (target ?? order.indexOf("-") + 1) : previous + 1;
    if (!Number.isInteger(pad) || pad < 1 || pad > 24) throw new Error("No free mode slot");
    if (order[pad - 1] === "melodic") throw new Error("Melodic is fixed");
    const reply = await window.tiles.usb.command(`MENU MODES ${pad} ${add ? name : "-"}`, false);
    if (reply[0] !== "OK") throw new Error(reply.join(" ") || "No reply");
    const updated = await readModeOrder();
    window.dispatchEvent(new CustomEvent(MODE_ORDER_CHANGED, { detail: updated }));
  });
  queue = task.catch(() => {});
  return task;
}
