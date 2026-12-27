import { ModeLibrary } from "./ModeLibrary";
import { openModeEditor } from "./modeNavigation";
import { PadColorSettings } from "./controls/PadColorSettings";
import { DeviceControl } from "./controls/DeviceControl";
import { TILT_KEYS, tiltEnds, tiltLabel, tiltRange, tiltValue } from "./controls/tiltRange";
import { SettingsSection, settingGroupHelp } from "./controls/SettingsSection";
import { createPortal } from "react-dom";
import { WorkspaceIcon } from "./WorkspaceIcon";
import "./SchemaSettings.css";
import { useCallback, useEffect, useState } from "react";

type SettingType = "bool" | "enum" | "int" | "uint" | "float" | "color";
type Setting = {
  id: number;
  key: string;
  type: SettingType;
  defaultValue: string;
  persist: boolean;
  min?: number;
  max?: number;
  options?: string[];
};

const TYPES = new Set<SettingType>([
  "bool",
  "enum",
  "int",
  "uint",
  "float",
  "color",
]);

function assertNoError(lines: string[], command: string) {
  const error = lines.find((line) => line.startsWith("ERR "));
  if (error) throw new Error(`${command}: ${error}`);
}

function parseSchema(lines: string[]): Setting[] {
  assertNoError(lines, "SCHEMA");

  const entries: Setting[] = [];

  for (const line of lines) {
    const fields: Record<string, string> = {};

    for (const token of line.trim().split(/\s+/)) {
      const separator = token.indexOf("=");

      if (separator > 0) {
        fields[token.slice(0, separator)] = token.slice(separator + 1);
      }
    }

    const id = Number(fields.id);
    const type = fields.type as SettingType;

    if (
      !fields.key ||
      !fields.id ||
      !Number.isInteger(id) ||
      !TYPES.has(type) ||
      fields.default === undefined
    ) {
      console.warn("Skipping incomplete SCHEMA entry:", line);
      continue;
    }

    const min = fields.min === undefined ? undefined : Number(fields.min);

    const max = fields.max === undefined ? undefined : Number(fields.max);

    if (
      (min !== undefined && !Number.isFinite(min)) ||
      (max !== undefined && !Number.isFinite(max))
    ) {
      console.warn("Skipping invalid SCHEMA range:", line);
      continue;
    }

    if (entries.some((entry) => entry.key === fields.key)) {
      continue;
    }

    entries.push({
      id,
      key: fields.key,
      type,
      defaultValue: fields.default,
      persist: fields.persist !== "0",
      min,
      max,
      options: fields.values?.split("|"),
    });
  }

  return entries;
}

function parseValues(lines: string[]) {
  assertNoError(lines, "LIST");
  const result: Record<string, string> = {};
  for (const line of lines) {
    const separator = line.indexOf("=");
    if (separator > 0)
      result[line.slice(0, separator)] = line.slice(separator + 1);
  }
  return result;
}

function title(text: string) {
  return text.replace(/_/g, " ").replace(/\b\w/g, (char) => char.toUpperCase());
}

