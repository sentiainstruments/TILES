import type { SoundSelection } from './synth/soundMenu'
import { TilesVisualizer } from './TilesVisualizer'
import { CustomScales } from './CustomScales'
import { GlobalDeviceSettings } from './GlobalDeviceSettings'
import type { ModeProjectTarget } from './modeNavigation'
import { SettingsSection } from './controls/SettingsSection'
import './DeviceSettingsPage.css'

type Props = {
  connected: boolean
  audioControlsHost: HTMLDivElement | null
  onDeviceMidiPreviewChange: (enabled: boolean) => void
  onDeviceMidiPortChange: (portId: string) => void
  livePreviewActive: boolean
  connectionMessage?: string
  onReconnect: () => void
  onEditSound: (selection: SoundSelection) => void
  onEditModeProject: (target: ModeProjectTarget) => void
}

export function DeviceSettingsPage({ connected, connectionMessage, onEditSound, onEditModeProject, audioControlsHost, onDeviceMidiPreviewChange, onDeviceMidiPortChange, livePreviewActive }: Props) {
  return <section className="device-settings-page">

    {!connected && connectionMessage &&
      <p className="snt-connection-note">{connectionMessage}</p>}
    <div className="snt-device-grid">
      <div className="snt-device-left">
          <TilesVisualizer audioControlsHost={audioControlsHost} onDeviceMidiPreviewChange={onDeviceMidiPreviewChange} onDeviceMidiPortChange={onDeviceMidiPortChange} livePreviewActive={livePreviewActive} connected={connected} onEditSound={onEditSound} onEditModeProject={onEditModeProject}/>
        <SettingsSection className="snt-scales-details snt-scales-switch-section" title="Custom scales"
          description="Edit the instrument's custom scale slots." collapsible>
          {connected ? <CustomScales /> : <p className="snt-muted">Connect TILES to edit custom scale slots.</p>}
        </SettingsSection>
      </div>
      <aside className="snt-panel snt-global-panel">
        <GlobalDeviceSettings connected={connected} />
      </aside>
    </div>
  </section>
}
