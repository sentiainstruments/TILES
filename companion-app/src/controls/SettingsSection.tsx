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
  title: string
  description: string
  children: ReactNode
  collapsible?: boolean
  defaultOpen?: boolean
  className?: string
  headingLevel?: 3 | 4
}

export function SettingsSection({ title, description, children, collapsible = false,
  defaultOpen = false, className = 'snt-schema-group', headingLevel = 4 }: Props) {
  const [open, setOpen] = useState(defaultOpen)
  const panelId = useId()
  const Heading = headingLevel === 3 ? 'h3' : 'h4'
  const expanded = !collapsible || open
  return <section className={`${className} snt-settings-disclosure`}>
    <div className="snt-settings-disclosure-header">
      <Heading className="snt-settings-disclosure-title">
        {collapsible ? <button type="button" className="snt-settings-disclosure-toggle"
          aria-expanded={expanded} aria-controls={panelId} onClick={() => setOpen(previous => !previous)}>
          {title}
        </button> : title}
      </Heading>
      <InfoIcon label={title} description={description} />
      {collapsible && <button type="button" className={`snt-toggle snt-section-switch ${expanded ? 'active' : ''}`}
        role="switch" aria-label={`Show ${title} settings`} aria-checked={expanded} aria-controls={panelId}
        onClick={() => setOpen(previous => !previous)}>
        <span className="snt-toggle-track" aria-hidden="true"><span /></span>
        <span aria-hidden="true">{expanded ? 'On' : 'Off'}</span>
      </button>}
    </div>
    <div id={panelId} className="snt-settings-disclosure-body" hidden={!expanded}>{children}</div>
  </section>
}

const GROUP_HELP: Record<string, string> = {
  pedal: 'Configure the connected pedal, its polarity, and sustain behavior.',
  expression: 'Configure expressive MIDI behavior, pitch bend and pressure sensitivity.',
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
