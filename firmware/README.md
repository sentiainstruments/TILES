# firmware/

Raspberry Pi Pico 2 (RP2350) firmware for SENTIA TILES, in C on the Pico
SDK with TinyUSB. Hardware truth lives in `../docs/hardware/` (its README
picks the revision); nothing here hard-codes a GPIO, I2C address or
channel that isn't in that revision's board map.

## Two builds

One source, a build per board, chosen with `-DTILES_BOARD=`:

| `TILES_BOARD` | Board | Notes |
|---|---|---|
| `rev_a0` (the default) | Rev A0, the pre-production units 1-4 | its GPIO map; the encoder, wheel and volume knob from the virtual control page (`../tools/controls/`); circle is the encoder's push and its LED the shift light |
| `first_edition` | First Edition, PCB1 V2 | its GPIO map (`../docs/hardware/first-edition.md`): keys on the TCA9555, the encoder and wheel by PIO, the volume knob on ADC1, the jack sense, the shift pixel, the stereo DAC; not yet qualified on a board |

`-DTILES_UNIT=N` names the unit as before. INFO says which board a build
is for (`board=`). The behaviour is the same on both: the design is
`../docs/architecture/standalone-recorder.md`, "Controls and navigation".

Build and flash: `BUILD.md`. Working on this code (conventions, flashing
several boards, the feedback loop): `AGENTS.md`. Tests: `test/README.md`.

## Modules

| Module | Owns | Read |
|---|---|---|
| `src/board/` | Every pin, bus handle and the 24-pad routing table. Nothing else touches a raw pin or mux channel. | `src/board/README.md` |
| `src/drivers/` | One small driver per chip (TCA9548A, TMAG5273, MPR121, PCA9685, TCA9554, SK6805, DAC80502) plus the shared bounded I2C layer. | `src/drivers/README.md` |
| `src/services/` | Everything musical and interactive: sensing, expression/MPE, modes and menus, lighting, haptics, standby, games, CV/gate. | `src/services/README.md` |
| `src/midi/` | The USB device (MIDI on three ports, CDC console, vendor, reset, audio input), MIDI in/out, DIN MIDI, the MPE wire protocol, product identity. | `src/midi/README.md` |
| `src/audio/` | TILES's own sound on core 1 (the wavetable synth and the drum sampler), streamed as a USB audio input; on the First Edition also the computer's sound to the jack. | `src/audio/README.md` |
| `src/link/` | Linker overrides: core 1's USB path and note handling placed in RAM. | `src/audio/README.md` |
| `src/usb_vendor/` | The text settings protocol for the companion app and scripts. | `src/usb_vendor/README.md` |
| `src/profiles/` | The settings table: every user-tunable value, saved to flash. | `src/profiles/README.md` |
| `src/storage/` | Power-cut-safe two-slot flash store and the flash region map. | `src/storage/README.md` |
| `src/diagnostics/` | Boot I2C scan and the serial Hall calibration commands. | `src/diagnostics/README.md` |
| `src/main.c` | Boot order and the main loop: one `scan()` per module per pass. | the file |

Each module with a long past also has a `HISTORY.md` (the development
log, with the hardware findings and feedback behind each change);
`HISTORY.md` in this directory is the older project-wide status log.

## Boot order

Per `../docs/hardware/SENTIA_FIRMWARE_CODEX_START.md`: safe GPIO levels
first, then I2C discovery with every output off, then the output
drivers configured before their outputs are enabled, then sensing, USB,
lighting, haptics, DIN MIDI and CV/gate. `main.c` follows it and says
why each step is where it is. A crash-recovery boot (watchdog) skips the
print-only steps and the boot animation.

## RAM

512 KB, nearly all static (the cores' stacks sit in the two 4 KB scratch
banks). First Edition build, 2026-12-27, from the link map
(`build-fe/src/sentia_tiles_firmware.elf.map`):

| What | KB | Why |
|---|---|---|
| Wavetables, four banks loaded at once | 166 | only the ones the tracks' sounds read; a bank is 8 frames, mip-mapped, 16-bit (42 KB); `audio_engine.c` builds others on demand |
| Code run from RAM | 107 | the voices, effects, engine and core 1's USB: from flash they stall behind core 0 (`src/link/`, `src/audio/README.md`); the audio files at `-O2`, but for what gains most from more (`src/CMakeLists.txt`) |
| Effects memory | 91 | the plate, the ping-pong delay and the ensemble at 24 kHz (`audio/fx_memory.h`) |
| Voices, sounds, the engine | 44 | every engine's voices share their slots; the sounds and their prepared notes; the FM sine (8) |
| Pads, lights, modes | 22 | physics, Bounce, Prism, haptics |
| Drum samples playing | 19 | the drum slots' first 1 KB, their rings |
| USB, the audio in and out | 17 | |
| The Deck, sequencers | 17 | the tapes' 1,536 notes, six bytes each (9 KB), the take's undo |
| Saving, settings | 10 | the 4 KB the saves and the wavetable building share, the settings reply (4: INFO fills most of it); what flash holds is told by a checksum, not a copy; custom scales stay in flash |
| C library, stacks, heap | 10 | |
| Free | ~9.6 | 2026-12-29 |

