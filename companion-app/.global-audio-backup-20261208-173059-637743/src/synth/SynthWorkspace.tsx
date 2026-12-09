import {
  saveVirtualPreset,
  slotName,
  slotRecord,
  markDraftDirty,
  selectSlot,
} from "./soundMenu";
import { FullPresetFields } from "./FullPresetFields";
import type { SoundSelection } from "./soundMenu";
import { useEffect, useRef, useState } from "react";
import type { ReactNode } from "react";
import {
  banks,
  engines,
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
  fmDb,
  setFmDb,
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
const noteNames = [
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
export function SynthWorkspace({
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
  const [enabled, setEnabled] = useState(false);
  const [velocity, setVelocity] = useState(0.8);
  const [octave, setOctave] = useState(4);
  const [held, setHeld] = useState<number[]>([]);
  const [slots, setSlots] = useState<Slot[]>([]);
  const [slot, setSlot] = useState(96);
  const [track, setTrack] = useState(2);
  const [supported, setSupported] = useState(false);
  const [standalone, setStandalone] = useState(false);
  const [busy, setBusy] = useState(false);
  const [status, setStatus] = useState(
    "Local sound design. Connect a compatible device to read and store presets.",
  );
  const [advanced, setAdvanced] = useState(false);
  const [editingLocal, setEditingLocal] = useState(true);
  const [localNew, setLocalNew] = useState(true);
  const [localSlot, setLocalSlot] = useState(firstEmptySoundSlot);
  const [saveNotice, setSaveNotice] = useState("New sound · not saved");
  const [, setLibraryRevision] = useState(0);
  const [catalogLoading, setCatalogLoading] = useState(false);
  const connectionEpoch = useRef(0);
  const preview = useRef<Preview | null>(null);
  const file = useRef<HTMLInputElement>(null);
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
  const [midiHeld, setMidiHeld] = useState<number[]>([]);
  const midiNotes = useRef(
    new Map<number, { channel: number; note: number }>(),
  );
  const resetMidi = () => {
    midiNotes.current.clear();
    preview.current?.stopMidi();
    soundDisplay.current?.releaseAll();
    setMidiHeld([]);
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
  const getPreview = () => preview.current ?? (preview.current = new Preview());
  const panic = () => {
    preview.current?.panic();
    soundDisplay.current?.releaseAll();
    midiNotes.current.clear();
    setMidiHeld([]);
    setHeld([]);
  };
  useEffect(() => {
    preview.current?.update(p);
  }, [p]);
  useEffect(() => {
    if (!soundSelection) return;
    panic();
    baseline.current = soundSelection.record.slice();
    setP(validate(soundSelection.record.slice()));
    setEngine(soundSelection.record[3]);
    setSlot(soundSelection.slot);
    setLocalSlot(soundSelection.slot);
    setTrack(soundSelection.track);
    setEditingLocal(true);
    setLocalNew(Boolean(soundSelection.isNew));
    markDraftDirty(false);
    setSaveNotice(
      soundSelection.isNew ? "New sound · not saved" : "Loaded local sound",
    );
    setStatus(
      `Simulator track ${soundSelection.track}, slot ${soundSelection.slot}: ${soundSelection.label}. No device data was read or written.`,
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

  function noteOn(note: number) {
    if (!enabled && engine !== 3) return;
    if (engine !== 3) getPreview().noteOn(note, p, velocity);
    soundDisplay.current?.press(`local-${note}`, velocity);
    setHeld((h) => [...new Set([...h, note])]);
  }
  function noteOff(note: number) {
    preview.current?.noteOff(note);
    soundDisplay.current?.release(`local-${note}`);
    setHeld((h) => h.filter((n) => n !== note));
  }
  useEffect(() => {
    const map = new Map<string, number>();
    const down = (e: KeyboardEvent) => {
      const c = current.current;
      if (
        !c.active ||
        (c.engine !== 3 && !c.enabled) ||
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
      if (c.engine !== 3) preview.current?.noteOn(n, pRef.current, c.velocity);
      soundDisplay.current?.press(`local-${n}`, c.velocity);
      setHeld((h) => [...new Set([...h, n])]);
    };
    const up = (e: KeyboardEvent) => {
      const n = map.get(e.key.toLowerCase());
      if (n === undefined) return;
      map.delete(e.key.toLowerCase());
      preview.current?.noteOff(n);
      soundDisplay.current?.release(`local-${n}`);
      setHeld((h) => h.filter((k) => k !== n));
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
    const syncHeld = () =>
      setMidiHeld([
        ...new Set(Array.from(midiNotes.current.values(), (v) => v.note)),
      ]);
    const release = (channel: number, note: number) => {
      const id = midiVoiceId(channel, note);
      if (!midiNotes.current.delete(id)) return;
      preview.current?.noteOff(id);
      soundDisplay.current?.release(`midi-${id}`);
      syncHeld();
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
            c.engine !== 3 &&
            (!c.enabled ||
              !player?.context ||
              player.context.state !== "running")
          )
            return;
          const id = midiVoiceId(channel, note);
          if (c.engine !== 3)
            player?.noteOn(note, pRef.current, velocity, id, true);
          soundDisplay.current?.press(`midi-${id}`, velocity);
          midiNotes.current.set(id, { channel, note });
          syncHeld();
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
    installPreset(record);
    setEditingLocal(true);
    setLocalNew(true);
    setLocalSlot(target);
    setSaveNotice("New sound · not saved");
  }
  function chooseLocalSound(id: number) {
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
      if (!localNew || !localSlot)
        throw Error("Choose an empty local slot first");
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
      openNewSound(data);
      setSlot(target);
      setStatus(
        `Loaded physical slot ${target}: ${name(data)}. Save sound to create a local copy.`,
      );
    });
  };
  const saveDevice = () => {
    if (engine === 3) {
      setStatus(
        "Bowed hardware writes require verified compatible firmware. Export or save locally for now.",
      );
      return;
    }
    if (!supported || !connected || simulated || busy) return;
    let q: Uint8Array;
    try {
      q = validate(p.slice());
    } catch (e) {
      setStatus(String(e));
      return;
    }
    if (
      !window.confirm(
        `Write ${name(q)} to TILES slot ${slot}? This replaces its existing record. Stop playing before continuing.`,
      )
    )
      return;
    void task(async () => {
      const existing = await window.tiles.usb.command(
        `PRESET GET ${slot}`,
        true,
      );
      if (existing[0] !== "ERR empty") {
        const backup = parseRecord(existing);
        download(backup);
      }
      const put = window.tiles.usb.putPreset;
      if (!put) throw Error("Binary preset IPC not installed");
      await put(slot, Array.from(q));
      const check = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${slot}`, true),
      );
      if (!check.every((b, i) => b === q[i]))
        throw Error(
          "Device readback does not match; inspect the slot before retrying.",
        );
      await listDevice();
      setStatus(
        `Saved and verified slot ${slot}: ${name(q)}. Load it on a track to play.`,
      );
    });
  };
  const clearDevice = () => {
    if (!connected || simulated || !supported || busy) return;
    const entry = slots.find((s) => s.id === slot);
    if (entry?.type !== "stored") {
      setStatus("Factory slots cannot be emptied with current firmware.");
      return;
    }
    if (
      !window.confirm(
        `Remove custom preset in physical slot ${slot}? The original factory sound will return if present. A backup file will be downloaded first. Stop playback before proceeding.`,
      )
    )
      return;
    void task(async () => {
      const backup = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${slot}`, true),
      );
      download(backup);
      const reply = await window.tiles.usb.command(`PRESET CLEAR ${slot}`);
      if (reply[0] !== "OK") throw Error(reply.join(" "));
      await listDevice();
      setStatus(
        `Cleared custom record in slot ${slot}. Restore your backup with Import preset then Save to TILES.`,
      );
    });
  };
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
          {engines.map((n, i) => (
            <button
              key={n}
              aria-pressed={engine === i}
              onClick={() => selectEngine(i)}
            >
              {n}
            </button>
          ))}
        </div>
        <div className="sw-sound-actions">
          {onReturnToDevice && soundSelection && (
            <button type="button" onClick={onReturnToDevice}>
              Back to device
            </button>
          )}
          {localNew && (
            <input
              aria-label="New sound name"
              placeholder="Sound name"
              maxLength={10}
              value={name(p)}
              onChange={(e) => setP((old) => rename(old, e.target.value))}
            />
          )}

          <select
            aria-label="Select sound"
            value={`local:${localSlot}`}
            disabled={busy}
            onChange={(e) => {
              const [source, id] = e.target.value.split(":");
              if (source === "device") readDevice(Number(id));
              else chooseLocalSound(Number(id));
            }}
          >
            <optgroup label="Local sounds">
              {localSlot === 0 && (
                <option value="local:0">New sound · no empty local slot</option>
              )}
              {Array.from({ length: 96 }, (_, i) => {
                const id = i + 1;
                const label = slotName(id);
                const onDevice =
                  connected &&
                  !simulated &&
                  supported &&
                  !!label &&
                  slots.some(
                    (entry) => entry.id === id && entry.name === label,
                  );
                return (
                  <option key={id} value={`local:${id}`}>
                    {onDevice ? "✓ " : ""}
                    {id} · {label || "Empty / new sound"}
                  </option>
                );
              })}
            </optgroup>
            {connected &&
              !simulated &&
              supported &&
              slots.some((entry) => slotName(entry.id) !== entry.name) && (
                <optgroup label="Other sounds on TILES">
                  {slots
                    .filter((entry) => slotName(entry.id) !== entry.name)
                    .map((entry) => (
                      <option key={entry.id} value={`device:${entry.id}`}>
                        ✓ {entry.id} · {entry.name} (device)
                      </option>
                    ))}
                </optgroup>
              )}
          </select>
          {localNew && (
            <button
              type="button"
              className="sw-save-sound"
              disabled={
                !localSlot || busy || !name(p).trim() || !!slotRecord(localSlot)
              }
              onClick={saveNewSound}
            >
              Save sound
            </button>
          )}
        </div>
      </div>
      <div className="sw-layout">
        <div className="sw-main">
          <Panel>
            <div className="sw-inline">
              {(engine === 0 || engine === 2) && (
                <Select
                  label=""
                  value={p[14]}
                  options={banks}
                  onChange={(v) => setP((old) => byte(old, 14, v))}
                />
              )}
            </div>
            <SentiaSoundDisplay
              record={p}
              active={active}
              analyser={
                enabled && engine !== 3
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
                    value={p[394] + 1}
                    min={1}
                    max={32}
                    step={1}
                    preview={false}
                    onChange={(v) => setP((old) => byte(old, 394, v - 1))}
                  />
                  <Dial
                    label="Feedback"
                    value={p[395]}
                    min={0}
                    max={7}
                    step={1}
                    preview={false}
                    onChange={(v) => setP((old) => byte(old, 395, v))}
                  />
                </div>
                <div className="sw-operators">
                  {Array.from({ length: 6 }, (_, i) => {
                    const off = 260 + (5 - i) * 21;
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
                  label="Grain source †"
                  value={p[188]}
                  options={["Wavetable", "Tape / drum slot"]}
                  onChange={(v) => setP((old) => byte(old, 188, v))}
                />
                {p[188] === 1 && (
                  <Select
                    label="Tape slot †"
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
                <p className="sw-muted">
                  Physical modelling preset. The shared display uses the real
                  record; local Bowed audio is not yet implemented.
                </p>
                <Select
                  label="Material"
                  value={p[260]}
                  options={["String", "Bar", "Glass"]}
                  onChange={(v) => setP((old) => byte(old, 260, v))}
                />
                <div className="sw-knobs">
                  <Dial
                    label="Modes"
                    value={p[261]}
                    min={1}
                    max={22}
                    step={1}
                    preview={false}
                    onChange={(v) => setP((old) => byte(old, 261, v))}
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
          <div className="sw-pair">
            <Panel
              title="Filter"
              tag={engine === 1 ? "WAVETABLE / GRAIN" : "VOICE"}
            >
              <Select
                label="Type"
                value={p[16]}
                options={["LP 12", "BP 12", "HP 12", "Ladder 24 †"]}
                onChange={(v) => setP((old) => byte(old, 16, v))}
              />
              <div className="sw-knobs">
                {dial("Cutoff", "cutoff", 40, 20000, 10, " Hz")}
                {dial("Resonance", "resonance", 0, 1, 0.01)}
                {dial("Key track", "keyTrack", -1, 2, 0.01, "", false)}
              </div>
            </Panel>
            <Panel title="Amp envelope" tag="ADSR">
              <Env p={p} />
              <div className="sw-knobs">
                {dial("Attack", "attack", 0, 6000, 10, " ms")}
                {dial("Decay", "decay", 0, 6000, 10, " ms")}
                {dial("Sustain", "sustain", 0, 1, 0.01)}
                {dial("Release", "release", 0, 6000, 10, " ms")}
              </div>
            </Panel>
          </div>
          <Panel title="Modulation & effects" tag="DEVICE PRESET FIELDS">
            <div className="sw-knobs">
              {dial("LFO rate", "lfoRate", 0, 30, 0.1, " Hz", false)}
              {dial("Wave LFO", "waveLfo", -2, 2, 0.01, "", false)}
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
                  {dial("Mod release", "modRelease", 0, 6000, 10, " ms", false)}
                  {xd("LFO 2 rate", "lfo2Rate", 0, 30, 0.1, false)}
                  {dial("Glide", "glide", 0, 1000, 1, " ms", false)}
                  {dial("Drift", "drift", 0, 100, 1, "¢", false)}
                </div>
                <Select
                  label="Voice mode †"
                  value={p[17]}
                  options={["Poly", "Mono", "Legato"]}
                  onChange={(v) => setP((old) => byte(old, 17, v))}
                />
              </>
            )}
          </Panel>
          <FullPresetFields p={p} setP={setP} />
        </div>
        <aside className="sw-side">
          <Panel title="Expression" tag="MPE / PATCH">
            <div className="sw-knobs">
              {dial("Velocity level", "velocityLevel", 0, 1, 0.01, "")}
              {dial("Pressure level", "pressureLevel", 0, 2, 0.01, "")}
              {dial("Pressure cutoff", "pressureOct", -8, 8, 0.1, " oct")}
              {dial("Slide cutoff", "slideOct", -8, 8, 0.1, " oct", false)}
              {dial(
                "Pressure wave",
                "wavePressure",
                -2,
                2,
                0.01,
                "",
                engine === 0,
              )}
              {dial("Slide wave", "waveSlide", -2, 2, 0.01, "", false)}
              {engine === 1 && (
                <>
                  <Dial
                    label="FM pressure"
                    value={fmDb(p, false)}
                    min={0}
                    max={24}
                    step={0.1}
                    unit=" dB"
                    preview={false}
                    onChange={(v) => setP((old) => setFmDb(old, false, v))}
                  />
                  <Dial
                    label="FM slide"
                    value={fmDb(p, true)}
                    min={0}
                    max={24}
                    step={0.1}
                    unit=" dB"
                    preview={false}
                    onChange={(v) => setP((old) => setFmDb(old, true, v))}
                  />
                </>
              )}
            </div>
          </Panel>

          <Panel
            title="Device presets"
            tag={simulated ? "SIMULATOR" : connected ? "CONNECTED" : "OFFLINE"}
          >
            <div className="sw-actions">
              <button
                onClick={() => {
                  try {
                    download(validate(p.slice()));
                  } catch (error) {
                    setStatus(String(error));
                  }
                }}
              >
                Export preset
              </button>
              <button onClick={() => file.current?.click()}>
                Import preset
              </button>
              <input
                ref={file}
                type="file"
                accept=".tiles-preset,.bin"
                hidden
                onChange={async (e) => {
                  const input = e.currentTarget;
                  const selected = input.files?.[0];
                  input.value = "";
                  if (!selected || !mayLeaveSound()) return;
                  try {
                    openNewSound(
                      validate(new Uint8Array(await selected.arrayBuffer())),
                    );
                  } catch (error) {
                    setStatus(String(error));
                  }
                }}
              />
            </div>

            <p className="sw-muted">
              Requires development firmware with PRESET commands. Writes replace
              a slot; the current record is downloaded first.
            </p>
            <button
              disabled={!connected || simulated || busy || catalogLoading}
              onClick={() => void task(listDevice)}
            >
              Discover device presets
            </button>
            <label className="sw-select">
              Slot
              <select value={slot} onChange={(e) => setSlot(+e.target.value)}>
                {Array.from({ length: 96 }, (_, i) => {
                  const s = slots.find((x) => x.id === i + 1);
                  return (
                    <option key={i} value={i + 1}>
                      {i + 1} ·{" "}
                      {s ? `${s.name} (${s.type})` : "Unknown / empty"}
                    </option>
                  );
                })}
              </select>
            </label>
            <div className="sw-actions">
              <button
                disabled={
                  !supported ||
                  !connected ||
                  busy ||
                  simulated ||
                  catalogLoading
                }
                onClick={() => void readDevice()}
              >
                Read slot
              </button>
              <button
                disabled={
                  engine === 3 ||
                  !supported ||
                  !connected ||
                  busy ||
                  simulated ||
                  !window.tiles.usb.putPreset
                }
                onClick={saveDevice}
              >
                Save to TILES
              </button>
            </div>
            <button
              disabled={
                !supported ||
                !connected ||
                busy ||
                simulated ||
                !window.tiles.usb.putPreset ||
                slots.find((s) => s.id === slot)?.type !== "stored"
              }
              onClick={clearDevice}
            >
              Remove custom / restore factory
            </button>
            <p className="sw-muted">
              Factory slots cannot be emptied by current firmware. Import a
              backed-up preset to restore a removed custom sound.
            </p>
            <Select
              label="Synth track"
              value={track - 1}
              options={["Track 1", "Track 2", "Track 3", "Track 4"]}
              onChange={(n) => setTrack(n + 1)}
            />
            <button
              disabled={
                !supported || !connected || !standalone || busy || simulated
              }
              onClick={() =>
                void task(async () => {
                  const r = await window.tiles.usb.command(
                    `SYNTH PATCH ${track} ${slot}`,
                  );
                  if (r[0] !== "OK") throw Error(r.join(" "));
                  setStatus(
                    `Track ${track}: slot ${slot} accepted by TILES. Play the instrument.`,
                  );
                })
              }
            >
              Load stored slot on track
            </button>
            <p role="status" className="sw-status">
              {status}
            </p>
          </Panel>
          <Panel title="Local audio" tag="APPROXIMATION">
            <button
              disabled={enabled || engine === 3}
              onClick={() =>
                void getPreview()
                  .enable()
                  .then(() => setEnabled(true))
                  .catch((error) => setStatus(String(error)))
              }
            >
              {engine === 3
                ? "Bowed audio unavailable"
                : enabled
                  ? "Audio enabled"
                  : "Enable audio"}
            </button>
            <p className="sw-muted" role="status">
              {midiStatus}
            </p>

            <p className="sw-muted">
              The front line in the sound display uses local audio when
              available. Bowed has a visual preview only.
            </p>
            <p className="sw-muted">
              Local Web Audio preview is not the embedded DSP. Controls marked †
              are preset-only. Wavetable position, detune, stereo width and
              filter update held notes. Other preview controls affect newly
              struck notes. FM and granular preview are simplified. Physical
              TILES MIDI supports velocity and channel pressure (level, cutoff
              and wavetable position). Slide, pitch bend, effects and exact bank
              spectra are not reproduced.
            </p>
            <button onClick={panic}>All notes off</button>
          </Panel>
        </aside>
      </div>
      <Panel title="Performance" tag="A W S E D F T G Y H U J K">
        <div className="sw-inline">
          <label>
            Velocity{" "}
            <input
              type="range"
              min="0.05"
              max="1"
              step=".01"
              value={velocity}
              onChange={(e) => setVelocity(+e.target.value)}
            />
            {velocity.toFixed(2)}
          </label>
          <label>
            Octave{" "}
            <button
              onClick={() => {
                panic();
                setOctave((o) => Math.max(1, o - 1));
              }}
            >
              −
            </button>{" "}
            C{octave}{" "}
            <button
              onClick={() => {
                panic();
                setOctave((o) => Math.min(6, o + 1));
              }}
            >
              +
            </button>
          </label>
        </div>
        <div className="sw-keys">
          {keys.map((k, i) => {
            const n = (octave + 1) * 12 + i;
            return (
              <button
                key={k}
                disabled={!enabled && engine !== 3}
                className={`${[1, 3, 6, 8, 10].includes(i) ? "black" : "white"} ${held.includes(n) || midiHeld.includes(n) ? "held" : ""}`}
                onPointerDown={(e) => {
                  e.currentTarget.setPointerCapture(e.pointerId);
                  noteOn(n);
                }}
                onPointerUp={() => noteOff(n)}
                onPointerCancel={() => noteOff(n)}
                onLostPointerCapture={() => noteOff(n)}
              >
                <b>{noteNames[i]}</b>
                <small>{k.toUpperCase()}</small>
              </button>
            );
          })}
        </div>
      </Panel>
    </div>
  );
}
