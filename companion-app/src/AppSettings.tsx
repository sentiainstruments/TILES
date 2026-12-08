import { useLayoutEffect, useState } from 'react'

export type AppTheme = 'dark' | 'light'
const THEME_KEY = 'sentia.app.theme'

export function useAppTheme() {
  const [theme, setTheme] = useState<AppTheme>(() => {
    try { return localStorage.getItem(THEME_KEY) === 'light' ? 'light' : 'dark' }
    catch { return 'dark' }
  })
  useLayoutEffect(() => {
    document.documentElement.dataset.theme = theme
    try { localStorage.setItem(THEME_KEY, theme) } catch { /* still apply for this session */ }
  }, [theme])
  return { theme, setTheme }
}

export function AppSettings({ theme, onThemeChange }: { theme: AppTheme; onThemeChange: (theme: AppTheme) => void }) {
  const dark = theme === 'dark'
  return <section className="snt-app-settings" aria-labelledby="snt-app-settings-title">
    <header>
      <h1 id="snt-app-settings-title">App Settings</h1>
      <p>Personalize your companion app.</p>
    </header>
    <section className="snt-panel snt-app-settings-panel" aria-labelledby="snt-appearance-title">
      <h2 id="snt-appearance-title">Appearance</h2>
      <div className="snt-app-settings-row">
        <div><h3>Dark mode</h3><p>Switch between the dark and light Sentia themes.</p></div>
        <button type="button" className={`snt-toggle ${dark ? 'active' : ''}`} role="switch"
          aria-label="Dark mode" aria-checked={dark} onClick={() => onThemeChange(dark ? 'light' : 'dark')}>
          <span className="snt-toggle-track" aria-hidden="true"><span /></span>
          <span aria-hidden="true">{dark ? 'On' : 'Off'}</span>
        </button>
      </div>
      <p className="snt-app-settings-note">Saved on this computer. Does not change the connected TILES or its LED colors.</p>
    </section>
  </section>
}
