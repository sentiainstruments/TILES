import { Preview as HardwareInspectorPreview } from "./synth/preview";
import { parseRecord as parseHardwareInspectorRecord } from "./synth/preset";
import { useHardwareSounds, SOUND_DRAG_TYPE } from "./hardwareSoundMenu";
import { parseRecord, name as presetRecordName } from "./synth/preset";
import { useModeOrder, changeModeOrder } from "./hardwareModeOrder";
import * as ModeDrag from "./ModeLibrary";
import type { DrumSlot } from "./drumSample";
import { HardwareAudioMonitor } from "./HardwareAudioMonitor";
import { createPortal } from "react-dom";
import { DrumSampleEditor } from "./DrumSampleEditor";
import { SettingsSection } from "./controls/SettingsSection";
import { TilesAmbient } from "./TilesAmbient";
import { OPEN_MODE_EDITOR } from "./modeNavigation";
import type { ModeProjectTarget } from "./modeNavigation";
import { SchemaSettings } from "./SchemaSettings";
import "./ModeWorkflow.css";
import { ScalePadEditor } from "./ScaleEditor";
import { factoryScale, makeScaleLibrary, parseScaleList } from "./scalePicker";
import type { FactoryOverrides } from "./scalePicker";
import { useEffect, useRef, useState } from "react";
import { CustomScales } from "./CustomScales";
import { Preview } from "./synth/preview";
import {
  pageColors,
  fxNames,
  fxColors,
  trackColors,
  previewNotes,
  modeTrack,
  slotAt,
  slotPage,
  wrap,
  slotName,
  selectedSlot,
  selectSlot,
  getEffects,
  setEffect as setTrackEffect,
  effectValue,
  isSaved,
  editSelection,
  makeSelection,
  hasFactory,
  restoreFactory,
} from "./synth/soundMenu";
import type { SoundSelection } from "./synth/soundMenu";
import type { CSSProperties } from "react";
import "./TilesVisualizer.css";
import { getMelodicPadInfo } from "./melodicNoteMap";
import { useTilesMidi } from "./useTilesMidi";
import { useDeviceMirror } from "./useDeviceMirror";
import { WorkspaceIcon } from "./WorkspaceIcon";

type ColorRole = "root" | "fifth" | "third" | "note" | "accidental";
type PreviewMode = "press" | "primary" | "secondary";
type Scale = { slot: number; name: string; intervals: number[] };
type ModeId =
  | "melodic"
  | "duet"
  | "bass"
  | "sequencer"
  | "drums"
  | "song"
  | "prism"
  | "ableton"
  | "volca"
  | "bounce"
  | "cradle"
  | "sand"
  | "ripples"
  | "orbits"
  | "deck";
type ViewId = "play" | "modes" | "scales" | "patterns" | "sounds" | "effects";

type Mode = {
  id: ModeId;
  name: string;
  row: number;
  col: number;
  color: string;
  setting?: string;
  description: string;
};

// Matches firmware/src/services/op_mode.c MENU_SLOTS (row and column 1-based).
// These are UI-preview colors, not measured physical LED values.
const MODES: Mode[] = [
  {
    id: "melodic",
    name: "Melodic",
    row: 1,
    col: 1,
    color: "#ff00ff",
    description: "Play notes on the melodic pad grid.",
  },
  {
    id: "duet",
    name: "Duet",
    row: 2,
    col: 1,
    color: "#ff4d8c",
    setting: "modes.duet",
    description: "Chord pads on the left; melody on the right.",
  },
  {
    id: "bass",
    name: "Bass guitar",
    row: 3,
    col: 1,
    color: "#bf4dff",
    setting: "modes.bass",
    description: "Four strings across the rows, frets across columns.",
  },
  {
    id: "sequencer",
    name: "Sequencer",
    row: 1,
    col: 2,
    color: "#ff0f00",
    setting: "modes.sequencer",
    description: "A 24-step view, with four independent lanes.",
  },
  {
    id: "drums",
    name: "Drums",
    row: 2,
    col: 2,
    color: "#ff5200",
    setting: "modes.drums",
    description: "Steps on columns 1–4; eight drum pads on 5–6.",
  },
  {
    id: "song",
    name: "Song",
    row: 3,
    col: 2,
    color: "#ffac18",
    setting: "modes.song",
    description: "A 24-slot song/looper view.",
  },
  {
    id: "prism",
    name: "Prism",
    row: 1,
    col: 3,
    color: "#2659ff",
    setting: "modes.prism",
    description: "Chord roots, voicings, qualities and extensions.",
  },
  {
    id: "ableton",
    name: "Ableton",
    row: 1,
    col: 4,
    color: "#00bf8c",
    setting: "modes.ableton",
    description: "Ableton Session View clip grid.",
  },
  {
    id: "volca",
    name: "Volca",
    row: 2,
    col: 4,
    color: "#00bfff",
    setting: "modes.volca",
    description: "Drum grid with a separate MIDI channel per drum.",
  },
  {
    id: "bounce",
    name: "Bouncing notes",
    row: 1,
    col: 5,
    color: "#99ff00",
    setting: "modes.bounce",
    description: "Six bouncing-note lanes shown at a time.",
  },
  {
    id: "cradle",
    name: "Newton's cradle",
    row: 2,
    col: 5,
    color: "#cccccc",
    setting: "modes.cradle",
    description: "Beat-driven cradle physics.",
  },
  {
    id: "sand",
    name: "Sand",
    row: 3,
    col: 5,
    color: "#cc8c40",
    setting: "modes.sand",
    description: "Build melodic piles in sand.",
  },
  {
    id: "ripples",
    name: "Ripples",
    row: 1,
    col: 6,
    color: "#4db3ff",
    setting: "modes.ripples",
    description: "Rings ripple from selected pads.",
  },
  {
    id: "orbits",
    name: "Orbits",
    row: 2,
    col: 6,
    color: "#6b14ff",
    setting: "modes.orbits",
    description: "Planets orbit around a musical center.",
  },
  {
    id: "deck",
    name: "Deck",
    row: 4,
    col: 1,
    color: "#d9d9d9",
    setting: "modes.deck",
    description: "Tape and step workspace.",
  },
];

const BUTTONS = [
  { symbol: "−", name: "Minus", hint: "Octave down / mode-specific action" },
  { symbol: "+", name: "Plus", hint: "Octave up / mode-specific action" },
  { symbol: "△", name: "Triangle", hint: "Open or close the mode menu" },
  { symbol: "◇", name: "Diamond", hint: "Transport / sequencer pattern bank" },
  {
    symbol: "□",
    name: "Square",
    hint: "Pitch-bend toggle / Feel menu (hold on hardware)",
  },
  {
    symbol: "○",
    name: "Circle",
    hint: "Shift (click to arm a combo in the preview)",
  },
] as const;

// Geometry follows the physical button artwork; indices are SW1–SW6.
const FUNCTION_BUTTON_PATHS = [
  "M98 2 H40 A38 38 0 0 0 40 78 H98 Z",
  "M2 2 H60 A38 38 0 0 1 60 78 H2 Z",
  "M44 7 Q50 -1 56 7 L96 68 Q102 78 90 78 H10 Q-2 78 4 68 Z",
  "M44 5 Q50 -1 56 5 L94 34 Q102 40 94 46 L56 75 Q50 81 44 75 L6 46 Q-2 40 6 34 Z",
  "M25 2 H75 Q98 2 98 25 V55 Q98 78 75 78 H25 Q2 78 2 55 V25 Q2 2 25 2 Z",
  "M50 2 A48 38 0 1 1 50 78 A48 38 0 1 1 50 2 Z",
] as const;

const DEFAULT_COLORS: Record<ColorRole, string> = {
  root: "660066",
  fifth: "240066",
  third: "none",
  note: "363636",
  accidental: "000000",
};
const DEFAULT_LOOK: Record<string, number> = {
  "look.idle_baseline_percent": 50,
  "look.natural_pad_percent": 21,
  "look.root_pad_percent": 40,
  "look.fifth_pad_percent": 40,
  "look.fifth_red_tint_percent": 35,
  "look.echo_sustain_tint_percent": 35,
  "look.echo_secondary_g_percent": 18,
  "look.echo_secondary_b_percent": 12,
  "look.echo_flash_ms": 180,
  "look.led_intensity_percent": 100,
};
const DEFAULT_PAD_COLORS: Record<string, string> = Object.fromEntries(
  Array.from({ length: 24 }, (_, i) => [
    String(i + 1).padStart(2, "0"),
    "none",
  ]),
);

function rgb(r: number, g: number, b: number): string {
  const hex = (n: number) =>
    Math.round(Math.max(0, Math.min(100, n)) * 2.55)
      .toString(16)
      .padStart(2, "0");
  return `#${hex(r)}${hex(g)}${hex(b)}`;
}

function legacyColor(role: ColorRole, look: Record<string, number>): string {
  const root = look["look.root_pad_percent"];
  const fifth = look["look.fifth_pad_percent"];
  const tint = look["look.fifth_red_tint_percent"];
  const natural = look["look.natural_pad_percent"];
  if (role === "root") return rgb(root, 0, root);
  if (role === "fifth") return rgb((fifth * tint) / 100, 0, fifth);
  return role === "accidental" ? "#000000" : rgb(natural, natural, natural);
}

function modernColor(
  role: ColorRole,
  colors: Record<ColorRole, string>,
): string {
  const value = colors[role] === "none" ? colors.note : colors[role];
  return /^[0-9a-f]{6}$/i.test(value) ? `#${value}` : "#000000";
}

function previewColor(mode: PreviewMode, look: Record<string, number>): string {
  if (mode === "primary")
    return rgb(
      look["look.echo_sustain_tint_percent"],
      100,
      look["look.echo_sustain_tint_percent"],
    );
  if (mode === "secondary")
    return rgb(
      100,
      look["look.echo_secondary_g_percent"],
      look["look.echo_secondary_b_percent"],
    );
  const baseline = look["look.idle_baseline_percent"];
  const level = baseline + (100 - baseline) * 0.35;
  return rgb(level, level, level);
}

function parseScales(rows: string[]): Scale[] {
  return parseScaleList(rows);
}

