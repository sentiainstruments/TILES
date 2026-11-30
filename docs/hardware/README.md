# TILES hardware revisions

Choose the hardware revision before developing or flashing firmware. The GPIO and button-expander assignments are not interchangeable.

| Revision | Human-readable specification | Machine-readable reference |
|---|---|---|
| **First Edition (PCB1 V2 / PCB2 Rev A1)**, ordered 2026-11-29 | [Production hardware specification](first-edition.md), [Physical signal paths and revision delta](first-edition-signal-paths.md) | [Board map](sentia_tiles_board_map_first_edition.json), [BOM](first-edition-bom.json), [Main routed netlist](first-edition-netlist.json), [Pad routed netlist](first-edition-pad-netlist.json) |
| **Pre-production Rev A0**, 2026-08-01 | [Firmware handoff](SENTIA_TILES_FIRMWARE_HANDOFF.md), [bring-up guide](SENTIA_FIRMWARE_CODEX_START.md) | [Rev A0 board map](sentia_tiles_board_map_v1.json) |

The First Edition specification records the actual released EasyEDA circuit, not earlier component proposals or firmware work in progress. Where older design notes describe proposed controls or audio circuitry, use the First Edition specification for the new hardware. The Rev A0 documents and [current measurements](current-measurements.md) remain references for the existing prototype. The new board is ordered, not yet bench-qualified. The new board map is release documentation, not a change to the shared protocol or an automatically selected firmware target.
