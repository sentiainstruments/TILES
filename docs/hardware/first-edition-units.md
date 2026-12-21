# First Edition units

Each board's name, its chip ID (the USB serial; `TILES_SERIAL` for
`tools/flash.sh` and `tools/bringup.py`) and where its bring-up stands.
Reports from `tools/bringup.py` are saved in `dist/bringup/` (not in git).

| Unit | Chip ID | First flashed | Bring-up |
|---|---|---|---|
| TILES-FE-01 | `FA31A5C17CECE8E8` (RP2350 A2) | 2026-12-15, First Edition build as unit 5 | Pads not connected. All chips and all 24 Hall sensors answer, no fault. 2026-12-16: the stereo out plays on headphones (the I2S pins were being reset by board init; fixed), jack sense reads 1 with a plug in, volume knob reads 0-1000; 12 motor channels at 100 % ran clean (no motors fitted). Noise: on USB power the pad LEDs' dimming (~940 Hz at half white) reaches the jack through the shared 5 V (less on the 12 V supply); to try: a ferrite and 47-100 µF at the amp's 5 V pin (U19 pin 14). Keys, encoder, wheel and lights still to test by hand. 2026-12-18: one core 1 crash while idle (undefined instruction at valid code in the limiter, image CRC matched; the fault record keeps it); it stays at 230.4 MHz. |
