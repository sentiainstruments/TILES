# TILES v1 (First Edition)

Internal name for production run 1, also called the First Edition. It is
Rev A0 (`SENTIA_TILES_FIRMWARE_HANDOFF.md`, `sentia_tiles_board_map_v1.json`)
with these changes; everything not listed here stays as on Rev A0.
Concept views: `mockups/`.

1. **Stereo audio out:** a DAC, a headphone amplifier and one phones/line
   jack in the right side, where the pedal jack was, with a push-to-pop
   volume knob beside it (`audio-output.md`). The pedal moves to a 3.5 mm
   jack on the back.
2. **A rotary encoder, a scroll wheel, and the volume pot's click**
   (owner, 2026-11-24). The encoder takes the circle key's place on the
   top (open: whether it has a push that stays circle, shift). The ribbed
   scroll wheel in the left side turns only, no click for now. The volume
   pot is analog on the audio out; its click is read, and records in
   standalone mode (`../architecture/standalone-recorder.md`). No other
   keys are added. Until the board exists, `tools/controls/` plays all
   three from the computer.
3. **The function buttons move to an I2C expander,** freeing their
   GPIOs for the encoders. Rev A0 has only three unused GPIOs (GP9, GP27,
   GP28) and the DAC needs all three.

Status: decided 2026-11-11 (audio, encoders, expander), 2026-11-17 (where
the jacks and knobs go); not yet drawn. The board map JSON stays the
Rev A0 truth until v1 has its own.

## GPIO changes

| GPIO | Rev A0 | TILES v1 |
|---:|---|---|
| GP9 | unused | I2S data (PCM5102A DIN) |
| GP14 | SW6 circle | encoder 1 A |
| GP15 | SW5 square | encoder 1 B |
| GP16 | SW3 triangle | encoder 2 A |
| GP17 | SW4 diamond | encoder 2 B |
| GP18 | SW2 right capsule | audio mute (DAC XSMT + amp EN), pull-down: muted until the firmware unmutes |
| GP19 | SW1 left capsule | spare (suggested: headphone-jack detect) |
| GP27 | unused | I2S BCK |
| GP28 | unused | I2S LRCK (must be the GPIO after BCK) |

Each encoder's A and B sit on adjacent GPIOs so a PIO state machine
counts the steps by itself: no CPU, no missed steps however fast the
knob turns.

## The button expander

| | |
|---|---|
| Part | TCA9554 (the part U12 already is: one part, one driver) |
| Bus / address | I2C1, `0x21` (A0 high; U12 is `0x20`) |
| P0-P5 | SW1-SW6 in order (SW1 left capsule ... SW6 circle) |
| P6, P7 | the volume pot's click, the encoder's push |
| INT | not connected: read once per main-loop pass |

- All eight pins are inputs, active low, with 10 k external pull-ups
  (the TCA9554's internal ones are weak for switch lines).
- One read per pass is a 1-byte I2C transfer, about 70 us at 400 kHz;
  buttons answer as fast as Rev A0's polled GPIOs.
- Encoder 1 keeps a light beside it on the circle key's channel: shift
  glows there while latched.
- The buttons now share I2C1 with haptics and the LED mux. The bounded
  I2C layer and bus recovery cover them; the button LEDs stay on the
  PCA9685s.

## Encoders

- Any detented encoder with a push switch (EC11 class). 10 k pull-ups to
  3.3 V on A and B; the PIO counter tolerates contact bounce.
- Planned use (owner, 2026-11-15): assignable parameter controls in
  standalone mode. Relative steps, so a knob moved to another parameter
  never jumps the sound to where the knob happens to sit. Until then the
  firmware reports their counts and pushes (INFO, settings shell).
- In standalone mode (`../architecture/standalone-recorder.md`, as
  built 2026-11-24): the encoder turns the tempo (a held step's pitch in
  a tape); the wheel scrolls the Deck's rows and a tape's pages; the
  volume pot's click records (shift + click: undo). The encoder's push
  (owner, 2026-11-24) is shift: held, or latched by a click; a double
  click is the metronome. Shift + wheel: the selected track's level;
  shift + encoder: the tempo in tenths of a BPM.
- **If a third is added** (not decided): its A/B need two adjacent free
  GPIOs, and after the changes above only GP19 is free. GP18 + GP19 work
  if the audio mute moves to a spare PCA9685 channel (6 and 10 on `0x40`
  are free) and headphone detect is dropped; its push needs a ninth
  expander input (a 16-pin TCA9555 in place of the TCA9554, or an
  encoder without a push). Decide before the board is drawn.

## Firmware

- `board_pins.h`: a v1 map beside Rev A0's, chosen at build time. Both
  keep working: four Rev A0 units exist.
- `services/buttons.c`: reads the expander on v1.
- A PIO quadrature counter per encoder (pio1 or pio2; pio0 has the
  two LED chains).
- Audio: I2S out, the system clock and the mute pin
  (`../architecture/audio-engine.md`).
