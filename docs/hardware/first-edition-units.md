# First Edition units

Each board's name, its chip ID (the USB serial; `TILES_SERIAL` for
`tools/flash.sh` and `tools/bringup.py`) and where its bring-up stands.
Reports from `tools/bringup.py` are saved in `dist/bringup/` (not in git).

| Unit | Chip ID | First flashed | Bring-up |
|---|---|---|---|
| TILES-FE-01 | `FA31A5C17CECE8E8` (RP2350 A2) | 2026-12-15, First Edition build as unit 5 | Pads not connected. All chips and all 24 Hall sensors answer, no fault; stereo out runs in standalone mode. Keys, encoder, wheel, volume, jack, lights, tone and 12 V still to test by hand. |
