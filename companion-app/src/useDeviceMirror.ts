import { useEffect, useState } from "react";

const MODES = [
  "melodic",
  "duet",
  "bass",
  "sequencer",
  "drums",
  "song",
  "prism",
  "ableton",
  "volca",
  "bounce",
  "cradle",
  "sand",
  "ripples",
  "orbits",
  "deck",
] as const;
const VIEWS = ["play", "modes", "scales", "patterns", "other"] as const;
export type MirrorMode = (typeof MODES)[number];
export type MirrorView = (typeof VIEWS)[number];
export type MirrorRole = "root" | "fifth" | "third" | "note" | "accidental";
const ROLES: Record<string, MirrorRole> = {
  r: "root",
  f: "fifth",
  t: "third",
  n: "note",
  a: "accidental",
};
const NAMES = ["C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"];
export type MirrorSnapshot = {
  mode: MirrorMode;
  view: MirrorView;
  octave: number;
  key: number;
  scale: number;
  pads: {
    midi: number | null;
    noteLabel: string;
    role: MirrorRole;
    isActiveNote: boolean;
    cents: number;
  }[];
};
// Alpha.7 board-bringup reports navigation through INFO, independently of HALL.
// These IDs are the firmware's enum order, NOT the mode menu's pad order.
const NAV_MODES: readonly (MirrorMode | null)[] = [
  "melodic",
  "duet",
  "sequencer",
  "bass",
  "song",
  "ableton",
  "drums",
  "prism",
  "bounce",
  "ripples",
  "sand",
  "orbits",
  "cradle",
  "deck",
];
export type InfoNavigation = {
  mode: MirrorMode | null;
  view: MirrorView | "sounds" | "effects";
  screen: string;
  deviceMode: "standalone" | "controller" | null;
  modeNumber: number;
  track: number;
};
export function parseInfoNavigation(rows: string[]): InfoNavigation | null {
  // Parse key/value fields independently: firmware may append fields or reorder them.
  const fields = new Map<string, string>();
  const navRow = rows.find((row) => /(?:^|\s)nav=/.test(row.trim()));
  if (!navRow) return null;
  for (const row of [
    navRow,
    ...rows.filter((row) => row.trim().startsWith("device.mode=")),
  ]) {
    for (const token of row.trim().split(/\s+/)) {
      const i = token.indexOf("=");
      if (i > 0) fields.set(token.slice(0, i), token.slice(i + 1));
    }
  }
  const rawScreen = fields.get("nav");
  const rawMode = fields.get("mode");
  const menu = fields.get("menu");
  if (
    !rawScreen ||
    !rawMode ||
    !/^\d+$/.test(rawMode) ||
    (menu !== "0" && menu !== "1")
  )
    return null;
  const modeNumber = Number(rawMode);
  if (!Number.isSafeInteger(modeNumber) || modeNumber < 0) return null;
  const rawTrack = fields.get("track");
  const track = rawTrack && /^\d+$/.test(rawTrack) ? Number(rawTrack) : 0;
  const screen = rawScreen;
  const rawDeviceMode = fields.get("device.mode");
  const deviceMode =
    rawDeviceMode === "standalone" || rawDeviceMode === "controller"
      ? rawDeviceMode
      : null;
  const view =
    // sentia-mode-accuracy-v2: Deck Home is a tape/scene grid, not the layout menu.
    menu === "1"
      ? "modes"
      : screen === "sound"
        ? "sounds"
        : screen === "effects"
          ? "effects"
          : screen === "play" && modeNumber !== 13
            ? "play"
            : "other";
  return {
    mode: NAV_MODES[modeNumber] ?? null,
    view,
    screen,
    deviceMode,
    modeNumber,
    track,
  };
}

export type MirrorStatus =
  "off" | "checking" | "hall" | "mirror" | "simulator" | "unavailable";
