import { SynthToolbarRow, SynthToolbarActions } from './SynthToolbarLayout'
import {
  useState as useLayeredState,
  useEffect as useLayeredEffect,
} from "react";
import { LayeredSynth } from "./LayeredSynth";
import { LfoControls } from "./LfoControls";
import { FilterResponse } from "./FilterResponse";
import {
  saveVirtualPreset,
  slotRecord,
  markDraftDirty,
  selectSlot,
} from "./soundMenu";
import { FullPresetFields } from "./FullPresetFields";
import { ExpressionMapping } from "./ExpressionMapping";
import type { SoundSelection } from "./soundMenu";
import { useEffect, useRef, useState } from "react";
import type { ReactNode } from "react";
import {
  banks,
  engines,
  ENGINE_AT,
  makePreset,
  f,
  g,
  x,
  byte,
  setF,
  setG,
  setX,
  name,
  rename,
  download,
  validate,
  parseRecord,
} from "./preset";
import type { Common, Grain, Extra, Engine } from "./preset";
import { Preview } from "./preview";
import { SentiaDial as Dial, SentiaSoundDisplay } from "./SentiaLook";
import type { Display } from "../../../shared/look/index.js";
import { bowedFields, bowedValue, setBowedValue } from "./preset";
import { connectTilesMidi, midiVoiceId } from "./midiInput";
import "./SynthWorkspace.css";
type Props = {
  connected: boolean;
  simulated: boolean;
  active: boolean;
  deviceMidiPreview?: boolean;
  deviceMidiPortId?: string;
  soundSelection?: SoundSelection | null;
  onReturnToDevice?: () => void;
};
type Slot = { id: number; name: string; type: string };
// Bowed, bubble and piano sounds play on TILES only.
const playsHere = (engine: number) => engine < 3;
const bankIds = [...banks.keys(), ...Array.from({ length: 8 }, (_, i) => 16 + i)];
const bankNames = bankIds.map((id) => banks[id] ?? `Imported ${id - 15}`);
function firstEmptySoundSlot() {
  return (
    Array.from({ length: 96 }, (_, i) => i + 1).find((id) => !slotRecord(id)) ??
    0
  );
}

async function readDeviceCatalog() {
  const info = await window.tiles.usb.command("INFO", true);
  if (info.some((line) => line.startsWith("ERR "))) throw Error(info.join(" "));
  const reply = await window.tiles.usb.command("PRESET LIST", true);
  if (reply.some((line) => line.startsWith("ERR "))) {
    throw Error(
      "This firmware does not expose PRESET LIST: " + reply.join(" "),
    );
  }
  const rows: Slot[] = reply.map((line) => {
    const match = /^(\d+) (.+) (factory|stored)$/.exec(line);
    if (!match) throw Error("Unexpected preset list response: " + line);
    return { id: +match[1], name: match[2], type: match[3] };
  });
  return { rows, standalone: info.includes("device.mode=standalone") };
}

