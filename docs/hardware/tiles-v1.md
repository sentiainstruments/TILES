# TILES v1 (First Edition)

**The actual release is PCB1 V2 / PCB2 Rev A1, ordered 2026-11-29.** Previous First Edition concept notes are superseded. The prototype Rev A0 map is not the pinout of the new board.

Start with the [production hardware specification](first-edition.md) and the [pin-by-pin signal paths and revision delta](first-edition-signal-paths.md). The authoritative machine-readable sources are the [board map](sentia_tiles_board_map_first_edition.json), [BOM](first-edition-bom.json) and [routed netlist](first-edition-netlist.json). These were checked against the production CAD/Gerbers, not inferred from firmware.

- Shift: EC12D1524403, GP14/15 phases, push on U16 P05, with its own RGB pixel after the four underglow pixels.
- Scroll: SRBE110301, GP16/17 phases, inward push on U16 P06. No low-profile footprint substitution.
- Volume: RK09K1110A0J, 10 kΩ linear; GP27/ADC1, no click, digital gain before I2S.
- U16: TCA9555 at I2C1 `0x21`, in addition to the existing U12 TCA9554 at `0x20`. Five function buttons, Shift click, wheel click and jack detection on P00…P07.
- DAC: PCM5102APWR; GP9 DIN, GP18 BCK, GP19 LRCK. GP28 shared active-low mute/amp disable. Jack detection is P07 of U16, not a Pico GPIO. See [audio output](audio-output.md).
- All 24 pad mappings and FPC signal order are unchanged. Preserve separate build targets for the existing Rev A0 boards and the new board.

Firmware built against Rev A0, simulated control events, and earlier control-design notes may still describe old assignments. They are not evidence of an implemented First Edition driver. The released hardware has no volume-click event; any standalone behavior depending on a volume-pot click must be assigned to a real control in a separate owner-approved firmware decision. Do not arbitrarily remap gestures. The First Edition physical hardware has not yet been bench-qualified.
