import { WorkspaceIcon } from './WorkspaceIcon'
import type { ModeProjectTarget } from './modeNavigation'
import { ModeProjectTargetPanel } from './ModeProjectTargetPanel'
import { hasUnsavedDraft, selectSlot } from './synth/soundMenu'
import type { SoundSelection } from './synth/soundMenu'
import { SynthWorkspace } from './synth/SynthWorkspace'
import { useCallback, useEffect, useRef, useState } from 'react'
import { ProjectWorkspace } from './project/ProjectWorkspace'
import { DeviceSettingsPage } from './DeviceSettingsPage'
import { FirmwareUpdate } from './firmwareUpdate'
import { AppSettings, useAppTheme } from './AppSettings'
import './App.css'

const TILES_IDS = [
  [0x1209, 0x0001],
  [0x2e8a, 0x100a],
]

function App() {
  const { theme, setTheme } = useAppTheme()
  const [connected, setConnected] = useState(false)
  const [error, setError] = useState('')
  const [simFirmware, setSimFirmware] = useState<string | null>(null)
  const [page, setPage] = useState<'workspace' | 'device' | 'synth' | 'settings'>('workspace')
  const connecting = useRef(false)
  const updating = useRef(false)
  const [firmwareOpen, setFirmwareOpen] = useState(false)
  const [firmwareVersion, setFirmwareVersion] = useState('')
  const [firmwareUnit, setFirmwareUnit] = useState('')
  const [deviceEpoch, setDeviceEpoch] = useState(0)
  const [audioControlsHost, setAudioControlsHost] = useState<HTMLDivElement | null>(null)
  const [deviceMidiPreview, setDeviceMidiPreview] = useState(false)
  const [deviceMidiPortId, setDeviceMidiPortId] = useState('')

  const [soundSelection, setSoundSelection] = useState<SoundSelection | null>(null)
  function editSound(selection: SoundSelection) {
    if(hasUnsavedDraft() && !window.confirm('Replace the unsaved Synth Workspace draft?'))return
    if(!selection.isNew && !selection.hardware)selectSlot(selection.track,selection.slot)
    setSoundSelection(selection)
    setPage('synth')
  }
  const [modeProjectTarget, setModeProjectTarget] = useState<ModeProjectTarget | null>(null)
  function editModeProject(target: ModeProjectTarget) {
    setModeProjectTarget(target)
    setPage('workspace')
  }


  const connect = useCallback(async () => {
  if (connecting.current || updating.current) return

  connecting.current = true

  try {
    setError('')
    setConnected(false)

    const devices = await window.tiles.usb.list()

    const tiles = devices.find(device =>
      TILES_IDS.some(([vid, pid]) =>
        device.vendorId === vid &&
        device.productId === pid
      )
    )

    if (!tiles) {
      throw new Error(
        'SENTIA TILES not found. You can still edit projects offline.'
      )
    }

    await window.tiles.usb.connect(
      tiles.vendorId,
      tiles.productId
    )

    const info = await window.tiles.usb.command('INFO', true)

    const infoError = info.find(line => line.startsWith('ERR '))
    if (infoError) throw new Error(infoError)

    const firmware =
      info.find(line => line.startsWith('firmware='))?.slice(9)
      ?? 'unknown'

    setFirmwareVersion(firmware)
    setFirmwareUnit(info.find(line => line.startsWith('unit='))?.slice(5) ?? '')
    console.log('TILES firmware:', firmware)

    setSimFirmware(
      info.includes('simulator=1') ? firmware : null
    )

    setConnected(true)
  } catch (reason) {
    setConnected(false)
    setSimFirmware(null)
    setFirmwareVersion('')
    setFirmwareUnit('')
    setError(
      reason instanceof Error
        ? reason.message
        : String(reason)
    )
  } finally {
    connecting.current = false
  }
}, [])

  async function changeSimFirmware(next: string) {
    try {
      setError('')
      const [reply] = await window.tiles.usb.command(`SIM VERSION ${next}`)
      if (reply !== 'OK') throw new Error(reply)
      setSimFirmware(next)
    } catch (reason) {
      setError(String(reason))
    }
  }

  useEffect(() => {
    void connect()
  }, [connect])

  useEffect(() => {
    if (simFirmware !== null) return
    return window.tiles.usb.onChanged(devices => {
      if (updating.current) return
      const present = devices.some(device => TILES_IDS.some(([vid, pid]) =>
        device.vendorId === vid && device.productId === pid))
      if (!present) {
        setConnected(false)
        setError('SENTIA TILES disconnected. Preview is available offline.')
      } else if (!connected) {
        void connect()
      }
    })
  }, [connect, connected, simFirmware])

  function firmwareFinished(refresh: boolean) {
    updating.current = false
    // Refresh INFO and the device settings/mirror hooks after reboot, but keep
    // the Project and Synth Workspace drafts mounted.
    if (refresh) setDeviceEpoch(value => value + 1)
    void connect()
  }

  return <main>
    <nav style={{ display: 'flex', gap: 12, padding: '14px 22px',
      borderBottom: '1px solid var(--border)', textAlign: 'left' }} aria-label="Companion app">
      <button type="button" aria-current={page === 'workspace' ? 'page' : undefined}
        onClick={() => setPage('workspace')} title="Project Workspace"><WorkspaceIcon kind="project" /></button>
      <button type="button" aria-current={page === 'device' ? 'page' : undefined}
        onClick={() => setPage('device')} title="Device Settings"><WorkspaceIcon kind="device" /></button>
      <button type="button" aria-current={page === 'synth' ? 'page' : undefined}
        onClick={() => setPage('synth')} title="Synth Workspace"><WorkspaceIcon kind="synth" /></button>
        <div className="nav-device-status">
          <span
            className={`nav-status-dot ${connected ? 'connected' : 'disconnected'}`}
          />
          {connected ? 'Device connected' : 'Device disconnected'}
        </div>
      <span style={{ marginLeft: 'auto', fontSize: 12, alignSelf: 'center' }}>
        {connected && simFirmware && <div className="snt-firmware-selector">
          <label>Simulated firmware{' '}
            <select value={simFirmware} onChange={e => void changeSimFirmware(e.currentTarget.value)}>
              <option value="0.2.0">0.2.0 — legacy</option>
              <option value="0.3.6">0.3.6 — main</option>
            <option value="alpha.6.5">Alpha 6.5 — previous</option>
            <option value="alpha.6.9">Alpha 6.9 — official main</option>
            <option value="board-bringup">Board bring-up — mode settings preview</option>
          </select>
        </label>
      </div>}
      {error && <p role="alert" className="snt-error" style={{ margin: 16 }}>{error}</p>}
    </span>
      <button type="button" title="Firmware Update" aria-label="Firmware Update" onClick={() => setFirmwareOpen(true)}>
        <WorkspaceIcon kind="firmware" />
      </button>
      <div className="snt-nav-audio" ref={setAudioControlsHost} />
      <button type="button" aria-current={page === 'settings' ? 'page' : undefined}
        title="App Settings" aria-label="App Settings" onClick={() => setPage('settings')}>
        <WorkspaceIcon kind="settings" />
      </button>
    </nav>
    {/* Keep the workspace mounted while switching tabs so edits remain staged. */}
    <div style={{ display: page === 'workspace' ? 'block' : 'none' }}>
      {modeProjectTarget && <ModeProjectTargetPanel target={modeProjectTarget} onBack={() => setPage('device')} onClose={() => setModeProjectTarget(null)} />}
      <ProjectWorkspace />
    </div>
    <section style={{ display: page === 'device' ? 'block' : 'none' }}>

      <div key={`${simFirmware ?? 'real-device'}:${deviceEpoch}`}>
        <DeviceSettingsPage connected={connected} connectionMessage={error} audioControlsHost={audioControlsHost} onDeviceMidiPreviewChange={setDeviceMidiPreview}
          onDeviceMidiPortChange={setDeviceMidiPortId} livePreviewActive={page !== 'synth'}
          onReconnect={() => { void connect() }} onEditSound={editSound} onEditModeProject={editModeProject} />
      </div>
    </section>
    <div style={{ display: page === 'synth' ? 'block' : 'none' }}>
      <SynthWorkspace deviceMidiPreview={deviceMidiPreview} deviceMidiPortId={deviceMidiPortId} connected={connected} simulated={simFirmware !== null} active={page === 'synth'} soundSelection={soundSelection} onReturnToDevice={()=>setPage('device')} />
    </div>
    {page === 'settings' && <AppSettings theme={theme} onThemeChange={setTheme} />}
    {firmwareOpen && <FirmwareUpdate connected={connected} simulated={simFirmware !== null}
      firmware={firmwareVersion} unit={firmwareUnit} onClose={() => setFirmwareOpen(false)}
      onBegin={() => { updating.current = true }} onFinished={firmwareFinished} />}
  </main>
}
export default App
