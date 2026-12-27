# Web engine: TILES's sound engine in a browser

The board's own audio engine (`firmware/src/audio`), built to WebAssembly
so a web page plays every factory sound exactly as TILES does: the sound
preview on start.sentiainstruments.com, embedded in sentiainstruments.com.

```
tools/web_engine/build.sh            # -> dist/web_engine/tiles_engine.wasm (~230 KB)
node tools/web_engine/check.mjs      # every sound loads and sounds (headless)
```

Needs [wasi-sdk](https://github.com/WebAssembly/wasi-sdk) (here
`~/opt/wasi-sdk-34.0-arm64-macos`; `WASI_SDK` points elsewhere). The
module imports nothing: a page instantiates it, calls `_initialize` then
`te_init`, and in an AudioWorklet (48 kHz) calls `te_render(128)` each
block, reading interleaved stereo floats from the returned pointer.

| Call | Does |
|---|---|
| `te_set_patch(track, slot)` | track 0-3 plays factory slot 0-99 (its wavetable built at once) |
| `te_midi(status, d1, d2)` | one channel message as TILES sends them: MPE notes on channels 2-9 (`0x91`...) with per-note pressure (`0xD_`) and bend (`0xE_`, 12 semitones), on the live track |
| `te_name(slot)` | a pointer to the slot's name (empty: no sound) |
| `te_engine(slot)` | its engine: 0 wavetable, 1 FM, 2 granular, 3 bowed, 4 bubble, 5 the recorded piano |
| `te_frames(slot)` | its wavetable's 8 frames, 96 points each, -1..1 (the picture) |
| `te_bank_frames(bank)` | a factory bank's 8 frames the same way (0-10; others: classic), for a saved sound's picture |
| `te_wave(slot)` | {wave, wave_pressure}: where it plays in them, how far pressure moves it |
| `te_fm_ops(slot)` | an FM sound's six operators, {ratio, level} each |
| `te_grain(slot)` | a granular sound's grains: size, density, spray, scan, jitter, and pressure's moves |
| `te_bowed(slot)` | a bowed sound's string: material (0 string, 1 bar, 2 glass), modes, bow position, brightness, decay |
| `te_bubble(slot)` | a bubble sound's stream: bubbles a second, more with pressure, size, how sizes differ, rise, fade, stereo spread, bubbles at the strike |
| `te_set_fx(target, param, v)` | an effect send or setting, 0-1 (`fx.h`) |
| `te_voices()` | voices sounding |

