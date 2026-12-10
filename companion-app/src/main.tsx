import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import './index.css'
import App from './App.tsx'

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <App />
  </StrictMode>,
)

import './SentiaTheme.css'

import './AmbientNavigation.css'


// Sentia shared look, loaded after the legacy skin so workspace overrides win.
import '@fontsource/exo-2/300.css'
import '@fontsource/exo-2/600.css'
import '@fontsource/sora/300.css'
import '@fontsource/sora/400.css'
import '@fontsource/sora/500.css'
import '../../shared/look/look.css'
import './synth/SentiaLook.css'

import './SentiaConsole.css'

// PR #32: one console backdrop for every workspace.
document.getElementById('root')?.classList.add('tl-page', 'sentia-console')

import './AppAppearance.css' // sentia-shared-settings-panels-v1
