// sentia-shared-settings-panels-v1
// sentia-app-settings-menu-v1
import { useEffect, useId, useLayoutEffect, useRef, useState } from "react";
import { createPortal } from "react-dom";
import type { AppTheme } from "./AppSettings";
import { WorkspaceIcon } from "./WorkspaceIcon";
import { FloatingPanel } from "./controls/FloatingPanel";
import "./AppSettingsMenu.css";

export function AppSettingsMenu({
  theme,
  onThemeChange,
  onFirmwareOpen,
}: {
  theme: AppTheme;
  onThemeChange: (theme: AppTheme) => void;
  onFirmwareOpen: () => void;
}) {
  const [open, setOpen] = useState(false);
  const [appearanceOpen, setAppearanceOpen] = useState(false);
  const trigger = useRef<HTMLButtonElement>(null);
  const popup = useRef<HTMLDivElement>(null);
  const menuId = useId();
  const dark = theme === "dark";

  useLayoutEffect(() => {
    if (!open) return;
    const position = () => {
      const button = trigger.current;
      const panel = popup.current;
      if (!button || !panel) return;
      const rect = button.getBoundingClientRect();
      const width = Math.min(250, Math.max(0, window.innerWidth - 16));
      panel.style.width = `${width}px`;
      panel.style.left = `${Math.max(8, Math.min(rect.right - width, window.innerWidth - width - 8))}px`;
      panel.style.top = `${rect.bottom + 6}px`;
      panel.style.maxHeight = `${Math.max(0, window.innerHeight - rect.bottom - 14)}px`;
    };
    position();
    popup.current
      ?.querySelector<HTMLButtonElement>("button")
      ?.focus({ preventScroll: true });
    window.addEventListener("resize", position);
    window.addEventListener("scroll", position, true);
    return () => {
      window.removeEventListener("resize", position);
      window.removeEventListener("scroll", position, true);
    };
  }, [open]);

  useEffect(() => {
    if (!open) return;
    const outside = (event: PointerEvent) => {
      const target = event.target;
      if (
        target instanceof Node &&
        !trigger.current?.contains(target) &&
        !popup.current?.contains(target)
      )
        setOpen(false);
    };
    const escape = (event: KeyboardEvent) => {
      if (event.key !== "Escape" || event.defaultPrevented) return;
      event.preventDefault();
      setOpen(false);
      trigger.current?.focus({ preventScroll: true });
    };
    document.addEventListener("pointerdown", outside, true);
    document.addEventListener("keydown", escape);
    return () => {
      document.removeEventListener("pointerdown", outside, true);
      document.removeEventListener("keydown", escape);
    };
  }, [open]);

  function choose(action: () => void) {
    setOpen(false);
    trigger.current?.focus({ preventScroll: true });
    action();
  }

  return (
    <>
      <button
        ref={trigger}
        id="snt-app-settings-trigger"
        type="button"
        className="snt-app-menu-trigger"
        title="App Settings"
        aria-label="App Settings"
        aria-expanded={open}
        aria-controls={open ? menuId : undefined}
        onClick={() => setOpen((previous) => !previous)}
      >
        <WorkspaceIcon kind="settings" />
      </button>
      {open &&
        createPortal(
          <div
            ref={popup}
            id={menuId}
            className="snt-app-menu-popup"
            role="group"
            aria-label="App Settings tools"
            onKeyDown={(event) => {
              if (!["ArrowDown", "ArrowUp", "Home", "End"].includes(event.key))
                return;
              const buttons = Array.from(
                event.currentTarget.querySelectorAll<HTMLButtonElement>(
                  "button",
                ),
              );
              if (!buttons.length) return;
              const index = buttons.indexOf(
                document.activeElement as HTMLButtonElement,
              );
              const next =
                event.key === "Home"
                  ? 0
                  : event.key === "End"
                    ? buttons.length - 1
                    : (index +
                        (event.key === "ArrowDown" ? 1 : -1) +
                        buttons.length) %
                      buttons.length;
              event.preventDefault();
              buttons[next]?.focus();
            }}
          >
            <button
              type="button"
              onClick={() => choose(() => setAppearanceOpen(true))}
            >
              <svg
                width="19"
                height="19"
                viewBox="0 0 24 24"
                fill="none"
                stroke="currentColor"
                strokeWidth="1.6"
                aria-hidden="true"
              >
                <circle cx="12" cy="12" r="4" />
                <path
                  strokeLinecap="round"
                  d="M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.5 1.5m11 11L19 19M19 5l-1.5 1.5m-11 11L5 19"
                />
              </svg>
              <span>Appearance</span>
            </button>
            <button
              type="button"
              onClick={() =>
                choose(() =>
                  window.dispatchEvent(new Event("tiles:open-audio-monitor")),
                )
              }
            >
              <svg
                width="19"
                height="19"
                viewBox="0 0 24 24"
                fill="none"
                stroke="currentColor"
                strokeWidth="1.6"
                strokeLinecap="round"
                strokeLinejoin="round"
                aria-hidden="true"
              >
                <path d="M3 14v-2a9 9 0 0 1 18 0v2M3 14h3a2 2 0 0 1 2 2v3H6a3 3 0 0 1-3-3v-2Zm18 0h-3a2 2 0 0 0-2 2v3h2a3 3 0 0 0 3-3v-2Z" />
              </svg>
              <span>Audio &amp; monitoring</span>
            </button>
            <button type="button" onClick={() => choose(onFirmwareOpen)}>
              <WorkspaceIcon kind="firmware" />
              <span>Firmware update</span>
            </button>
          </div>,
          document.body,
        )}
      {appearanceOpen && (
        <FloatingPanel
          title="Appearance"
          onClose={() => setAppearanceOpen(false)}
        >
          <div className="snt-appearance-floating">
            <div className="snt-appearance-floating-row">
              <span>Dark mode</span>
              <button
                type="button"
                className={`snt-toggle ${dark ? "active" : ""}`}
                role="switch"
                aria-label="Dark mode"
                aria-checked={dark}
                onClick={() =>
                  onThemeChange(theme === "dark" ? "light" : "dark")
                }
              >
                <span className="snt-toggle-track" aria-hidden="true">
                  <span />
                </span>
                <span aria-hidden="true">{dark ? "On" : "Off"}</span>
              </button>
            </div>
          </div>
        </FloatingPanel>
      )}
    </>
  );
}
