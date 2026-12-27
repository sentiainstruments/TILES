# midi/

Musical I/O and the USB device itself: USB-MIDI (four ports), DIN MIDI in
and out, and the MPE wire protocol. Configuration and calibration traffic
never goes over MIDI; that's `usb_vendor/`.

| File | What it is |
|---|---|
| `usb_device`, `usb_descriptors.c`, `tusb_config.h` | The composite USB device: CDC console, MIDI (4 cables), vendor (settings), picotool reset interface, and USB audio, in and on the First Edition out (last, so the others keep their interface numbers; `../audio/README.md`). MS OS 2.0 descriptors give Windows WinUSB for the vendor and reset interfaces. |
| `product_identity.h` | USB VID/PID, firmware version, SysEx manufacturer ID, all in one place. **The USB ID is a test ID and must be replaced before any unit ships.** |
| `midi_ports.h` | The ports: MAIN (cable 0, "MIDI"), DAW (cable 1, "DAW"), PARTS (cable 2, "Parts"), JACKS (cable 3, "Jacks"), DIN. |
| `midi_out` | Every outgoing message, including the MPE zone setup (RPN 6 + RPN 0), per-note setup, panic, DAW-only CCs and SysEx. Channel messages are also copied to TILES's own sound (`../audio/`). |
| `midi_in` | The one reader of all MIDI input. It parses each source with its own parser (running status, SysEx, Real-Time) and fires callbacks. |
| `usb_midi_packet` | USB-MIDI 1.0 packet packing, used instead of TinyUSB's byte-stream API. Pure, tested. |
| `din_midi`, `din_midi_queue`, `din_midi_tx.pio` | DIN: a PIO UART out, UART0 in, and the hardware-free queues (coalescing, running status, Real-Time priority). The queues are pure and tested. |
| `identity` | Answers the standard MIDI Identity Request. |

## Ports

| Port | Carries | macOS / Live name |
|---|---|---|
| MAIN | Notes, MPE, pedals, clock and transport Start/Stop, Identity; show-link SysEx in (`../services/README.md`, "Show link") | "SENTIA TILES 2 MIDI" / "SENTIA TILES 2 (MIDI)" (unit 2) |
| DAW | Only the Ableton control surface script: Scene Launch and transport CCs out; clip/scene SysEx and TILES DISPLAY echo notes in | "SENTIA TILES 2 DAW" / "SENTIA TILES 2 (DAW)" (unit 2) |
| JACKS | The TRS jacks as the computer's MIDI interface, below | "SENTIA TILES 2 Jacks" / "SENTIA TILES 2 (Jacks)" (unit 2) |
| DIN | Everything MAIN and PARTS carry, and what the computer sends to JACKS | TRS jack |

The DAW port exists so script traffic never reaches an instrument track,
the same way Launchkey, Push and KeyLab do it. Setup in Live:
`../../../daw-integration/README.md`.

## TILES as a MIDI interface

The Jacks port gives the computer the two TRS jacks, both boards, both
modes. TILES keeps using them itself at the same time.

- **IN jack to the computer:** every message as it came (channel
  messages, SysEx of any length, System Common, clock); Active Sensing
  stays behind. TILES still follows it as before (clock, notes).
- **Computer to OUT jack:** joined with what TILES plays. Bend, pressure
  and the continuous CCs are coalesced like TILES's own when the wire is
  behind; everything else goes out in order. TILES itself doesn't play
  what arrives on this port.
- **A SysEx stays whole.** TILES's notes wait for its end (32 messages; if
  more come the SysEx is cut there, F7, so playing wins). One that stops
  half way is ended after 300 ms.
- **Pace:** the computer's messages wait in USB once 64 bytes (20 ms) are
  ahead of them on the wire. USB has one pipe for all four ports, so
  while a long SysEx goes out, the other ports' input waits behind it.
- **Checked** on a board with the OUT queue fed back into the IN queue:
  45 KB of random messages and SysEx back byte for byte at the wire's
  full 3.1 KB/s, a note there and back in 1-1.5 ms. Not yet through a cable.
  `midi.jacks` in `tools/tiles_control.py info` counts the packets.

## MPE

A single Lower Zone. Channel 1 is the Master Channel (zone RPNs, pedals;
all notes when MPE is off). Channels 2-9 are Member Channels, one per
held note, all 8 in the zone (a part could claim some, none does); the
channel map is `../services/midi_channels.h` and per-note allocation is
`../services/mpe_alloc.h`. Conformance to MMA RP-053:

- The zone is declared with RPN 6, always followed by RPN 0 (pitch bend
  range 48, also sent on each member: MPE's own default, so a receiver
  that ignores RPN 0 bends as far as TILES does). MPE off: 12, on
  channel 1. How far a full side tilt goes inside it is
  `expression.pitch_bend_range`, 1-12 semitones (3). The zone is re-declared only when idle, because a zone
  change stops notes.
- Before each Note-On the channel's bend is recentered and its pressure
  zeroed (only if needed). At Note-Off nothing is reset, so tails ring
  as played.
- Pressure is Channel Pressure (not Poly Aftertouch). Release velocity
  is real. CC74 is the tilt away from the player. With
  `expression.pressure_mode` on `aftertouch`, USB and DIN get other
  pressure than TILES's own sound (`tiles_midi_send_pressure()`).
- Pedals go on the Master Channel only. Panic is the one broadcast.

## USB details worth knowing

- `tud_task()` must run every pass (linking `tinyusb_device` turns off
  the SDK's background task): core 0 calls `tiles_usb_task()`, which runs
  it in Rev A0's controller mode; otherwise core 1 owns it
  (`../audio/README.md`) and the call does nothing. Never call
  `tud_task()` directly on core 0.
- USB writes wait for FIFO room for up to 5 ms, pumping `tiles_usb_task()`,
  then give up and log. They never block indefinitely.
- On macOS, a device that once enumerated with a different port layout can
  leave stale entries in CoreMIDI; the cleanup is in
  `../../../daw-integration/README.md`.

## DIN details worth knowing

- Output is 31,250 baud, about 1 ms per message. Notes and ordinary CCs
  are reliable and ordered. Bend, pressure and continuous CCs are
  coalesced to the latest value, and a channel's pending values flush
  before its next note.
- Running status is on (DIN only). Active Sensing is sent after 250 ms
  of silence.
- TRS polarity defaults to Type A and changes only through the
  `midi.din_trs_type` setting; it is never auto-detected. Type A = GP0
  is inferred from the handoff docs, so check it first if a Type A
  device hears nothing.
- TILES sends no SysEx or System Common of its own to DIN; the computer
  may, through the Jacks port.

## Tests

`firmware/test/`: `test_midi_in.c`, `test_usb_midi_packet.c`,
`test_din_midi_queue.c` (plus `pio_sim_din_tx.py` for the PIO program)
and `test_identity.c`.

## History

`HISTORY.md` holds the full development log: the MPE pitch bend range
saga, the USB truncation and stuck-sustain fixes, DIN bring-up, the
USB ID change and the two-port split.