type MirrorState = {
  status: MirrorStatus;
  activePads: ReadonlySet<number>;
  pressedPads: ReadonlySet<number>;
  activeButtons: ReadonlySet<number> | null;
  keyLights: readonly number[] | null;
  snapshot: MirrorSnapshot | null;
  navigation: InfoNavigation | null;
  navigationDiagnostic: string;
  error: string;
  signature: string;
};
const empty = (status: MirrorStatus, error = ""): MirrorState => ({
  status,
  activePads: new Set(),
  pressedPads: new Set(),
  activeButtons: null,
  keyLights: null,
  snapshot: null,
  navigation: null,
  navigationDiagnostic: "",
  error,
  signature: "",
});

export function parseHallFrame(rows: string[]): {
  activePads: Set<number>;
  pressedPads: Set<number>;
} {
  const seen = new Set<number>();
  const touched = new Set<number>();
  const pressed = new Set<number>();
  for (const row of rows) {
    const fields = row.trim().split(",");
    const id = Number(fields[0]);
    if (
      fields.length < 7 ||
      !Number.isInteger(id) ||
      id < 1 ||
      id > 24 ||
      !["0", "1"].includes(fields[6]) ||
      seen.has(id)
    ) {
      throw new Error(`Invalid HALL response: ${row}`);
    }
    seen.add(id);
    const depth = Number(fields[4]);
    if (!Number.isFinite(depth) || fields[4].trim() === "")
      throw new Error(`Invalid HALL depth: ${row}`);
    if (fields[6] === "1") {
      touched.add(id);
      // Firmware's mode menu selects on a press past half travel.
      if (depth > 450) pressed.add(id);
    }
  }
  if (seen.size !== 24)
    throw new Error(`Incomplete HALL response (${seen.size}/24 pads)`);
  return { activePads: touched, pressedPads: pressed };
}

export function parseHall(rows: string[]): Set<number> {
  return parseHallFrame(rows).activePads;
}

export function parseMirror(line: string): {
  activePads: Set<number>;
  snapshot: MirrorSnapshot;
  heldKeys: Set<number> | null;
  keyLights: number[] | null;
} {
  const [
    tag,
    mode,
    view,
    oct,
    key,
    scale,
    mask,
    notes,
    cents,
    roles,
    ...extra
  ] = line.trim().split(",");
  if (
    tag !== "MIRROR" ||
    !MODES.includes(mode as MirrorMode) ||
    !VIEWS.includes(view as MirrorView) ||
    !/^-?\d+$/.test(oct ?? "") ||
    !/^\d+$/.test(key ?? "") ||
    !/^\d+$/.test(scale ?? "") ||
    !/^[0-9a-f]{6}$/i.test(mask ?? "") ||
    !/^[0-9a-f]{48}$/i.test(notes ?? "") ||
    !/^[0-9a-f]{6}$/i.test(cents ?? "") ||
    !/^[rftna]{24}$/.test(roles ?? "") ||
    (extra.length !== 0 &&
      (extra.length !== 2 ||
        !/^[0-9a-f]{2}$/i.test(extra[0]) ||
        parseInt(extra[0], 16) > 0x7f ||
        !/^[0-9a-f]{12}$/i.test(extra[1])))
  ) {
    throw new Error(`Invalid MIRROR response: ${line}`);
  }
  const activePads = new Set<number>();
  const touchMask = parseInt(mask, 16);
  const centsMask = parseInt(cents, 16);
  const pads = Array.from({ length: 24 }, (_, i) => {
    if (touchMask & (1 << i)) activePads.add(i + 1);
    const raw = parseInt(notes.slice(i * 2, i * 2 + 2), 16);
    if (raw > 127 && raw !== 255) throw new Error("Invalid MIRROR MIDI note");
    const midi = raw === 255 ? null : raw;
    const offset = centsMask & (1 << i) ? 50 : 0;
    return {
      midi,
      cents: offset,
      role: ROLES[roles[i]],
      isActiveNote: midi !== null,
      noteLabel:
        midi === null
          ? "—"
          : NAMES[midi % 12] +
            (Math.floor(midi / 12) - 1) +
            (offset ? ` +${offset}¢` : ""),
    };
  });
  return {
    activePads,
    heldKeys:
      extra.length === 2
        ? new Set(
            Array.from({ length: 6 }, (_, i) => i + 1).filter(
              (id) => (parseInt(extra[0], 16) & (1 << (id - 1))) !== 0,
            ),
          )
        : null,
    keyLights:
      extra.length === 2
        ? Array.from({ length: 6 }, (_, i) =>
            parseInt(extra[1].slice(i * 2, i * 2 + 2), 16),
          )
        : null,
    snapshot: {
      mode: mode as MirrorMode,
      view: view as MirrorView,
      octave: Number(oct),
      key: Number(key),
      scale: Number(scale),
      pads,
    },
  };
}

