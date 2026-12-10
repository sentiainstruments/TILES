import { useModeOrder, changeModeOrder } from "./hardwareModeOrder";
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
function modeName(key: string) {
  return key.slice('modes.'.length).replace(/[_-]/g, ' ').replace(/\b\w/g, c => c.toUpperCase())
}
export function ModeLibrary({ settings, values, busy, onUpdate }: Props) {
  const [search,] = useState('')
  const [dragging, setDragging] = useState<string | null>(null)
  const [dropTarget, setDropTarget] = useState(false)
  const [pending, setPending] = useState<string | null>(null)
  const [error, setError] = useState('')
  const lock = useRef(false)
  const order = useModeOrder()
  const installed = (key: string) => order ? order.includes(key.slice(6)) : values[key] === '1'
  const availableMode = (key: string) => order ? !installed(key) : values[key] === '0'
  const modes = settings.filter(s => s.type === 'bool' && s.key.startsWith('modes.') && s.key !== 'modes.melodic' && (!order || s.key !== 'modes.song'))
  if (order && !modes.some(s => s.key === 'modes.deck')) modes.push({key:'modes.deck',type:'bool'})
  // const installed = modes.filter(s => values[s.key] === '1').length
  const filtered = modes.filter(s => modeName(s.key).toLowerCase().includes(search.trim().toLowerCase()))
  const disabled = busy || pending !== null

  async function change(key: string, add: boolean) {
    if (disabled || lock.current || !modes.some(s => s.key === key)) return
    const current = order ? (installed(key) ? '1' : '0') : values[key]
    const next = add ? '1' : '0'
    if ((current !== '0' && current !== '1') || current === next) return
    lock.current = true
    setPending(key)
    setError('')
    try { if (order) await changeModeOrder(key.slice(6), add); else await onUpdate(key, next) }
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
    if (disabled || !availableMode(key)) { event.preventDefault(); return }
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
        <div className="snt-library-name"><span>Melodic</span></div>
        <span className="snt-library-fixed-label">Fixed</span></div>}
      {filtered.map(setting => {
        const name = modeName(setting.key)
        const onDevice = installed(setting.key)
        const available = availableMode(setting.key)
        return <div key={setting.key} className={`snt-library-tile${dragging === setting.key ? ' is-dragging' : ''}${onDevice ? ' is-installed' : ''}`}
          draggable={!disabled && available} onDragStart={event => dragStart(event, setting.key)} onDragEnd={clearDrag}>
          
          
          <button type="button" className="snt-library-name" onClick={() => openModeEditor(setting.key)} title={`Open ${name} editor`}>
            <span>{name}</span>
          </button>
          <button type="button" className="snt-library-action" disabled={disabled || (!onDevice && !available)}
            aria-label={`${onDevice ? 'Remove' : 'Add'} ${name} ${onDevice ? 'from' : 'to'} TILES`}
            onClick={() => { if (!onDevice) showMenu(); void change(setting.key, !onDevice) }}>
            {pending === setting.key ? 'Saving…' : onDevice ? 'Remove' : 'Add'}
          </button>
        </div>
      })}
      {!filtered.length && search.trim() && !'melodic'.includes(search.trim().toLowerCase()) && <div className="snt-library-empty">No matching modes.</div>}
    </div>
    {error && <p role="alert" className="snt-error">{error}</p>}
  </div>
}
