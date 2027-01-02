# test/

Host-side unit tests for the logic that doesn't need the Pico SDK or
hardware. Run them all from `firmware/`:

```bash
./test/run.sh
```

Each test compiles the real module source with the host `cc`; where a
module calls into TinyUSB or pico time, `stubs/` stands in. Hardware
paths are checked on the board instead (`src/diagnostics/`).

| Test | Covers |
|---|---|
| `test_pad_config.c` | `board/pad_config.c`: all 24 touch, Hall, LED, haptic and FPC routes unique; row/col/FPC order; LED mux index -> enable port. |
| `test_note_map.c` | `services/note_map.c`: the default chromatic layout, pad 19 = lowest C, bottom-to-top and left-to-right through all 24 pads. |
| `test_mpe_alloc.c` | `services/mpe_alloc.c`: MPE Member Channel choice (spec section 3.2: same-note reuse, longest idle first) and steal order (pedal-held first, then oldest, never a harmonic). |
| `test_midi_channels.c` | `services/midi_channels.c`: the fixed channels, the shared pool a part and the live MPE zone draw from (nothing claims it since Song mode went) (highest free first, contiguous zone size, declared vs. actual zone size), and that neither can take a channel the other is using. |
| `test_usb_midi_packet.c` | `midi/usb_midi_packet.c`: USB-MIDI 1.0 event packets (cable + Code Index Number) for every message TILES sends, SysEx chunking, receive-side byte counts. |
| `test_midi_in.c` | `midi/midi_in.c`: USB MAIN, USB DAW and DIN parsed with separate state, running status per source, one clock owner at a time, loss recovery, SysEx tagged with its port. |
| `test_din_midi_queue.c` | `midi/din_midi_queue.c`: DIN OUT ordering, coalescing of pitch bend/pressure/expression, Real-Time priority, whole-message overflow drops, wraparound. |
| `test_identity.c` | `midi/identity.c`: the Universal MIDI Identity Request/Reply; malformed or unrelated SysEx ignored. |
| `test_kv_store.c` | `storage/kv_store.c` on simulated NOR flash with a power cut after every erase/program step: always the old or the new payload, never garbage. |
| `test_controls.c` | `services/controls.c`: the encoder's push as a click, as shift and as the metronome's double click, and what keeps it from being a click. |
| `test_drum_strike.c` | `services/drum_strike.c`: strokes recorded from a real pad, read at every phase of a 1 to 3 ms pass, hit once and alike; again without lifting; a slow lean, a bouncing finger and a key moving untouched don't. |
| `test_steps.c` | `services/deck.c`: a tape's steps pressed, held and turned as a player would: the note picker, chords, what is heard and what isn't; the drum track's sequencer: selecting, playing, steps, pages, the page following what plays; a take: count-in, a note just before it, metronome, time signature, called off. |
| `test_rescue.c` | the engine with a NaN, an infinity or a runaway planted in a voice, an insert or the shared effects: silenced within a block, the next notes as ever. |
| `test_haptics.c` | `services/haptics.c` and `feel_core.c` over a faked sound, power and motor chips: a pad moves as its note does, a dead tail leaves it still, the knock, drums, beats on time, controller mode's hand; never more motors, or starts closer, than the power allows. |
| `test_press_after.c` | `services/press_after.c`: pressure counted from where the strike settled, easing off, a strike past a full press. |
| `test_prism.c` | `services/touch.c`, `hall.c` and `harmony.c` with the sensor chips played: every Prism chord, its right hand before or on the chord, by fingers that are sensed, never sensed or lost half the time; what isn't a press (a bad read, a finger's weight, a rest that moved), a key held down for good, the charge found again. |
| `test_arp_core.c` | `services/arp_core.c`: the Arp layout's order, its steps on the grid, a start or a jump under held notes, letting go. |
| `test_arp.c` | `services/arp.c`: the layout's Note-Ons and Note-Offs, at the tempo with the clock stopped and on the song's eighths, and nothing left sounding when it goes. |
| `test_deck_core.c` | `services/deck_core.c`: steps on their pulses, pages off dropping out of the loop, launches and scenes on the bar, a take's notes on the nearest step with offset and length, a new tape growing, undo, copy, a full pool, packing a track for flash, a note recorded over itself struck once. |
| `test_menus.c` (effects) | the effects menu: off is exactly off; the drum track's own, all but the pump. |
| `test_out_queue.c` | `audio/out_queue.h`: the stereo out's blocks filled ahead of a clock; a slow one isn't late, one longer than all that's ready is, and is counted. |
| `test_clicks.c` | No cracks: every factory sound struck, struck again and again, and changed under held notes, no millisecond's edge far over the sound's own. |
| `test_mpe.c` | Every factory sound's expression (`docs/architecture/factory-presets.md`, "Expression"): a held note louder and brighter pressed, a tone change slid at its level, a bend of 2 semitones 200 cents; the short hits named in it get the level only. |
| `test_settings.c` | `profiles/settings.c` and `settings_persist.c`: parsing and ranges, schema text, the sparse flash blob, and the debounced saver (idle gating, retry, RESET). |
| `pio_sim_din_tx.py` | The assembled DIN OUT PIO program, simulated and decoded as 8N1 at 31,250 baud. Needs a firmware build first (reads pioasm's header); skipped otherwise. |
| `pio_sim_quadrature.py` | The assembled encoder PIO program, simulated: 40 steps counted each way, a bouncing contact one step, quiet at rest. Needs a firmware build first, like the one above. |

None of these cover the DIN electrical side (jacks, buffer, opto, TRS
polarity); that is only testable on hardware.
