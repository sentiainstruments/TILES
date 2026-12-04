import { useEffect, useRef, useState } from 'react'
import type { DragEvent } from 'react'
import { openModeEditor } from './modeNavigation'
import './ModeLibrary.css'

export const MODE_DRAG_TYPE = 'application/x-sentia-mode'
export const MODE_BOARD_DRAG_TYPE = 'application/x-sentia-mode-from-board'
export const MODE_INSTALL_EVENT = 'tiles:mode-install-requested'
export const MODE_DRAG_EVENT = 'tiles:mode-library-drag'
export const MODE_MENU_EVENT = 'tiles:mode-library-menu'

type ModeSetting = { key: string; type: string }
type Props = {
  settings: readonly ModeSetting[]
  values: Record<string, string>
  busy: boolean
  onUpdate: (key: string, value: '0' | '1') => Promise<void>
}
const colors: Record<string, string> = {
  melodic: '#ff00ff', duet: '#ff598c', sequencer: '#ff2200', drums: '#f48a15',
  song: '#ffac18', prism: '#487bff', bass: '#ac81ed', ableton: '#00bfa2',
  volca: '#43c4ec', bounce: '#b9ee43', cradle: '#a3b4ce', sand: '#e0ad5b',
  ripples: '#266ae8', orbits: '#6856c9',
}
function modeName(key: string) {
  return key.slice('modes.'.length).replace(/[_-]/g, ' ').replace(/\b\w/g, c => c.toUpperCase())
}
function ModeGlyph({ modeKey }: { modeKey: string }) {
  const color = colors[modeKey.slice('modes.'.length)] ?? '#ad83ed'
  return <svg className="snt-library-glyph" viewBox="0 0 30 26" aria-hidden="true">
    {Array.from({ length: 12 }, (_, i) => <rect key={i} x={3 + (i % 4) * 6}
      y={4 + Math.floor(i / 4) * 6} width="4.5" height="4.5" rx="1"
      fill={color} opacity={i % 4 === 0 ? .42 : .95} />)}
  </svg>
}
export function ModeLibrary({ settings, values, busy, onUpdate }: Props) {
  const [search, setSearch] = useState('')
  const [dragging, setDragging] = useState<string | null>(null)
  const [dropTarget, setDropTarget] = useState(false)
  const [pending, setPending] = useState<string | null>(null)
  const [error, setError] = useState('')
  const lock = useRef(false)
  const modes = settings.filter(s => s.type === 'bool' && s.key.startsWith('modes.') && s.key !== 'modes.melodic')
  const installed = modes.filter(s => values[s.key] === '1').length
  const filtered = modes.filter(s => modeName(s.key).toLowerCase().includes(search.trim().toLowerCase()))
  const disabled = busy || pending !== null

  async function change(key: string, add: boolean) {
    if (disabled || lock.current || !modes.some(s => s.key === key)) return
    const current = values[key]
    const next = add ? '1' : '0'
    if ((current !== '0' && current !== '1') || current === next) return
    lock.current = true
    setPending(key)
    setError('')
    try { await onUpdate(key, next) }
    catch (reason) { setError(String(reason)) }
    finally { lock.current = false; setPending(null) }
  }
  useEffect(() => {
    function install(event: Event) {
      const key = (event as CustomEvent<string>).detail
      if (typeof key === 'string') void change(key, true)
    }
    window.addEventListener(MODE_INSTALL_EVENT, install)
    return () => window.removeEventListener(MODE_INSTALL_EVENT, install)
  })
  function showMenu() { window.dispatchEvent(new Event(MODE_MENU_EVENT)) }
  function dragStart(event: DragEvent, key: string) {
    if (disabled || values[key] !== '0') { event.preventDefault(); return }
    event.dataTransfer.setData(MODE_DRAG_TYPE, key)
    event.dataTransfer.effectAllowed = 'copy'
    setDragging(key)
    window.dispatchEvent(new CustomEvent(MODE_DRAG_EVENT, { detail: key }))
  }
  function clearDrag() {
    setDragging(null); setDropTarget(false)
    window.dispatchEvent(new CustomEvent(MODE_DRAG_EVENT, { detail: null }))
  }
  return <div className={`snt-mode-library snt-library-zone${dropTarget ? ' is-drop-target' : ''}`} aria-busy={disabled}
    onDragOver={event => {
      if (disabled || !event.dataTransfer.types.includes(MODE_BOARD_DRAG_TYPE)) return
      event.preventDefault(); event.dataTransfer.dropEffect = 'move'; setDropTarget(true)
    }}
    onDragLeave={event => {
      if (!(event.relatedTarget instanceof Node) || !event.currentTarget.contains(event.relatedTarget)) setDropTarget(false)
    }}
    onDrop={event => {
      if (disabled || !event.dataTransfer.types.includes(MODE_BOARD_DRAG_TYPE)) return
      event.preventDefault()
      const key = event.dataTransfer.getData(MODE_BOARD_DRAG_TYPE)
      clearDrag(); void change(key, false)
    }}>


    <div className="snt-library-scroll">
      {(!search.trim() || 'melodic'.includes(search.trim().toLowerCase())) && <div className="snt-library-tile snt-library-fixed">
        <ModeGlyph modeKey="modes.melodic" /><div className="snt-library-name"><span>Melodic</span><small>Base mode · On TILES</small></div>
        <span className="snt-library-fixed-label">Fixed</span></div>}
      {filtered.map(setting => {
        const name = modeName(setting.key)
        const onDevice = values[setting.key] === '1'
        const available = values[setting.key] === '0'
        return <div key={setting.key} className={`snt-library-tile${dragging === setting.key ? ' is-dragging' : ''}${onDevice ? ' is-installed' : ''}`}
          draggable={!disabled && available} onDragStart={event => dragStart(event, setting.key)} onDragEnd={clearDrag}>
          <span className="snt-library-grip" aria-hidden="true">{onDevice ? '✓' : '⠿'}</span>
          <ModeGlyph modeKey={setting.key} />
          <button type="button" className="snt-library-name" onClick={() => openModeEditor(setting.key)} title={`Open ${name} editor`}>
            <span>{name}</span><small>{onDevice ? 'On TILES' : available ? 'Factory mode · Available' : 'State unavailable'}</small>
          </button>
          <button type="button" className="snt-library-action" disabled={disabled || (!onDevice && !available)}
            aria-label={`${onDevice ? 'Remove' : 'Add'} ${name} ${onDevice ? 'from' : 'to'} TILES`}
            onClick={() => { if (!onDevice) showMenu(); void change(setting.key, !onDevice) }}>
            {pending === setting.key ? '…' : onDevice ? '×' : '+'}
          </button>
        </div>
      })}
      {!filtered.length && search.trim() && !'melodic'.includes(search.trim().toLowerCase()) && <div className="snt-library-empty">No matching modes.</div>}
    </div>
    {error && <p role="alert" className="snt-error">{error}</p>}
  </div>
}
