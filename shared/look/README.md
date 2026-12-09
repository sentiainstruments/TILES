# shared/look/

The Sentia look for any TILES screen, ready to drop in: the same code that
draws start.sentiainstruments.com's sound preview and player, as plain
JavaScript modules with no framework and no dependencies, with TypeScript
types. Owner: Mats2000. The companion app uses it so it looks like the site.

| File | What it is |
|---|---|
| `look.css` | The colours, fonts and type sizes as `--tl-*` variables, and every piece's style under `.tl-*` classes. |
| `display.js` | The display: a sound as lines of light in depth, each engine its own picture (wavetable frames, FM operators, grains, a bowed string's modes), the camera swaying and nodding, the sound itself as the magenta line in front. |
| `pictures.js` | What the display draws for a sound, from TILES's own engine: a factory slot, or any sound's preset record (`PRESET GET`). |
| `face.js` | TILES's face from the footprint: the six keys and 24 pads, root pads glowing, pressed pads filling with a ring going out, lit keys. One `MIRROR KEYS` line drives it. |
| `knob.js` | The console dial: a thin ring, one magenta arc of light to the value (sharp at the value, softer toward the start), a solid dot at its end, the value inside. Use it for every dial in the app. |
| `lfo.js` | The LFO: a dot pulsing with its value, its shape drawn as it plays with a tail that spreads and fades (TILES's shapes, rate, sync, delay, depth). |
| `envelope.js` | An envelope: its shape as a line of light; while a note plays a dot rides it, the way it came glowing behind it; let go, it rides the release. |
| `filter.js` | A filter: TILES's own responses (low-, band-, high-pass, ladder) as a line of light, a dot at the cutoff, afterimages as it moves with expression. |
| `curve.js` | A response curve: the line, its two points to drag; a strike drops onto it and rings out, a held touch rides it. |
| `light.js` | What the pictures share: glowing lines, tails, solid dots, the frame loop. |
| `index.js`, `index.d.ts` | Everything from one import, with types. |
| `tiles_engine.wasm` | TILES's sound engine as WebAssembly (`tools/web_engine`), here for the pictures. |
| `demo.html` | Every piece working, without TILES. |
| `synth-demo.html` | The synth's pictures and dials together: hold "note", slide up for pressure. |
| `wavetable-demo.html` | Choosing a wavetable: the names, the display sweeping its frames, importing a WAV (needs `../protocol/` beside it, as in the repo). |

## See it

```
cd shared/look && python3 -m http.server 8000
```

Then open http://localhost:8000/demo.html: choose an engine and a sound,
press the pads (slide up for pressure), turn the dials.

## In the companion app (React, Vite, Electron)

1. **Fonts: Exo 2 and Sora, nothing else.** Install them so they work
   offline: `npm i @fontsource/exo-2 @fontsource/sora`, then in
   `src/main.tsx`:

   ```ts
   import '@fontsource/exo-2/300.css'
   import '@fontsource/exo-2/600.css'
   import '@fontsource/sora/300.css'
   import '@fontsource/sora/400.css'
   import '@fontsource/sora/500.css'
   import '../../shared/look/look.css'
   ```

2. **Let Vite reach `shared/`:** in `vite.config.ts`, add
   `server: { fs: { allow: ['..'] } }`. The types come with the import
   (`index.d.ts` sits beside `index.js`).

3. **The colours.** Point the app's own variables at the look's, and use
   them everywhere:

   | App now (`SentiaTheme.css`) | The look |
   |---|---|
   | `--sentia-ink` `#0e1728`, `--sentia-panel`, `--sentia-surface` | `var(--tl-ink)` `#171d3a` (panels the same ink; separate them with `var(--tl-line)` hairlines, not fills) |
   | `--sentia-ice` | `var(--tl-ink-l)` `#e6e9f6` |
   | `--sentia-muted` | `var(--tl-ink-2d)` `#9ca3c6` |
   | `--sentia-blue` | `var(--tl-peri)` `#94abf9` |
   | `--sentia-pink`, `--sentia-control` | `var(--tl-pink)` `#ff00ff`, only for what's pressed or lit |
   | `--sentia-line` | `var(--tl-line)`, `var(--tl-line-2)` |
   | the grain texture, the gradient cards and backdrop | none: give the app's root `class="tl-page"` (the ink and one soft light from above) |

4. **The display**, as a component:

   ```tsx
   import { useEffect, useRef } from 'react'
   import { createDisplay, loadEngine, pictureFromRecord, type Display } from '../../shared/look/index.js'
   import engineUrl from '../../shared/look/tiles_engine.wasm?url'

   const engine = loadEngine(engineUrl)

   export function SoundDisplay({ record, analyser }: { record: Uint8Array | null; analyser: AnalyserNode | null }) {
     const canvas = useRef<HTMLCanvasElement>(null)
     const display = useRef<Display | null>(null)
     useEffect(() => {
       if (!canvas.current) return
       const d = createDisplay(canvas.current)
       display.current = d
       d.start()
       return () => d.stop()
     }, [])
     useEffect(() => {
       if (record) void engine.then(lib => display.current?.setPicture(pictureFromRecord(lib, record)))
     }, [record])
     useEffect(() => { display.current?.setAnalyser(analyser) }, [analyser])
     return <div className="tl-screen"><canvas ref={canvas} role="img" aria-label="Moving picture of the sound as it plays" /></div>
   }
   ```

5. **Feed it from TILES** (`shared/protocol/README.md` has every command):
   - **Which sound:** `SYNTH LIST` ends with each track's sound by name
     (`track <t> <name>`); its slot is in the same list. `PRESET GET <slot>`
     gives the record as hex lines: join them, `recordFromHex()`, and hand
     the bytes to the component. Any sound draws this way, saved ones too.
   - **The notes:** TILES's MIDI (Web MIDI): each note on its own channel,
     2 to 9, with its pressure. Note on: `display.press(channel, pressure)`;
     channel pressure (`0xD_`, 0-127): `display.move(channel, value / 127)`;
     note off: `display.release(channel)`.
   - **The line in front:** TILES's own audio. `HardwareAudioMonitor`
     already opens the TILES input; connect its stream to an analyser
     (`fftSize` 2048: `context.createMediaStreamSource(stream).connect(analyser)`)
     and pass it in. With no audio the line rests straight.
   - **The face:** `createFace(svg)` on an empty `<svg>`; ask `MIRROR KEYS`
     about every 50 ms while it's on screen and call
     `face.applyMirror(line)`: roots, pressed pads and lit keys follow
     TILES. Pass `onPress`/`onMove`/`onRelease` only if the app plays it.
   - **Dials:** `createKnob(host, { label, sub, value, def, format, onInput })`
     for any 0-1 control; `knob.set(v)` when TILES moves it (it lights
     without calling `onInput`).

6. **The synth screen** (`synth-demo.html` shows them wired together):
   - Each picture is a `<canvas>` in a `.tl-lfo`, `.tl-env`, `.tl-filter`
     or `.tl-curve` (add `.tl-wide` for a full-width one); `create...()`
     then `start()`. Feed them the preset's values (`set({...})`); from
     TILES's MIDI: a note on is `env.noteOn()` and `lfo.retrigger()`, its
     velocity `curve.strike(v / 127)`, channel pressure
     `curve.follow(p / 127)` and `filter.moveBy(octaves)`, note off
     `env.noteOff()`.
   - Every dial is `createKnob()`, not the app's own.
   - **Wavetables:** `WAVETABLE BANKS` gives the list for a names row
     (`.tl-browse`); show the chosen one with
     `display.setPicture(pictureOfWavetable(lib, bank, bytes))` (`bytes`
     from `WAVETABLE GET` for an imported one); try it on with
     `SYNTH WAVETABLE <track> <bank>`, keep it in the preset's byte 14.
     Import with `../protocol/wavetable.js`
     (`shared/protocol/README.md`, "Wavetables").

7. **Other pieces in the look:** small options (`.tl-opts` buttons with
   `aria-pressed`), the big row of names (`.tl-browse` with `.tl-names`
   buttons, `aria-current` on the chosen one, between two `.tl-step`
   keys). `demo.html` has their markup to copy.

## The rules

From `docs/style/manuals.md` and the site's `DESIGN.md`; they apply to
every screen that shows TILES:

- Exo 2 and Sora only; the palette above, nothing else.
- Magenta only for what's pressed or lit; periwinkle for what you see or
  hear (the chosen sound, a value moving).
- No gloss, frosted glass, textures or gradient cards: ink, hairlines and
  light.
- The display is a void: no window, frame, fill or label around it.
- Motion is slow and calm (the camera sways over 26 s and nods over 19 s,
  the light breathes over 10 s); with reduced motion everything holds
  still (each module checks it).
- Words in lowercase for sounds; describe TILES's features in their own
  terms, naming nothing outside Sentia.

## Keeping it in step

The site is the reference: TILES_QuickStart's `preview/` and `play/`.
When it changes, this folder changes with it in one pull request.
When the sounds or engines change, rebuild the engine
(`tools/web_engine/build.sh`) and copy `dist/web_engine/tiles_engine.wasm`
here.
