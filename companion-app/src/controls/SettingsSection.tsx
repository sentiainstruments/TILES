import { useRef as useModesRef, useEffect as useModesEffect, useLayoutEffect as useModesLayoutEffect } from 'react'
import { useId, useState } from 'react'
import type { ReactNode } from 'react'
import './SettingsSection.css'

export function InfoIcon({ label, description }: { label: string; description: string }) {
  const id = useId()
  const [open, setOpen] = useState(false)
  return <span className="snt-info-wrap">
    <button type="button" className="snt-info-icon" aria-label={`About ${label}`}
      aria-expanded={open} aria-controls={id} title={`About ${label}`}
      onClick={() => setOpen(previous => !previous)}
      onKeyDown={event => { if (event.key === 'Escape') setOpen(false) }}>
      <svg width="15" height="15" viewBox="0 0 20 20" fill="none" aria-hidden="true">
        <circle cx="10" cy="10" r="8" stroke="currentColor" strokeWidth="1.4" />
        <path d="M10 9v5" stroke="currentColor" strokeWidth="1.5" strokeLinecap="round" />
        <circle cx="10" cy="6" r=".9" fill="currentColor" />
      </svg>
    </button>
    <span id={id} className="snt-info-content" hidden={!open} role="note">{description}</span>
  </span>
}

type Props = {
  modesPopup?: boolean
  title: string
  description: string
  children: ReactNode
  collapsible?: boolean
  defaultOpen?: boolean
  className?: string
  headingLevel?: 3 | 4
}

// Override sections may use the same switch for the device setting and disclosure.
type SectionOverride = {
  checked: boolean
  disabled?: boolean
  unavailable?: boolean
  onChange: (next: boolean) => void
}
// sentia-global-modes-popup-v1: only the Global Settings Modes group uses this.
// Keep children mounted when closed so the library's event listeners survive.
function ModesMenuSection({ title, description, children, className, headingLevel }: {
  title: string; description: string; children: ReactNode; className: string; headingLevel: 3 | 4
}) {
  const [menuOpen, setMenuOpen] = useState(false)
  const anchor = useModesRef<HTMLButtonElement>(null)
  const section = useModesRef<HTMLElement>(null)
  const panel = useModesRef<HTMLDivElement>(null)
  const menuId = useId()
  const Heading = headingLevel === 3 ? 'h3' : 'h4'

  useModesLayoutEffect(() => {
    const popup = panel.current
    const button = anchor.current
    if (!popup || !button) return
    // Chromium's non-modal top layer avoids clipping by the scrolling settings panel.
    // Fixed positioning remains available as a fallback on older Electron versions.
    const native = typeof popup.showPopover === 'function' && typeof popup.hidePopover === 'function'
    if (native) popup.setAttribute('popover', 'manual')
    if (!menuOpen) {
      if (native && popup.matches(':popover-open')) popup.hidePopover()
      return
    }
    const position = () => {
      const rect = button.getBoundingClientRect()
      const margin = 8
      const width = Math.min(320, Math.max(0, window.innerWidth - margin * 2))
      const left = Math.max(margin, Math.min(rect.left, window.innerWidth - width - margin))
      const below = window.innerHeight - rect.bottom - margin * 2
      const above = rect.top - margin * 2
      const upward = below < 180 && above > below
      popup.style.width = `${width}px`
      popup.style.left = `${left}px`
      popup.style.maxHeight = `${Math.max(0, Math.min(380, upward ? above : below))}px`
      popup.style.top = upward ? 'auto' : `${Math.max(margin, rect.bottom + 6)}px`
      popup.style.bottom = upward ? `${window.innerHeight - rect.top + 6}px` : 'auto'
    }
    position()
    if (native && !popup.matches(':popover-open')) popup.showPopover()
    window.addEventListener('resize', position)
    window.addEventListener('scroll', position, true)
    return () => {
      window.removeEventListener('resize', position)
      window.removeEventListener('scroll', position, true)
      if (native && popup.matches(':popover-open')) popup.hidePopover()
    }
  }, [menuOpen])

  useModesEffect(() => {
    if (!menuOpen) return
    const outside = (event: PointerEvent) => {
      if (event.target instanceof Node && !section.current?.contains(event.target)) setMenuOpen(false)
    }
    const key = (event: KeyboardEvent) => {
      if (event.key !== 'Escape') return
      const inside = section.current?.contains(document.activeElement)
      setMenuOpen(false)
      if (inside) anchor.current?.focus()
    }
    document.addEventListener('pointerdown', outside, true)
    document.addEventListener('keydown', key)
    return () => {
      document.removeEventListener('pointerdown', outside, true)
      document.removeEventListener('keydown', key)
    }
  }, [menuOpen])

  return <section ref={section} className={`${className} snt-settings-disclosure snt-modes-popup-section`}>
    <div className="snt-settings-disclosure-header" onDragOver={event => {
      // Hovering a board-to-library drag over the header reveals the drop zone.
      if (event.dataTransfer.types.includes('application/x-sentia-mode-from-board')) setMenuOpen(true)
    }}>
      <Heading className="snt-settings-disclosure-title">
        <button ref={anchor} type="button" className="snt-modes-popup-trigger"
          aria-expanded={menuOpen} aria-controls={menuId} onClick={() => setMenuOpen(previous => !previous)}>
          {title}
          <svg width="12" height="12" viewBox="0 0 16 16" fill="none" aria-hidden="true">
            <path d="M4 6l4 4 4-4" stroke="currentColor" strokeWidth="1.5" strokeLinecap="round" strokeLinejoin="round" />
          </svg>
        </button>
      </Heading>
      <InfoIcon label={title} description={description} />
    </div>
    <div ref={panel} id={menuId} className="snt-modes-popup" hidden={!menuOpen}>
      {children}
    </div>
  </section>
}