export function SchemaSettings({
  onlyModeKey,
  modeId,
  selectedPad,
  refreshHost,
}: {
  onlyModeKey?: string;
  modeId?: string;
  selectedPad?: number | null;
  refreshHost?: HTMLElement | null;
} = {}) {
  const [schema, setSchema] = useState<Setting[]>([]);
  const [values, setValues] = useState<Record<string, string>>({});
  const [loading, setLoading] = useState(true);
  const [busy, setBusy] = useState<string | null>(null);
  const [error, setError] = useState("");

  const refresh = useCallback(async () => {
    setLoading(true);
    setError("");
    try {
      // usb.command is serialized in the main process. These are protocol responses, not a local catalog.
      const schemaLines = await window.tiles.usb.command("SCHEMA", true);
      const listLines = await window.tiles.usb.command("LIST", true);
      const parsed = parseSchema(schemaLines);
      if (!parsed.length)
        throw new Error("The device returned an empty SCHEMA");
      setSchema(parsed);
      setValues(parseValues(listLines));
    } catch (reason) {
      setError(String(reason));
      setSchema([]);
      setValues({});
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void refresh();
  }, [refresh]);

  // Keep this global settings view synchronized when a contextual mode editor
  // changes a setting. The device remains the source of truth.
  useEffect(() => {
    function changed(event: Event) {
      const detail = (event as CustomEvent<{ key: string; value: string }>)
        .detail;
      if (
        detail &&
        typeof detail.key === "string" &&
        typeof detail.value === "string"
      ) {
        setValues((previous) => ({ ...previous, [detail.key]: detail.value }));
      }
    }
    window.addEventListener("tiles:setting-changed", changed);
    return () => window.removeEventListener("tiles:setting-changed", changed);
  }, []);

  const publish = (key: string, value: string) =>
    window.dispatchEvent(
      new CustomEvent("tiles:setting-changed", { detail: { key, value } }),
    );

  async function update(setting: Setting, next: string) {
    setBusy(setting.key);
    setError("");
    try {
      const lines = await window.tiles.usb.command(
        `SET ${setting.key} ${next}`,
      );
      if (lines[0] !== "OK")
        throw new Error(`${setting.key}: ${lines[0] ?? "No reply"}`);
      // Read back, as the instrument owns the authoritative value.
      const returned = await window.tiles.usb.command(`GET ${setting.key}`);
      assertNoError(returned, `GET ${setting.key}`);
      if (returned[0] === undefined)
        throw new Error(`No value returned for ${setting.key}`);
      setValues((previous) => ({ ...previous, [setting.key]: returned[0] }));
      publish(setting.key, returned[0]);
    } catch (reason) {
      setError(String(reason));
    } finally {
      setBusy(null);
    }
  }

  async function reset(setting: Setting) {
    setBusy(setting.key);
    setError("");
    try {
      const lines = await window.tiles.usb.command(`RESET ${setting.key}`);
      if (lines[0] !== "OK")
        throw new Error(`${setting.key}: ${lines[0] ?? "No reply"}`);
      const returned = await window.tiles.usb.command(`GET ${setting.key}`);
      assertNoError(returned, `GET ${setting.key}`);
      if (returned[0] === undefined)
        throw new Error(`No value returned for ${setting.key}`);
      setValues((previous) => ({ ...previous, [setting.key]: returned[0] }));
      publish(setting.key, returned[0]);
    } catch (reason) {
      setError(String(reason));
    } finally {
      setBusy(null);
    }
  }

  const grouped = schema.reduce<Record<string, Setting[]>>(
    (result, setting) => {
      // Mode settings have their own editor; do not mix them into Global Settings.
      if (setting.key.startsWith("mode.")) return result;
      const group = setting.key.split(".")[0];
      (result[group] ??= []).push(setting);
      return result;
    },
    {},
  );

  const contextMode = modeId ?? onlyModeKey?.replace(/^modes\./, "");
  if (contextMode) {
    const prefix = `mode.${contextMode}.`;
    const contextual = schema.filter((setting) =>
      setting.key.startsWith(prefix),
    );
    const byKey = new Map(schema.map((setting) => [setting.key, setting]));
    const enabled = byKey.get(onlyModeKey ?? `modes.${contextMode}`);
    const locked = busy !== null || loading;
    const hasOverrides = contextual.length > 0;
    const modern = schema.some((setting) => setting.key.startsWith("mode."));
    const modeLabel = title(contextMode);
    const find = (keys: string[]) =>
      keys.flatMap((key) => {
        const setting = byKey.get(key);
        return setting ? [setting] : [];
      });
    const label = (setting: Setting) => {
      const key = setting.key.startsWith(prefix)
        ? setting.key.slice(prefix.length)
        : setting.key;
      const names: Record<string, string> = {
        "seq.lock": "Phase lock",
        "midi.clock_lead_ms": "Clock lead (ms)",
        "midi.parts_port": "Parts MIDI port",
        "scale.name": "Scale",
        "scale.key": "Key (0–11)",
        "color.root": "Root",
        "color.third": "Third",
        "color.fifth": "Fifth",
        "color.note": "Other notes",
        "color.accidental": "Accidental",
        "look.play_effect": "Play effect",
        "layout.melodic": "Note layout",
        "features.melodic_harmonics": "Melodic harmonics",
        "expression.aftertouch_sensitivity": "Aftertouch sensitivity",
        "expression.pitch_bend_mode": "Pitch bend mode",
      };
      return names[key] ?? tiltLabel(key) ?? title(key.replace(/\./g, " "));
    };
    const renderControl = (
      setting: Setting,
      disabled = false,
      name = label(setting),
    ) => (
      <div key={setting.key} className="snt-schema-card">
        <DeviceControl
          setting={tiltRange(setting, values[setting.key])}
          ends={tiltEnds(setting)}
          words={(value) => tiltValue(setting.key, value)}
          label={name}
          value={values[setting.key]}
          busy={locked || disabled}
          onUpdate={async (_, next) => {
            await update(setting, next);
          }}
          onReset={() => reset(setting)}
        />
      </div>
    );
    const section = (name: string, description: string, entries: Setting[]) =>
      entries.length > 0 && (
        <SettingsSection
          className="snt-schema-group snt-mode-parameter-group"
          key={name}
          title={name}
          description={description}
          collapsible
        >
          <p className="snt-mode-parameter-note">{description}</p>
          <div className="snt-schema-grid">
            {entries.map((setting) => renderControl(setting))}
          </div>
        </SettingsSection>
      );
    // sentia-mode-accuracy-v2: not all schema-advertised colors are used by every renderer.
    const lightingCapability: Record<
      string,
      { fields: string[]; note?: string }
    > = {
      melodic: {
        fields: [
          "color.root",
          "color.third",
          "color.fifth",
          "color.note",
          "color.accidental",
          "look.play_effect",
        ],
      },
      duet: {
        fields: [
          "color.root",
          "color.third",
          "color.fifth",
          "color.note",
          "color.accidental",
          "look.play_effect",
        ],
      },
      bass: {
        fields: ["look.play_effect"],
      },
      prism: {
        fields: ["color.root", "color.fifth", "color.note"],
      },
      sequencer: {
        fields: ["look.play_effect"],
      },
      drums: {
        fields: ["look.play_effect"],
      },
      bounce: {
        fields: [],
      },
      ripples: {
        fields: [],
      },
      sand: {
        fields: [],
      },
      orbits: {
        fields: [],
      },
      cradle: {
        fields: [],
      },
      deck: {
        fields: [],
      },
    };
    const modeLighting = lightingCapability[contextMode];
    const overrideGroups = [
      {
        id: "scale",
        name: "Scale and key",
        match: (key: string) => key.startsWith("scale."),
      },
      {
        id: "lighting",
        name: "Lighting and effects",
        match: (key: string) =>
          key.startsWith("color.") ||
          key.startsWith("look.") ||
          key.startsWith("lighting."),
      },
      {
        id: "expression",
        name: "Expression and response curves",
        match: (key: string) => key.startsWith("expression."),
      },
    ];
    const remaining = contextual.filter(
      (setting) =>
        !overrideGroups.some((group) =>
          group.match(setting.key.slice(prefix.length)),
        ),
    );
    const timing = ["sequencer", "drums", "volca", "deck"].includes(contextMode)
      ? find(["seq.lock", "midi.clock_lead_ms", "midi.parts_port"])
      : [];
    const melodicGlobal =
      contextMode === "melodic"
        ? find(["layout.melodic", "features.melodic_harmonics"])
        : [];
    const padSettings =
      contextMode === "melodic"
        ? schema.filter(
            (setting) =>
              setting.key === "color.custom_pads" ||
              /^color\.pad\.\d{2}$/.test(setting.key),
          )
        : [];
    const quickPad =
      selectedPad == null
        ? undefined
        : byKey.get(`color.pad.${String(selectedPad).padStart(2, "0")}`);
    const legacyColors =
      contextMode === "melodic" && !hasOverrides
        ? schema.filter((setting) => setting.key.startsWith("color."))
        : padSettings;
    const hardwareOnly: Record<string, string> = {
      sequencer:
        "Pattern notes, lane selection, step length, probability, ratchets, tempo and transport are controlled on the instrument. A production pattern-editing USB API was not found.",
      drums:
        "Drum tune, decay, instrument selection, banks, steps and transport are hardware controls; their production USB editing API was not found. The sample editor below uses the separate SAMPLE protocol.",
      volca:
        "Drum steps and banks are controlled on the instrument. Volca uses its own MIDI channel per drum.",
      prism:
        "Chord voicing, quality and extensions are instrument gestures; no dedicated settings for them were found.",
      ableton:
        "Clip and session navigation use the DAW/MIDI integration; no mode override schema was found in board-bringup.",
      bounce:
        "Gravity and note motion are instrument controls; no dedicated remote physics settings were found.",
      ripples:
        "Ripple physics are controlled by pad gestures; no dedicated remote physics settings were found.",
      sand: "Sand piles and their motion are controlled by pad gestures; no dedicated remote physics settings were found.",
      orbits:
        "Orbital motion is controlled by pad gestures; no dedicated remote physics settings were found.",
      cradle:
        "Cradle motion is controlled by pad gestures; no dedicated remote physics settings were found.",
      deck: "Deck tapes, steps and mixing need a stable production editing API; diagnostic TEST commands are not used here.",
      song: modern
        ? "Song mode was removed in board-bringup. The old enable key may still be registered but is inert."
        : "Song is a legacy mode; dedicated remote controls were not found.",
    };
    return (
      <section
        className="snt-schema-settings snt-mode-parameters"
        aria-label={`${modeLabel} parameters`}
      >
        <div className="snt-mode-parameter-toolbar">
          {refreshHost &&
            createPortal(
              <button
                type="button"
                disabled={locked}
                onClick={() => void refresh()}
                title="Refresh mode settings"
                aria-label="Refresh mode settings"
              >
                <WorkspaceIcon kind="refresh" />
              </button>,
              refreshHost,
            )}
        </div>
        {loading && <p className="snt-muted">Reading mode settings…</p>}
        {error && (
          <p className="snt-error" role="alert">
            {error}
          </p>
        )}
        {!loading && schema.length > 0 && (
          <>
            {hasOverrides &&
              overrideGroups.map((group) => {
                // sentia-hide-unsupported-lighting
                // Keep the full group classification so hidden keys cannot leak into Additional mode parameters.
                if (
                  group.id === "lighting" &&
                  modeLighting?.fields.length === 0
                )
                  return null;

                const toggle = byKey.get(`${prefix}${group.id}.override`);
                const fields = contextual.filter(
                  (setting) =>
                    setting.key !== toggle?.key &&
                    group.match(setting.key.slice(prefix.length)) &&
                    (group.id !== "lighting" ||
                      !modeLighting ||
                      modeLighting.fields.includes(
                        setting.key.slice(prefix.length),
                      )),
                );
                if (
                  group.id === "lighting" &&
                  modeLighting &&
                  fields.length === 0
                ) {
                  return (
                    <SettingsSection
                      className="snt-schema-group snt-mode-parameter-group"
                      key={group.id}
                      title={group.name}
                      description={group.description}
                      collapsible
                    >
                      <p className="snt-mode-parameter-note">
                        {group.description}
                      </p>
                    </SettingsSection>
                  );
                }
                if (!toggle && !fields.length) return null;
                const inherited = !!toggle && values[toggle.key] !== "1";
                return (
                  <SettingsSection
                    className="snt-schema-group snt-mode-parameter-group"
                    key={`${contextMode}:${group.id}`}
                    overrideControl={
                      toggle
                        ? {
                            checked: values[toggle.key] === "1",
                            disabled: locked,
                            unavailable: values[toggle.key] === undefined,
                            onChange: (next) => {
                              void update(toggle, next ? "1" : "0");
                            },
                          }
                        : undefined
                    }
                    title={group.name}
                    description={group.description}
                    collapsible
                  >
                    <p className="snt-mode-parameter-note">
                      {group.description}
                    </p>

                    {!inherited && (
                      <div className="snt-schema-grid">
                        {fields.map((setting) => renderControl(setting))}
                      </div>
                    )}
                  </SettingsSection>
                );
              })}
            {section(
              "Additional mode parameters",
              "Other parameters advertised by this firmware for this mode.",
              remaining,
            )}
            {section(
              "Shared timing and MIDI",
              "Changes here affect the shared clock or routing, not just this mode.",
              timing,
            )}
            {section(
              "Melodic hardware settings (global)",
              "These settings are shared device settings, not per-mode overrides.",
              melodicGlobal,
            )}
            {legacyColors.length > 0 && (
              <SettingsSection
                className="snt-schema-group snt-mode-parameter-group"
                title={
                  hasOverrides
                    ? "Individual pad colors (global)"
                    : "Pad and scale-role colors (global)"
                }
                description="Edit shared colors for melodic pads."
                collapsible
              >
                <p className="snt-mode-parameter-note">
                  Individual pad overrides are global and apply to melodic mode
                  only.
                </p>
                <PadColorSettings
                  settings={legacyColors}
                  values={values}
                  busy={locked}
                  onUpdate={update}
                  renderSetting={(setting) => renderControl(setting)}
                />
                {quickPad && (
                  <div className="snt-schema-grid">
                    {renderControl(quickPad)}
                  </div>
                )}
              </SettingsSection>
            )}
            {contextMode === "melodic" && !hasOverrides && (
              <>
                {section(
                  "Lighting (global)",
                  "Legacy firmware: these edits change global settings.",
                  schema.filter((setting) => setting.key.startsWith("look.")),
                )}
                {section(
                  "Expression (global)",
                  "Legacy firmware: these edits change global settings.",
                  schema.filter((setting) =>
                    setting.key.startsWith("expression."),
                  ),
                )}
              </>
            )}
            {hardwareOnly[contextMode] && (
              <SettingsSection
                className="snt-schema-group snt-mode-parameter-group"
                title="Hardware-only controls"
                description="Controls currently available on the instrument itself."
                collapsible
              >
                <p className="snt-mode-parameter-note">
                  {hardwareOnly[contextMode]}
                </p>
              </SettingsSection>
            )}
          </>
        )}
      </section>
    );
  }

  return (
    <section className="snt-schema-settings">
      {loading && <p className="snt-muted">Reading SCHEMA and LIST…</p>}
      {error && (
        <p className="snt-error" role="alert">
          {error}
        </p>
      )}
      {!loading &&
        Object.entries(grouped)
          .sort(
            ([a], [b]) => Number(b === "modes") - Number(a === "modes"),
          ) /* mode-library-first */
          .map(([group, settings]) => (
            <SettingsSection
              key={group}
              title={title(group)}
              description={settingGroupHelp(group)}
              headingLevel={3}
            
          modesPopup={group === "modes" /* sentia-global-modes-popup-v1 */}>
              {group === "modes" ? (
                <ModeLibrary
                  settings={settings}
                  values={values}
                  busy={busy !== null || loading}
                  onUpdate={async (key, value) => {
                    const setting = settings.find(
                      (item) => item.key === key && item.type === "bool",
                    );
                    if (setting) await update(setting, value);
                  }}
                />
              ) : group === "color" ? (
                <PadColorSettings
                  settings={settings}
                  values={values}
                  onUpdate={update}
                  busy={busy !== null || loading}
                  renderSetting={(setting) => (
                    <div
                      key={setting.key}
                      className={`snt-schema-card ${["int", "uint", "float"].includes(setting.type) ? "numeric" : ""}`}
                    >
                      <DeviceControl
                        onLabelClick={
                          setting.type === "bool" &&
                          setting.key.startsWith("modes.")
                            ? () => openModeEditor(setting.key)
                            : undefined
                        }
                        setting={setting}
                        label={title(
                          setting.key.split(".").slice(1).join(" ") ||
                            setting.key,
                        )}
                        value={values[setting.key]}
                        busy={busy !== null || loading}
                        onUpdate={async (_, next) => {
                          await update(setting, next);
                        }}
                        onReset={() => reset(setting)}
                      />
                    </div>
                  )}
                />
              ) : (
                <div
                  className={`snt-schema-grid ${group === "modes" ? "snt-modes-grid" : ""}`}
                >
                  {[
                    ...TILT_KEYS.flatMap((key) =>
                      settings.filter((setting) => setting.key === key),
                    ),
                    ...settings.filter(
                      (setting) => !TILT_KEYS.includes(setting.key),
                    ),
                  ].map((setting) => (
                    <div
                      key={setting.key}
                      className={`snt-schema-card ${["int", "uint", "float"].includes(setting.type) ? "numeric" : ""}`}
                    >
                      <DeviceControl
                        onLabelClick={
                          setting.type === "bool" &&
                          setting.key.startsWith("modes.")
                            ? () => openModeEditor(setting.key)
                            : undefined
                        }
                        setting={tiltRange(setting, values[setting.key])}
                        ends={tiltEnds(setting)}
                        words={(value) => tiltValue(setting.key, value)}
                        label={
                          tiltLabel(setting.key) ??
                          title(
                            setting.key.split(".").slice(1).join(" ") ||
                              setting.key,
                          )
                        }
                        value={values[setting.key]}
                        busy={busy !== null || loading}
                        onUpdate={async (_, next) => {
                          await update(setting, next);
                        }}
                        onReset={() => reset(setting)}
                      />
                    </div>
                  ))}
                </div>
              )}
            </SettingsSection>
          ))}
    </section>
  );
}
