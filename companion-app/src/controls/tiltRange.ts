// The tilt settings, for every key: how many notes a side tilt bends, and
// how far a key tilts for the full effect. The device takes 0.001-1 for
// those, but hands only reach a small part, so the slider covers that part.
type Ranged = { key: string; min?: number; max?: number; step?: number }

const HAND = { min: 0.02, max: 0.12 }

const NOTES = 'expression.pitch_bend_range'

const TILT: Record<string, string> = {
  [NOTES]: 'Side tilt reaches',
  'expression.pitch_bend_sensitivity': 'Side tilt distance',
  'expression.tilt_sensitivity': 'Forward tilt distance',
}

const plain = (key: string) => key.replace(/^mode\.[^.]+\./, '') // a mode's own value reads the same

export const TILT_KEYS = Object.keys(TILT)

export function tiltLabel(key: string): string | undefined {
  return TILT[plain(key)]
}

/** What the slider's two ends say. */
export function tiltEnds(setting: Ranged): [string, string] | undefined {
  if (!tiltLabel(setting.key)) return undefined
  return plain(setting.key) === NOTES ? [String(setting.min ?? ''), String(setting.max ?? '')] : ['Small', 'Big']
}

/** The value in words, where a number says something. */
export function tiltValue(key: string, value: string): string | undefined {
  if (plain(key) !== NOTES || !value) return undefined
  return `${value} ${value === '1' ? 'note' : 'notes'}`
}

/** The setting with the slider's range; wider if the device already holds a value outside it. */
export function tiltRange<T extends Ranged>(setting: T, value: string | undefined): T {
  if (!tiltLabel(setting.key) || plain(setting.key) === NOTES) return setting
  const now = Number(value)
  const held = value !== undefined && Number.isFinite(now) ? now : HAND.min
  return {
    ...setting,
    step: 0.001,
    min: Math.max(setting.min ?? HAND.min, Math.min(HAND.min, held)),
    max: Math.min(setting.max ?? HAND.max, Math.max(HAND.max, held)),
  }
}