const keys = ["a", "w", "s", "e", "d", "f", "t", "g", "y", "h", "u", "j", "k"];
function Panel({
  title,
  children,
  tag,
}: {
  title?: string;
  children: ReactNode;
  tag?: string;
}) {
  return (
    <section className="sw-panel">
      <header>
        <h3>{title}</h3>
        <small>{tag}</small>
      </header>
      {children}
    </section>
  );
}
function Select({
  label,
  value,
  options,
  onChange,
}: {
  label: string;
  value: number;
  options: string[];
  onChange: (n: number) => void;
}) {
  return (
    <label className="sw-select">
      {label}
      <select value={value} onChange={(e) => onChange(+e.target.value)}>
        {options.map((s, i) => (
          <option key={s} value={i}>
            {s}
          </option>
        ))}
      </select>
    </label>
  );
}
function Env({ p, mod = false }: { p: Uint8Array; mod?: boolean }) {
  const a = f(p, mod ? "modAttack" : "attack"),
    d = f(p, mod ? "modDecay" : "decay"),
    s = f(p, mod ? "modSustain" : "sustain"),
    r = f(p, mod ? "modRelease" : "release");
  const total = a + d + r + 500;
  const xx = (n: number) => 10 + (300 * n) / total;
  const yy = 93 - 80 * s;
  return (
    <svg className="sw-graph sw-env" viewBox="0 0 320 105">
      <path
        d={`M10 93 L${xx(a)} 13 L${xx(a + d)} ${yy} L${xx(a + d + 500)} ${yy} L310 93 Z`}
        fill="#a982ed25"
        stroke="#bd9fff"
        strokeWidth="2"
      />
    </svg>
  );
}
function DevicePresetWorkspace({
  connected,
  simulated,
  active,
  deviceMidiPreview = false,
  deviceMidiPortId = "",
  soundSelection,
  onReturnToDevice,
}: Props) {
  const [p, setP] = useState<Uint8Array>(() =>
    rename(makePreset(0), "New Preset"),
  );
  const [engine, setEngine] = useState<number>(0);
  const [audioReady, setAudioReady] = useState(false);
  const [synthAudioError, setSynthAudioError] = useState("");
  const enabled = audioReady && active && deviceMidiPreview;
  const velocity = 0.8;
  const octave = 4;
  const [slots, setSlots] = useState<Slot[]>([]);
  const [slot, setSlot] = useState(96);
  const [track, setTrack] = useState(2);
  const [supported, setSupported] = useState(false);
  const [, setStandalone] = useState(false);
  const [busy, setBusy] = useState(false);
  const [, setStatus] = useState(
    "Local sound design. Connect a compatible device to read and store presets.",
  );
  const [advanced, setAdvanced] = useState(false);
  const [editingLocal, setEditingLocal] = useState(true);
  const [hardwareTarget, setHardwareTarget] = useState<SoundSelection | null>(
    null,
  );
  const [hardwareNotice, setHardwareNotice] = useState("");
  const hardwareWriteLock = useRef(false);
  const [localNew, setLocalNew] = useState(true);
  const [localSlot, setLocalSlot] = useState(firstEmptySoundSlot);
  const [, setSaveNotice] = useState("New sound · not saved");
  const [, setLibraryRevision] = useState(0);
  const [catalogLoading, setCatalogLoading] = useState(false);
  const [libraryOpen, setLibraryOpen] = useState(false);
  const [libraryQuery, setLibraryQuery] = useState("");
  const [libraryEngine, setLibraryEngine] = useState("all");
  const [deviceEngines, setDeviceEngines] = useState<
    Record<number, { name: string; engine: number }>
  >({});
  const [deviceSource, setDeviceSource] = useState<{
    id: number;
    name: string;
  } | null>(null);
  const libraryHost = useRef<HTMLDivElement>(null);
  const libraryTrigger = useRef<HTMLButtonElement>(null);
  const librarySearch = useRef<HTMLInputElement>(null);
  useEffect(() => {
    if (!libraryOpen) return;
    librarySearch.current?.focus();
    const outside = (event: PointerEvent) => {
      if (
        event.target instanceof Node &&
        !libraryHost.current?.contains(event.target)
      )
        setLibraryOpen(false);
    };
    const escape = (event: KeyboardEvent) => {
      if (event.key === "Escape") {
        setLibraryOpen(false);
        libraryTrigger.current?.focus();
      }
    };
    document.addEventListener("pointerdown", outside);
    document.addEventListener("keydown", escape);
    return () => {
      document.removeEventListener("pointerdown", outside);
      document.removeEventListener("keydown", escape);
    };
  }, [libraryOpen]);
  useEffect(() => {
    if (!active) setLibraryOpen(false);
  }, [active]);
  useEffect(() => {
    setDeviceEngines({});
    setDeviceSource(null);
  }, [connected, simulated]);
  const connectionEpoch = useRef(0);
  const preview = useRef<Preview | null>(null);

  const soundDisplay = useRef<Display | null>(null);
  const pRef = useRef(p);
  pRef.current = p;
  const current = useRef({
    octave,
    velocity,
    enabled,
    engine,
    active,
    deviceMidiPreview,
  });
  current.current = {
    octave,
    velocity,
    enabled,
    engine,
    active,
    deviceMidiPreview,
  };
  const [midiStatus, setMidiStatus] = useState("MIDI: waiting for TILES");
  const midiNotes = useRef(
    new Map<number, { channel: number; note: number }>(),
  );
  const resetMidi = () => {
    midiNotes.current.clear();
    preview.current?.stopMidi();
    soundDisplay.current?.releaseAll();
  };
  const baseline = useRef(p.slice());
  useEffect(() => {
    const dirty = p.some((v, i) => v !== baseline.current[i]);
    markDraftDirty(dirty);
    if (!dirty || !editingLocal || localNew || !localSlot) return;
    try {
      // If the sound was removed elsewhere, don't silently recreate it.
      if (!slotRecord(localSlot))
        throw Error("Sound was removed from the local library");
      saveVirtualPreset(localSlot, p);
      baseline.current = p.slice();
      markDraftDirty(false);
      setSaveNotice("All changes saved locally");
    } catch (error) {
      setSaveNotice(`Not saved: ${String(error)}`);
    }
  }, [p, editingLocal, localNew, localSlot]);
  useEffect(() => {
    const refresh = () => setLibraryRevision((n) => n + 1);
    window.addEventListener("tiles:sim-presets-changed", refresh);
    return () =>
      window.removeEventListener("tiles:sim-presets-changed", refresh);
  }, []);
  const panic = () => {
    preview.current?.panic();
    soundDisplay.current?.releaseAll();
    midiNotes.current.clear();
  };
  // The global Audio & monitoring switch owns local playback.
  // The synth keeps its own voice bank for the currently edited patch.
  useEffect(() => {
    let cancelled = false;
    setAudioReady(false);
    setSynthAudioError("");
    if (!active || !deviceMidiPreview) {
      panic();
      return;
    }
    const player = preview.current ?? (preview.current = new Preview());
    void player
      .enable()
      .then(() => {
        if (!cancelled) setAudioReady(true);
      })
      .catch((error) => {
        if (!cancelled) setSynthAudioError(String(error));
      });
    return () => {
      cancelled = true;
      player.panic();
    };
  }, [active, deviceMidiPreview]);

  // Report synth-specific audio status in the global monitor, not the editor.
  useEffect(() => {
    const detail = !active
      ? ""
      : !playsHere(engine)
        ? `${engines[engine]}: visual preview only; play it on TILES to hear it.`
        : !deviceMidiPreview
          ? "Synth local preview is off."
          : synthAudioError
            ? `Synth audio: ${synthAudioError}`
            : !enabled
              ? "Starting synth preview…"
              : `Synth preview ready. ${midiStatus}`;
    window.dispatchEvent(
      new CustomEvent("tiles:synth-audio-status", { detail }),
    );
  }, [active, engine, deviceMidiPreview, enabled, synthAudioError, midiStatus]);

  useEffect(() => {
    const stop = () => panic();
    window.addEventListener("tiles:all-notes-off", stop);
    return () => window.removeEventListener("tiles:all-notes-off", stop);
  }, []);

  useEffect(() => {
    preview.current?.update(p);
  }, [p]);
  useEffect(() => {
    if (!soundSelection) return;
    setDeviceSource(null);
    panic();
    baseline.current = soundSelection.record.slice();
    setP(validate(soundSelection.record.slice()));
    setEngine(soundSelection.record[3]);
    setSlot(soundSelection.slot);
    setLocalSlot(soundSelection.slot);
    setTrack(soundSelection.track);
    setHardwareTarget(soundSelection.hardware ? soundSelection : null);
    setHardwareNotice(
      soundSelection.hardware
        ? `Loaded TILES slot ${soundSelection.slot}. Changes are staged until Save to TILES.`
        : "",
    );
    setEditingLocal(!soundSelection.hardware);
    setLocalNew(Boolean(soundSelection.isNew));
    markDraftDirty(false);
    setSaveNotice(
      soundSelection.isNew ? "New sound · not saved" : "Loaded local sound",
    );
    setStatus(
      soundSelection.hardware
        ? `Physical slot ${soundSelection.slot}: ${soundSelection.label}. No data written.`
        : `Simulator track ${soundSelection.track}, slot ${soundSelection.slot}: ${soundSelection.label}. No device data was read or written.`,
    );
  }, [soundSelection]);
  useEffect(() => {
    if (!active) {
      panic();
    }
  }, [active]);
  useEffect(
    () => () => {
      preview.current?.close();
    },
    [],
  );
  useEffect(() => {
    const epoch = ++connectionEpoch.current;
    setSupported(false);
    setStandalone(false);
    setSlots([]);
    setCatalogLoading(false);
    if (!active || !connected || simulated) return;
    setCatalogLoading(true);
    void readDeviceCatalog()
      .then(({ rows, standalone }) => {
        if (connectionEpoch.current !== epoch) return;
        setSlots(rows);
        setStandalone(standalone);
        setSupported(true);
        setStatus(`${rows.length} device presets found. No data written.`);
      })
      .catch((error) => {
        if (connectionEpoch.current === epoch) setStatus(String(error));
      })
      .finally(() => {
        if (connectionEpoch.current === epoch) setCatalogLoading(false);
      });
    return () => {
      if (connectionEpoch.current === epoch) connectionEpoch.current++;
    };
  }, [active, connected, simulated]);

  useEffect(() => {
    const map = new Map<string, number>();
    const down = (e: KeyboardEvent) => {
      const c = current.current;
      if (
        !c.active ||
        (playsHere(c.engine) && !c.enabled) ||
        e.repeat ||
        e.ctrlKey ||
        e.metaKey ||
        e.altKey ||
        /INPUT|SELECT|TEXTAREA|BUTTON/.test((e.target as HTMLElement)?.tagName)
      )
        return;
      const k = keys.indexOf(e.key.toLowerCase());
      if (k < 0) return;
      e.preventDefault();
      const n = (c.octave + 1) * 12 + k;
      map.set(e.key.toLowerCase(), n);
      if (playsHere(c.engine)) preview.current?.noteOn(n, pRef.current, c.velocity);
      soundDisplay.current?.press(`local-${n}`, c.velocity);
    };
    const up = (e: KeyboardEvent) => {
      const n = map.get(e.key.toLowerCase());
      if (n === undefined) return;
      map.delete(e.key.toLowerCase());
      preview.current?.noteOff(n);
      soundDisplay.current?.release(`local-${n}`);
    };
    const blur = () => {
      map.clear();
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
  // The MIDI connection is separate from the USB vendor configuration connection.
  useEffect(() => {
    if (!active || !deviceMidiPreview || !deviceMidiPortId) {
      resetMidi();
      setMidiStatus(
        deviceMidiPreview
          ? "MIDI: select a TILES input in Audio & monitoring"
          : "MIDI: enable local preview in Audio & monitoring",
      );
      return;
    }
    const release = (channel: number, note: number) => {
      const id = midiVoiceId(channel, note);
      if (!midiNotes.current.delete(id)) return;
      preview.current?.noteOff(id);
      soundDisplay.current?.release(`midi-${id}`);
    };
    return connectTilesMidi(
      {
        status: setMidiStatus,
        reset: resetMidi,
        noteOn: (channel, note, velocity) => {
          const c = current.current,
            player = preview.current;
          if (!c.active || !c.deviceMidiPreview) return;
          if (
            playsHere(c.engine) &&
            (!c.enabled ||
              !player?.context ||
              player.context.state !== "running")
          )
            return;
          const id = midiVoiceId(channel, note);
          if (playsHere(c.engine))
            player?.noteOn(note, pRef.current, velocity, id, true);
          soundDisplay.current?.press(`midi-${id}`, velocity);
          midiNotes.current.set(id, { channel, note });
        },
        noteOff: release,
        pressure: (channel, pressure) => {
          for (const [id, v] of midiNotes.current) {
            if (v.channel === channel) {
              preview.current?.setPressure(id, pressure, pRef.current);
              soundDisplay.current?.move(`midi-${id}`, pressure);
            }
          }
        },
        slide: (channel, slide) => {
          for (const [id, v] of midiNotes.current) {
            if (v.channel === channel)
              preview.current?.setSlide(id, slide, pRef.current);
          }
        },
        allNotesOff: (channel) => {
          for (const v of Array.from(midiNotes.current.values())) {
            if (v.channel === channel) release(channel, v.note);
          }
        },
      },
      deviceMidiPortId,
    );
  }, [active, deviceMidiPreview, deviceMidiPortId]);
  function selectEngine(n: number) {
    if (n === engine) return;
    if (
      !window.confirm(
        "Change engine? This initializes a new sound and replaces the current draft.",
      )
    )
      return;
    panic();
    setEngine(n);
    setP(rename(makePreset(n as Engine), localNew ? "New Preset" : name(p)));
  }
  function installPreset(q: Uint8Array) {
    panic();
    const valid = validate(q);
    baseline.current = valid.slice();
    setP(valid);
    setEngine(q[3]);
    markDraftDirty(false);
  }
  async function task(fn: () => Promise<void>) {
    if (busy) return;
    setBusy(true);
    try {
      await fn();
    } catch (e) {
      setStatus(String(e));
    } finally {
      setBusy(false);
    }
  }
  async function listDevice() {
    setDeviceEngines({});
    const epoch = connectionEpoch.current;
    const { rows, standalone } = await readDeviceCatalog();
    if (connectionEpoch.current !== epoch) return;
    setSlots(rows);
    setStandalone(standalone);
    setSupported(true);
    setStatus(`${rows.length} device presets found. No data written.`);
  }
  function mayLeaveSound() {
    const dirty = p.some((v, i) => v !== baseline.current[i]);
    return !dirty || window.confirm("Discard unsaved changes to this sound?");
  }
  function openNewSound(record: Uint8Array, target = firstEmptySoundSlot()) {
    setHardwareTarget(null);
    setDeviceSource(null);
    installPreset(record);
    setEditingLocal(true);
    setLocalNew(true);
    setLocalSlot(target);
    setSaveNotice("New sound · not saved");
  }
  function chooseLocalSound(id: number) {
    // A local selection replaces any previous device-only association.
    if (busy) return;
    const record = id ? slotRecord(id) : undefined;
    if ((record || !localNew) && !mayLeaveSound()) return;
    if (!record) {
      // Move an unsaved draft between empty slots without losing its parameters.
      if (localNew) {
        setLocalSlot(id);
        return;
      }
      openNewSound(rename(makePreset(engine as Engine), "New Preset"), id);
      return;
    }
    setHardwareTarget(null);
    setDeviceSource(null);
    installPreset(record);
    setEditingLocal(true);
    setLocalNew(false);
    setLocalSlot(id);
    setSlot(id);
    selectSlot(track, id);
    setSaveNotice("Loaded local sound");
  }
  function saveNewSound() {
    try {
      if (!localNew) throw Error("This sound already exists");
      if (!localSlot) throw Error("No empty local slot is available");
      if (slotRecord(localSlot))
        throw Error("That slot is now occupied. Choose another empty slot.");
      saveVirtualPreset(localSlot, validate(p.slice()));
      selectSlot(track, localSlot);
      baseline.current = p.slice();
      markDraftDirty(false);
      setEditingLocal(true);
      setLocalNew(false);
      setSlot(localSlot);
      setSaveNotice("All changes saved locally");
    } catch (error) {
      setSaveNotice(`Not saved: ${String(error)}`);
    }
  }
  const readDevice = (target = slot) => {
    if (
      busy ||
      catalogLoading ||
      !connected ||
      simulated ||
      !supported ||
      !mayLeaveSound()
    )
      return;
    const epoch = connectionEpoch.current;
    const previousDraft = pRef.current;
    void task(async () => {
      const data = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${target}`, true),
      );
      if (connectionEpoch.current !== epoch) return;
      if (pRef.current !== previousDraft) {
        setStatus(
          "Sound changed while reading TILES. Read the slot again when ready.",
        );
        return;
      }
      openNewSound(data, slotRecord(target) ? firstEmptySoundSlot() : target);
      setDeviceSource({ id: target, name: name(data) });
      setSlot(target);
      setStatus(
        `Loaded physical slot ${target}: ${name(data)}. Save sound to create a local copy.`,
      );
    });
  };
  const realCatalog = connected && !simulated && supported;
  const localSounds = Array.from({ length: 96 }, (_, i) => i + 1).flatMap(
    (id) => {
      const record = slotRecord(id);
      return record
        ? [
            {
              id,
              label: name(record),
              engine: record[3],
              source: "local" as const,
              device: realCatalog
                ? slots.find(
                    (entry) => entry.id === id && entry.name === name(record),
                  )
                : undefined,
            },
          ]
        : [];
    },
  );
  const deviceOnlySounds = realCatalog
    ? slots
        .filter(
          (entry) => !localSounds.some((row) => row.device?.id === entry.id),
        )
        .map((entry) => ({
          id: entry.id,
          label: entry.name,
          source: "device" as const,
          device: entry,
          engine:
            deviceEngines[entry.id]?.name === entry.name
              ? deviceEngines[entry.id].engine
              : -1,
        }))
    : [];
  const selectedDevice = realCatalog
    ? deviceSource
      ? slots.find(
          (entry) =>
            entry.id === deviceSource.id && entry.name === deviceSource.name,
        )
      : !localNew && editingLocal
        ? slots.find(
            (entry) => entry.id === localSlot && entry.name === name(p),
          )
        : undefined
    : undefined;
  const deviceOccupied =
    realCatalog && slots.some((entry) => entry.id === localSlot);
  const canAdd =
    realCatalog &&
    !catalogLoading &&
    !busy &&
    !localNew &&
    editingLocal &&
    !!localSlot &&
    !deviceOccupied &&
    !!window.tiles.usb.putPreset &&
    !!name(p).trim();
  const canRemove =
    realCatalog &&
    !catalogLoading &&
    !busy &&
    selectedDevice?.type === "stored";
  const deviceActionHint = !realCatalog
    ? "Connect firmware that supports PRESET LIST"
    : catalogLoading || busy
      ? "Device operation in progress"
      : selectedDevice?.type === "factory"
        ? "Factory sounds cannot be removed by this firmware"
        : selectedDevice
          ? "Remove the custom record; its factory sound may return"
          : localNew
            ? "Save the sound locally first"
            : deviceOccupied
                ? "This device slot contains another sound. Use the explicit device preset controls to choose another slot."
                : !window.tiles.usb.putPreset
                  ? "Binary preset IPC is not available"
                  : "Copy this sound to the same empty slot on TILES";
  const visibleSounds = [...localSounds, ...deviceOnlySounds].filter((row) => {
    const query = libraryQuery.trim().toLowerCase();
    const kind = engines[row.engine] ?? "Unknown engine";
    return (
      (libraryEngine === "all" || row.engine === Number(libraryEngine)) &&
      (!query || `${row.label} ${kind} ${row.id}`.toLowerCase().includes(query))
    );
  });
  function startNewPreset() {
    if (busy || !mayLeaveSound()) return;
    openNewSound(rename(makePreset(engine as Engine), "New Preset"));
    setLibraryOpen(false);
  }
  async function saveHardwareSound() {
    const target = hardwareTarget;
    const put = window.tiles.usb.putPreset;
    if (
      !target?.hardware ||
      !connected ||
      simulated ||
      !active ||
      busy ||
      hardwareWriteLock.current ||
      !put
    )
      return;
    let record: Uint8Array;
    try {
      record = validate(pRef.current.slice());
    } catch (error) {
      setHardwareNotice(String(error));
      return;
    }
    const previous = baseline.current.slice();
    const equal = (a: Uint8Array, b: Uint8Array) =>
      a.length === b.length && a.every((v, i) => v === b[i]);
    if (equal(record, previous)) {
      setHardwareNotice("No unsaved changes.");
      return;
    }
    if (
      !window.confirm(
        `Update physical TILES preset ${target.slot} (${name(previous)})? Stop playing and stop the clock first. This replaces the stored record in this slot.`,
      )
    )
      return;
    const epoch = connectionEpoch.current;
    hardwareWriteLock.current = true;
    setBusy(true);
    setHardwareNotice("Checking hardware preset before writing…");
    let writeAttempted = false;
    try {
      const info = await window.tiles.usb.command("INFO", true);
      if (
        !info.includes(target.hardware.unit) ||
        !info.includes(target.hardware.board) ||
        !info.includes(target.hardware.firmware) ||
        info.includes("simulator=1")
      )
        throw Error(
          "Device identity or firmware changed; reopen the sound from TILES",
        );
      if (connectionEpoch.current !== epoch)
        throw Error("Connection or workspace changed");
      const currentRecord = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${target.slot}`, true),
      );
      if (!equal(currentRecord, previous))
        throw Error(
          "Preset changed on TILES since opening; reopen it before saving",
        );
      if (connectionEpoch.current !== epoch)
        throw Error("Connection or workspace changed");
      // Keep the original record as a downloadable backup before the first write.
      download(currentRecord);
      writeAttempted = true;
      await put(target.slot, Array.from(record));
      if (connectionEpoch.current !== epoch)
        throw Error("Connection or workspace changed during write");
      const readback = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${target.slot}`, true),
      );
      if (!equal(readback, record))
        throw Error(
          "Readback differs; inspect the hardware slot before retrying",
        );
      if (connectionEpoch.current !== epoch)
        throw Error("Connection or workspace changed during verification");
      baseline.current = readback.slice();
      markDraftDirty(!equal(pRef.current, readback));
      setHardwareNotice(
        `Saved and verified on TILES slot ${target.slot}. Reselect the sound on the instrument to hear it.`,
      );
      window.dispatchEvent(new Event("tiles:hardware-preset-saved"));
    } catch (error) {
      setHardwareNotice(
        `${String(error)}. ${writeAttempted ? "Write may have occurred; inspect the slot before retrying." : "No write attempted."}`,
      );
    } finally {
      hardwareWriteLock.current = false;
      setBusy(false);
    }
  }
  function saveFromToolbar() {
    if (hardwareTarget) {
      void saveHardwareSound();
      return;
    }
    if (localNew) {
      saveNewSound();
      return;
    }
    if (!editingLocal || !localSlot) return;
    try {
      if (!slotRecord(localSlot))
        throw Error("Sound was removed from the local library");
      saveVirtualPreset(localSlot, validate(p.slice()));
      baseline.current = p.slice();
      markDraftDirty(false);
      setSaveNotice("All changes saved locally");
    } catch (error) {
      setSaveNotice(`Not saved: ${String(error)}`);
    }
  }
  function changeLibraryEngine(value: string) {
    setLibraryEngine(value);
    if (value === "all" || busy || catalogLoading) return;
    const unknown = deviceOnlySounds.filter((row) => row.engine < 0);
    if (!unknown.length) return;
    const epoch = connectionEpoch.current;
    void task(async () => {
      for (const row of unknown) {
        if (connectionEpoch.current !== epoch) return;
        try {
          const record = parseRecord(
            await window.tiles.usb.command(`PRESET GET ${row.id}`, true),
          );
          if (connectionEpoch.current !== epoch) return;
          if (name(record) === row.label)
            setDeviceEngines((old) => ({
              ...old,
              [row.id]: { name: row.label, engine: record[3] },
            }));
        } catch {
          /* Keep unknown entries explicit; do not guess their engine. */
        }
      }
    });
  }
  function chooseLibraryRow(row: (typeof visibleSounds)[number]) {
    if (busy || catalogLoading) return;
    if (row.source === "device") readDevice(row.id);
    else chooseLocalSound(row.id);
    setLibraryOpen(false);
    libraryTrigger.current?.focus();
  }
  function toggleSelectedDevice() {
    if (selectedDevice) {
      if (!canRemove) return;
      const target = selectedDevice.id;
      const expectedName = selectedDevice.name;
      if (
        !window.confirm(
          `Remove ${expectedName} from TILES slot ${target}? A factory sound may return. Your local copy is retained. Stop playing before continuing.`,
        )
      )
        return;
      const epoch = connectionEpoch.current;
      void task(async () => {
        const { rows } = await readDeviceCatalog();
        if (connectionEpoch.current !== epoch) return;
        if (
          !rows.some(
            (row) =>
              row.id === target &&
              row.name === expectedName &&
              row.type === "stored",
          )
        )
          throw Error("Device sound changed; refresh and try again");
        const backup = parseRecord(
          await window.tiles.usb.command(`PRESET GET ${target}`, true),
        );
        if (connectionEpoch.current !== epoch) return;
        if (name(backup) !== expectedName)
          throw Error("Device sound changed; nothing removed");
        download(backup);
        const reply = await window.tiles.usb.command(`PRESET CLEAR ${target}`);
        if (reply[0] !== "OK") throw Error(reply.join(" "));
        await listDevice();
        if (connectionEpoch.current === epoch) {
          setDeviceSource(null);
          setDeviceEngines({});
          setStatus(
            `Custom sound removed from slot ${target}. Local sounds are unchanged; any factory sound is restored.`,
          );
        }
      });
      return;
    }
    if (!canAdd) return;
    const target = localSlot;
    let record: Uint8Array;
    try {
      record = validate(p.slice());
    } catch (error) {
      setStatus(String(error));
      return;
    }
    if (
      !window.confirm(
        `Add ${name(record)} to empty TILES slot ${target}? Stop playing before continuing.`,
      )
    )
      return;
    const epoch = connectionEpoch.current;
    void task(async () => {
      const { rows } = await readDeviceCatalog();
      if (connectionEpoch.current !== epoch) return;
      if (rows.some((row) => row.id === target))
        throw Error("Device slot is occupied. Nothing overwritten.");
      const put = window.tiles.usb.putPreset;
      if (!put) throw Error("Binary preset IPC not installed");
      await put(target, Array.from(record));
      if (connectionEpoch.current !== epoch) return;
      const check = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${target}`, true),
      );
      if (!check.every((byte, i) => byte === record[i]))
        throw Error(
          "Device readback differs; inspect the slot before retrying",
        );
      await listDevice();
      if (connectionEpoch.current === epoch)
        setStatus(
          `Added and verified ${name(record)} on TILES slot ${target}.`,
        );
    });
  }

  const dial = (
    label: string,
    k: Common,
    min: number,
    max: number,
    step: number,
    unit = "",
    audition = true,
  ) => (
    <Dial
      key={k}
      label={label}
      value={f(p, k)}
      min={min}
      max={max}
      step={step}
      unit={unit}
      preview={audition}
      onChange={(v) => setP((prev) => setF(prev, k, v))}
    />
  );
  const gd = (
    label: string,
    k: Grain,
    min: number,
    max: number,
    step: number,
    unit = "",
    audition = true,
  ) => (
    <Dial
      key={k}
      label={label}
      value={g(p, k)}
      min={min}
      max={max}
      step={step}
      unit={unit}
      preview={audition}
      onChange={(v) => setP((prev) => setG(prev, k, v))}
    />
  );
  const xd = (
    label: string,
    k: Extra,
    min: number,
    max: number,
    step: number,
    audition = true,
  ) => (
    <Dial
      key={k}
      label={label}
      value={x(p, k)}
      min={min}
      max={max}
      step={step}
      preview={audition}
      onChange={(v) => setP((prev) => setX(prev, k, v))}
    />
  );
  return (
    <div className="sw-root tl-page">
      <div className="sw-sound-toolbar">
        <div className="sw-tabs tl-opts" aria-label="Synth engine">
          {/* Bubble and piano sounds come from TILES: a tab only while one is open. */}
          {engines.map(
            (n, i) =>
              (i < 4 || engine === i) && (
                <button
                  key={n}
                  aria-pressed={engine === i}
                  onClick={() => selectEngine(i)}
                >
                  {n}
                </button>
              ),
          )}
        </div>
        <SynthToolbarActions><div className="sw-sound-actions">
          {onReturnToDevice && soundSelection && (
            <button type="button" disabled={busy} onClick={onReturnToDevice}>
              Back to device
            </button>
          )}
          <input
            aria-label="Sound name"
            placeholder="Sound name"
            maxLength={10}
            value={name(p)}
            onChange={(event) => setP((old) => rename(old, event.target.value))}
          />
          <button type="button" disabled={busy} onClick={startNewPreset}>
            New Preset
          </button>
          <button
            type="button"
            className="sw-save-sound"
            disabled={
              hardwareTarget
                ? busy ||
                  !connected ||
                  simulated ||
                  !window.tiles.usb.putPreset ||
                  !name(p).trim()
                : busy ||
                  !localSlot ||
                  !name(p).trim() ||
                  (!localNew && !editingLocal) ||
                  (localNew && !!slotRecord(localSlot))
            }
            onClick={saveFromToolbar}
          >
            {hardwareTarget ? "Save to TILES" : "Save Sound"}
          </button>
          <button
            type="button"
            className="sw-device-action"
            title={deviceActionHint}
            disabled={
              !!hardwareTarget || (selectedDevice ? !canRemove : !canAdd)
            }
            onClick={toggleSelectedDevice}
          >
            {selectedDevice ? "Remove from device" : "Add to device"}
          </button>
          <div className="sw-library-host" ref={libraryHost}>
            <button
              type="button"
              className="sw-library-trigger"
              ref={libraryTrigger}
              aria-label="Sound library"
              title="Sound library"
              aria-expanded={libraryOpen}
              aria-controls="sw-sound-library"
              onClick={() => setLibraryOpen((open) => !open)}
            >
              <svg
                viewBox="0 0 24 24"
                width="22"
                height="22"
                fill="none"
                stroke="currentColor"
                strokeWidth="1.5"
                strokeLinecap="round"
                aria-hidden="true"
              >
                <path d="M4 6h16M4 12h16M4 18h16" />
              </svg>
            </button>
            {libraryOpen && (
              <section
                className="sw-library-popover snt-synth-sound-library-popup"
                id="sw-sound-library"
                aria-label="Sound library"
              >
                <header>
                  <strong>Sound library</strong>
                  <button
                    type="button"
                    aria-label="Close sound library"
                    onClick={() => {
                      setLibraryOpen(false);
                      libraryTrigger.current?.focus();
                    }}
                  >
                    ×
                  </button>
                </header>
                <input
                  ref={librarySearch}
                  type="search"
                  aria-label="Search sounds"
                  placeholder="Search sounds…"
                  value={libraryQuery}
                  onChange={(event) => setLibraryQuery(event.target.value)}
                />
                <div className="sw-library-filters">
                  <label>
                    Engine{" "}
                    <select
                      aria-label="Filter by synth engine"
                      value={libraryEngine}
                      disabled={busy || catalogLoading}
                      onChange={(event) =>
                        changeLibraryEngine(event.target.value)
                      }
                    >
                      <option value="all">All engines</option>
                      {engines.map((kind, i) => (
                        <option key={kind} value={i}>
                          {kind}
                        </option>
                      ))}
                    </select>
                  </label>
                  <button
                    type="button"
                    disabled={!connected || simulated || busy || catalogLoading}
                    onClick={() => void task(listDevice)}
                  >
                    Refresh device
                  </button>
                </div>

                <div className="sw-library-list">
                  {visibleSounds.map((row) => {
                    const chosen =
                      row.source === "device"
                        ? deviceSource?.id === row.id &&
                          deviceSource.name === row.label
                        : !localNew && !deviceSource && row.id === localSlot;
                    return (
                      <button
                        type="button"
                        key={`${row.source}:${row.id}`}
                        className="sw-library-row"
                        aria-current={chosen ? "true" : undefined}
                        disabled={busy || catalogLoading}
                        onClick={() => chooseLibraryRow(row)}
                      >
                        <span className="sw-library-index">
                          {String(row.id).padStart(2, "0")}
                        </span>
                        <span className="sw-library-name">
                          {row.label}
                          <small>
                            {engines[row.engine] ?? "Unknown engine"}
                            {row.source === "device" ? " · Device only" : ""}
                          </small>
                        </span>
                        {row.device ? (
                          <span
                            className="sw-library-check"
                            title={
                              row.device.type === "factory"
                                ? "On TILES · factory sound"
                                : "On TILES · stored sound"
                            }
                            aria-label="On TILES"
                          >
                            ✓
                          </span>
                        ) : (
                          <span
                            className="sw-library-check sw-library-unverified"
                            title={
                              realCatalog
                                ? "Not matched on TILES"
                                : "Device presence unknown"
                            }
                          >
                            —
                          </span>
                        )}
                      </button>
                    );
                  })}
                  {!visibleSounds.length && (
                    <p className="sw-library-meta">No matching sounds.</p>
                  )}
                </div>
              </section>
            )}
          </div>
        </div></SynthToolbarActions>
      </div>
      {hardwareTarget && (
        <p className="sw-library-meta" role="status">
          Hardware preset {hardwareTarget.slot} · {hardwareNotice}
          {!connected || simulated
            ? " · Connect the original physical TILES to save."
            : !window.tiles.usb.putPreset
              ? " · Binary preset IPC missing; saving is disabled."
              : ""}
        </p>
      )}
      <div data-sw-module-layout="true" className="sw-layout">
        <div data-sw-module-flow="true" className="sw-main">
          <div className="sw-module-engine">
            <Panel>
              <div className="sw-inline">
                {(engine === 0 || engine === 2) && (
                  <Select
                    label=""
                    value={bankIds.indexOf(p[14])}
                    options={bankNames}
                    onChange={(v) => setP((old) => byte(old, 14, bankIds[v]))}
                  />
                )}
              </div>
              <SentiaSoundDisplay
                record={p}
                active={active}
                analyser={
                  enabled && playsHere(engine)
                    ? (preview.current?.analyser ?? null)
                    : null
                }
                displayRef={soundDisplay}
              />
              {engine === 0 && (
                <>
                  <div className="sw-knobs">
                    {dial("Position", "wave", 0, 1, 0.01)}
                    <Dial
                      label="Unison"
                      value={Math.max(1, p[15])}
                      min={1}
                      max={7}
                      step={1}
                      onChange={(v) => setP((old) => byte(old, 15, v))}
                    />
                    {dial("Detune", "detune", 0, 100, 1, "¢")}
                    {dial("Width", "width", 0, 1, 0.01)}
                    {xd("Sub", "sub", 0, 1, 0.01)}
                    {xd("Noise", "noise", 0, 1, 0.01, false)}
                    {dial("Drive", "drive", 0, 8, 0.01, "", false)}
                    {dial("Fold", "fold", 0, 1, 0.01, "", false)}
                  </div>
                </>
              )}
              {engine === 1 && (
                <>
                  <div className="sw-inline">
                    <Dial
                      label="Algorithm"
                      value={p[322] + 1}
                      min={1}
                      max={32}
                      step={1}
                      preview={false}
                      onChange={(v) => setP((old) => byte(old, 322, v - 1))}
                    />
                    <Dial
                      label="Feedback"
                      value={p[323]}
                      min={0}
                      max={7}
                      step={1}
                      preview={false}
                      onChange={(v) => setP((old) => byte(old, 323, v))}
                    />
                  </div>
                  <div className="sw-operators">
                    {Array.from({ length: 6 }, (_, i) => {
                      const off = ENGINE_AT + (5 - i) * 21;
                      return (
                        <div key={i}>
                          <b>OP {i + 1}</b>
                          <label>
                            Output {i > 1 ? "†" : ""}{" "}
                            <input
                              type="range"
                              min={0}
                              max={99}
                              value={p[off + 16]}
                              onChange={(e) =>
                                setP((old) =>
                                  byte(old, off + 16, +e.target.value),
                                )
                              }
                            />
                            {p[off + 16]}
                          </label>
                          <label>
                            Coarse {i > 1 ? "†" : ""}{" "}
                            <input
                              type="number"
                              min={0}
                              max={31}
                              value={p[off + 18]}
                              onChange={(e) =>
                                setP((old) =>
                                  byte(
                                    old,
                                    off + 18,
                                    Math.max(0, Math.min(31, +e.target.value)),
                                  ),
                                )
                              }
                            />
                          </label>
                          <label>
                            Fine †{" "}
                            <input
                              type="number"
                              min={0}
                              max={99}
                              value={p[off + 19]}
                              onChange={(e) =>
                                setP((old) =>
                                  byte(
                                    old,
                                    off + 19,
                                    Math.max(0, Math.min(99, +e.target.value)),
                                  ),
                                )
                              }
                            />
                          </label>
                        </div>
                      );
                    })}
                  </div>
                </>
              )}
              {engine === 2 && (
                <>
                  <div className="sw-knobs">
                    {gd("Size", "size", 15, 500, 1, " ms")}
                    {gd("Density", "density", 2, 45, 1, "/s")}
                    {gd("Spray", "spray", 0, 1, 0.01)}
                    {gd("Scatter", "scatter", 0, 1200, 1, "¢")}
                    {gd("Spread", "spread", 0, 1, 0.01)}
                    {gd("Jitter", "jitter", 0, 1, 0.01, "", false)}
                    {gd("Scan", "scan", -8, 8, 0.01, "", false)}
                    {gd("Reverse", "reverse", 0, 1, 0.01, "", false)}
                  </div>
                  <Select
                    label="Grain source"
                    value={p[188]}
                    options={["Wavetable", "Tape / drum slot"]}
                    onChange={(v) => setP((old) => byte(old, 188, v))}
                  />
                  {p[188] === 1 && (
                    <Select
                      label="Tape slot"
                      value={p[189]}
                      options={Array.from(
                        { length: 8 },
                        (_, i) => `Drum ${i + 1}`,
                      )}
                      onChange={(v) => setP((old) => byte(old, 189, v))}
                    />
                  )}
                </>
              )}
              {engine === 3 && (
                <>
                  <Select
                    label="Material"
                    value={p[ENGINE_AT]}
                    options={["String", "Bar", "Glass"]}
                    onChange={(v) => setP((old) => byte(old, ENGINE_AT, v))}
                  />
                  <div className="sw-knobs">
                    <Dial
                      label="Modes"
                      value={p[ENGINE_AT + 1]}
                      min={1}
                      max={22}
                      step={1}
                      preview={false}
                      onChange={(v) => setP((old) => byte(old, ENGINE_AT + 1, v))}
                    />
                    {bowedFields
                      .slice(0, 7)
                      .map(({ key, label, min, max, step, unit }) => (
                        <Dial
                          key={key}
                          label={label}
                          value={bowedValue(p, key)}
                          min={min}
                          max={max}
                          step={step}
                          unit={unit}
                          preview={false}
                          onChange={(v) =>
                            setP((old) => setBowedValue(old, key, v))
                          }
                        />
                      ))}
                  </div>
                  <details>
                    <summary>All bowed parameters</summary>
                    <div className="sw-knobs">
                      {bowedFields
                        .slice(7)
                        .map(({ key, label, min, max, step, unit }) => (
                          <Dial
                            key={key}
                            label={label}
                            value={bowedValue(p, key)}
                            min={min}
                            max={max}
                            step={step}
                            unit={unit}
                            preview={false}
                            onChange={(v) =>
                              setP((old) => setBowedValue(old, key, v))
                            }
                          />
                        ))}
                    </div>
                  </details>
                </>
              )}
            </Panel>
          </div>

          <div className="sw-pair">
            <Panel title="Modulation">
              <LfoControls p={p} setP={setP} />
            </Panel>

            <Panel title="Effects">
              <div className="sw-knobs">
                {dial("Reverb", "reverb", 0, 1, 0.01, "", false)}
                {dial("Delay", "delay", 0, 1, 0.01, "", false)}
                {dial("Chorus", "chorus", 0, 1, 0.01, "", false)}
                {dial("FX drive", "fxDrive", 0, 1, 0.01, "", false)}
                {dial("Crush", "crush", 0, 1, 0.01, "", false)}
                {dial("Pump", "pump", 0, 1, 0.01, "", false)}
              </div>
              <button onClick={() => setAdvanced(!advanced)}>
                {advanced ? "Hide advanced" : "Show advanced"}
              </button>
              {advanced && (
                <>
                  <Env p={p} mod />
                  <div className="sw-knobs">
                    {dial("Mod attack", "modAttack", 0, 6000, 10, " ms", false)}
                    {dial("Mod decay", "modDecay", 0, 6000, 10, " ms", false)}
                    {dial("Mod sustain", "modSustain", 0, 1, 0.01, "", false)}
                    {dial(
                      "Mod release",
                      "modRelease",
                      0,
                      6000,
                      10,
                      " ms",
                      false,
                    )}
                    {xd("LFO 2 rate", "lfo2Rate", 0, 30, 0.1, false)}
                    {dial("Glide", "glide", 0, 1000, 1, " ms", false)}
                    {dial("Drift", "drift", 0, 100, 1, "¢", false)}
                  </div>
                  <Select
                    label="Voice mode"
                    value={p[17]}
                    options={["Poly", "Mono", "Legato"]}
                    onChange={(v) => setP((old) => byte(old, 17, v))}
                  />
                </>
              )}
            </Panel>
          </div>
          <ExpressionMapping p={p} setP={setP} />
          <FullPresetFields p={p} setP={setP} />
        </div>
        <aside data-sw-module-flow="true" className="sw-side">
          <div className="sw-module-filter">
            <Panel title="Filter">
              <FilterResponse
                type={p[16]}
                cutoff={f(p, "cutoff")}
                resonance={f(p, "resonance")}
              />
              <Select
                label="Type"
                value={p[16]}
                options={["LP 12", "BP 12", "HP 12", "Ladder 24"]}
                onChange={(v) => setP((old) => byte(old, 16, v))}
              />
              <div className="sw-knobs">
                {dial("Cutoff", "cutoff", 40, 20000, 1, " Hz")}
                {dial("Resonance", "resonance", 0, 1, 0.01)}
                {dial("Key track", "keyTrack", -1, 2, 0.01, "", false)}
              </div>
            </Panel>
          </div>
          <div className="sw-module-amp">
            <Panel title="Amp envelope">
              <Env p={p} />
              <div className="sw-knobs">
                {dial("Attack", "attack", 0, 6000, 10, " ms")}
                {dial("Decay", "decay", 0, 6000, 10, " ms")}
                {dial("Sustain", "sustain", 0, 1, 0.01)}
                {dial("Release", "release", 0, 6000, 10, " ms")}
              </div>
            </Panel>
          </div>
        </aside>
      </div>
    </div>
  );
}

// SENTIA_LAYERED_SYNTH_PROTOTYPE: retain both editors and their drafts.
export function SynthWorkspace(props: Props) {
  const [layered, setLayered] = useLayeredState(false);
  useLayeredEffect(() => {
    if (props.soundSelection) setLayered(false);
  }, [props.soundSelection]);
  return (
    <>
      <SynthToolbarRow><div className="ls-switch" aria-label="Synth editor">
        <button
          type="button"
          aria-pressed={!layered}
          onClick={() => setLayered(false)}
        >
          Default Synth
        </button>
        <button
          type="button"
          aria-pressed={layered}
          onClick={() => setLayered(true)}
        >
          Sam's Synth
        </button>
      </div></SynthToolbarRow>
      <div style={{ display: layered ? "none" : "block" }}>
        <DevicePresetWorkspace {...props} active={props.active && !layered} />
      </div>
      <div style={{ display: layered ? "block" : "none" }}>
        <LayeredSynth
          active={props.active && layered}
          deviceMidiPreview={props.deviceMidiPreview}
          deviceMidiPortId={props.deviceMidiPortId}
        />
      </div>
    </>
  );
}