export function SettingsSection({ modesPopup = false, title, description, children, collapsible = false, overrideControl,
  defaultOpen = false, className = 'snt-schema-group', headingLevel = 4 }: Props & { overrideControl?: SectionOverride }) {
  const [open, setOpen] = useState(defaultOpen)
  const toggleOpen = () => {
    if (overrideControl) {
      if (!overrideControl.disabled && !overrideControl.unavailable)
        overrideControl.onChange(!overrideControl.checked)
    } else {
      setOpen(previous => !previous)
    }
  }
  const panelId = useId()
  const Heading = headingLevel === 3 ? 'h3' : 'h4'
  const expanded = !collapsible || (overrideControl ? overrideControl.checked : open)
  if (modesPopup) return <ModesMenuSection title={title} description={description} children={children} className={className} headingLevel={headingLevel} />
  return <section className={`${className} snt-settings-disclosure`}>
    <div className="snt-settings-disclosure-header">
      <Heading className="snt-settings-disclosure-title">
        {collapsible ? <button type="button" className="snt-settings-disclosure-toggle"
          aria-expanded={expanded} aria-controls={panelId}
          disabled={overrideControl?.disabled || overrideControl?.unavailable} onClick={toggleOpen}>
          {title}
        </button> : title}
      </Heading>
      <InfoIcon label={title} description={description} />
      {collapsible && <button type="button" className={`snt-toggle snt-section-switch ${expanded ? 'active' : ''}`}
        role="switch" aria-label={overrideControl ? `Override ${title} settings` : `Show ${title} settings`} aria-checked={expanded} aria-controls={panelId}
        disabled={overrideControl?.disabled || overrideControl?.unavailable} onClick={toggleOpen}>
        <span className="snt-toggle-track" aria-hidden="true"><span /></span>
        <span aria-hidden="true">{overrideControl?.unavailable ? 'Unavailable' : expanded ? 'On' : 'Off'}</span>
      </button>}
    </div>
    <div id={panelId} className="snt-settings-disclosure-body" hidden={!expanded}>{children}</div>
  </section>
}

const GROUP_HELP: Record<string, string> = {
  pedal: 'Configure the connected pedal, its polarity, and sustain behavior.',
  expression: 'How keys answer to tilt and pressure. A side tilt bends the note, by up to as many notes as you set; a forward tilt changes the tone. The distances are how far a key tilts for the full effect. They apply to every key.',
  cv_gate: 'Configure CV/gate output and voltage scaling and calibration.',
  look: 'Adjust LED brightness, resting illumination and playing effects.',
  midi: 'Configure MIDI routing, DIN connection type and clock timing.',
  features: 'Configure optional playing features, including melodic harmonics.',
  color: 'Set the shared colors for scale roles and custom pad colors.',
  modes: 'Choose which modes are available in the instrument’s mode menu.',
  layout: 'Configure the layout of the musical note grid.',
  seq: 'Configure sequencer behavior.',
}
export function settingGroupHelp(group: string) {
  return GROUP_HELP[group] ?? `Configure ${group.replace(/_/g, ' ')} settings exposed by the connected firmware.`
}
