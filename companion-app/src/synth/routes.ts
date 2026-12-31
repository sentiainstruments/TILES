// A sound's 16 routes: a source times an amount, added to a destination
// (firmware/src/audio/synth_voice.h). They fill from the first slot.
export const ROUTES = 16
const WIDE = 8, WIDE_AT = 360, MORE_AT = 402, BITS = 22
export type SoundRoute = { src: number; dst: number; amount: number }

export const SOURCES = ['Velocity', 'Pressure', 'Slide / CC74', 'Bend', 'LFO 1', 'LFO 2', 'Mod envelope', 'Amp envelope', 'Motion', 'Random', 'Key']
  .map((label, i) => ({ id: i + 1, label }))
export const DESTINATIONS = [
  { id: 1, label: 'Pitch', min: -24, max: 24, unit: 'semitones' },
  { id: 2, label: 'Level', min: -1, max: 2, unit: '' },
  { id: 3, label: 'Morph', min: -1, max: 1, unit: '' },
  { id: 4, label: 'Layer balance', min: -2, max: 2, unit: '' },
  { id: 5, label: 'Cutoff', min: -8, max: 8, unit: 'octaves' },
  { id: 6, label: 'Resonance', min: -1, max: 1, unit: '' },
  { id: 7, label: 'Wave position', min: -1, max: 1, unit: '' },
  { id: 8, label: 'Wave B position', min: -1, max: 1, unit: '' },
  { id: 9, label: 'A / B mix', min: -1, max: 1, unit: '' },
  { id: 10, label: 'Drive', min: -8, max: 8, unit: '' },
  { id: 11, label: 'Fold', min: -1, max: 1, unit: '' },
  { id: 12, label: 'Decay time', min: -5, max: 3, unit: 'octaves' },
]
const LAYER = 4, WAVE_B = 8, MIX = 9, DECAY = 12
const FROM_VOICE = [5, 6, 7, 8] // the LFOs and envelopes
const AT_THE_START = [1, 10, 11] // velocity, random, key

// Oscillator B sounds once its mix, or the press or tilt on it, is above 0.
function hasB(p: Uint8Array) {
  const d = new DataView(p.buffer, p.byteOffset, p.byteLength)
  return [192, 196, 200].some(at => d.getFloat32(at, true) > 0)
}
/** What TILES plays: other engines take pitch, level, morph and the layer. */
export function reaches(p: Uint8Array, dst: number) {
  if (dst === LAYER) return p[353] !== 0
  if (dst === WAVE_B || dst === MIX) return p[3] === 0 && hasB(p)
  return p[3] === 0 || dst < LAYER
}
export function feeds(p: Uint8Array, src: number, dst: number) {
  if (dst === DECAY) return AT_THE_START.includes(src)
  return !FROM_VOICE.includes(src) || (p[3] === 0 && dst !== LAYER)
}

/** The routes a sound uses, amounts in the destination's unit. */
export function getRoutes(p: Uint8Array): SoundRoute[] {
  const found: SoundRoute[] = []
  for (let i = 0; i < ROUTES; i++) {
    let src, dst, thousandths
    if (i < WIDE) {
      const at = WIDE_AT + 4 * i
      ;[src, dst] = [p[at], p[at + 1]]
      thousandths = ((p[at + 2] | (p[at + 3] << 8)) << 16) >> 16
    } else {
      let v = 0, at = 8 * MORE_AT + BITS * (i - WIDE)
      for (let b = 0; b < BITS; b++, at++) v |= ((p[at >> 3] >> (at & 7)) & 1) << b
      ;[src, dst] = [v & 15, (v >> 4) & 15]
      thousandths = 4 * (((v >> 8) << 18) >> 18)
    }
    if (src > 0 && src <= SOURCES.length && dst > 0 && dst <= DESTINATIONS.length)
      found.push({ src, dst, amount: thousandths / 1000 })
  }
  return found
}

export function setRoutes(p: Uint8Array, routes: SoundRoute[]) {
  const q = p.slice()
  q.fill(0, WIDE_AT, WIDE_AT + 4 * WIDE)
  q.fill(0, MORE_AT, 424)
  routes.slice(0, ROUTES).forEach(({ src, dst, amount }, i) => {
    const t = Math.max(-32768, Math.min(32767, Math.round(1000 * amount)))
    if (i < WIDE) {
      q.set([src, dst, t & 255, (t >> 8) & 255], WIDE_AT + 4 * i)
      return
    }
    // The last eight share 22 bytes: 4 bits each way, the amount in fours.
    const fours = Math.min(8191, Math.sign(t) * Math.round(Math.abs(t) / 4))
    const v = src | (dst << 4) | ((fours & 0x3fff) << 8)
    let at = 8 * MORE_AT + BITS * (i - WIDE)
    for (let b = 0; b < BITS; b++, at++) q[at >> 3] |= ((v >> b) & 1) << (at & 7)
  })
  return q
}