function dimColor(hex: string, multiplier: number): string {
  if (!/^#[\da-f]{6}$/i.test(hex)) return hex;
  return (
    "#" +
    [1, 3, 5]
      .map((i) =>
        Math.round(
          parseInt(hex.slice(i, i + 2), 16) *
            Math.max(0, Math.min(multiplier, 1)),
        )
          .toString(16)
          .padStart(2, "0"),
      )
      .join("")
  );
}

function padInModeMenu(pad: number): Mode | undefined {
  const row = Math.floor((pad - 1) / 6) + 1;
  const col = ((pad - 1) % 6) + 1;
  return MODES.find((mode) => mode.row === row && mode.col === col);
}

function modePadPreview(
  mode: ModeId,
  pad: number,
  selected: Set<number>,
): {
  color: string;
  text: string;
} {
  const col = (pad - 1) % 6;
  const row = Math.floor((pad - 1) / 6);
  const active = selected.has(pad);
  switch (mode) {
    case "duet":
      return {
        color: col < 2 ? "#c65389" : "#7b438d",
        text: col < 2 ? `C${row + 1}` : `${pad}`,
      };
    case "bass":
      return {
        color: ["#ad8cee", "#9574e4", "#7c65cb", "#6454ae"][row],
        text: `${col + 1}`,
      };
    case "sequencer":
      return { color: active ? "#f2243a" : "#4a1319", text: String(pad) };
    case "drums":
    case "volca":
      return col < 4
        ? {
            color: active ? "#ff7529" : "#543020",
            text: String(row * 4 + col + 1),
          }
        : {
            color: mode === "volca" ? "#53e3eb" : "#e3b139",
            text: `D${row * 2 + col - 3}`,
          };
    case "song":
      return { color: active ? "#ffd264" : "#6a4310", text: String(pad) };
    case "prism":
      return {
        color: [
          "#3764ff",
          "#537cfa",
          "#6f95f8",
          "#ca70c5",
          "#59c5fb",
          "#b4b8ff",
        ][col],
        text: col < 3 ? `${pad}` : col === 3 ? "V" : col === 4 ? "Q" : "E",
      };
    case "ableton":
      return {
        color: active ? "#45ffc2" : (row + col) % 2 ? "#126e6a" : "#168e84",
        text: `T${col + 1}`,
      };
    case "bounce":
      return {
        color:
          row === 3 || active
            ? "#b5ef4b"
            : dimColor("#a8dd4a", 0.2 + 0.17 * row),
        text: `${pad}`,
      };
    case "cradle":
      return {
        color: active ? "#f3f5ff" : dimColor("#b9c9ea", 0.3 + col * 0.1),
        text: `${pad}`,
      };
    case "sand":
      return {
        color: active ? "#ffcf79" : dimColor("#d9ab65", 0.2 + (3 - row) * 0.15),
        text: `${pad}`,
      };
    case "ripples":
      return {
        color: active
          ? "#c9ebff"
          : dimColor("#3e83ee", 0.18 + Math.abs(col - 2.5) * 0.12),
        text: `${pad}`,
      };
    case "orbits":
      return {
        color: active
          ? "#ddd4ff"
          : dimColor("#7b64de", 0.2 + ((row + col) % 4) * 0.13),
        text: `${pad}`,
      };
    default:
      return { color: "#555555", text: String(pad) };
  }
}

// Physical grid: columns 5–6, top to bottom, are sample slots 1–8.
function drumSlotForPad(pad: number): number | null {
  if (!Number.isInteger(pad) || pad < 1 || pad > 24) return null;
  const col = (pad - 1) % 6;
  return col < 4 ? null : Math.floor((pad - 1) / 6) * 2 + col - 3;
}

export function TilesVisualizer({
  connected = true,
  onEditSound,
  onEditModeProject,
  audioControlsHost,
  onDeviceMidiPreviewChange,
  onDeviceMidiPortChange,
  livePreviewActive = true,
}: {
  connected?: boolean;
  onEditSound?: (selection: SoundSelection) => void;
  onEditModeProject?: (target: ModeProjectTarget) => void;
  audioControlsHost?: HTMLDivElement | null;
  onDeviceMidiPreviewChange?: (enabled: boolean) => void;
  onDeviceMidiPortChange?: (portId: string) => void;
  livePreviewActive?: boolean;
} = {}) {
  const [standalonePreview, setStandalonePreview] = useState(true);
  const [midiEnabled, setMidiEnabled] = useState(false);
  const midi = useTilesMidi(midiEnabled);
  useEffect(() => {
    onDeviceMidiPortChange?.(midi.portId);
  }, [midi.portId, onDeviceMidiPortChange]);
  useEffect(() => {
    if (
      midiEnabled &&
      midi.ports.length &&
      !midi.ports.some((port) => port.id === midi.portId)
    ) {
      midi.setPortId(midi.ports[0].id);
    }
  }, [midiEnabled, midi.ports, midi.portId, midi.setPortId]);
  const [drumSlots, setDrumSlots] = useState<DrumSlot[]>([]);
  const [drumPadMessage, setDrumPadMessage] = useState("");

  const mirror = useDeviceMirror(connected);
  const menuOrder = useModeOrder(
    connected && mirror.status !== "simulator" && mirror.status !== "off",
  );
  const [menuError, setMenuError] = useState("");
  const [menuBusy, setMenuBusy] = useState(false);
  const menuLock = useRef(false);
  function modeAt(pad: number) {
    if (menuOrder) return MODES.find((m) => m.id === menuOrder[pad - 1]);
    const mode = padInModeMenu(pad);
    return mode?.id === "deck" ? undefined : mode;
  }
  async function moveMode(key: string, pad: number) {
    if (menuLock.current) return;
    menuLock.current = true;
    setMenuBusy(true);
    setMenuError("");
    try {
      await changeModeOrder(key.slice(6), true, pad);
    } catch (error) {
      setMenuError(String(error));
    } finally {
      menuLock.current = false;
      setMenuBusy(false);
    }
  }
  const hardware = connected ? mirror.snapshot : null;
  const navigation = connected ? mirror.navigation : null;
  // Fail closed during a hardware connection; never silently show simulator presets.
  const physicalSounds =
    connected && mirror.status !== "simulator" && mirror.status !== "off";
  const [hardwareBrowser, setHardwareBrowser] = useState(false);
  const [hardwarePresetSlot, setHardwarePresetSlot] = useState<number | null>(
    null,
  );
  useEffect(() => {
    if (!physicalSounds) {
      setHardwareBrowser(false);
      setHardwarePresetSlot(null);
    }
  }, [physicalSounds]);
  const mirrorStatus =
    mirror.status === "hall"
      ? navigation
        ? "USB: mode / menu + pads"
        : "USB: pads only (no menu state)"
      : mirror.status === "mirror"
        ? navigation
          ? "USB: live mirror + navigation"
          : "USB: live mirror"
        : mirror.status === "simulator"
          ? "Simulator"
          : mirror.status === "checking"
            ? "Connecting…"
            : mirror.status === "unavailable"
              ? "USB unavailable"
              : "Offline preview";

  const [soundTrack, setSoundTrack] = useState(2);
  const [soundPage, setSoundPage] = useState(0);
  const [soundRevision, setSoundRevision] = useState(0);
  const [refreshHost, setRefreshHost] = useState<HTMLSpanElement | null>(null);

  const [soundEditorSlot, setSoundEditorSlot] = useState<number | null>(null);
  useEffect(() => {
    const changed = () => setSoundRevision((n) => n + 1);
    window.addEventListener("tiles:sim-presets-changed", changed);
    return () =>
      window.removeEventListener("tiles:sim-presets-changed", changed);
  }, []);
  // One user gesture unlocks the existing preview AudioContext. Use a
  // separate voice bank for held MIDI notes so preset audition timers cannot
  // release a live melodic voice.
  const [audioEnabled, setAudioEnabled] = useState(false);
  useEffect(() => {
    onDeviceMidiPreviewChange?.(audioEnabled);
    return () => onDeviceMidiPreviewChange?.(false);
  }, [audioEnabled, onDeviceMidiPreviewChange]);

  const audioRequest = useRef(0);
  const hardwareMonitoringRef = useRef(false);
  function handleHardwareMonitoring(active: boolean) {
    hardwareMonitoringRef.current = active;
    if (active) {
      onDeviceMidiPreviewChange?.(false);
      audioRequest.current++;
      setAudioStarting(false);
      setAudioEnabled(false);
      setMidiEnabled(false);
      stopLiveNotes();
      stopAudition();
    }
  }
  const livePlayer = useRef<Preview | null>(null);
  const liveNotes = useRef(new Set<number>());
  const liveArmed = useRef(false);
  const soundPadLatch = useRef({
    context: "",
    armed: false,
    used: new Set<number>(),
  });
  const visualizerRef = useRef<HTMLElement | null>(null);
  const audition = useRef<Preview | null>(null);
  const auditionTimer = useRef<number | undefined>(undefined);
  const auditionGeneration = useRef(0);
  function stopAudition() {
    auditionGeneration.current++;
    window.clearTimeout(auditionTimer.current);
    audition.current?.panic();
  }
  useEffect(
    () => () => {
      auditionGeneration.current++;
      window.clearTimeout(auditionTimer.current);
      audition.current?.close();
      audition.current = null;
    },
    [],
  );
  function stopLiveNotes() {
    livePlayer.current?.panic();
    liveNotes.current.clear();
    liveArmed.current = false;
  }
  const [audioError, setAudioError] = useState("");
  const [audioStarting, setAudioStarting] = useState(false);
  async function toggleAudio() {
    if (hardwareMonitoringRef.current || audioStarting) return;
    const request = ++audioRequest.current;
    if (audioEnabled) {
      setAudioEnabled(false);
      setMidiEnabled(false);
      stopLiveNotes();
      stopAudition();
      return;
    }
    setAudioError("");
    setAudioStarting(true);
    try {
      const live = livePlayer.current ?? (livePlayer.current = new Preview());
      const sample = audition.current ?? (audition.current = new Preview());
      await Promise.all([live.enable(), sample.enable()]);
      if (request !== audioRequest.current) return;
      setAudioEnabled(true);
      setMidiEnabled(true);
    } catch (error) {
      if (request === audioRequest.current) setAudioError(String(error));
    } finally {
      if (request === audioRequest.current) setAudioStarting(false);
    }
  }
  useEffect(
    () => () => {
      audioRequest.current++;
      livePlayer.current?.close();
      livePlayer.current = null;
      liveNotes.current.clear();
      liveArmed.current = false;
    },
    [],
  );
  async function auditionSound(track: number, row: number) {
    if (hardwareMonitoringRef.current) return;
    stopAudition();
    const generation = auditionGeneration.current;
    const selection = makeSelection(track);
    if (!selection) return;
    const player = audition.current ?? (audition.current = new Preview());
    try {
      await player.enable();
      if (generation !== auditionGeneration.current) return;
      const note = previewNotes[row];
      player.noteOn(note, selection.record, 100 / 127);
      auditionTimer.current = window.setTimeout(
        () => player.noteOff(note),
        600,
      );
    } catch (error) {
      if (generation === auditionGeneration.current)
        console.warn("Could not audition sound", error);
    }
  }

  const [colors, setColors] = useState(DEFAULT_COLORS);
  // sentia-mode-color-sync: schema defaults mean inheritance, not a literal color.
  const [modeColorDefaults, setModeColorDefaults] = useState<
    Record<string, string>
  >({});
  const [padColors, setPadColors] =
    useState<Record<string, string>>(DEFAULT_PAD_COLORS);
  const [customPads, setCustomPads] = useState(false);
  const [look, setLook] = useState(DEFAULT_LOOK);
  const [modern, setModern] = useState(false);
  const [layout, setLayout] = useState("rows");
  const [, setEffect] = useState("off");
  const [scales, setScales] = useState<Scale[]>([]);
  const [scaleChoice, setScaleChoice] = useState("chromatic");
  const [scaleEditorSlot, setScaleEditorSlot] = useState<number | null>(null);
  const [factoryScaleOverrides, setFactoryScaleOverrides] =
    useState<FactoryOverrides>({});
  const [scaleUploadsSupported, setScaleUploadsSupported] = useState(false);
  const [activePad, setActivePad] = useState<number | null>(null);
  const [previewMode] = useState<PreviewMode>("press");
  const [previewPressed] = useState(false);
  const [previewActiveMode, setActiveMode] = useState<ModeId>("melodic");
  const hardwareMode = hardware?.mode ?? navigation?.mode ?? undefined;
  const activeMode: ModeId = hardwareMode ?? previewActiveMode;
  const [editorMode, setEditorMode] = useState<ModeId>("melodic");
  const [newModeSlot, setNewModeSlot] = useState<number | null>(null);
  const [newModeName, setNewModeName] = useState("");
  const editorAnchor = useRef<HTMLDivElement | null>(null);
  const [editorRequest, setEditorRequest] = useState(0);
  useEffect(() => {
    function open(event: Event) {
      const key = (event as CustomEvent<string>).detail;
      const found = MODES.find((candidate) => candidate.setting === key);

      if (!found) return;

      setView((current) =>
        current === "sounds" || current === "effects" ? "modes" : current,
      );

      setNewModeSlot(null);
      setEditorMode(found.id);
      setEditorRequest((n) => n + 1);
    }
    window.addEventListener(OPEN_MODE_EDITOR, open);
    return () => window.removeEventListener(OPEN_MODE_EDITOR, open);
  }, []);
  useEffect(() => {
    if (editorRequest)
      editorAnchor.current?.scrollIntoView({
        block: "nearest",
        behavior: "auto",
      });
  }, [editorRequest]);
  const [previewView, setView] = useState<ViewId>("play");
  /* mode-library-v2 */
  const [libraryModeView, setLibraryModeView] = useState(false);
  const [libraryDragKey, setLibraryDragKey] = useState<string | null>(null);
  // sentia-mode-accuracy-v2: MIRROR is the fast, authoritative view for
  // layouts and their menus. INFO distinguishes the screens MIRROR calls other.
  const reportedView = hardware
    ? hardware.view !== "other"
      ? hardware.view
      : navigation?.view === "sounds" || navigation?.view === "effects"
        ? navigation.view
        : "other"
    : navigation?.view;
  const view =
    reportedView === "modes"
      ? "modes"
      : libraryModeView
        ? "modes"
        : physicalSounds && hardwareBrowser
          ? "sounds"
          : (reportedView ?? previewView);
  useEffect(() => {
    if (reportedView === "modes") setHardwareBrowser(false);
  }, [reportedView]);
  const deviceSounds = useHardwareSounds(physicalSounds && view === "sounds");
  const hardwarePreset =
    hardwarePresetSlot === null
      ? undefined
      : deviceSounds.data?.presets.get(hardwarePresetSlot);
  const [openingHardwareSound, setOpeningHardwareSound] = useState(false);
  const [hardwareEditError, setHardwareEditError] = useState("");
  const hardwareReadEpoch = useRef(0);
  useEffect(() => {
    hardwareReadEpoch.current++;
    setOpeningHardwareSound(false);
    setHardwareEditError("");
    return () => {
      hardwareReadEpoch.current++;
    };
  }, [physicalSounds, hardwarePresetSlot, view]);
  useEffect(() => {
    const refresh = () => {
      void deviceSounds.refresh();
    };
    window.addEventListener("tiles:hardware-preset-saved", refresh);
    return () =>
      window.removeEventListener("tiles:hardware-preset-saved", refresh);
  }, [deviceSounds.refresh]);
  async function editHardwareSound() {
    if (
      !physicalSounds ||
      !hardwarePreset ||
      !onEditSound ||
      openingHardwareSound ||
      deviceSounds.busy
    )
      return;
    const target = hardwarePreset;
    const epoch = ++hardwareReadEpoch.current;
    setOpeningHardwareSound(true);
    setHardwareEditError("");
    try {
      const info = await window.tiles.usb.command("INFO", true);
      const unit = info.find((line) => line.startsWith("unit="));
      const board = info.find((line) => line.startsWith("board="));
      const firmware = info.find((line) => line.startsWith("firmware="));
      if (!unit || !board || !firmware || info.includes("simulator=1"))
        throw Error("Could not identify physical TILES");
      if (epoch !== hardwareReadEpoch.current) return;
      const record = parseRecord(
        await window.tiles.usb.command(`PRESET GET ${target.slot}`, true),
      );
      if (epoch !== hardwareReadEpoch.current) return;
      if (presetRecordName(record) !== target.name)
        throw Error("Preset changed on TILES; refresh and try again");
      stopAudition();
      onEditSound({
        slot: target.slot,
        track:
          navigation && navigation.track >= 1 && navigation.track <= 4
            ? navigation.track
            : soundTrack,
        record,
        label: target.name,
        hardware: { unit, board, firmware },
      });
    } catch (error) {
      if (epoch === hardwareReadEpoch.current)
        setHardwareEditError(String(error));
    } finally {
      if (epoch === hardwareReadEpoch.current) setOpeningHardwareSound(false);
    }
  }
  const soundPosition = (pad: number) => soundPage * 24 + pad;
  const hardwarePages = (deviceSounds.data?.order.length ?? 96) / 24;
  const displayedSlot = (pad: number) =>
    physicalSounds
      ? (deviceSounds.data?.order[soundPosition(pad) - 1] ?? null)
      : slotAt(soundPage, pad);
  const displayedName = (pad: number) => {
    const slot = displayedSlot(pad);
    return slot === null
      ? ""
      : physicalSounds
        ? (deviceSounds.data?.presets.get(slot)?.name ?? "")
        : slotName(slot);
  };
  useEffect(() => {
    if (physicalSounds && view === "sounds") {
      setSoundPage(0);
      setHardwarePresetSlot(null);
      stopAudition();
    }
  }, [physicalSounds, view]);
  // sentia-physical-sound-page-buttons-v1
  // MIRROR KEYS reports held keys, not LED brightness. Only count rising edges.
  const soundPageKeys = useRef<{ active: boolean; keys: Set<number> }>({
    active: false,
    keys: new Set<number>(),
  });
  useEffect(() => {
    const current = mirror.activeButtons;
    const active =
      physicalSounds &&
      view === "sounds" &&
      (mirror.status === "mirror" || mirror.status === "hall") &&
      current !== null;
    const previous = soundPageKeys.current;
    soundPageKeys.current = { active, keys: new Set(current ?? []) };
    if (!active || !previous.active || current === null) return;
    // Circle + either pill is track selection, not page navigation.
    if (current.has(6) || previous.keys.has(6)) return;
    const minus = current.has(1) && !previous.keys.has(1);
    const plus = current.has(2) && !previous.keys.has(2);
    if (minus === plus) return;
    setSoundPage((page) => wrap(page + (plus ? 1 : -1), hardwarePages));
    setHardwarePresetSlot(null);
  }, [physicalSounds, view, mirror.status, mirror.activeButtons, hardwarePages]);

  // Library editing may temporarily show the mode grid, but a hardware
  // navigation change takes precedence once the user is no longer dragging.
  useEffect(() => {
    if (reportedView !== undefined && !libraryDragKey)
      setLibraryModeView(false);
  }, [reportedView, hardwareMode, libraryDragKey]);
  useEffect(() => {
    function showLibraryMenu() {
      setLibraryModeView(true);
    }
    function onLibraryDrag(event: Event) {
      const key = (event as CustomEvent<string | null>).detail;
      setLibraryDragKey(key);
      if (key) setLibraryModeView(true);
    }
    window.addEventListener(ModeDrag.MODE_MENU_EVENT, showLibraryMenu);
    window.addEventListener(ModeDrag.MODE_DRAG_EVENT, onLibraryDrag);
    return () => {
      window.removeEventListener(ModeDrag.MODE_MENU_EVENT, showLibraryMenu);
      window.removeEventListener(ModeDrag.MODE_DRAG_EVENT, onLibraryDrag);
    };
  }, []);
  const [modeSettings, setModeSettings] = useState<Record<string, string>>({});
  const [shiftArmed, setShiftArmed] = useState(false);
  const [octave, setOctave] = useState(0);
  const [, setRunning] = useState(false);
  const [, setPitchBend] = useState(true);
  const [, setMpe] = useState(true);
  const [, setDrumPage] = useState(1);
  const [selectedPads, setSelectedPads] = useState<Set<number>>(new Set());

  // Old firmware exposes physical pad depth but not the active menu.
  // Only interpret presses as mode selections when the local menu is open.
  const hallMenu = useRef<{ armed: boolean; pending: ModeId | null }>({
    armed: false,
    pending: null,
  });
  useEffect(() => {
    const state = hallMenu.current;
    if (
      !connected ||
      mirror.status !== "hall" ||
      navigation ||
      view !== "modes"
    ) {
      state.armed = false;
      state.pending = null;
      return;
    }
    // Require a clean release on entering the menu so a held note cannot select a mode.
    if (!state.armed) {
      if (mirror.activePads.size === 0) state.armed = true;
      return;
    }
    if (state.pending !== null) {
      if (mirror.activePads.size !== 0) return;
      const picked = state.pending;
      state.pending = null;
      state.armed = false;
      setActiveMode(picked);
      setEditorMode(picked);
      setNewModeSlot(null);
      setSelectedPads(new Set());
      setActivePad(null);
      setShiftArmed(false);
      setView("play");
      return;
    }
    // Same order and depth threshold as the firmware; ignore empty/disabled slots.
    for (const pad of [...mirror.pressedPads].sort((a, b) => a - b)) {
      const picked = modeAt(pad);
      if (!picked || (picked.setting && modeSettings[picked.setting] === "0"))
        continue;
      state.pending = picked.id;
      setEditorMode(picked.id);
      setNewModeSlot(null);
      break;
    }
  }, [
    connected,
    mirror.status,
    mirror.activePads,
    mirror.pressedPads,
    view,
    modeSettings,
    navigation,
  ]);

  const previousHardwareSelection = useRef<{
    mode: ModeId | undefined;
    view: typeof reportedView;
  }>({ mode: undefined, view: undefined });
  useEffect(() => {
    const previous = previousHardwareSelection.current;
    previousHardwareSelection.current = {
      mode: hardwareMode,
      view: reportedView,
    };
    if (!hardwareMode || reportedView === "modes") return;
    // The firmware commits a layout pick only after the pads are released.
    // Re-select even if the same layout was chosen after inspecting another one.
    const changedMode = previous.mode !== hardwareMode;
    const leftMenu = previous.view === "modes";
    if (!changedMode && !leftMenu) return;
    setEditorMode(hardwareMode);
    setNewModeSlot(null);
    setActivePad(null);
    setSelectedPads(new Set());
    setShiftArmed(false);
  }, [hardwareMode, reportedView]);

  useEffect(() => {
    // App connects asynchronously; avoid issuing LIST/SCALES before it is ready.
    if (!connected) return;
    let cancelled = false;
    async function loadSettings() {
      try {
        const lines = await window.tiles.usb.command("LIST", true);
        if (cancelled) return;
        const lookup = new Map<string, string>(
          lines
            .filter((l) => l.includes("="))
            .map(
              (l) =>
                [l.slice(0, l.indexOf("=")), l.slice(l.indexOf("=") + 1)] as [
                  string,
                  string,
                ],
            ),
        );
        setModern(lookup.has("color.root"));
        setColors(
          (prev) =>
            Object.fromEntries(
              Object.keys(prev).map((role) => [
                role,
                lookup.get(`color.${role}`) ?? prev[role as ColorRole],
              ]),
            ) as Record<ColorRole, string>,
        );
        setPadColors((prev) =>
          Object.fromEntries(
            Object.keys(prev).map((pad) => [
              pad,
              lookup.get(`color.pad.${pad}`) ?? "none",
            ]),
          ),
        );
        setCustomPads(lookup.get("color.custom_pads") === "1");
        setLayout(lookup.get("layout.melodic") ?? "rows");
        setEffect(lookup.get("look.play_effect") ?? "off");
        setMpe(lookup.get("expression.mpe_enabled") !== "0");
        setModeSettings(
          Object.fromEntries(
            [...lookup.entries()].filter(
              ([key]) => key.startsWith("modes.") || key.startsWith("mode."),
            ),
          ),
        );
        setLook((prev) =>
          Object.fromEntries(
            Object.entries(prev).map(([key, value]) => [
              key,
              Number(lookup.get(key) ?? value),
            ]),
          ),
        );
        // Read actual defaults instead of assuming that "none" always means inherit.
        try {
          const rows = await window.tiles.usb.command("SCHEMA", true);
          if (cancelled) return;
          const defaults: Record<string, string> = {};
          for (const row of rows) {
            const key = /(?:^|\s)key=(\S+)/.exec(row)?.[1];
            const value = /(?:^|\s)default=(\S+)/.exec(row)?.[1];
            if (key?.startsWith("mode.") && value !== undefined)
              defaults[key] = value;
          }
          setModeColorDefaults(defaults);
        } catch (reason) {
          if (cancelled) return;
          console.warn("Could not read mode color defaults", reason);
          setModeColorDefaults({});
        }
      } catch (reason) {
        console.warn("Could not read TILES settings", reason);
      }
    }
    async function loadScales() {
      try {
        const rows = await window.tiles.usb.command("SCALES", true);
        if (cancelled) return;
        const current = parseScales(rows);
        setScales(current);
        setScaleUploadsSupported(true);
        setScaleChoice((previous) =>
          makeScaleLibrary(current).some(
            (s) => s.id === previous && s.intervals.length,
          )
            ? previous
            : "chromatic",
        );
      } catch (reason) {
        if (!cancelled) {
          setScaleUploadsSupported(false);
          setScales([]);
          setScaleChoice((previous) =>
            makeScaleLibrary([]).some(
              (s) => s.id === previous && s.intervals.length,
            )
              ? previous
              : "chromatic",
          );
        }
        console.warn("Could not read custom scales", reason);
      }
    }
    function changed(event: Event) {
      const { key, value } = (
        event as CustomEvent<{ key: string; value: string }>
      ).detail;
      if (key in DEFAULT_LOOK) {
        const number = Number(value);
        if (Number.isFinite(number))
          setLook((prev) => ({ ...prev, [key]: number }));
      } else if (key === "layout.melodic") setLayout(value);
      else if (key === "look.play_effect") setEffect(value);
      else if (key === "color.custom_pads") setCustomPads(value === "1");
      else if (key === "expression.mpe_enabled") setMpe(value === "1");
      else if (key.startsWith("modes.") || key.startsWith("mode.")) {
        setModeSettings((prev) => ({ ...prev, [key]: value }));
      } else if (key.startsWith("color.pad.")) {
        setPadColors((prev) => ({ ...prev, [key.slice(10)]: value }));
      } else if (key.startsWith("color.")) {
        const role = key.slice(6) as ColorRole;
        if (role in DEFAULT_COLORS)
          setColors((prev) => ({ ...prev, [role]: value }));
      }
    }
    window.addEventListener("tiles:setting-changed", changed);
    window.addEventListener("tiles:scales-changed", loadScales);
    void loadSettings();
    void loadScales();
    return () => {
      cancelled = true;
      window.removeEventListener("tiles:setting-changed", changed);
      window.removeEventListener("tiles:scales-changed", loadScales);
    };
  }, [connected]);

  function modeEnabled(mode: Mode): boolean {
    return menuOrder
      ? menuOrder.includes(mode.id)
      : !mode.setting || modeSettings[mode.setting] !== "0";
  }

  useEffect(() => {
    const selected = MODES.find((candidate) => candidate.id === activeMode);
    if (
      !hardwareMode &&
      selected?.setting &&
      modeSettings[selected.setting] === "0"
    ) {
      setActiveMode("melodic");
      setView("play");
      setSelectedPads(new Set());
    }
  }, [activeMode, modeSettings, hardwareMode]);

  // Use the playing mode, not the mode whose editor is open.
  const effectiveColors = { ...colors };
  if (modeSettings[`mode.${activeMode}.lighting.override`] === "1") {
    for (const role of Object.keys(colors) as ColorRole[]) {
      const key = `mode.${activeMode}.color.${role}`;
      const value = modeSettings[key];
      const defaultValue = modeColorDefaults[key];
      if (
        value !== undefined &&
        defaultValue !== undefined &&
        value.toLowerCase() !== defaultValue.toLowerCase()
      ) {
        effectiveColors[role] = value;
      }
    }
  }
  const mode = MODES.find((m) => m.id === activeMode) ?? MODES[0];
  const editingMode = MODES.find((m) => m.id === editorMode) ?? MODES[0];
  function editSelectedModePreset() {
    if (!onEditModeProject) return;
    if (newModeSlot !== null) {
      const name = newModeName.trim();
      if (!name) return;
      stopAudition();
      onEditModeProject({ slot: newModeSlot, modeId: null, name, kind: "new" });
      return;
    }
    stopAudition();
    onEditModeProject({
      slot:
        menuOrder && menuOrder.includes(editingMode.id)
          ? menuOrder.indexOf(editingMode.id) + 1
          : (editingMode.row - 1) * 6 + editingMode.col,
      modeId: editingMode.id,
      name: editingMode.name,
      kind: "existing",
    });
  }
  function previewModeSelection(picked: Mode) {
    if (!modeEnabled(picked)) return;
    stopAudition();
    setActiveMode(picked.id);
    setNewModeSlot(null);
    setEditorMode(picked.id);
    setView("play");
    setSelectedPads(new Set());
    setActivePad(null);
  }
  const scaleLibrary = makeScaleLibrary(scales, factoryScaleOverrides);
  const editingScale =
    scaleEditorSlot === null ? undefined : scaleLibrary[scaleEditorSlot - 1];
  const activeScale =
    scaleLibrary.find((s) => s.id === scaleChoice && s.intervals.length) ??
    scaleLibrary[0];
  const intervals = activeScale.intervals;

  const soundView = view === "sounds" || view === "effects";
  const chosenSlot = selectedSlot(soundTrack);
  const editingSoundSlot = soundEditorSlot ?? chosenSlot;
  const editingSoundName = slotName(editingSoundSlot);
  // The revision triggers a repaint of the app-session simulator store.
  const soundFx = getEffects(soundTrack);
  function changeSoundTrack(track: number) {
    stopAudition();
    setSoundTrack(track);
    setSoundPage(slotPage(selectedSlot(track)));
    setSoundEditorSlot(null);
  }

  function openSoundView(next: "sounds" | "effects") {
    stopAudition();
    setSoundEditorSlot(null);
    if (view === next) {
      setView("play");
      return;
    }
    changeSoundTrack(
      soundView
        ? soundTrack
        : modeTrack(activeMode === "deck" ? "melodic" : activeMode),
    );
    setView(next);
  }

  function editSelectedSound() {
    if (!onEditSound) return;
    stopAudition();
    onEditSound(editSelection(soundTrack, editingSoundSlot));
  }

  function auditionSelectedSound() {
    if (!editingSoundName) return;
    if (selectedSlot(soundTrack) !== editingSoundSlot) {
      if (!selectSlot(soundTrack, editingSoundSlot)) return;
      setSoundRevision((n) => n + 1);
    }
    void auditionSound(
      soundTrack,
      Math.floor(((editingSoundSlot - 1) % 24) / 6),
    );
  }
  function restoreSelectedSound() {
    if (!hasFactory(editingSoundSlot)) return;
    if (
      !window.confirm(
        `Restore original factory sound in slot ${editingSoundSlot}?`,
      )
    )
      return;

    stopAudition();
    try {
      restoreFactory(editingSoundSlot);
      // Reload the factory sound and its effect defaults for the current track.
      selectSlot(soundTrack, editingSoundSlot);
    } catch (error) {
      console.warn("Could not restore factory preset", error);
    } finally {
      setSoundRevision((n) => n + 1);
    }
  }

  function handleButton(index: number) {
    // These two virtual controls browse the saved hardware menu. They do not
    // send button presses to the instrument or alter its active sound.
    if (physicalSounds && view === "sounds" && (index === 0 || index === 1)) {
      if (deviceSounds.busy || !deviceSounds.data || scaleEditorSlot !== null)
        return;
      setSoundPage((page) => wrap(page + (index === 0 ? -1 : 1), hardwarePages));
      setHardwarePresetSlot(null);
      return;
    }
    // sentia-virtual-triangle-connected
    // This is a local menu override, not a physical button press.
    if (index === 2 && (hardware || navigation) && scaleEditorSlot === null) {
      setLibraryModeView((current) => !current);
      return;
    }
    if (hardware || navigation || scaleEditorSlot !== null) return;
    if (index === 5) {
      // Circle is a held modifier on hardware. A click arms the *next*
      // combo in this mouse-operated preview, rather than faking a hold.
      setShiftArmed((current) => !current);
      return;
    }
    if (soundView && (index === 0 || index === 1)) {
      stopAudition();
      const delta = index === 1 ? 1 : -1;
      if (view === "effects" || shiftArmed) {
        const t = wrap(soundTrack - 1 + delta, 4) + 1;
        changeSoundTrack(t);
      } else setSoundPage((p) => wrap(p + delta, 4));
      setShiftArmed(false);
      return;
    }
    if (soundView && index === 2) stopAudition();
    if (index === 2) {
      if (shiftArmed) {
        setView((current) =>
          activeMode === "drums" ||
          activeMode === "volca" ||
          current === "scales"
            ? "play"
            : "scales",
        );
        if (activeMode === "drums" || activeMode === "volca")
          setDrumPage((p) => (p === 1 ? 2 : 1));
      } else {
        setView((current) => (current === "modes" ? "play" : "modes"));
      }
    } else if (index === 3) {
      if (standalonePreview && activeMode !== "sequencer") {
        openSoundView(shiftArmed ? "effects" : "sounds");
      } else if (shiftArmed) {
        setView("play"); // capture needs separate firmware-backed implementation
      } else if (activeMode === "sequencer") {
        setView((current) => (current === "patterns" ? "play" : "patterns"));
      } else if (activeMode === "drums" || activeMode === "volca") {
        setDrumPage((p) => (p === 1 ? 2 : 1));
        setView("play");
      } else {
        setRunning((prev) => !prev);
      }
    } else if (index === 4) {
      if (shiftArmed) setMpe((prev) => !prev);
      else setPitchBend((prev) => !prev);
    } else if (index === 0 || index === 1) {
      if (
        activeMode === "sequencer" ||
        activeMode === "drums" ||
        activeMode === "volca"
      ) {
        setRunning(index === 1);
      } else {
        setOctave((prev) =>
          Math.max(-3, Math.min(3, prev + (index === 1 ? 1 : -1))),
        );
      }
    }
    setShiftArmed(false);
  }

  function selectSoundPad(pad: number, play: boolean) {
    const slot = slotAt(soundPage, pad);
    stopAudition();
    setSoundEditorSlot(slot);
    const occupied = Boolean(slotName(slot));
    if (occupied && selectedSlot(soundTrack) !== slot) {
      if (!selectSlot(soundTrack, slot)) return;
    }
    setSoundRevision((n) => n + 1);
    setEditorRequest((n) => n + 1);
    if (play && occupied)
      void auditionSound(soundTrack, Math.floor((pad - 1) / 6));
  }

  // Do not replay mirrored physical hits: firmware's drum mode already
  // triggers its own sampler. Only explicit UI clicks send SAMPLE PLAY.
  async function playDrumPad(slot: number) {
    const sample = drumSlots.find((item) => item.slot === slot);
    if (sample && !sample.name) {
      setDrumPadMessage(`Slot ${slot} is empty.`);
      return;
    }
    try {
      const reply = await window.tiles.usb.command(`SAMPLE PLAY ${slot} 100`);
      if (reply.length !== 1 || reply[0] !== "OK")
        throw new Error(reply.join(" ") || "No reply");
      setDrumPadMessage("");
    } catch (error) {
      setDrumPadMessage(`Drum playback: ${String(error)}`);
    }
  }
  function handlePad(pad: number) {
    if (view === "play" && activeMode === "drums") {
      const slot = drumSlotForPad(pad);
      if (
        slot !== null &&
        (mirror.status === "hall" || mirror.status === "mirror")
      ) {
        void playDrumPad(slot);
        return;
      }
      // Step pads retain the existing local preview behavior below.
    }
    if (view === "other") return;
    if (view === "sounds") {
      if (physicalSounds) {
        // sentia-hardware-patch-select-v1
        const slot = displayedSlot(pad);
        const track = navigation?.track;
        if (!Number.isInteger(slot) || slot < 1 || slot > 144) return;
        if (
          track === undefined ||
          !Number.isInteger(track) ||
          track < 1 ||
          track > 4
        ) {
          console.warn("Cannot load sound: active hardware track is unknown");
          return;
        }
        void (async () => {
          try {
            const reply = await window.tiles.usb.command(
              `SYNTH PATCH ${track} ${slot}`,
            );
            if (reply.length !== 1 || reply[0] !== "OK") {
              throw new Error(reply.join(" ") || "No reply");
            }
            setHardwarePresetSlot(slot);
            setHardwareEditError("");
          } catch (error) {
            const message = `Could not load preset ${slot} on track ${track}: ${String(error)}`;
            setHardwareEditError(message);
            console.warn(message);
          }
        })();
        return;
      }
      // A mouse click is itself an audio-unlocking gesture.
      selectSoundPad(pad, true);
      return;
    }
    if (view === "effects") {
      if (physicalSounds) return; // Hardware FX is a separate integration.
      setTrackEffect(soundTrack, (pad - 1) % 6, effectValue(pad));
      setSoundRevision((n) => n + 1);
      return;
    }
    if (view === "modes") {
      const picked = modeAt(pad);
      stopAudition();
      if (picked) {
        setNewModeSlot(null);
        setEditorMode(picked.id);

        if (modeEnabled(picked)) {
          setActiveMode(picked.id);
          setSelectedPads(new Set());
          setActivePad(null);
        }
      } else if (onEditModeProject) {
        if (newModeSlot !== pad) setNewModeName("");
        setNewModeSlot(pad);
      } else return;
      setEditorRequest((n) => n + 1);
      return;
    }
    if (view === "scales") {
      if (scaleEditorSlot !== null) return;
      const scale = scaleLibrary[pad - 1];
      if (!scale) return;
      if (
        scale.intervals.length ||
        (scale.customSlot && scaleUploadsSupported)
      ) {
        setScaleEditorSlot(pad);
      }
      return;
    }
    if (view === "patterns") {
      const lane = Math.floor((pad - 1) / 6);
      setSelectedPads((previous) => {
        const next = new Set(
          [...previous].filter((item) => Math.floor((item - 1) / 6) !== lane),
        );
        next.add(pad);
        return next;
      });
      return;
    }
    if (
      activeMode === "melodic" ||
      activeMode === "duet" ||
      activeMode === "bass"
    ) {
      setActivePad((prev) => (prev === pad ? null : pad));
    } else {
      setSelectedPads((prev) => {
        const next = new Set(prev);
        if (next.has(pad)) next.delete(pad);
        else next.add(pad);
        return next;
      });
    }
  }

  // hardware-sound-audition-v1: read the selected device preset, never write it.
  const hardwareInspectorPlayer = useRef<HardwareInspectorPreview | null>(null);
  const hardwareInspectorSequence = useRef(0);
  const hardwareInspectorTimer = useRef<number | undefined>(undefined);
  useEffect(() => {
    const root = visualizerRef.current;
    if (
      !root ||
      !connected ||
      view !== "sounds" ||
      (mirror.status !== "hall" && mirror.status !== "mirror")
    )
      return;
    function stopInspectorPreview() {
      hardwareInspectorSequence.current++;
      window.clearTimeout(hardwareInspectorTimer.current);
      hardwareInspectorPlayer.current?.panic();
    }
    function onInspectorClick(event: MouseEvent) {
      if (!(event.target instanceof Element)) return;
      const button = event.target.closest<HTMLButtonElement>(
        "button[data-physical-sound-inspect-pad]",
      );
      if (
        !button ||
        button.disabled ||
        !root?.contains(button) ||
        !root.getClientRects().length
      )
        return;
      // The firmware previews its own physical picks through USB audio.
      // Use local synthesis for mouse clicks, or physical picks when monitoring is off.
      stopInspectorPreview();
      if (!event.isTrusted && hardwareMonitoringRef.current) return;
      const slotText = button.querySelector("small")?.textContent?.trim() ?? "";
      const slotMatch = /^(\d{1,3})(?:\s|$)/.exec(slotText);
      const slot = Number(slotMatch?.[1]);
      if (
        !Number.isInteger(slot) ||
        slot < 1 ||
        slot > 144 ||
        button.dataset.empty === "true" ||
        /^empty$/i.test(button.querySelector("span")?.textContent?.trim() ?? "")
      )
        return;
      const request = hardwareInspectorSequence.current;
      const player =
        hardwareInspectorPlayer.current ??
        (hardwareInspectorPlayer.current = new HardwareInspectorPreview());
      // Start AudioContext.resume in the click itself, before waiting on USB.
      void (async () => {
        try {
          await player.enable();
          if (request !== hardwareInspectorSequence.current) return;
          const record = parseHardwareInspectorRecord(
            await window.tiles.usb.command(`PRESET GET ${slot}`, true),
          );
          if (request !== hardwareInspectorSequence.current) return;
          // Firmware assigns the preview pitch by the preset's home row.
          const note = [36, 60, 57, 72][Math.floor(((slot - 1) % 24) / 6)];
          player.noteOn(note, record, 100 / 127);
          hardwareInspectorTimer.current = window.setTimeout(() => {
            if (request === hardwareInspectorSequence.current)
              player.noteOff(note);
          }, 600);
        } catch (error) {
          if (request === hardwareInspectorSequence.current)
            console.warn("Hardware sound local audition failed", error);
        }
      })();
    }
    function onVisibility() {
      if (document.hidden) stopInspectorPreview();
    }
    const observer = new MutationObserver(() => {
      if (!root.getClientRects().length) stopInspectorPreview();
    });
    for (let el = root.parentElement; el; el = el.parentElement)
      observer.observe(el, {
        attributes: true,
        attributeFilter: ["style", "class", "hidden"],
      });
    root.addEventListener("click", onInspectorClick, true);
    window.addEventListener("blur", stopInspectorPreview);
    document.addEventListener("visibilitychange", onVisibility);
    return () => {
      root.removeEventListener("click", onInspectorClick, true);
      window.removeEventListener("blur", stopInspectorPreview);
      document.removeEventListener("visibilitychange", onVisibility);
      observer.disconnect();
      stopInspectorPreview();
    };
  }, [connected, view, mirror.status, soundPage, soundTrack]);
  useEffect(
    () => () => {
      hardwareInspectorSequence.current++;
      window.clearTimeout(hardwareInspectorTimer.current);
      hardwareInspectorPlayer.current?.close();
      hardwareInspectorPlayer.current = null;
    },
    [],
  );

  // physical-sound-inspector-v4: follow the real pad's existing click action.
  // The hardware library has its own selection state, separate from the simulator.
  useEffect(() => {
    const latch = soundPadLatch.current;
    const root = visualizerRef.current;
    const available =
      connected && (mirror.status === "hall" || mirror.status === "mirror");
    const visible = Boolean(root?.getClientRects().length);
    const context =
      available && visible && view === "sounds"
        ? `${soundTrack}:${soundPage}:${mirror.status}`
        : "";
    const active = mirror.activePads;

    if (latch.context !== context) {
      latch.context = context;
      latch.used.clear();
      // Do not turn a held performance note into a browser selection.
      for (const pad of active) latch.used.add(pad);
      return;
    }
    if (!context || !root) return;

    const newlyActive = [...active]
      .filter(
        (pad) =>
          Number.isInteger(pad) &&
          pad >= 1 &&
          pad <= 24 &&
          !latch.used.has(pad),
      )
      .sort((a, b) => a - b);
    latch.used.clear();
    for (const pad of active) latch.used.add(pad);
    if (!newlyActive.length) return;

    // The same button action as a mouse click, scoped to the sound grid.
    // No new preset writes, audio commands, or navigation commands are added.
    const button = root.querySelector<HTMLButtonElement>(
      `button[data-physical-sound-inspect-pad="${newlyActive[0]}"]`,
    );
    if (button && !button.disabled) button.click();
  });

  // Use actual incoming MIDI pitches, not the simulated pad note mapping.
  // MIDI and USB serve different purposes: sound vs. physical position.
  useEffect(() => {
    const player = livePlayer.current;
    if (
      !audioEnabled ||
      !player ||
      !livePreviewActive ||
      document.hidden ||
      !midiEnabled ||
      !midi.opened ||
      view !== "play" ||
      activeMode !== "melodic"
    ) {
      if (liveArmed.current || liveNotes.current.size) stopLiveNotes();
      return;
    }
    const notes = new Set<number>();
    for (let note = 0; note < 128; note++)
      if (midi.activeNotes.has(note)) notes.add(note);
    if (!liveArmed.current) {
      if (notes.size === 0) liveArmed.current = true;
      return;
    }
    for (const note of liveNotes.current) {
      if (!notes.has(note)) {
        player.noteOff(note);
        liveNotes.current.delete(note);
      }
    }
    const selection = makeSelection(modeTrack("melodic"));
    if (!selection) return;
    for (const note of notes) {
      if (liveNotes.current.has(note)) continue;
      player.noteOn(note, selection.record, 100 / 127);
      liveNotes.current.add(note);
    }
  });

  // Keep connected-device audio available across Device and Project workspaces.
  // Stop local audition when navigating away, and release notes on blur/hidden windows.
  useEffect(() => {
    const stop = () => {
      stopLiveNotes();
      stopAudition();
    };
    const onVisibility = () => {
      if (document.hidden) stop();
    };
    const observer = new MutationObserver(() => {
      if (!visualizerRef.current?.getClientRects().length) stopAudition();
    });
    for (
      let el = visualizerRef.current?.parentElement;
      el;
      el = el.parentElement
    ) {
      observer.observe(el, {
        attributes: true,
        attributeFilter: ["style", "hidden", "class"],
      });
    }
    window.addEventListener("blur", stop);
    document.addEventListener("visibilitychange", onVisibility);
    return () => {
      observer.disconnect();
      window.removeEventListener("blur", stop);
      document.removeEventListener("visibilitychange", onVisibility);
    };
  }, []);

  const audioPanel = (
    <HardwareAudioMonitor
      connected={connected}
      onActiveChange={handleHardwareMonitoring}
      previewEnabled={audioEnabled}
      previewStarting={audioStarting}
      onTogglePreview={() => {
        void toggleAudio();
      }}
      previewError={audioError}
      onPanicPreview={() => {
        stopLiveNotes();
        stopAudition();
        window.dispatchEvent(new Event("tiles:all-notes-off"));
      }}
      standalonePreview={standalonePreview}
      onStandalonePreviewChange={setStandalonePreview}
      midiPorts={midi.ports}
      midiPortId={midi.portId}
      onMidiPortChange={midi.setPortId}
      midiError={midi.error}
      mirrorStatus={mirrorStatus}
      buttonStatus={
        mirror.activeButtons === null
          ? "Button state unavailable"
          : "Six function buttons mirrored"
      }
    />
  );

  return (
    <>
      {audioControlsHost ? createPortal(audioPanel, audioControlsHost) : null}
      <div className="snt-panel snt-preview-panel">
        <TilesAmbient />
        <section className="tiles-visualizer" ref={visualizerRef}>
          <div className="tiles-preview-workspace">
            <div className="tiles-device-and-notes">
              <div
                className={`tiles-device ${soundView ? "tiles-sound-device" : ""}`}
                style={
                  soundView
                    ? ({
                        "--sound-track-color": trackColors[soundTrack - 1],
                      } as CSSProperties)
                    : undefined
                }
              >
                {/* {navigation && (
                  <p
                    className="snt-muted"
                    role="status"
                    style={{ margin: "0 0 10px", fontSize: 11 }}
                  >
                    {navigation.view === "modes"
                      ? "Hardware: mode menu"
                      : navigation.view === "other"
                        ? `Hardware: ${navigation.screen} (layout unavailable)`
                        : `Hardware: ${navigation.screen}`}
                    {navigation.deviceMode ? ` · ${navigation.deviceMode}` : ""}
                  </p>
                )} */}

                <div className="tiles-device-header">
                  <div
                    className="tiles-buttons"
                    aria-label="TILES function buttons"
                  >
                    {BUTTONS.map((button, index) => {
                      const soundPageButton =
                        physicalSounds &&
                        view === "sounds" &&
                        (index === 0 || index === 1);
                      const soundPageTitle =
                        index === 0 ? "Previous sound page" : "Next sound page";
                      const physicalPressed =
                        mirror.activeButtons?.has(index + 1) ?? false;
                      const selected =
                        (index === 2 && view === "modes") ||
                        (index === 3 && soundView) ||
                        (index === 5 && shiftArmed);
                      return (
                        <button
                          key={button.symbol}
                          type="button"
                          data-button={button.name.toLowerCase()}
                          style={
                            mirror.keyLights === null
                              ? undefined
                              : ({
                                  "--hardware-key-light":
                                    mirror.keyLights[index] / 255,
                                  "--hardware-key-light-percent": `${(mirror.keyLights[index] / 255) * 100}%`,
                                } as CSSProperties)
                          }
                          data-hardware-light={
                            mirror.keyLights !== null ? "true" : undefined
                          }
                          data-hardware-pressed={
                            physicalPressed ? "true" : undefined
                          }
                          className={`tiles-function-button ${selected ? "is-selected" : ""}`}
                          disabled={
                            index === 2 &&
                            (hardware || navigation) &&
                            scaleEditorSlot === null
                              ? false
                              : soundPageButton
                                ? deviceSounds.busy ||
                                  !deviceSounds.data ||
                                  scaleEditorSlot !== null
                                : hardware !== null || navigation !== null
                          }
                          onClick={() => handleButton(index)}
                          title={
                            soundPageButton
                              ? soundPageTitle
                              : index === 3 &&
                                  standalonePreview &&
                                  activeMode !== "sequencer"
                                ? "Sound Menu / circle + diamond: effects"
                                : button.hint
                          }
                          aria-label={
                            soundPageButton
                              ? soundPageTitle
                              : index === 3 &&
                                  standalonePreview &&
                                  activeMode !== "sequencer"
                                ? "Diamond: Sound Menu"
                                : `${button.name}: ${button.hint}`
                          }
                          aria-pressed={physicalPressed || selected}
                        >
                          <svg
                            viewBox="0 0 100 80"
                            preserveAspectRatio="none"
                            aria-hidden="true"
                            focusable="false"
                          >
                            <path d={FUNCTION_BUTTON_PATHS[index]} />
                          </svg>
                        </button>
                      );
                    })}
                  </div>
                </div>
                {editingScale && scaleEditorSlot !== null && (
                  <ScalePadEditor
                    key={scaleEditorSlot}
                    scale={editingScale}
                    factory={factoryScale(editingScale.id)}
                    initial={scales.find(
                      (s) => s.slot === editingScale.customSlot,
                    )}
                    onClose={() => setScaleEditorSlot(null)}
                    onSaved={(saved) => {
                      setScales(saved);
                      if (
                        !saved.some((s) => String(s.slot) === scaleChoice) &&
                        !factoryScale(scaleChoice)
                      )
                        setScaleChoice("chromatic");
                      setView("scales");
                      window.dispatchEvent(new Event("tiles:scales-changed"));
                    }}
                    onFactorySave={(edit) => {
                      setFactoryScaleOverrides((previous) => {
                        const next = { ...previous };
                        if (edit) next[editingScale.id] = edit;
                        else delete next[editingScale.id];
                        return next;
                      });
                    }}
                    onUse={() => {
                      if (!editingScale.intervals.length) return;
                      setScaleChoice(editingScale.id);
                      setScaleEditorSlot(null);
                      setView("play");
                      setActivePad(null);
                      setSelectedPads(new Set());
                    }}
                  />
                )}
                {/* {libraryModeView && <div className="snt-mode-board-toolbar">
          <span>{libraryDragKey ? 'Drop onto TILES to enable the mode in its assigned pad.' : 'Mode menu · Drag an installed pad back to the library to remove it.'}</span>
          <button type="button" className="snt-library-menu" onClick={() => {
            setLibraryModeView(false); setLibraryDragKey(null)
          }}>Return to live view</button>
        </div>} */}
                <div
                  className={`tiles-pad-grid${libraryDragKey ? " snt-mode-drop-active" : ""}`}
                  onDragOverCapture={(event) => {
                    if (
                      physicalSounds &&
                      view === "sounds" &&
                      event.dataTransfer.types.includes(SOUND_DRAG_TYPE)
                    ) {
                      if (!deviceSounds.busy && deviceSounds.data) {
                        event.preventDefault();
                        event.stopPropagation();
                        event.dataTransfer.dropEffect = "move";
                      }
                      return;
                    }
                    if (
                      !event.dataTransfer.types.includes(
                        ModeDrag.MODE_DRAG_TYPE,
                      ) &&
                      !(
                        menuOrder &&
                        event.dataTransfer.types.includes(
                          ModeDrag.MODE_BOARD_DRAG_TYPE,
                        )
                      )
                    )
                      return;
                    event.preventDefault();
                    event.stopPropagation();
                    event.dataTransfer.dropEffect =
                      event.dataTransfer.types.includes(
                        ModeDrag.MODE_BOARD_DRAG_TYPE,
                      )
                        ? "move"
                        : "copy";
                  }}
                  onDropCapture={(event) => {
                    if (
                      physicalSounds &&
                      view === "sounds" &&
                      event.dataTransfer.types.includes(SOUND_DRAG_TYPE)
                    ) {
                      event.preventDefault();
                      event.stopPropagation();
                      const source = /^(\d+):(\d+)$/.exec(
                        event.dataTransfer.getData(SOUND_DRAG_TYPE),
                      );
                      const target = (
                        event.target as HTMLElement
                      ).closest<HTMLElement>("[data-mode-pad]");
                      const pad = Number(target?.dataset.modePad);
                      if (
                        source &&
                        Number.isInteger(pad) &&
                        pad >= 1 &&
                        pad <= 24
                      )
                        void deviceSounds.move(
                          Number(source[1]),
                          Number(source[2]),
                          soundPosition(pad),
                        );
                      return;
                    }
                    if (
                      !event.dataTransfer.types.includes(
                        ModeDrag.MODE_DRAG_TYPE,
                      ) &&
                      !(
                        menuOrder &&
                        event.dataTransfer.types.includes(
                          ModeDrag.MODE_BOARD_DRAG_TYPE,
                        )
                      )
                    )
                      return;
                    event.preventDefault();
                    event.stopPropagation();
                    const key =
                      event.dataTransfer.getData(ModeDrag.MODE_DRAG_TYPE) ||
                      event.dataTransfer.getData(ModeDrag.MODE_BOARD_DRAG_TYPE);
                    if (menuOrder) {
                      const target = (
                        event.target as HTMLElement
                      ).closest<HTMLElement>("[data-mode-pad]");
                      if (target && !menuBusy)
                        void moveMode(key, Number(target.dataset.modePad));
                      setLibraryDragKey(null);
                      return;
                    }
                    if (MODES.some((mode) => mode.setting === key)) {
                      setLibraryModeView(true);
                      window.dispatchEvent(
                        new CustomEvent(ModeDrag.MODE_INSTALL_EVENT, {
                          detail: key,
                        }),
                      );
                    }
                    setLibraryDragKey(null);
                  }}
                >
                  {Array.from({ length: 24 }, (_, index) => {
                    const pad = index + 1;
                    const padInfo =
                      hardware && activeMode === "melodic"
                        ? hardware.pads[index]
                        : getMelodicPadInfo(pad, layout, intervals, octave);
                    const role = padInfo.role;
                    const override = padColors[String(pad).padStart(2, "0")];
                    const isActive = activePad === pad;
                    const isHardwareActive =
                      connected && mirror.activePads.has(pad);
                    const isMidiActive =
                      (mirror.status === "off" ||
                        mirror.status === "simulator" ||
                        mirror.status === "unavailable") &&
                      midiEnabled &&
                      view === "play" &&
                      activeMode === "melodic" &&
                      padInfo.midi !== null &&
                      midi.activeNotes.has(padInfo.midi);
                    const candidateMode = modeAt(pad);
                    // Alpha.7 removed Song; standalone hides controller-only modes.
                    // Preserve all library targets when explicitly editing the library.
                    const physicalMenu =
                      !libraryModeView && reportedView === "modes";
                    const controllerOnly =
                      candidateMode &&
                      ["sequencer", "drums", "volca", "ableton"].includes(
                        candidateMode.id,
                      );
                    const menuMode =
                      physicalMenu &&
                      (candidateMode?.id === "song" ||
                        (navigation?.deviceMode === "standalone" &&
                          controllerOnly))
                        ? undefined
                        : candidateMode;
                    const enabled = menuMode ? modeEnabled(menuMode) : false;
                    let baseColor = "";
                    let label = String(pad);
                    let selected = isActive;
                    if (view === "other") {
                      baseColor = "#242735";
                      selected = false;
                    } else if (view === "sounds") {
                      const slot = displayedSlot(pad);
                      const name = displayedName(pad);
                      label =
                        physicalSounds && !deviceSounds.data
                          ? ""
                          : name || "Empty";
                      selected =
                        slot !== null &&
                        slot ===
                          (physicalSounds
                            ? hardwarePresetSlot
                            : editingSoundSlot);
                      // A preset's preview color follows its identity, not its menu position.
                      baseColor =
                        name && slot !== null
                          ? pageColors[slotPage(slot) % 4][
                              Math.floor(((slot - 1) % 24) / 6)
                            ]
                          : "#242735";
                    } else if (view === "effects") {
                      const col = index % 6;
                      const threshold = effectValue(pad);
                      const amount = physicalSounds ? -1 : soundFx[col];
                      label = physicalSounds
                        ? ""
                        : `${fxNames[col]} ${Math.round(threshold * 100)}%`;
                      selected =
                        threshold === 0
                          ? amount === 0
                          : amount >= threshold - 0.001;
                      baseColor = physicalSounds ? "#242735" : fxColors[col];
                    } else if (view === "modes") {
                      baseColor =
                        enabled && menuMode ? menuMode.color : "#131625";
                      label = menuMode ? menuMode.name : "";
                      selected =
                        !libraryModeView && reportedView === "modes"
                          ? Boolean(
                              menuMode &&
                              hardwareMode &&
                              menuMode.id === hardwareMode,
                            )
                          : newModeSlot !== null
                            ? pad === newModeSlot
                            : Boolean(menuMode && menuMode.id === editorMode);
                    } else if (view === "scales") {
                      const scale = scaleLibrary[pad - 1];
                      const available = Boolean(scale?.intervals.length);
                      selected = available && scale.id === scaleChoice;
                      baseColor = selected
                        ? "#ffffff"
                        : available
                          ? "#800080"
                          : "#141824";
                      label = available ? scale.name : "Empty";
                    } else if (view === "patterns") {
                      selected = selectedPads.has(pad);
                      baseColor = selected ? "#ff89f6" : "#842c62";
                      label = `P${((pad - 1) % 6) + 1}`;
                    } else if (activeMode === "melodic") {
                      label = padInfo.noteLabel;
                      const idle = !padInfo.isActiveNote
                        ? "#000000"
                        : modern
                          ? customPads && override && override !== "none"
                            ? `#${override}`
                            : modernColor(role, effectiveColors)
                          : legacyColor(role, look);
                      baseColor =
                        isActive && previewPressed
                          ? previewColor(previewMode, look)
                          : idle;
                    } else {
                      const result = modePadPreview(
                        activeMode,
                        pad,
                        selectedPads,
                      );
                      baseColor = selectedPads.has(pad)
                        ? dimColor(result.color, 1)
                        : result.color;
                      const drumSlot =
                        activeMode === "drums" ? drumSlotForPad(pad) : null;
                      const drumSample =
                        drumSlot === null
                          ? undefined
                          : drumSlots.find((item) => item.slot === drumSlot);
                      label = drumSample
                        ? drumSample.name || `D${drumSlot} · Empty`
                        : result.text;
                      selected = selectedPads.has(pad);
                    }
                    const color = dimColor(
                      baseColor,
                      look["look.led_intensity_percent"] / 100,
                    );
                    return (
                      <button
                        key={pad}
                        type="button"
                        className={`tiles-pad ${selected ? "is-active" : ""} ${view === "play" && activeMode === "melodic" && selected ? "is-edit-selected" : ""} ${view === "modes" && selected ? "is-current-mode" : ""} ${view === "modes" && !menuMode ? (onEditModeProject ? "tiles-mode-empty" : "is-disabled-preview") : ""} ${view === "modes" && menuMode && !enabled ? "tiles-mode-off" : ""} ${view === "scales" && scaleUploadsSupported && !scaleLibrary[pad - 1]?.intervals.length ? "tiles-scale-empty" : ""}`}
                        data-mode-pad={pad}
                        data-mode-drop-target={
                          view === "modes" &&
                          Boolean(
                            libraryDragKey &&
                            menuMode?.setting === libraryDragKey,
                          )
                            ? "true"
                            : undefined
                        }
                        draggable={
                          physicalSounds && view === "sounds"
                            ? !deviceSounds.busy && Boolean(displayedName(pad))
                            : view === "modes" &&
                              Boolean(
                                menuMode?.setting &&
                                (menuOrder
                                  ? !menuBusy
                                  : modeSettings[menuMode.setting] === "1"),
                              )
                        }
                        onDragStart={(event) => {
                          if (physicalSounds && view === "sounds") {
                            const slot = displayedSlot(pad);
                            if (
                              slot === null ||
                              !displayedName(pad) ||
                              deviceSounds.busy
                            ) {
                              event.preventDefault();
                              return;
                            }
                            event.dataTransfer.setData(
                              SOUND_DRAG_TYPE,
                              `${slot}:${soundPosition(pad)}`,
                            );
                            event.dataTransfer.effectAllowed = "move";
                            return;
                          }
                          const key = menuMode?.setting;
                          if (
                            view !== "modes" ||
                            !key ||
                            (menuOrder ? menuBusy : modeSettings[key] !== "1")
                          ) {
                            event.preventDefault();
                            return;
                          }
                          event.dataTransfer.setData(
                            ModeDrag.MODE_BOARD_DRAG_TYPE,
                            key,
                          );
                          event.dataTransfer.effectAllowed = "move";
                        }}
                        data-midi-active={
                          isHardwareActive || isMidiActive ? "true" : undefined
                        }
                        style={{ "--pad-color": color } as CSSProperties}
                        disabled={
                          physicalSounds && view === "effects"
                            ? true
                            : view === "scales"
                              ? !scaleLibrary[pad - 1]?.intervals.length &&
                                !scaleUploadsSupported
                              : view === "modes" &&
                                !enabled &&
                                !onEditModeProject
                        }
                        data-empty={
                          view === "sounds" && !displayedName(pad)
                            ? "true"
                            : undefined
                        }
                        onContextMenu={(e) => {
                          if (view === "modes" && menuMode && enabled) {
                            e.preventDefault();
                            previewModeSelection(menuMode);
                          }
                        }}
                        title={
                          view === "scales"
                            ? scaleLibrary[pad - 1]?.intervals.length
                              ? `Edit ${scaleLibrary[pad - 1].name}`
                              : `Custom scale ${pad - 15}${scaleUploadsSupported ? ": create" : ": unavailable"}`
                            : view === "sounds"
                              ? `Preset ${displayedSlot(pad) ?? "—"} · ${label}`
                              : view === "effects"
                                ? label
                                : view === "modes"
                                  ? menuMode
                                    ? `${menuMode.name} · Open mode editor${enabled ? " · Right-click to preview" : " · Disabled"}`
                                    : onEditModeProject
                                      ? "Name a new mode preset"
                                      : "Unavailable"
                                  : activeMode === "melodic"
                                    ? `Pad ${pad} · ${padInfo.noteLabel} · ${role}`
                                    : `Pad ${pad} · ${mode.name}`
                        }
                        aria-label={
                          view === "scales"
                            ? scaleLibrary[pad - 1]?.intervals.length
                              ? `Edit ${scaleLibrary[pad - 1].name}`
                              : `Custom scale ${pad - 15}${scaleUploadsSupported ? ": create" : ": unavailable"}`
                            : view === "sounds"
                              ? `Preset ${displayedSlot(pad) ?? "—"}: ${label}`
                              : view === "effects"
                                ? label
                                : view === "modes"
                                  ? menuMode
                                    ? `Open ${menuMode.name} mode editor`
                                    : "New mode preset"
                                  : `Preview pad ${pad} in ${mode.name}`
                        }
                        data-physical-sound-inspect-pad={
                          view === "sounds" ? pad : undefined
                        }
                        aria-pressed={
                          selected || isHardwareActive || isMidiActive
                        }
                        onKeyDown={(event) => {
                          if (
                            view === "modes" &&
                            menuMode &&
                            enabled &&
                            event.shiftKey &&
                            event.key === "Enter"
                          ) {
                            event.preventDefault();
                            previewModeSelection(menuMode);
                          }
                        }}
                        onClick={() => handlePad(pad)}
                      >
                        <span>{label}</span>
                        {view === "modes" && !menuMode && onEditModeProject && (
                          <span className="tiles-mode-add" aria-hidden="true">
                            +
                          </span>
                        )}
                        {view === "sounds" &&
                          !physicalSounds &&
                          !displayedName(pad) && (
                            <span
                              className="tiles-add-preset"
                              aria-hidden="true"
                            >
                              +
                            </span>
                          )}
                        {view === "sounds" && (
                          <small>
                            {displayedSlot(pad) ?? ""}
                            {physicalSounds
                              ? deviceSounds.data?.presets.get(
                                  displayedSlot(pad) ?? 0,
                                )?.source === "stored"
                                ? " · EDIT"
                                : ""
                              : isSaved(slotAt(soundPage, pad))
                                ? " · EDIT"
                                : ""}
                          </small>
                        )}
                      </button>
                    );
                  })}
                </div>
              </div>
            </div>
          </div>
        </section>
      </div>

      {menuError && (
        <p role="alert" className="snt-error">
          {menuError}
        </p>
      )}
      <div className="snt-mode-editor-anchor" ref={editorAnchor}>
        {view === "scales" ? (
          <aside
            className="melodic-editor snt-melodic-compact snt-mode-context"
            aria-label="Custom scales"
          >
            <div className="melodic-editor-heading">
              <h3>Custom scales</h3>
            </div>

            {connected ? (
              <CustomScales />
            ) : (
              <p className="snt-muted">
                Connect TILES to edit custom scale slots.
              </p>
            )}
          </aside>
        ) : soundView && physicalSounds ? (
          <aside
            className="snt-panel snt-sound-editor"
            aria-label="Hardware sound library"
          >
            <div className="melodic-editor-heading">
              <h3>
                {view === "effects"
                  ? "Hardware effects"
                  : hardwarePreset?.name || "Hardware sound library"}
              </h3>
              {view === "sounds" && (
                <div className="snt-mode-preview-action">
                  <button
                    type="button"
                    disabled={
                      !hardwarePreset ||
                      !onEditSound ||
                      deviceSounds.busy ||
                      openingHardwareSound
                    }
                    onClick={() => void editHardwareSound()}
                    title="Edit the actual TILES preset"
                    aria-label="Edit hardware preset"
                  >
                    <WorkspaceIcon kind="edit" />
                  </button>
                  <button
                    type="button"
                    disabled={deviceSounds.busy || openingHardwareSound}
                    onClick={() => void deviceSounds.refresh()}
                    title="Read presets and order from TILES"
                    aria-label="Refresh hardware sounds"
                  >
                    <WorkspaceIcon kind="refresh" />
                  </button>
                </div>
              )}
            </div>
            {view === "sounds" && (
              <>
                {openingHardwareSound && (
                  <p role="status" className="snt-muted">
                    Reading preset from TILES…
                  </p>
                )}
                {hardwareEditError && (
                  <p role="alert" className="snt-error">
                    {hardwareEditError}
                  </p>
                )}
                {deviceSounds.error && (
                  <p role="alert" className="snt-error">
                    {deviceSounds.error}
                  </p>
                )}
              </>
            )}
          </aside>
        ) : soundView ? (
          <aside className="snt-panel snt-sound-editor">
            <div className="melodic-editor-heading">
              <div className="snt-sound-editor-title">
                <h3>
                  {view === "effects"
                    ? "Synth Effects"
                    : editingSoundName || "New sound preset"}
                </h3>
              </div>
              {view === "sounds" && (
                <div className="snt-mode-preview-action">
                  <button
                    type="button"
                    disabled={!editingSoundName}
                    onClick={auditionSelectedSound}
                    title="Audition current sound"
                    aria-label="Audition current sound"
                  >
                    <WorkspaceIcon kind="speaker" />
                  </button>
                  <button
                    type="button"
                    disabled={!onEditSound}
                    onClick={editSelectedSound}
                    title={editingSoundName ? "Edit Preset" : "Create Preset"}
                    aria-label={
                      editingSoundName ? "Edit Preset" : "Create Preset"
                    }
                  >
                    <WorkspaceIcon kind="edit" />
                  </button>
                  <button
                    type="button"
                    disabled={!hasFactory(editingSoundSlot)}
                    onClick={restoreSelectedSound}
                    title="Restore factory preset"
                    aria-label="Restore factory preset"
                  >
                    <WorkspaceIcon kind="reset" />
                  </button>
                </div>
              )}
            </div>

            <div className="tiles-sound-toolbar" data-revision={soundRevision}>
              <div className="tiles-sound-nav">
                <button
                  type="button"
                  onClick={() =>
                    openSoundView(view === "sounds" ? "effects" : "sounds")
                  }
                >
                  {view === "sounds" ? "Effects" : "Sounds"}
                </button>
              </div>
            </div>
          </aside>
        ) : newModeSlot !== null ? (
          <aside
            className="melodic-editor snt-melodic-compact snt-mode-context"
            aria-label="New mode preset"
          >
            <form
              onSubmit={(event) => {
                event.preventDefault();
                editSelectedModePreset();
              }}
            >
              <div className="melodic-editor-heading">
                <h3>New mode preset</h3>
                <button
                  type="submit"
                  className="snt-subtle-button"
                  disabled={!newModeName.trim() || !onEditModeProject}
                >
                  Edit Preset
                </button>
              </div>
              <section className="snt-schema-group snt-new-mode-form">
                <label htmlFor="snt-new-mode-name">Preset name</label>
                <input
                  id="snt-new-mode-name"
                  type="text"
                  value={newModeName}
                  placeholder="Name your preset"
                  maxLength={64}
                  onChange={(event) =>
                    setNewModeName(event.currentTarget.value)
                  }
                />
              </section>
            </form>
          </aside>
        ) : (
          <aside
            className="melodic-editor snt-melodic-compact snt-mode-context"
            aria-label={`${editingMode.name} mode settings`}
          >
            <div className="melodic-editor-heading">
              <h3>{editingMode.name}</h3>
              <div className="snt-mode-preview-action">
                <button
                  type="button"
                  disabled={!modeEnabled(editingMode)}
                  onClick={() => previewModeSelection(editingMode)}
                  title="Preview Mode"
                >
                  <WorkspaceIcon kind="preview" />
                </button>

                <button
                  type="button"
                  disabled={!onEditModeProject}
                  onClick={editSelectedModePreset}
                  title="Edit Preset"
                >
                  <WorkspaceIcon kind="edit" />
                </button>
                <span className="snt-mode-refresh-host" ref={setRefreshHost} />
              </div>
            </div>
            <SchemaSettings
              key={editingMode.id}
              modeId={editingMode.id}
              refreshHost={refreshHost}
              onlyModeKey={editingMode.setting}
              selectedPad={
                editorMode === "melodic" && activeMode === "melodic"
                  ? activePad
                  : null
              }
            />
            {editorMode === "drums" && (
              <div className="snt-schema-settings">
                <SettingsSection
                  title="Drum samples"
                  description="Load, audition, replace or remove onboard drum samples."
                  collapsible
                >
                  <DrumSampleEditor onSlotsChange={setDrumSlots} />
                  {drumPadMessage && (
                    <p role="status" className="snt-muted">
                      {drumPadMessage}
                    </p>
                  )}
                </SettingsSection>
              </div>
            )}
          </aside>
        )}
      </div>
    </>
  );
}
