import { useState } from 'react';
import { useLayoutEffect } from "react";

export type AppTheme = "dark" | "light";
const THEME_KEY = "sentia.app.theme";

export function useAppTheme() {
  // sentia-working-theme-state-v1
  const [theme, setTheme] = useState<AppTheme>(() => {
    try {
      return localStorage.getItem(THEME_KEY) === "light" ? "light" : "dark";
    } catch {
      return "dark";
    }
  });
  useLayoutEffect(() => {
    document.documentElement.dataset.theme = theme;
    try {
      localStorage.setItem(THEME_KEY, theme);
    } catch {
      // Theme remains usable for this session if storage is unavailable.
    }
  }, [theme]);
  return { theme, setTheme };
}

export function AppSettings(_props: {
  theme: AppTheme;
  onThemeChange: (theme: AppTheme) => void;
}) {
  return (
    <section
      className="snt-app-settings"
      aria-labelledby="snt-app-settings-title"
    >
      <header>
        <h1 id="snt-app-settings-title">App Settings</h1>
      </header>
      <section
        className="snt-panel snt-app-settings-panel"
        aria-labelledby="snt-appearance-title"
      >
        <h2 id="snt-appearance-title">Appearance</h2>
      </section>
    </section>
  );
}
