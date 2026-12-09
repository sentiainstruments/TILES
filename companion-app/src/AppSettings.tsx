import { useLayoutEffect } from 'react'

export type AppTheme = 'dark' | 'light'
const THEME_KEY = 'sentia.app.theme'

export function useAppTheme() {
  useLayoutEffect(() => {
    document.documentElement.dataset.theme = 'dark'
    try { localStorage.setItem(THEME_KEY, 'dark') } catch { /* storage optional */ }
  }, [])
  return { theme: 'dark' as AppTheme, setTheme: (_theme: AppTheme) => {} }
}

export function AppSettings(_props: { theme: AppTheme; onThemeChange: (theme: AppTheme) => void }) {
  return <section className="snt-app-settings" aria-labelledby="snt-app-settings-title">
    <header>
      <h1 id="snt-app-settings-title">App Settings</h1>
    </header>
    <section className="snt-panel snt-app-settings-panel" aria-labelledby="snt-appearance-title">
      <h2 id="snt-appearance-title">Appearance</h2>
      <div className="snt-app-settings-row">
        <div><h3>Sentia console</h3><p>The shared Sentia appearance is used across all workspaces.</p></div>
      </div>
      <p className="snt-app-settings-note">Does not change the connected TILES or its LED colors.</p>
    </section>
  </section>
}
