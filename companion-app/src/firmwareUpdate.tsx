import { useEffect, useRef, useState } from "react";
import type { FirmwareFile, FirmwareStatus } from "./firmwareProtocol";
import "./FirmwareUpdate.css";

type Props = {
  connected: boolean;
  simulated: boolean;
  firmware: string;
  unit: string;
  onClose: () => void;
  onBegin: () => void;
  onFinished: (refresh: boolean) => void;
};

const phases = ["checking", "bootloader", "flashing", "reconnecting"] as const;
const labels = [
  "Preflight checks",
  "Enter BOOTSEL",
  "Write and verify",
  "Reconnect",
];

export function FirmwareUpdate({
  connected,
  simulated,
  firmware,
  unit,
  onClose,
  onBegin,
  onFinished,
}: Props) {
  const dialog = useRef<HTMLDialogElement>(null);
  const lock = useRef(false);
  const rebootStarted = useRef(false);
  const [file, setFile] = useState<FirmwareFile | null>(null);
  const [busy, setBusy] = useState(false);
  const [choosing, setChoosing] = useState(false);
  const [status, setStatus] = useState<FirmwareStatus | null>(null);
  const [error, setError] = useState("");
  const [result, setResult] = useState("");
  const [warning, setWarning] = useState("");
  const [ack, setAck] = useState(false);
  useEffect(() => {
    const el = dialog.current;
    el?.showModal();
    const unsubscribe = window.tiles.firmware.onStatus((next) => {
      if (next.phase !== "checking") rebootStarted.current = true;
      setStatus(next);
    });
    return () => {
      unsubscribe();
      el?.close();
    };
  }, []);

  async function choose() {
    setChoosing(true);
    setFile(null);
    setAck(false);
    setError("");
    setResult("");
    setWarning("");
    setStatus(null);
    try {
      setFile(await window.tiles.firmware.choose());
    } catch (e) {
      setError(String(e));
    } finally {
      setChoosing(false);
    }
  }

  async function install() {
    if (lock.current || !file || !connected || simulated || !ack) return;
    lock.current = true;
    rebootStarted.current = false;
    setBusy(true);
    setError("");
    setResult("");
    setWarning("");
    setStatus({ phase: "checking", message: "Starting firmware preflight…" });
    onBegin();
    try {
      const installed = await window.tiles.firmware.install();
      if (installed.outcome === "cancelled") {
        setStatus(null);
        return;
      }
      rebootStarted.current = true;
      setResult(
        installed.firmware
          ? `Flash verified. Running firmware: ${installed.firmware}`
          : "Flash verified by picotool.",
      );
      setWarning(installed.warning ?? "");
      setFile(null);
      setAck(false);
    } catch (e) {
      setError(String(e));
      setAck(false);
    } finally {
      lock.current = false;
      setBusy(false);
      onFinished(rebootStarted.current);
    }
  }

  return (
    <dialog
      ref={dialog}
      className="snt-firmware-dialog"
      aria-labelledby="snt-firmware-title"
      onCancel={(e) => {
        e.preventDefault();
        if (!lock.current && !choosing) onClose();
      }}
    >
      <header className="snt-firmware-header">
        <div>
          <h2 id="snt-firmware-title">Firmware Update</h2>
        </div>
        <button
          type="button"
          title="Close firmware update"
          aria-label="Close firmware update"
          disabled={busy || choosing}
          onClick={onClose}
        >
          ×
        </button>
      </header>
      <section className="snt-firmware-card">
        <h3>Connected instrument</h3>
        <p>
          {simulated
            ? "Simulator — flashing unavailable"
            : connected
              ? "Physical TILES connected"
              : "Connect TILES in normal operating mode"}
        </p>
        <div className="snt-firmware-info">
          <span>
            Firmware <strong>{firmware || "Unknown"}</strong>
          </span>
          <span>
            Unit <strong>{unit || "Unknown"}</strong>
          </span>
        </div>
      </section>
      <section className="snt-firmware-card">
        <h3>Firmware file</h3>
        <button
          type="button"
          disabled={busy || choosing || simulated}
          onClick={() => void choose()}
        >
          {choosing
            ? "Selecting…"
            : file
              ? "Choose another UF2"
              : "Choose .uf2 file"}
        </button>
        {file && (
          <>
            <strong>{file.name}</strong>
            <small>
              {(file.bytes / 1024).toFixed(1)} KB · {file.blocks} blocks ·{" "}
              {file.family}
            </small>
          </>
        )}
      </section>
      <section className="snt-firmware-card">
        <h3>Install firmware</h3>

        <label className="snt-firmware-ack">
          <input
            type="checkbox"
            checked={ack}
            disabled={!file || busy}
            onChange={(e) => setAck(e.currentTarget.checked)}
          />{" "}
          I have the correct unit-specific firmware and have backed up important
          data.
        </label>
        <button
          className="snt-firmware-install"
          type="button"
          disabled={
            !file || !connected || simulated || busy || choosing || !ack
          }
          onClick={() => void install()}
        >
          {busy ? "Updating…" : "Install Firmware"}
        </button>
        {status && (
          <ol className="snt-firmware-steps" aria-label="Update progress">
            {phases.map((phase, index) => (
              <li
                key={phase}
                data-active={phase === status.phase}
                data-done={
                  index < phases.indexOf(status.phase) ||
                  Boolean(result && !warning)
                }
              >
                {labels[index]}
              </li>
            ))}
          </ol>
        )}
        {busy && status && <p role="status">{status.message}</p>}
        {result && (
          <p role="status" className="snt-firmware-success">
            {result}
          </p>
        )}
        {warning && (
          <p role="status" className="snt-firmware-warning">
            {warning}
          </p>
        )}
        {error && (
          <p role="alert" className="snt-firmware-warning">
            {error}
          </p>
        )}
      </section>
    </dialog>
  );
}
