import { useEffect, useRef } from 'react'
import { createLfo } from '../../../shared/look/index.js'
import type { Lfo, LfoOptions } from '../../../shared/look/index.js'

/** Convert the existing editor's waveform labels to Sentia's supported shapes. */
export function normalizeSentiaLfoShape(value: unknown): number | string {
  if (typeof value === 'number') return value
  const key = String(value).trim().toLowerCase()
  if (/^[0-4]$/.test(key)) return Number(key)
  if (key.includes('tri')) return 'triangle'
  if (key.includes('saw')) return 'saw'
  if (key.includes('square') || key.includes('pulse')) return 'square'
  if (key.includes('random') || key.includes('hold') || key === 's&h') return 'random'
  return 'sine'
}

type Props = Pick<LfoOptions, 'shape' | 'rate'> &
  Partial<Pick<LfoOptions, 'synced' | 'bpm' | 'delay' | 'depth'>> & {
    /** False when this synth/module is not visible or enabled. */
    active?: boolean
    /** Increment on a qualifying note-on if retriggering is enabled. */
    trigger?: number
    label?: string
  }

/** Visual preview only: does not generate audio or write device settings.
 * rate is Hz, or beats per cycle when synced is true; delay is milliseconds.
 */
export function SentiaLfoView({ shape, rate, synced = false, bpm = 120,
  delay = 0, depth = 1, active = true, trigger, label = 'LFO waveform preview' }: Props) {
  const canvas = useRef<HTMLCanvasElement>(null)
  const renderer = useRef<Lfo | null>(null)
  const lastTrigger = useRef(trigger)
  const latest = useRef({ shape, rate, synced, bpm, delay, depth })
  latest.current = { shape, rate, synced, bpm, delay, depth }

  useEffect(() => {
    const element = canvas.current
    if (!element || !active) return
    let instance: Lfo | null = null
    const sync = () => {
      if (element.clientWidth < 90 || element.clientHeight < 24 || !element.getClientRects().length) {
        instance?.stop()
        return
      }
      if (!instance) {
        if (!element.getContext('2d')) return
        instance = createLfo(element, latest.current)
        renderer.current = instance
      }
      instance.start()
    }
    const resize = new ResizeObserver(sync)
    resize.observe(element)
    sync()
    return () => {
      resize.disconnect()
      instance?.stop()
      if (renderer.current === instance) renderer.current = null
    }
  }, [active])

  useEffect(() => {
    renderer.current?.set({ shape, rate, synced, bpm, delay, depth })
  }, [shape, rate, synced, bpm, delay, depth])

  useEffect(() => {
    if (trigger !== undefined && trigger !== lastTrigger.current) renderer.current?.retrigger()
    lastTrigger.current = trigger
  }, [trigger])

  return <div className="tl-lfo" style={{ height: 78, minWidth: 0, overflow: 'hidden',
    border: '1px solid var(--sentia-line, var(--tl-line-2, #414861))',
    borderRadius: 5, background: 'var(--sentia-recess, var(--tl-ink, #171d3a))' }}>
    <canvas ref={canvas} role="img" aria-label={label}
      style={{ display: 'block', width: '100%', height: '100%' }} />
  </div>
}
