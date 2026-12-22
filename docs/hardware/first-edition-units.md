# First Edition units

Each board's name, its chip ID (the USB serial; `TILES_SERIAL` for
`tools/flash.sh` and `tools/bringup.py`) and where its bring-up stands.
Reports from `tools/bringup.py` are saved in `dist/bringup/` (not in git).

| Unit | Chip ID | First flashed | Bring-up |
|---|---|---|---|
| TILES-FE-01 | `FA31A5C17CECE8E8` (RP2350 A2) | 2026-12-15, First Edition build as unit 5 | Pads not connected. All chips and all 24 Hall sensors answer, no fault. 2026-12-16: the stereo out plays on headphones (the I2S pins were being reset by board init; fixed), jack sense reads 1 with a plug in, volume knob reads 0-1000; 12 motor channels at 100 % ran clean (no motors fitted). Noise: on USB power the pad LEDs' dimming (~940 Hz at half white) reaches the jack through the shared 5 V (less on the 12 V supply); to try: a ferrite and 47-100 µF at the amp's 5 V pin (U19 pin 14). Keys, encoder, wheel and lights still to test by hand. 2026-12-18: one core 1 crash while idle (undefined instruction at valid code in the limiter, image CRC matched; the fault record keeps it); it stays at 230.4 MHz. 2026-12-21: 30 min soak at 230.4 MHz (phrases, four heavy tracks with drums and pressure, minute-long idles, program read back every 30 s): no restart or fault, 62 of 62 read-backs matched, 0 underruns, peak load 80 %, 21-25 C. Then at 307.2 MHz and 1.25 V (flash at a quarter, 4 half-cycles late): program read back identical, bring-up check 12 of 12, all 16 factory sets struck and leaned with 0 underruns and no note lost (worst load 81 %), a 30 min soak with tilt storms on hybrids (no restart or fault, 61 of 61 read-backs matched, 0 underruns, peak 83 %, 27.6-29 C; the stereo out not listened to). |