/** BUTTONS returns held and newly pressed bitmasks, bit 0 = SW1 (minus). */
export function parseButtons(line: string): {
  held: Set<number>;
  pressed: Set<number>;
} {
  const match = /^BUTTONS,([0-9a-f]{2}),([0-9a-f]{2})$/i.exec(line.trim());
  if (!match) throw new Error("Invalid BUTTONS response: " + line);
  const masks = [parseInt(match[1], 16), parseInt(match[2], 16)];
  if (masks.some((mask) => mask > 0x3f))
    throw new Error("Invalid BUTTONS mask");
  const decode = (mask: number) =>
    new Set(
      Array.from({ length: 6 }, (_, i) => i + 1).filter(
        (id) => (mask & (1 << (id - 1))) !== 0,
      ),
    );
  return { held: decode(masks[0]), pressed: decode(masks[1]) };
}

/** Read only. One outstanding request at a time; old firmware falls back to HALL. */
export function useDeviceMirror(enabled: boolean): MirrorState {
  const [state, setState] = useState<MirrorState>(() =>
    empty(enabled ? "checking" : "off"),
  );
  useEffect(() => {
    if (!enabled) {
      setState(empty("off"));
      return;
    }
    let cancelled = false;
    let timer: number | undefined;
    let protocol: "hall" | "mirror" | null = null;
    let buttonSupport: boolean | null = null;
    let extendedSupport: boolean | null = null;
    let navigation: InfoNavigation | null = null;
    let navigationDiagnostic = "";
    let nextNavigationPoll = 0;
    const acceptInfo = (rows: string[]) => {
      const raw = rows.find((row) => /(?:^|\s)nav=/.test(row.trim()));
      navigation = parseInfoNavigation(rows);
      navigationDiagnostic = raw
        ? navigation
          ? raw.trim()
          : " " + raw.trim()
        : "";
      nextNavigationPoll = Date.now() + (navigation ? 300 : 2000);
    };
    const readNavigation = async () => {
      if (cancelled || Date.now() < nextNavigationPoll) return;
      // Re-probe even if the first response did not contain navigation.
      // Navigation failure must not take the pad mirror offline.
      try {
        const rows = await window.tiles.usb.command("INFO", true);
        if (!cancelled) acceptInfo(rows);
      } catch (error) {
        navigation = null;
        navigationDiagnostic = "INFO failed: " + String(error);
        nextNavigationPoll = Date.now() + 2000;
      }
    };
    const publish = (next: MirrorState) => {
      if (!cancelled)
        setState((prev) =>
          prev.status === next.status &&
          prev.signature === next.signature &&
          prev.error === next.error
            ? prev
            : next,
        );
    };
    const schedule = (ms: number) => {
      if (!cancelled)
        timer = window.setTimeout(() => {
          void poll();
        }, ms);
    };
    const ids = (items: ReadonlySet<number>) =>
      [...items].sort((a, b) => a - b).join(",");
    const buttonSignature = (buttons: ReadonlySet<number> | null) =>
      buttons === null ? "unsupported" : ids(buttons);
    const readButtons = async (): Promise<Set<number> | null> => {
      if (buttonSupport === false || cancelled) return null;
      const [line] = await window.tiles.usb.command("BUTTONS");
      if (line?.startsWith("ERR ")) {
        buttonSupport = false;
        return null;
      }
      let data: ReturnType<typeof parseButtons>;
      try {
        data = parseButtons(line ?? "");
      } catch {
        buttonSupport = false;
        return null;
      }
      const { held, pressed } = data;
      // Ignore historical edges on first connection, but show all currently held keys.
      const active =
        buttonSupport === null ? held : new Set([...held, ...pressed]);
      buttonSupport = true;
      return active;
    };
    const hall = async () => {
      await readNavigation();
      if (cancelled) return;
      const frame = parseHallFrame(
        await window.tiles.usb.command("HALL", true),
      );
      const activeButtons = await readButtons();
      publish({
        ...frame,
        activeButtons,
        keyLights: null,
        navigation,
        navigationDiagnostic,
        status: "hall",
        snapshot: null,
        error: "",
        signature: `${ids(frame.activePads)}|${ids(frame.pressedPads)}|${buttonSignature(activeButtons)}|${JSON.stringify(navigation)}|${navigationDiagnostic}`,
      });
    };
    const publishMirror = async (line: string) => {
      const data = parseMirror(line);
      await readNavigation();
      if (cancelled) return;
      const activeButtons = data.heldKeys ?? (await readButtons());
      publish({
        activePads: data.activePads,
        snapshot: data.snapshot,
        keyLights: data.keyLights,
        activeButtons,
        navigation,
        navigationDiagnostic,
        pressedPads: new Set(),
        status: "mirror",
        error: "",
        signature:
          line +
          "|" +
          buttonSignature(activeButtons) +
          "|" +
          JSON.stringify(navigation) +
          "|" +
          navigationDiagnostic,
      });
    };
    const readMirror = async (): Promise<string> => {
      if (extendedSupport !== false) {
        const [line] = await window.tiles.usb.command("MIRROR KEYS", false);
        if (cancelled) return "";
        try {
          const parsed = parseMirror(line ?? "");
          if (parsed.heldKeys !== null) {
            extendedSupport = true;
            return line;
          }
        } catch {
          // Older firmware may reject the extended command.
        }
        extendedSupport = false;
      }
      const [line] = await window.tiles.usb.command("MIRROR", false);
      return line ?? "";
    };
    async function poll() {
      if (cancelled) return;
      try {
        if (protocol === null) {
          const info = await window.tiles.usb.command("INFO", true);
          if (cancelled) return;
          if (info.includes("simulator=1")) {
            publish(empty("simulator"));
            schedule(4000);
            return;
          }
          if (!info.some((line) => line.startsWith("firmware=")))
            throw new Error("No valid TILES INFO response");
          acceptInfo(info);
          const line = await readMirror();
          if (cancelled) return;
          try {
            await publishMirror(line ?? "");
            protocol = "mirror";
            schedule(50);
            return;
          } catch {
            // Older or incompatible firmware can still mirror physical pads.
            protocol = "hall";
          }
        }
        if (protocol === "hall") {
          await hall();
          schedule(100);
        } else {
          const line = await readMirror();
          try {
            await publishMirror(line ?? "");
            schedule(50);
          } catch {
            protocol = "hall";
            await hall();
            schedule(100);
          }
        }
      } catch (error) {
        protocol = null;
        buttonSupport = null;
        extendedSupport = null;
        navigation = null;
        navigationDiagnostic = "";
        nextNavigationPoll = 0;
        publish(
          empty(
            "unavailable",
            error instanceof Error ? error.message : String(error),
          ),
        );
        schedule(2000);
      }
    }
    publish(empty("checking"));
    void poll();
    return () => {
      cancelled = true;
      window.clearTimeout(timer);
    };
  }, [enabled]);
  return enabled ? state : empty("off");
}
