import { useCallback, useEffect, useRef, useState } from "react";

export const SOUND_DRAG_TYPE = "application/x-sentia-hardware-sound";
export type HardwarePreset = { slot: number; name: string; source: "factory" | "stored" };
export type HardwareSounds = { order: (number | null)[]; presets: Map<number, HardwarePreset> };
const validSlot = (n: number) => Number.isInteger(n) && n >= 1 && n <= 144;
function checked(rows: string[]) {
  const err = rows.find(row => row.startsWith("ERR"));
  if (err) throw new Error(err);
  return rows.filter(row => row !== "OK");
}
export function parseSoundOrder(rows: string[]): (number | null)[] {
  const pages = new Map<number, (number | null)[]>();
  const seen = new Set<number>();
  for (const row of checked(rows)) {
    const [kind, page, ...slots] = row.trim().split(/\s+/);
    const p = Number(page);
    if (kind !== "page" || !Number.isInteger(p) || p < 1 || p > 6 || pages.has(p) || slots.length !== 24)
      throw new Error("Invalid sound menu row: " + row);
    pages.set(p, slots.map(token => {
      if (token === "-") return null;
      const slot = Number(token);
      if (!/^\d+$/.test(token) || !validSlot(slot) || seen.has(slot)) throw new Error("Invalid or repeated preset slot: " + token);
      seen.add(slot);
      return slot;
    }));
  }
  const order = Array.from(pages.keys()).sort((a, b) => a - b);
  // Six pages; TILES's first releases had four.
  if ((order.length !== 4 && order.length !== 6) || order.some((p, i) => p !== i + 1)) throw new Error("Missing sound menu page");
  return order.flatMap(p => pages.get(p)!);
}
export function parsePresetList(rows: string[]) {
  const presets = new Map<number, HardwarePreset>();
  for (const row of checked(rows)) {
    const m = /^(\d+)\s+(.+?)\s+(factory|stored)$/.exec(row.trim());
    if (!m || !validSlot(Number(m[1])) || presets.has(Number(m[1]))) throw new Error("Invalid preset row: " + row);
    const slot = Number(m[1]);
    presets.set(slot, { slot, name: m[2], source: m[3] as HardwarePreset["source"] });
  }
  return presets;
}
async function readSounds(): Promise<HardwareSounds> {
  const order = parseSoundOrder(await window.tiles.usb.command("MENU SOUNDS", true));
  const presets = parsePresetList(await window.tiles.usb.command("PRESET LIST", true));
  return { order, presets };
}
export function useHardwareSounds(enabled: boolean) {
  const [data, setData] = useState<HardwareSounds | null>(null);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const session = useRef(0);
  const lock = useRef(false);
  const active = useRef(false);
  const refresh = useCallback(async () => {
    if (!active.current || lock.current) return;
    const token = session.current;
    lock.current = true; setBusy(true); setError("");
    try {
      const next = await readSounds();
      if (token === session.current) setData(next);
    } catch (reason) {
      if (token === session.current) { setData(null); setError(String(reason)); }
    } finally {
      if (token === session.current) { lock.current = false; setBusy(false); }
    }
  }, []);
  useEffect(() => {
    session.current++; active.current = enabled; lock.current = false;
    setData(null); setBusy(false); setError("");
    if (enabled) void refresh();
    return () => { session.current++; active.current = false; lock.current = false; };
  }, [enabled, refresh]);
  async function move(slot: number, from: number, to: number) {
    if (!active.current || lock.current || !data || !validSlot(slot) || !validSlot(from) || !validSlot(to) || from === to) return;
    if (data.order[from - 1] !== slot) return;
    const token = session.current;
    lock.current = true; setBusy(true); setError("");
    try {
      const before = parseSoundOrder(await window.tiles.usb.command("MENU SOUNDS", true));
      if (token !== session.current) return;
      if (before[from - 1] !== slot || before[to - 1] !== data.order[to - 1]) throw new Error("Sound menu changed; refresh and try again");
      const result = await window.tiles.usb.command(`MENU SOUNDS ${to} ${slot}`, false);
      if (result[0] !== "OK") throw new Error(result.join(" ") || "No reply");
      const after = parseSoundOrder(await window.tiles.usb.command("MENU SOUNDS", true));
      if (after[to - 1] !== slot || after[from - 1] !== before[to - 1]) throw new Error("Hardware did not confirm the expected swap");
      if (token === session.current) setData({ ...data, order: after });
    } catch (reason) {
      if (token === session.current) { setData(null); setError(String(reason) + " — refresh to read the actual hardware arrangement."); }
    } finally {
      if (token === session.current) { lock.current = false; setBusy(false); }
    }
  }
  return { data: enabled ? data : null, busy, error, refresh, move };
}