Controller mode never starts the sound, and switching modes restarts
TILES, so controller mode's sequencer and drum-mode patterns and Ableton
mode's clip states (24 KB) live at the front of the effects memory
(`tiles_fx_memory_take()`): standalone never loads, saves or shows them (it
has none of those modes), and the pad capture borrows what's after them
there (~5 s instead of ~6.5 s).

Two parts are idle at times and stay where they are. A wavetable slot no
sound needs keeps the last tables built, so going back to a sound is
instant (the string engine borrows one). The drum samples' starts (8 KB)
are unused while every drum is synthesized, but one hit on a sampled drum
needs its own at once: lent out, the hit would come late or cut.

`arm-none-eabi-size -A` on the `.elf` gives the totals; the map, symbol
by symbol. Kept as it is on purpose: the FM sine (8 KB) as a quarter wave
would save 6 KB but add ~5 cycles to every operator-sample (~16 now),
~7 % of core 1 at full FM polyphony, the engine nearest its limit.

## Non-negotiables

- GP20 is the shared PCA9685 output enable (active low), not an address
  strap. Drive it low only after every PCA9685 channel is configured;
  never drive it high.
- Only one Hall mux channel open across all three TCA9548As at a time.
- All pad-LED mux banks disabled while the select lines change.
- Both PCA9685s start all-off before any other output service.
- Never select a USB power budget above 500 mA automatically.
- CV/gate stay off unless GP22 shows external power (and CV/gate is
  explicitly enabled).
- A failed subsystem disables itself; it never blocks USB or the rest.
- Every flash erase or program goes through `tiles_flash_write_begin()` /
  `tiles_flash_write_end()` (`storage/storage_flash.h`): core 1 runs from
  flash and must be paused first.
- No unbounded waits: every I2C, PIO and USB wait has a timeout, and no
  code prints periodically from the main loop (a blocked USB-CDC print
  stalls everything).

## Status (2026-10-04)

Four pre-production units (Rev A0), firmware 0.3.6 (`src/midi/product_identity.h`),
built with Arm GNU Toolchain 15.3 (native arm64). Each unit names itself "SENTIA TILES N" over
USB (`src/board/unit_id.h`), so several can play in one DAW session.

Set for now (compile-time switches, see `daw-integration/README.md`):

- Performance transport (`OP_TRANSPORT_SHIFT_STOP 1` in `services/op_mode.c`):
  diamond plays, hold records, circle + diamond stops; while Live plays,
  diamond alone does nothing. Circle + diamond's other job (Ableton stop-all)
  is off meanwhile.
- Ableton mode: a plain press on an empty slot does nothing; circle +
  press records a new clip there.

- Played and working on hardware: melodic, chord, bass guitar,
  sequencer (4 lanes, pattern bank, capture), Ableton mode with the
  control surface script and TILES DISPLAY, MPE (and plain MIDI with MPE
  off), velocity, pressure, per-note pitch bend and vibrato, pedal and
  melodic harmonics, haptics, lighting, standby and deep sleep, games,
  settings saved to flash.
- **Drum mode**: played on
  units 2 and 4 (0.2.8); 0.2.9-0.3.0 add pages, rolls and lag fixes. Colour schemes and custom scales (0.2.7) not
  yet played.
- Main loop: ~2.2-2.5 ms per pass (INFO `loop.*`, 2026-10-10, unit 2).
- DIN MIDI (TRS jacks) works on hardware (confirmed 2026-10-04).
- Supply current measured on USB (2026-10-06, `docs/hardware/current-measurements.md`):
  0.15 A idle, 0.34 A mashing every pad, ~0.42 A worst case at the USB LED
  ceiling (now 50%). TILES declares 500 mA to the USB host.
- Not yet verified on hardware: CV/gate (and the DAC80502 driver), the
  Windows WinUSB descriptors, an expression pedal.
- **Before any unit leaves the building**: replace the test USB ID (see
  `src/midi/product_identity.h` and the root `README.md` checklist).
- Not built: per-pad Hall calibration curves, the companion app's larger
  protocol (remap, guided calibration, live streaming, firmware update).
