# protocol/

The **first, deliberately narrow version** of the USB vendor protocol --
a plain-text settings GET/SET, covering only the
runtime toggles the firmware already built with a companion-app hook in
mind. It is **not** the fuller protocol `docs/protocol/README.md`'s own
design notes describe (pad remap, guided per-pad calibration, live 24-pad
XYZ streaming at ~120Hz, profile read/write, firmware update) -- those
are real, still open, and this version deliberately doesn't try to
answer their harder questions (binary framing, sequence IDs/streaming,
versioning, schema-based encoding). Scoped and confirmed this way on
purpose: prove the USB vendor interface and a real settings round-trip
work at all, over the simplest protocol that could possibly work, before
investing in the bigger design.

## Transport

A dedicated USB vendor-class interface (interface string "SENTIA TILES
Control"), separate from both the CDC diagnostics console and the MIDI
interface -- implemented in `../../firmware/src/usb_vendor/usb_vendor.c`.
Full-speed bulk endpoints, 64-byte packets.

The device's USB ID is `firmware/src/midi/product_identity.h`'s: the
pid.codes TEST ID `0x1209:0x0001` while TILES is pre-production (in-house
use only -- it must become a real allocated ID before any unit is given
out; that file says how). Firmware before 2026-09-29 used `0x2E8A:0x100A`,
a Raspberry Pi product ID that turned out to be allocated to another
company's board. A host should identify TILES by the interface string, not
the ID alone. On Windows the interface binds to Microsoft's WinUSB driver
automatically (Microsoft OS 2.0 descriptors, device interface GUID
`{8cfdc7ad-aecd-411d-9610-df8c9929713c}`) -- no driver install; not yet
tested on a Windows machine.

## Wire format

Plain ASCII text, one command per line, newline-terminated (`\n`; `\r`
is also accepted and treated the same as `\n`, so a naive line-based
terminal on either line-ending convention works unmodified):

```
LIST\n                    every setting: one <key>=<value> line each, then OK
GET <key>\n               the value as one line, or ERR unknown-key
SET <key> <value>\n       OK, or ERR unknown-key / bad-value / out-of-range
RESET <key>|ALL\n         one setting (or every one) back to its default: OK / ERR unknown-key
SAVE\n                    write unsaved changes to flash now: OK / ERR save-failed-<why>
REBOOT BOOTSEL\n          reboot into the ROM bootloader for reflashing (no reply -- see below)
REBOOT APP\n              plain warm restart back into this firmware: OK
SCHEMA\n                  one line per setting describing it, then OK (see below)
INFO\n                    unit=, firmware=, power, settings-store and content-store status, as key=value lines, then OK
SCALES\n                  every custom scale on the device, one line each, then OK (see "Custom scales")
SCALE GET <slot>\n        one custom scale's line, then OK; or ERR bad-slot / empty
SCALE PUT <slot> <name> <intervals> [pack=<id>] [item=<id>] [version=<n>]\n
                          save a custom scale into slot 1-9 (saved before OK)
SCALE DELETE <slot>\n     empty a slot: OK (also when already empty)
CONTENT LIST\n            every record in the content store, one line each, then OK
CONTENT CLEAR\n           wipe the content store (every custom scale, the menus' order): OK
MENU MODES\n              the mode menu: 4 lines `row <r>` of 6 pads, a mode's name or `-`, then OK (see "Menus")
MENU MODES <pad> <name|->\n  put a mode on pad 1-24 (what was there takes its old pad), or `-` to empty
                          the pad: OK (saved), or ERR bad-pad / unknown-mode / melodic-stays
MENU SOUNDS\n             the sound menu: 6 lines `page <p>` of 24 pads, a preset slot 1-144 or `-`, then OK
MENU SOUNDS <position> <slot|->\n  put slot 1-144 at position 1-144 (page by page, row by row; what was
                          there takes its old place), or `-`: OK (saved), or ERR bad-position / bad-slot
MENU DRUMS\n              the drum pads in reading order, a drum 1-8 each, one line `drums ...`, then OK
MENU DRUMS <pad 1-8> <drum 1-8>\n  put a drum on a drum pad (swapped with what was there): OK (saved),
                          or ERR bad-pad / bad-drum
MENU RESET <MODES|SOUNDS|DRUMS>\n  that one back to how TILES ships: OK
SAMPLE LIST\n             the drum sampler's 8 slots, one line each, then OK (see "Drum samples")
SAMPLE BEGIN <slot> <channels> <frames> <crc32> <name>\n
                          load a slot: OK <bytes>, then the audio as raw bytes, then OK / ERR
SAMPLE DELETE <slot>\n    empty a slot: OK (also when already empty); ERR playing as BEGIN
SAMPLE PLAY <slot> [velocity]\n  hit a slot in TILES's own sound: OK
MIRROR\n                  the mode, open screen, octave, key, scale and pads, one line (see "MIRROR")
MIRROR KEYS\n             the same, and the held keys and their lights
WAVETABLE LIST\n          the 8 imported wavetables (`<n> <name>` or `<n> empty`), then OK (see "Wavetables")
WAVETABLE BANKS\n         every wavetable a sound can read (`<bank> <name> factory|imported`, `<bank> empty`), then OK
WAVETABLE GET <slot>\n    an imported one: `bytes=16384`, then hex lines (48 bytes each), then OK; ERR empty / slot-1-8
WAVETABLE PUT <slot> <crc32 hex> <name>\n
                          import one: OK 16384, then 16,384 raw bytes, then OK / ERR
WAVETABLE DELETE <slot>\n empty a slot: OK (also when already empty)
SYNTH WAVETABLE\n          each track's wavetable (`track <t> <bank>`, `-` for an FM, bowed or tape sound), then OK
SYNTH WAVETABLE <track> <bank>\n  the track's sound reads that wavetable now, in RAM only: OK, OK building
                          (~0.3 s), or ERR unknown-wavetable / no-wavetable / full (the other tracks
                          hold every wavetable slot) / busy (its last change still switching)
SYNTH LIST\n              the preset slots holding a sound (`<slot 1-144> <name>`), then each track's
                          (`track <t> <name>`), then OK
SYNTH PATCH <track> <slot|name>\n  give track 1-4 a preset slot's sound: OK, or ERR unknown-patch
                          (an empty slot) / track-1-4 / busy (the last change still
                          switching, or the other tracks hold every wavetable slot);
                          a sound whose wavetable isn't in RAM switches ~0.2 s after OK
PRESET LIST\n             the preset slots holding a sound (`<slot> <name> factory|stored`), then OK (see "Presets")
PRESET GET <slot>\n       a slot's record (1-144): `bytes=508`, then hex lines (48 bytes each), then OK; ERR empty
PRESET PUT <slot> <crc32>\n  write a slot: OK 508, then the 508-byte record as raw bytes (crc32 = zlib's of
                          them), then OK or ERR crc / record / flash / timeout; ERR playing while the
                          clock runs or TILES sounds
PRESET CLEAR <slot>\n     a slot back to its factory sound (or empty): OK; ERR playing as PUT
SYNTH MIDI <status hex> <data1> [data2]\n  a channel message (80-EF) to the synth only, not sent out: OK
SYNTH BANK\n              the DX7 bank's voices (`<n> <name>`, 1-32), then OK; ERR no-bank
SYNTH BANK PUT <crc32 hex>\n  load a DX7 32-voice bank: OK 4104, then the 4,104-byte sysex as raw
                          bytes (F0 43 0n 09 20 00 ... checksum F7; crc32 = zlib's of all of them),
                          then OK or ERR not-a-dx7-bank / checksum / crc / flash / timeout;
                          ERR playing while the clock runs or TILES sounds
SYNTH VOICE <track> <n>\n  track 1-4 plays the bank's voice n (1-32): OK, ERR no-bank / busy
SYNTH BENCH\n              one voice of each sound timed: `<name> <cycles per sample>` lines, then each effect's
                          (`fx-<chorus|delay|reverb|drive|crush|pump|resample|clear|master> <cycles>`, only while no app
                          streams; resample: the plate's and delay's half-band down and up; clear: the clear chorus;
                          master: the master stage), then OK
                          (core 0 pauses ~5 ms an item)
SYNTH FX\n                 each track's effects (`track <t> reverb=<0-100> delay= chorus= drive= dark= crush= pump=
                          resonator=`, track 5 the drums),
                          then the shared ones' settings (`bus <name>=<value>`), then OK
SYNTH FX <t|BUS> <name> <value>\n  set one: a track 1-5's (reverb delay chorus drive dark crush pump resonator, 0-100; its
                          sound's again when the sound changes) or the shared ones' (decay damping mod tone
                          feedback echo-verb chorus-rate chorus-depth pump-release resonator-decay 0-100, predelay in ms,
                          time in sixteenths): OK, or ERR unknown-fx / busy
TEST LEDS <0-100>\n       bench only: every LED white at that % (current measurement)
TEST MOTORS <n> [duty%]\n bench only: pads 1..n's motors for 8 s
TEST MOTOR <pad> [duty%]\n bench only: one pad's motor (1-24) for 1 s
TEST MODE <name>\n        bench only: switch mode (melodic duet sequencer bass ableton drums volca prism bounce ripples sand orbits cradle deck show arp)
TEST FEEL <strike> <follow> <edge>\n  every sound felt like this (0-100 each), for an editor's sliders, until TEST FEEL OFF
                          or a restart: OK (Presets, "Feel")
TEST AMP <ON|AUTO>\n      bench only, First Edition: the stereo out held on in silence, or on with the sound: OK
TEST DECK <what>\n        bench only, standalone's recorder without the pads: STEP <track 1-5> <row 1-8> <step 1-128>,
                          PLAY <track> <row>, REC [<track> <row>], CLEAR <track> <row>, LEVEL <track> <0-100>,
                          NOTE <pitch> <velocity, 0: off>, HITS <n>, METRONOME, TICKS, STOP: OK and what it did; STATE: `playing ...`
TEST OFF\n                bench only: back to normal
INPUT ENC TURN <n>\n      the encoder turned n clicks (+-100, + is clockwise), as by hand: OK
INPUT ENC <DOWN|UP|CLICK>\n  its push: OK
INPUT POT <0-1000>\n      the volume knob, until it is next turned: OK
PROBE\n                   which chips answer, the Hall sensors and the controls as read, then OK (tools/bringup.py)
TOUCH\n                   every pad's touch: pad=<p> touched=<0|1> filtered=<n> baseline=<n> delta=<n>, key=1 for
                          a pressed key with no finger sensed, then OK
HAPTICS\n                 the motors' state and each pad's counts, then OK; HAPTICS RESET clears the counts.
                          crowded=<n>: struck with no motor free in time, so no knock; drive=<0-1>: now
FLASH CRC\n               the program read back from flash uncached (~0.1 s): crc=<zlib CRC-32 hex>
                          bytes=<n>; equal to the build's .bin's while the flash timing holds
FAULT CLEAR\n             forget the crash INFO reports as fault.saved (a flash write, the sound
                          paused ~50 ms): OK / ERR flash
CAPTURE START <pad>\n     record pad 1-24's raw Hall readings, one per pass (~8 s max): OK
CAPTURE WATCH <pad>\n     the same, never stopping: keeps the newest 4000, skips passes that
                          only repeat the last (the studio): OK
CAPTURE STOP\n            stop recording: OK (the records stay readable)
CAPTURE RELEASE\n         the records' memory back to TILES's reverb and delay, quiet since the first
                          START/WATCH (START/WATCH answer ERR memory-busy if they couldn't have it): OK
CAPTURE STATUS\n          pad=<p> running=<0|1> count=<n> max=<m> watching=<0|1> total=<seq>
                          bend mode=<m> sensitivity=<s> bx=<b> by=<b> strokes=<n>
                          (the pad's bend setup when recording started), then OK
CAPTURE READ\n            every record held, one line each, then OK:
                          t_ms,x,y,z,depth,smoothed_depth,bend,flags,state,velocity,aftertouch,
                          strike_ms,peak_depth (firmware/test/captures/README.md)
CAPTURE READ <from>\n     seq=<first>, then up to 300 records from sequence number <from>
                          on (smoothed_depth to 0.1), then OK; ask again from first + rows
HALL\n                    every pad now, one line each, then OK:
                          pad,x,y,z,depth,valid,touched,rest_z,rest_confirmed,sensor_ok,depth_gain
BEND PATHS\n              every pad's learned press path, then OK: pad=<p> bx=<b> by=<b> strokes=<n>
BEND RESET\n              forget every learned press path: OK
TUNE\n                    live tuning (firmware/src/services/tune.h), one line per key, then OK:
                          key=<k> value=<v> default=<d> min=<m> max=<M> group=<g>
TUNE SET <key> <value>\n  OK | ERR unknown-key | bad-value | out-of-range | conflict (breaks an
                          order the code needs, e.g. key.up_depth >= strike.depth)
TUNE RESET [<key>]\n      one key, or every key, back to its default: OK
```

`TUNE` values are the feel constants (sensor averaging and the automatic
per-pad depth gain, strike, velocity, pressure, key, bend, vibrato, press
path learner). They apply at once and are **never saved**: a
board boots with the defaults compiled in. The calibration studio
(`tools/studio/`) is the tool for them; values that work become the defaults
in the code.

`SET`/`RESET` apply **immediately** and are saved to flash **automatically** ~2 s
after the last change, only while no pad is being touched (a flash write stalls
the firmware for tens of ms). `SAVE` skips the wait -- don't send it mid-phrase.

Errors: `bad-value` = not parseable as the setting's type (`1.5x`, `true` for a
bool); `out-of-range` = parsed but outside the setting's range, or an unknown
enum name. A value never partially applies.

No binary framing, no capability negotiation -- a command is answered by
exactly the response(s) it produces, in order, before the next command is
read (the device won't start the next command until the previous response
has been fully sent). Good enough for occasional, human- or script-driven
settings changes; genuinely insufficient for high-rate telemetry (live sensor
streaming), deferred to whatever protocol version eventually covers that.
Replies can be long (SCHEMA is
~5 KB; LIST, SCHEMA, SCALES and CONTENT LIST are streamed, so they have no
size limit) and arrive across many 64-byte USB packets: **read lines, not
packets**, and read until the final `OK` (or an `ERR` line).

### Request tags (firmware 0.3.7+)

A command may start with a tag, `@` plus 1-16 of `A-Z a-z 0-9 _ -`, and a
space. Every line of its reply then starts with the same tag:

```
@7 GET pedal.mode\n      ->  @7 sustain
@8 LIST\n                ->  @8 pedal.mode=sustain  ...  @8 OK
@9\n                     ->  @9 ERR missing-command
@a+b GET x\n             ->  ERR bad-tag   (untagged: the tag couldn't be read)
```

Untagged commands are answered untagged, exactly as before. Tags let a host
match every line to its request and skip lines that aren't its answer --
for instance the rest of a long reply that was still streaming when the
previous app quit (the device can't tell the interface was released, so
those lines wait for the next reader). Replies still come in command order;
a host that reads from several places at once should still send one command
at a time (the companion app queues them: `companion-app/src/main/usb.ts`).
Firmware before 0.3.7 answers a tagged command `ERR unknown-command`,
untagged; a host can fall back to plain commands on that.

Don't write a batch of commands without reading: the device stops reading
while a reply waits to be collected, so the write stalls and can time out
partway through a line. From 0.3.8 a partial line (no newline yet) is
dropped after 1 s with nothing arriving while the device waits for input,
so a half-sent command can't glue itself onto the next one.

### REBOOT

Real feedback: "will we be able to flash updates without putting the board in
bootloader mode" -> "yes add the software reboot command." `REBOOT BOOTSEL`
puts the device in the RP2350's ROM USB bootloader (for reflashing); the
device does its best to get an `OK` out first, but don't rely on seeing it --
it may vanish from USB before the reply arrives, and the correct client
behaviour is to treat that disconnect as success, not a failure, and wait for
a device in BOOTSEL mode to reappear. `REBOOT APP` is a plain warm restart
back into the same firmware and always replies `OK` normally.

This is the software/scriptable path. `picotool load -f` and `picotool
reboot -u` don't need either command -- the device also exposes a standard
USB reset interface (a fourth, separate composite interface; see
`firmware/src/midi/README.md`) that `picotool` already knows how to drive
without any app-level protocol at all.

### SCHEMA

Everything a UI needs to build a control for a setting, so an app never
hard-codes the list:

```
id=256 key=pedal.mode type=enum values=sustain|expression default=sustain
id=513 key=expression.pitch_bend_sensitivity type=float min=0.00100000 max=1.00000 default=0.065000
id=514 key=expression.aftertouch_sensitivity type=uint min=1 max=65535 default=1350
id=768 key=cv_gate.enabled type=bool default=0 persist=0
```
`type` is `bool|uint|int|float|enum|color`; `persist=0` marks a setting that is
never saved (it boots at its default every time). A few tuning settings are
left out of SCHEMA (the app shows no control for them) but answer GET, SET
and LIST as usual: `features.harmonics.*`. A `color` line has no
min/max: `id=1792 key=color.root type=color default=660066`. `id` is permanent (what a future
binary protocol will use); `key` is the human name.

## Key catalog

Booleans are the literal text `0` or `1`. Floats round-trip through
`%.6f`/`strtof`. Ranges are what the device accepts (a SET outside them is
refused, not clamped); the default is whatever the owning module boots with --
`SCHEMA` reports it.

| Id | Key | Type | Range / values | Default | Saved |
|---|---|---|---|---|---|
| 0x0100 | `pedal.mode` | enum | `sustain`, `expression` | `sustain` | yes |
| 0x0101 | `pedal.polarity` | enum | `normally_open`, `normally_closed` | `normally_open` | yes |
| 0x0102 | `pedal.sustain_style` | enum | `synth` (pedal sends CC64, the synth sustains -- standard), `hold` (no CC64; TILES keeps real notes on until the pedal lifts, so harmonic plucks still release) | `synth` | yes |
| 0x0200 | `expression.mpe_enabled` | bool | | `1` | yes |
| 0x0201 | `expression.pitch_bend_sensitivity` | float | 0.001 - 1.0 (how far a key leans to a side, as a cosine, for the whole bend) | `0.065` | yes |
| 0x0202 | `expression.aftertouch_sensitivity` | uint | 1 - 65535 (full-scale depth) | `1350` | yes |
| 0x0203 | `expression.pitch_bend_mode` | enum | `legacy` (Alpha 6.6), `cosine` (direction cosine per sample), `path` (each pad's learned press path subtracted first); new notes use it | `path` | yes |
| 0x0204-0x020D | `expression.curve.<velocity\|aftertouch\|pitch_bend\|release\|tilt>.<low\|high>` | float | 0 - 1: the curve's output at 1/3 (`low`) and 2/3 (`high`) of its input (see "Response curves") | `0.333333`, `0.666667` (straight) | yes |
| 0x020E | `expression.tilt_sensitivity` | float | 0.001 - 1.0 (the same for the lean away from the player: slide, CC74) | `0.065` | yes |
| 0x020F | `expression.pressure_mode` | enum | `full_press` (pressure is the whole press, the strike included), `aftertouch` (0 as the note sounds, then what the hand adds); MIDI and CV only, TILES's own sounds always count from the strike | `full_press` | yes |
| 0x0210 | `expression.tilt_away_gain` | float | 0.5 - 3.0 (the lean away counts this many times) | `1.0` | yes |
| 0x0211 | `expression.pitch_bend_range` | uint | 1 - 12 (semitones a whole side tilt bends, in TILES's own sound and in a receiver alike; the MIDI bend range itself stays 48 with MPE, 12 without) | `3` | yes |
| 0x0300 | `cv_gate.enabled` | bool | | `0` | **no** -- boots off, every time |
| 0x0301 | `cv_gate.pitch.volts_per_semitone` | float | 0.001 - 1.0 | `0.0833333` (1V/oct) | yes |
| 0x0302 | `cv_gate.pitch.reference_note` | int | 0 - 127 (MIDI note at 0V) | `0` | yes |
| 0x0303 | `cv_gate.pitch.zero_trim_volts` | float | -2.5 - 2.5 | `0.0` | yes |
| 0x0304 | `cv_gate.pitch.gain_trim` | float | 0.5 - 2.0 | `1.0` | yes |
| 0x0305 | `cv_gate.pressure.full_scale_volts` | float | 0.1 - 10.0 | `10.0` | yes |
| 0x0306 | `cv_gate.pressure.zero_trim_volts` | float | -2.5 - 2.5 | `0.0` | yes |
| 0x0307 | `cv_gate.pressure.gain_trim` | float | 0.5 - 2.0 | `1.0` | yes |
| 0x0400 | `look.idle_baseline_percent` | uint | 0 - 100 | `50` | yes |
| 0x0405 | `look.echo_sustain_tint_percent` | uint | 0 - 100 | `35` | yes |
| 0x0406 | `look.echo_secondary_g_percent` | uint | 0 - 100 | `18` | yes |
| 0x0407 | `look.echo_secondary_b_percent` | uint | 0 - 100 | `12` | yes |
| 0x0408 | `look.echo_flash_ms` | uint | 0 - 2000 (0 = no flash) | `180` | yes |
| 0x0409 | `look.pressure_hue_degrees` | uint | 0 - 90 (0 = off) | `40` | yes |
| 0x040A | `look.bend_dim_percent` | uint | 0 - 90 (0 = off) | `50` | yes |
| 0x040B | `look.led_intensity_percent` | uint | 0 - 100 (0 = off) | `100` | yes |
| 0x040C | `look.play_effect` | enum | `off`, `afterglow`, `ripple`, `cross`, `halo`, `warmth`, `prism_ripple`, `touch_colour`, `heatmap`, `fireworks`, `rise`, `ink` (the light effect while playing; Feel menu, circle + square) | `off` | yes |
| 0x0500 | `midi.din_trs_type` | enum | `a`, `b` (TRS polarity of DIN MIDI OUT) | `a` | yes |
| 0x0501 | `midi.clock_lead_ms` | uint | 0 - 50 (ms early that pulses come through when following a DAW's clock, so the notes they trigger land on its grid; 0 = off) | `15` | yes |
| 0x0502 | `midi.parts_port` | enum | `parts` (the sequencer, drums, Volca, Bouncing notes, chords and games on their own USB port, "Parts"), `main` (all on the MIDI port) | `parts` | yes |
| 0x0600 | `features.melodic_harmonics` | bool | | `1` | yes |
| 0x0601 | `features.harmonics.arm_ms` | uint | 0 - 1000 (ms a struck note is held alone before other touches may pluck); not in SCHEMA | `150` | yes |
| 0x0602 | `features.harmonics.confirm_ms` | uint | 0 - 500 (ms a touch waits before plucking); not in SCHEMA | `40` | yes |
| 0x0603 | `features.harmonics.press_depth` | uint | 1 - 1000 (Hall depth, rest 0 / strike 150, above which a touch counts as a real press, not a harmonic); not in SCHEMA | `128` | yes |
| 0x0700 | `color.root` | color | `RRGGBB` or `none` | `660066` (Sentia pink) | yes |
| 0x0701 | `color.third` | color | `RRGGBB` or `none` | `none` (no highlight) | yes |
| 0x0702 | `color.fifth` | color | `RRGGBB` or `none` | `240066` (violet) | yes |
| 0x0703 | `color.note` | color | `RRGGBB` or `none` | `363636` (dim white) | yes |
| 0x0704 | `color.accidental` | color | `RRGGBB` or `none` | `000000` (dark) | yes |
| 0x0705 | `color.custom_pads` | bool | | `0` | yes |
| 0x0710 - 0x0727 | `color.pad.01` ... `color.pad.24` | color | `RRGGBB` or `none` | `none` | yes |
| 0x0800 | `modes.duet` | bool | | `1` | yes |
| 0x0801 | `modes.sequencer` | bool | | `1` | yes |
| 0x0802 | `modes.drums` | bool | | `1` | yes |
| 0x0803 | `modes.song` | bool | inert: Song mode was removed, the id stays taken | `1` | yes |
| 0x0804 | `modes.prism` | bool | | `1` | yes |
| 0x0805 | `modes.bass` | bool | | `1` | yes |
| 0x0806 | `modes.ableton` | bool | | `1` | yes |
| 0x0807 | `modes.volca` | bool | | `1` | yes |
| 0x0808 | `modes.bounce` | bool | | `1` | yes |
| 0x0809 | `modes.cradle` | bool | | `1` | yes |
| 0x080A | `modes.sand` | bool | | `1` | yes |
| 0x080B | `modes.ripples` | bool | | `1` | yes |
| 0x080C | `modes.orbits` | bool | | `1` | yes |
| 0x0900 | `layout.melodic` | enum | `rows` (the default), `columns`, `fourths`, `keys`, `fifths`, `tonnetz`, `quarter_tones` (melodic mode's note layout; Feel menu, circle + triangle; firmware/src/services/note_map.h) | `rows` | yes |
| 0x0A00 | `seq.lock` | enum | `off`, `bar`: a sequencer lane or the drums started while others play joins on the next step at the step it would be on had it played from the song's top, and stays there (16-step patterns share the bar line). No hardware gesture (firmware/src/services/op_mode.h) | `off` | yes |
| 0x0A01 | `steps.hear_pitch` | bool | a step's notes sound as they are picked or turned (standalone) | `1` | yes |
| 0x0A02 | `record.count_in` | uint | 0 - 4 (bars of clicks before a take from stopped) | `1` | yes |
| 0x0A03 | `record.time_signature` | enum | `4/4`, `3/4`, `5/8`, `6/8`, `7/8` (a new one waits until nothing plays) | `4/4` | yes |
| 0x0A04 | `record.metronome` | bool | clicks through a take | `1` | yes |
| 0x0A05 | `record.quantize` | uint | 0 - 100 (how much of a note's distance from its step is taken off as it plays; the take keeps its own timing) | `80` | yes |
| 0x0B00 | `device.mode` | enum | `controller` (MIDI/MPE, settings, console; TILES's own sound off), `standalone` (adds TILES's own sound and a stereo USB audio input). The First Edition also plays the computer's sound out of its jack, in both. A change saves the settings and restarts TILES (the USB descriptor differs); tapping triangle during the boot animation switches it too. Read from flash before USB starts, so the id must never change (firmware/src/services/device_mode.h) | `standalone`; Rev A0 `controller` | yes |

Ids `0x0401`-`0x0404` (`look.natural_pad_percent`, `look.root_pad_percent`,
`look.fifth_pad_percent`, `look.fifth_red_tint_percent`) were retired in
firmware 0.2.7: the colour scheme below replaced them, with the same look as
its default. A saved value for one of them is ignored.

The `look.*` values are whole percent of the **fixed** LED brightness ceiling
(50% USB-only / 90% external power) -- no setting can raise the ceiling itself.
See `firmware/src/services/lighting.h` for what each tier is. Two act on
touched pads in every mode: `look.pressure_hue_degrees` turns a pad's colour
toward Sentia blue (#94ABF9) by up to that many degrees at full pressure (white
tints partway toward it instead), brightness unchanged, with MPE on only; `look.bend_dim_percent`
is how much a bending pad's brightness falls at full bend (a smooth swell).
`look.led_intensity_percent` scales the pads, underglow and button LEDs below the ceiling
(the Feel menu's row 4 sets 0, 4, 16, 36, 64 or 100; 0 = off).

`modes.*` add or remove modes from the mode menu (triangle), for the companion
app: `0` takes the pad off the menu (dark, can't be picked), `1` puts it back.
Melodic is always there; turning off the mode in use switches to melodic.
`modes.duet` is the chord + melody mode, `modes.prism` the chord machine,
`modes.bounce` Bouncing notes, `modes.cradle` Newton's cradle, and
`modes.sand`, `modes.ripples`, `modes.orbits` the other physics modes. The
menu itself is laid out by family, one column each: melodic / Duet / bass
(magenta, pink, lilac), sequencers (sequencer scarlet, drums orange),
Prism (blue), hardware (Ableton teal, Volca cyan), then two columns of
physical modelling and experimental modes, each in the colour of what it
models: Bouncing notes (lime), Newton's cradle (steel), Sand (sand); Ripples
(water), Orbits (night sky). A mode's underglow and resting pads are always
its menu colour.

`cv_gate.enabled` being true here does **not** mean CV/gate is actually
driving anything -- `services/power.h`'s own external-power confirmation
is a separate, hardware-enforced gate this protocol has no ability to
override, by design (see `services/cv_gate.h`'s own header comment).

Ids are permanent: never reuse or renumber one. Grouped by hundreds (`0x01xx`
pedal, `0x02xx` expression, `0x03xx` CV/gate, `0x04xx` look, `0x05xx` MIDI,
`0x06xx` features, `0x07xx` colours, `0x08xx` mode menu, `0x10xx`-`0x12xx` the
per-mode overrides).

### Response curves

`expression.curve.*` shape how a measurement becomes MIDI, each with two
points: the output at 1/3 (`low`) and at 2/3 (`high`) of the input, the ends
fixed at 0 and 1, joined by a monotone cubic Hermite (the companion app's
`ResponseCurveEditor` draws exactly this curve). `0.333333`/`0.666667` is the
straight line, the default. Keep `low` at or below `high` (a `high` under
`low` reads as `low`).

| Curve | Input | Output |
|---|---|---|
| `velocity` | the strike (depth and speed together) | note-on velocity, on every pad that strikes (the Deck's too) |
| `aftertouch` | depth over `expression.aftertouch_sensitivity` | pressure 0-127 |
| `pitch_bend` | tilt over `expression.pitch_bend_sensitivity` | bend, either way alike |
| `release` | the lift's speed | release velocity |
| `tilt` | the tilt away over `expression.tilt_sensitivity` | slide (CC74) |

### Per-mode overrides

A mode may take its own **scale**, **lighting** or **expression** setting
instead of the global one, set from the companion app. Modes: `melodic`,
`duet`, `bass`, `prism`, `bounce`, `ripples`, `sand`, `orbits`, `cradle`,
`sequencer`, `drums`, `deck`. Keys, each mode the same 24 (`mode.melodic.`
here):

| Slot | Key | Mirrors |
|---|---|---|
| 0x00 | `mode.melodic.scale.override` (bool, default `1`) | |
| 0x01 | `mode.melodic.scale.name` (enum: `chromatic`, `ionian`, `dorian`, `phrygian`, `lydian`, `mixolydian`, `aeolian`, `locrian`, `blues_major`, `blues_minor`, `arabian`, `diminished`, `combination_diminished`, `pentatonic_major`, `pentatonic_minor`, `egyptian`, `whole_tone`, `miyakobushi`, `raga_todi`, `custom_1`-`custom_9`) | the scale picker |
| 0x02 | `mode.melodic.scale.key` (int 0-11, 0 = C) | the key |
| 0x08 | `mode.melodic.lighting.override` (bool, default `1`) | |
| 0x09-0x0D | `mode.melodic.color.<root\|third\|fifth\|note\|accidental>` | `color.*` |
| 0x0E | `mode.melodic.look.play_effect` | `look.play_effect` |
| 0x10 | `mode.melodic.expression.override` (bool, default `1`) | |
| 0x11-0x13 | `mode.melodic.expression.<pitch_bend_sensitivity\|aftertouch_sensitivity\|pitch_bend_mode>` | the same `expression.*` |
| 0x14-0x1D | `mode.melodic.expression.curve.<curve>.<low\|high>` | `expression.curve.*` |

Id = `0x1000 + 0x40 x mode + slot`, modes in the order above (melodic 0,
deck 11). Everything after `mode.<mode>.` is the global key with the same
type and range, so the app can build the same control.

- **A mode's value takes over in that mode once it differs from the
  default** (what SCHEMA reports). At the default the mode follows the
  global value: `RESET mode.melodic.color.root` sends it back to global.
  A mode can't be set to exactly the default while the global value is
  something else.
- **The global value stays global.** A SET on a global key changes the
  value every mode without its own uses; a mode with its own never sees
  it. Changes made on TILES itself (the scale picker, the Feel and light
  menus) are global too, also in a mode with its own value (it keeps it).
- **The `.override` switches** start on; `0` sends the group back to the
  global values in that mode and keeps the mode's own for when it's `1`
  again.
- INFO `overrides=melodic:scale,lighting` (or `overrides=none`): the
  groups the mode in use overrides right now.
### Colour schemes and pad colours

What melodic mode's idle pads look like (and chord mode's melody grid), by
the role of each pad's note in the current key and scale. Five colours make a
scheme; the app owns the schemes (names, presets, sharing) and writes the
five values to apply one:

| Role | Key | Lights | Default |
|---|---|---|---|
| Root | `color.root` | the key's root, every octave | `660066`, Sentia pink |
| Fifth | `color.fifth` | the perfect fifth (7 semitones) | `240066`, violet |
| Third | `color.third` | the scale's major third (4) if it has one, else its minor third (3) | `none` |
| Accidental | `color.accidental` | a sharp/flat pitch class (the "black keys"); mostly matters in chromatic | `000000`, dark |
| Note | `color.note` | every other scale note | `363636`, dim white |

- A pad with several roles takes the first in that order: root, fifth,
  third, accidental, note.
- `none` turns a role off: its pads fall through to the next role that
  applies (`color.third` defaults to `none`, so thirds show as notes).
- Values are what the pad shows **before** the power ceiling (50% on USB,
  90% on external power), so brightness is in the value: `363636` is a dim
  white, `FFFFFF` full. The ceiling still applies on top; no setting can
  raise it.
- Pressed pads (white) and the echo after a note still draw over the
  scheme.
- Defaults are the device's original look: `RESET color.root` (or `RESET
  ALL`) brings a role back.

**Custom pad colours** (an advanced feature): set `color.custom_pads` to `1`
and any of `color.pad.01`...`color.pad.24` to a colour, and that pad shows
it in melodic mode instead of its role colour. Pads left at `none` keep the
scheme. Pad numbers are TILES' logical pads (1-24, top-left to bottom-right,
the same numbers as everywhere else in this protocol). Chord mode keeps the
scheme: its grid is laid out differently. Turning `color.custom_pads` off
keeps the per-pad values, so the user can switch back.

Writing a whole scheme is 5 `SET`s (a full pad map, 25); they apply at once
and are saved together ~2 s after the last one.

### Custom scales

The scale picker (pads 16-24 while choosing a scale) has 9 custom slots.
An empty slot is unavailable on the device; a filled one lights and plays
like a built-in scale (root and fifth colouring included). The app pushes
scales into slots and can pull back everything on the device.

```
SCALE PUT 1 Hirajoshi 0,2,3,7,8 pack=japan item=hirajoshi version=1
OK
SCALES
1 Hirajoshi 0,2,3,7,8 pack=japan item=hirajoshi version=1
4 My_Blues 0,3,5,6,7,10 version=0
OK
```

- `<slot>`: 1-9 (picker pads 16-24, in order).
- `<name>`: 1-16 printable ASCII characters, no spaces (show `_` as a
  space if you like).
- `<intervals>`: semitones above the root, comma-separated: 1-12 of them,
  starting at `0`, strictly increasing, each 0-11. The root comes from the
  device's key, as for built-in scales.
- `pack=`, `item=` (each 0-16 characters, no spaces) say which pack and which
  item in it the scale came from; leave them out for a user-made scale.
  `version=` (0-65535, default 0) is the item's version, so the app can tell
  an outdated copy. All three are stored and listed, never interpreted by
  the device (see `docs/architecture/content-packs.md`).
- A `SCALES` line is exactly a `SCALE PUT`'s arguments, so a pulled scale
  pushes back unchanged. Empty slots aren't listed.
- `PUT` replaces whatever was in the slot. It and `DELETE` are written to
  flash **before** the reply (the write pauses the device for tens of ms, so
  don't send them mid-phrase): `OK` means saved.
- Errors: `bad-slot`, `bad-name` (name/pack/item empty where required, too
  long, or with a space/control character), `bad-intervals`, `bad-field`
  (an unknown `key=` or a bad version), `content-full`, `no-storage`,
  `newer-format` (see below), `save-failed-<why>`. On any error nothing
  changes.

Built-in scales aren't listed: they're fixed per firmware version (pads
1-15 of the picker, `SCALE_GRID_ORDER` in `firmware/src/services/note_map.c`).

### Drum samples

The drum sampler's 8 slots (`firmware/src/audio/sample_slot.h`), slot
`n` = drum `n` of drum mode's first bank. A slot holds 16-bit
little-endian audio at 48 kHz, mono or stereo (interleaved L/R), up to
96,000 frames mono (2 s) or 48,000 stereo (1 s); or a **long** recording,
mono, up to 312,000 frames (6.5 s), packed at 4 bits. Granular sounds play
all three; the drums don't play a long one (its drum stays the built-in
one). The sender converts (rate, depth, trimming, packing); the device
stores and plays what arrives.

```
SAMPLE LIST
1 kick mono 23990
2 crash-long mono 96000
3 choir long 312000
4 empty
...
OK
```

Loading:

```
SAMPLE BEGIN 1 1 23990 cee3e54f kick     -> OK 47980
<47980 raw bytes>                        -> OK
```

- `BEGIN`'s arguments: slot 1-8, channels 1 or 2 (0: long), frames, the CRC-32
  (zlib's) of the audio bytes in hex, and a name (1-23 printable ASCII,
  no spaces). The slot reads empty from here on.
- After `OK <bytes>`, the next `<bytes>` bytes on the interface are the
  audio, not commands. Then the device reads the slot back from flash,
  checks the CRC, writes the slot's header last and answers `OK`; or
  `ERR crc` / `flash` / `size` and the slot stays empty. A sender silent
  for 3 s mid-load gets `ERR timeout`. A power cut mid-load leaves the
  slot empty, never half-filled.
- Errors on `BEGIN`: `slot-1-8`, `missing-arg`, `bad-format` (channels,
  length or name), `busy`, `no-storage`, and `playing` (`DELETE` too):
  both write flash (tens of ms a sector), so they wait for the clock to
  stop and TILES's own sound to be silent.
- A long one's bytes are 160 and then 80 for each 128 frames, the last
  ones rounded up (312,000 frames: 195,200 bytes): `tools/grain/README.md`.
- About 3 s for a full slot. `tools/tiles_control.py sample put` does the
  conversion and the load (`--long` packs).

### MIRROR

What TILES shows now, for the companion app's mirror, one line (no `OK`):

```
MIRROR,<mode>,<view>,<octave>,<key>,<scale>,<touched>,<notes>,<quarter>,<roles>
```

- `mode`: `melodic`, `duet`, `bass`, `sequencer`, `drums`, `volca`, `song`,
  `prism`, `ableton`, `bounce`, `cradle`, `sand`, `ripples`, `orbits`, `deck`,
  `arp`, `show` (Show desk, firmware services/README.md).
- `view`: `play`; `modes` (the mode menu, or standalone's layout menu);
  `scales` (the scale picker); `patterns` (the pattern bank); `other` (a
  sound menu, a step edit, a capture, the Deck's screens but its drum pads).
- `octave` (signed), `key` 0-11, `scale` (the scale picker's number, in
  the order of `mode.<mode>.scale.name`).
- `touched`: 6 hex digits, bit n = pad n + 1 touched.
- `notes`: 48 hex digits, two a pad (pad 1 first): the MIDI note it plays,
  or `ff` for none (every pad in `sequencer`, `drums`, `volca`, `ableton`
  and `deck`, whose pads don't play the note map).
- `quarter`: 6 hex digits, bit n = pad n + 1 sits a quarter tone up.
- `roles`: 24 letters, `r` root, `f` fifth, `t` third, `a` accidental, `n`
  any other (and pads without a note).

`MIRROR KEYS` adds two fields, `...,<held>,<lights>`:

- `held`: 2 hex digits, bits 0-5 the keys "-", "+", triangle, diamond,
  square and circle (the First Edition's encoder push), bit 6 the wheel's
  click.
- `lights`: 12 hex digits, the same six keys' lights, `00` (dark) to `ff`
  (as bright as they go), the Feel menu's LED intensity included.

### Menus

The mode menu, the sound menu and the drum pads hold their modes, sounds and drums in an order
the app can change, so nothing is tied to a pad: a mode is its name, a
sound its preset slot, and the menus' order says where each sits. Pads are
numbered 1-24 from the top left, row by row; the sound menu's positions
1-144 are its six pages of 24 the same way.

```
MENU MODES
row 1 melodic duet bass prism bounce cradle
row 2 sand ripples orbits arp sequencer drums
row 3 volca ableton - - - -
row 4 - - - - - -
OK
MENU MODES 6 sand
OK
```

That's the order TILES ships with. The names are the `modes.<name>`
settings' (`melodic` has none: it is always on the menu, the way back;
`arp` and `show` have none either).
Moving a mode onto a pad swaps it with whatever was there; `-` takes a mode
off the menu. A mode on the menu still needs its `modes.<name>` setting on
to show, and only in the device mode that has it (`sequencer`, `drums`,
`ableton`, `volca` and `show` are controller mode's). The sound menu works the
same way with slot numbers:

```
MENU SOUNDS
page 1 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24
page 2 25 26 ...
...
page 6 121 122 ...
OK
MENU SOUNDS 1 44
OK
```

Firmware before the six pages has four and 96 slots: a host reads how many
from this reply.

A sound keeps its own colour and preview note wherever it sits.

The drum pads work the same way: drum 1-8 is a sampler slot, a drum
machine model and a Drum Rack note, wherever it sits. Every drum is always
on a pad (a move is a swap). One order serves both drum pad areas, each
read in reading order: drum mode's two columns on the right (2 a row) and
the Deck's drum pads (rows 3-4, columns 1-4, 4 a row).

```
MENU DRUMS
drums 1 2 3 4 5 6 7 8
OK
MENU DRUMS 1 4
OK
```

Every order is saved in the content store before OK (`menu modes`, `menu
sounds`, `menu drums` in `CONTENT LIST`; the order TILES ships with is kept
as no record); `CONTENT CLEAR` puts them all back.

### Wavetables

Eight slots for wavetables of your own (`firmware/src/audio/wt_store.h`):
each 8 frames of one cycle, 1024 samples a frame, 16-bit little-endian mono,
frame after frame (16,384 bytes). Slot `n` plays as wavetable 15 + `n`
(16-23) in a preset's byte 14, in the wavetable and granular engines: built
from its harmonics like the factory ones, frames 1 to 8 swept as those are.
An empty slot plays the classic wavetable.

```
WAVETABLE LIST
1 morph
2 empty
...
OK
WAVETABLE PUT 1 9a0c33e1 morph          -> OK 16384
<16384 raw bytes>                       -> OK
WAVETABLE DELETE 2                      -> OK
```

- `PUT`'s arguments: slot 1-8, the CRC-32 (zlib's) of the 16,384 bytes in
  hex, a name (1-23 printable ASCII, no spaces; the device shows its first
  7 letters). Then exactly like `SAMPLE BEGIN`: the raw bytes, the CRC
  checked against what flash holds, the header written last (`ERR crc` /
  `flash` / `size` / `timeout`, and the slot stays empty), a power cut
  leaving the slot empty, never half-filled.
- `PUT` and `DELETE` answer `ERR playing` while the clock runs or TILES's
  own sound rings (both write flash), and `slot-1-8`, `missing-arg`,
  `bad-format`, `no-storage`.
- A sound using a slot that is imported over or deleted picks up the change
  (it rebuilds, ~0.2 s). The sender converts: `tools/tiles_control.py
  wavetable put` takes a WAV of single cycles (2048 samples each, or
  `--cycle N`), picks 8 evenly and resamples them to 1024
  (`tools/tiles_wavetable.py`); in JavaScript, `wavetable.js` here does
  the same from the samples (and the CRC, and reads `GET`'s lines back).

**A selector** (the companion app's wavetable choice):

```
WAVETABLE BANKS
0 classic factory
1 glass factory
...
10 hard factory
...
13 reed factory
16 morph imported
17 empty
...
OK
SYNTH WAVETABLE 2 16        -> OK building   (track 2 hears it ~0.3 s later)
SYNTH WAVETABLE             -> track 1 0, track 2 16, track 3 2, track 4 1, OK
WAVETABLE GET 1             -> bytes=16384, 342 hex lines, OK
```

- The number is a preset's byte 14: trying one on (`SYNTH WAVETABLE`)
  changes only what the track plays, until its sound changes; keep it by
  writing the preset with that byte (`PRESET PUT`), then choose the slot
  again. Choosing the slot again without writing brings the stored sound
  back.
- TILES keeps four wavetables in RAM: classic always, and three more for
  the four tracks between them. A fourth different one while the other
  tracks hold the three answers `ERR full`: move one of them to a
  wavetable already in use, or to classic. One in RAM plays at once, a
  new one in ~0.3 s; the track plays its old one meanwhile (or is
  silent, when its own old wavetable is the only room).
- Pictures: a factory wavetable's frames come from the engine itself
  (`shared/look/`: `pictureOfWavetable()`), an imported one's from `GET`.
- An empty number (17 above) plays classic; `WAVETABLE BANKS` is the list
  to show, `WAVETABLE LIST` only the imported eight.

### Presets

144 slots, numbered 1-144 here (and in SYNTH LIST / PATCH). A slot holds a
record written by PRESET PUT, else its factory sound (slots 1-100), else
nothing. Records are kept in flash and survive updates and
power cuts; PRESET CLEAR gives a slot its factory sound back. A track
playing a slot doesn't change when the slot is written: choose it again
(SYNTH PATCH) to hear the new record.

**The record** (version 2):

508 bytes, little-endian, fixed offsets; floats are IEEE 754 single. TILES
writes version 2 and reads both. A field added later is off at 0, so a
sound from before it plays as it did: keep a byte you don't know as it was
read, and make it 0 in a new record. A record is refused if the marker or version is
wrong, the name is empty or not printable ASCII, an enum or a layer is out
of range, or a float isn't finite; floats out of their range are clamped
(the ranges are in `firmware/src/audio/presets.c`).

| Offset | Size | Field |
|---:|---:|---|
| 0 | 2 | `TP` |
| 2 | 1 | version (2) |
| 3 | 1 | engine: 0 wavetable, 1 FM, 2 granular, 3 bowed, 4 bubble, 5 piano |
| 4 | 10 | name, ASCII, NUL-padded |
| 14 | 4 | wavetable (0 classic, 1 glass, 2 voice, 3 talk, 4 growl, 5 fold, 6 bits, 7 sweep, 8 organ, 9 neuro, 10 hard, 11 piano, 12 tine, 13 reed; 16-23 the imported wavetables 1-8, see "Wavetables"; 14-15 refused), unison (1-7), filter (0 LP, 1 BP, 2 HP, 3 ladder), voice mode (0 poly, 1 mono, 2 legato) |
| 18 | 1 | flags: 1 phase reset, 2 LFO synced, 4 LFO retrigger |
| 19 | 1 | LFO shape (0 sine, 1 triangle, 2 saw down, 3 square, 4 random) |
| 20 | 168 | 42 floats: wave, wave_pressure, wave_slide, wave_env, wave_lfo, detune_cents, width, drive, fold, cutoff_hz, resonance, key_track, env_oct, velocity_oct, pressure_oct, slide_oct, lfo_oct, amp attack/decay/sustain/release (ms, ms, 0-1, ms), mod the same, lfo rate, lfo delay_ms, vibrato_cents, pitch_env_semis, pitch_env_ms, glide_ms, level, velocity_level, pressure_level, drift_cents, effect sends and inserts: reverb, delay, chorus, drive, dark, crush, pump |
| 188 | 164 | the engine's own block, below |
| 352 | 1 | group, its colour on the pads: 0 none, 1 bass, 2 keys, 3 pluck, 4 lead, 5 strings, 6 pad, 7 texture, 8 bubbles; 16 and up the app's own |
| 353 | 1 | layer, a second sound under every note: 0 none, 1-96 that slot's sound, 97-124 TILES's own, 161-208 slots 97-144 |
| 354 | 1 | the resonator send, 0-255 |
| 355 | 1 | the feel's strike, below |
| 356 | 3 | signed bytes: the balance with the layer (/127, under 0 the layer fades, over 0 this sound), what full pressure adds to it (x 2/127), how far the tilt away moves the layer's morph (x 2/127) |
| 359 | 1 | the feel's follow |
| 360 | 32 | routes 1-8, 4 bytes each, below |
| 392 | 8 | signed bytes, oscillator A's form: pulse width (/127), what LFO 1 and the mod envelope move it by (/127 each); hard sync above the note, what the mod envelope, pressure and slide move it by (quarters of a semitone each); then looseness (/127), how far each note strays from the sound |
| 400 | 1 | the chorus's kind, 0 to 127 (clear) |
| 401 | 1 | flags: 1 the pitch envelope moves oscillator A only |
| 402 | 22 | routes 9-16, 22 bits each, below |
| 424 | 4 | sub shape (0 sine, 1 square), LFO 2 shape, LFO 2 flags (2 synced, 4 retrigger), the feel's edge |
| 428 | 28 | 7 floats: noise, sub, LFO 2 rate, lfo2_oct, lfo2_wave, lfo2_cents, lfo2_level |
| 456 | 36 | 9 floats: drive_env, fold_env, res_env (the mod envelope on the drive, fold and resonance), hp_hz (a high-pass before the filter, 0 off), hp_resonance, hp_follow (its share of the filter's movement), body (the band-pass's low-pass mixed in, 0-1), amp hold_ms, mod hold_ms (the top held before the decay, 0-1000) |
| 492 | 12 | 3 floats added at full pressure: pressure_res (to the resonance, -1 to 1), pressure_drive (to the drive, -8 to 8), pressure_fold (to the fold, -1 to 1); granular sounds take only pressure_res |
| 504 | 4 | signed bytes, more jobs for pressure: LFO 1's rate (sixteenths of an octave), a chop at LFO 2's rate (/127), the held note's level (/127: over 0 brings back what died away, under 0 waits for pressure), the reverb and delay sends (/32: x 1 + this) |

**The engine's block**, at 188. Bytes it doesn't name are 0:

| Engine | Offset | Size | Field |
|---|---:|---:|---|
| wavetable | 188 | 2 | oscillator B: its wavetable (numbers as byte 14), its copies (0-3) |
| | 192 | 32 | 8 floats: mix (0 only A, 1 only B), mix_pressure, mix_slide, b_wave, b_follow, b_semis, b_cents, b_detune_cents |
| FM | 188 | 155 | the voice, unpacked (`fm_voice.h`) |
| | 344 | 8 | 2 floats: pressure_db, slide_db |
| granular | 188 | 3 | source (0 wave, 1 a sample slot), sample slot (0-7), root note |
| | 192 | 68 | 17 floats: size_ms, density, jitter, spray, scan, scatter_cents, octave_up, octave_down, fifth, reverse, spread, skew, size_pressure, density_pressure, spray_pressure, spray_slide, scatter_slide |
| bowed | 188 | 2 | material (0 string, 1 bar, 2 glass), modes (1-22, at most this many) |
| | 192 | 80 | 20 floats: stiffness, position, position_slide, position_pressure, decay_s, brightness, force, force_pressure, speed, speed_pressure, noise, body_hz, body_res, body_mix, pulse, pulse_pressure, pulse_slide, attack_ms, release_ms, force_slide |
| bubble | 192 | 108 | 27 floats: rate, rate_pressure, size, size_spread, size_velocity, rise, decay_ms, pitch_spread, scale_lock, spread, tone, burst, settle, settle_ms, shine, ratio, shine_life, shine_rest, reach, climb, stride, from, grid, hits, hits_pressure, weave, loose_ms |
| piano | | | nothing of its own: `wave` is the velocity its loud recordings begin at |

A bowed sound reads of the common fields only level, velocity_level,
glide_ms, the voice mode, cutoff_hz, pressure_oct and slide_oct (its tone
filter) and the effects.

**Routes**: up to 16, each a source times an amount, added to a
destination. They fill from the first; TILES skips one whose source or
destination is 0 or unknown.

| Source | | Destination | Its unit |
|---:|---|---:|---|
| 1 | velocity, 0 to 1 | 1 | pitch, semitones |
| 2 | pressure after the strike, 0 to 1 | 2 | level, x (1 + this) |
| 3 | tilt away (slide), 0 to 1 | 3 | morph, the engine's own movement |
| 4 | bend, -1 to 1 (an octave either way) | 4 | the balance with the layer |
| 5 | LFO 1, -1 to 1 | 5 | cutoff, octaves |
| 6 | LFO 2, -1 to 1 | 6 | resonance |
| 7 | mod envelope, 0 to 1 | 7 | wave position |
| 8 | amp envelope, 0 to 1 | 8 | oscillator B's wave position |
| 9 | motion (CC1), 0 to 1 | 9 | mix of A and B |
| 10 | random, a new one each note, -1 to 1 | 10 | drive |
| 11 | key, octaves from middle C | 11 | fold |
| | | 12 | decay time, octaves, set as the note starts |
| | | 13 | the feel, the pad's motor, 0 to 1 (never heard) |

- Routes 1-8, 4 bytes each: source, destination, the amount as a signed
  16-bit number in thousandths of the destination's unit.
- Routes 9-16, 22 bits each, one after another from byte 402, low bits
  first: source (4 bits), destination (4), the amount in steps of 4
  thousandths (14, signed).
- **What is heard:** a wavetable sound plays them all, but the LFOs and
  envelopes don't reach the layer's balance, and only velocity, random and
  key reach the decay time. The other engines play destinations 1-4 and 13 from
  every source but the LFOs and envelopes. 4 needs a layer, 8 and 9 an
  oscillator B.
- Firmware with 8 routes plays the first 8 and ignores the rest.

**Feel**: how the pad under a note moves, in standalone (2027-01-01). Three
settings, 0 to 1, a byte each: 1 + 200 x the setting, so 1 to 201.

| Setting | Byte | At 0 | At 1 |
|---|---:|---|---|
| strike | 355 | no knock as the note starts | the whole knock |
| follow | 359 | after it, the pad moves with the hand's pressure | with the sound itself: its chop, tremolo, bubbles and decay |
| edge | 427 | smooth | every rise and fall sharpened |

A byte at 0 leaves that setting to the sound's group, or to its engine with
no group or one of the app's own. What it is then, in percent:

| Group | Strike | Follow | Edge | | Engine | Strike | Follow | Edge |
|---|---:|---:|---:|---|---|---:|---:|---:|
| bass | 100 | 90 | 70 | | wavetable | 90 | 70 | 50 |
| keys | 90 | 80 | 30 | | FM | 90 | 80 | 40 |
| pluck | 80 | 100 | 60 | | granular | 40 | 100 | 90 |
| lead | 90 | 70 | 50 | | bowed | 30 | 90 | 20 |
| strings | 30 | 90 | 20 | | bubble | 50 | 100 | 100 |
| pad | 25 | 90 | 30 | | piano | 90 | 80 | 30 |
| texture | 40 | 100 | 90 | | | | | |
| bubbles | 50 | 100 | 100 | | | | | |

- An editor shows a 0 byte at its group's value, writes one only once it is
  moved, and can put it back to 0.
- To feel a slider as it moves, `TEST FEEL` gives all three to everything
  played, without writing the slot; `TEST FEEL OFF` when the editor closes.
- Route 13 adds to what the pad does after the knock: in a wavetable sound,
  LFO 1 at 0.3 pulses it.
- A layer's own feel isn't used, only the sound's that is played.
- Firmware from before it ignores the three bytes and skips route 13.

**Version 1** has engines 0-3 and none of the fields from 352 to 423. Every
record keeps the granular block at 188, with the layer in byte 191 (the
tilt away moves its morph); the other engines' block is at 260, laid out as
from 188 above. The rest is the same.

The fields are the firmware's `synth_patch_t`, `tiles_grain_params_t`,
`tiles_fm_patch_t`, `tiles_bowed_params_t` and `tiles_bubble_params_t`
(`firmware/src/audio/synth_voice.h`, `grain_voice.h`, `fm_voice.h`,
`bowed_voice.h`, `bubble_voice.h` say what each means).

### Content store

Custom scales live in the **content store**: its own two-sector flash region
next to the settings, power-cut safe the same way, ~4 KB (all nine scales at
their largest take ~0.6 KB), and the menus' order (see "Menus"). It is built
to hold more kinds of content later (data for modes and games) without a
format change, which is why `CONTENT LIST` names each record's type:

```
CONTENT LIST
scale 1 bytes=34 version=1 pack=japan item=hirajoshi
scale 4 bytes=20 version=0
menu sounds bytes=98
OK
```

A record of a type this firmware doesn't know (written by a newer one) is
kept and listed as `type<N> <slot> bytes=<n>`, never applied. If the whole
store was written by a newer firmware's format, it's read-only
(`newer-format` on every change, `content.storage=newer-format` in INFO)
until `CONTENT CLEAR`, so a downgrade can't silently destroy it.
`CONTENT CLEAR` erases every custom scale and the menus' order; settings are separate and
untouched (`RESET ALL` is theirs).

### INFO

`key=value` lines, then `OK`: `unit=2/4`, `firmware=alpha.4` or `alpha.4.1` (stage.build[.point]; product_identity.h), `settings=<n>`,
`power=usb_only|external_only|usb_and_external|fault` and its
`power.budget_ma`, `power.led_ceiling_percent`, `power.haptic_voices`; the
settings store's `store.*` (loaded, restored, slot, seq, saved_bytes, writes,
last_result, pending, failures); the content store's
`content.storage=ok|none|newer-format`, `content.scales=<n>/9`,
`content.records`, `content.bytes=<used>/<capacity>`, `content.writes`,
`content.last_result`; main-loop timing `loop.avg_us`, `loop.max_us` (last
second) and `loop.max_ever_us`; sensor health `hall.rezeros`,
`hall.unconfirmed`, `hall.reinits`, `hall.dead`, `touch.recoveries`,
`touch.recharges`, `touch.fixed`, `touch.by_key`; the MIDI jacks' port
`midi.jacks=<n> to the computer, <n> from it, <n> dropped`;
`tune.changed` (live tuning values away from their defaults); the
sequencer's autosave `seq.storage`, `seq.saved_bytes`, `seq.saves`,
`seq.pending`, `seq.truncated`; `uptime_s` (seconds since this boot);
`clk_khz`, `vreg_mv`, `temp_c` (the system clock, the core regulator's
setting, the chip's sensor);
`boot.reset=<cause> (0x<CHIP_RESET>)`, what reset the chip before this boot:
`watchdog-timer` (a hang, or a restart that lets the watchdog run out:
REBOOT APP, picotool), `watchdog-force` (a caught crash), else `por`
(power on), `bor` (brown-out), `run` (the RUN pin), `glitch`, ...; boot timing `boot.ms` (power-on to the main loop) and
`boot.sensors_ms`; `boot.hang`, the init step a watchdog reset cut short on
the last boot (`none` when it booted cleanly); `fault`, the panic or hard
fault that ended the last boot (`none`, or `core<n> pc=... lr=...
cfsr=... hfsr=... bfar=... sp=...`, then `fault.callers=` four code
addresses and `fault.code=<word> flash=<word> psr=...`, for code that runs from RAM the
word at pc and the one it was loaded from (different: overwritten), and
`fault.message=` a panic's text); `fault.saved`, the last such
crash kept in flash until `FAULT CLEAR` (`none`, or `<firmware> image=<bytes>
count=<n>`, the build by its image size and the crashes saved since the
last clear, then `fault.saved_at=`, `fault.saved_callers=`,
`fault.saved_code=` and `fault.saved_message=` as above, and what TILES was
doing, below); `dips`, which of the chip's four detectors have seen the
core's timing slip since the start, as in a dip of the supply too short to
restart it (`none`, or their numbers, `0,2`); drum mode's store `drums.storage`,
`drums.saved_bytes`, `drums.saves`, `drums.pending`; the play state (mode,
scale, key, octave kept across power cycles) `state.storage`,
`state.saved=mode:<n> scale:<n> octave:<n> key:<n>` (once something is
saved), `state.saves`, `state.pending`; `device.mode=controller|standalone`;
the motor chips' health `pca.mode1=<0x40>,<0x41>` (hex, `00` when
awake), `pca.resets` (chips found asleep after losing power and set up
again) and `pca.read_fails`; TILES's own sound `audio.*`
(`firmware/src/audio/README.md`), with the drum sampler's `audio.drums`
(ringing now) and `audio.drum_underruns`, the effects' `audio.fx=on|lent` (lent: the
pad capture holds their memory) and `audio.fx_cost` (cycles per sample), `audio.usb_gap_us` (core 1's
longest stretch between USB task calls while streaming, in us: under
1,000 or packets miss frames), and each track's synth sound
`audio.patch=<t1>,<t2>,<t3>,<t4>`, the wavetable banks in RAM
`audio.wt=<bank>,<bank>,<bank>,<bank>` (`-` an empty slot, `+` one being
built; an imported one by its first 7 letters) and the last build's
`audio.wt_build=<ms> ms, step <us> us` (standalone mode); the per-mode
overrides of the mode in use, `overrides=<mode>:<groups>` or `none`. The SYNTH commands
answer `ERR standalone-only` in controller mode. New keys may be added;
ignore ones you don't know.

A saved crash also says what TILES was doing (no such lines for a crash
older firmware saved):

```
fault.saved_doing=up 812 s, untouched 4 s, in lights, saved 35 s before
fault.saved_power=usb_only, 1250 mV, dips none, 31.4 C
fault.saved_sound=standalone mode 0, load 62 %, voices 9, drums 2, sounds 12,40,97,3
```

- `doing`: the time since the start and since anything was touched, the
  main loop's part (`loop.parts`' names, or `start-up`), and the last flash
  write (`saving`, `saved <n> s before` or `nothing saved`).
- `power`: the source, the core's voltage setting, `dips` as above and the
  chip's temperature.
- `sound`: the device mode, the mode's number, core 1's load, the voices
  and drums ringing, each track's preset slot, and `, computer sound` at
  the end while the computer played through TILES.

## Persistence

Settings are saved to flash (`firmware/src/storage/`, two alternating 4 KB
sectors, CRC-protected, power-cut safe) and restored at boot, **sparsely**: only
values that differ from their default are written, so a setting you never
touched follows the firmware's default if a later build changes it. They
survive reboots and firmware updates (`picotool load` doesn't touch that
region). Design and rules: `firmware/src/profiles/README.md`. The content
store (custom scales) is a second, separate region with the same guarantees
(`firmware/src/profiles/content.h`).

## Testing

`../../tools/tiles_control.py` -- a plain Python script (`pyusb`) that
connects to the vendor interface and exercises every command above
(`list`, `schema`, `get`, `set`, `reset`, `save`, `info`, `scales`, `scale
get|put|delete`, `content list|clear`, `test`). See that script's own
header for setup (on macOS, `pyusb` needs `libusb` installed, and vendor-class
devices sometimes need the terminal running it to have been granted the OS's own
USB-device permission prompt the first time).

## Scene Launch (Ableton Live)

A second, separate protocol, on TILES's second USB-MIDI port, **"SENTIA
TILES DAW"** (`firmware/src/midi/midi_ports.h`) -- NOT the vendor-interface
settings protocol above (this one talks to Ableton Live's own Remote
Script, not a host control app). It used to share the instrument's port
("SENTIA TILES MIDI", notes/CC/clock); since the standardization round
(real feedback: "do 8 as how standardized stuff works. production ready
industry stuff") everything below travels on the DAW port only, the
firmware only accepts the clip/scene SysEx from that port, and nothing
here is ever mirrored to DIN. The history below is from the shared-port
days. Real feedback: "lets implemebt a new mode that triggers
scenes in ableton live keep it simple for now... can we pull the colors
of the scenes from ableton?"

**Architecture, rewritten twice after several real-hardware rounds
with no confirmed successful delivery**: "master stop doesnt work at
all, individual start and stop doesnt work and hasent for the past few
pushes. i need you to look at how a lounchapd works or abletoun push
works to pull the exxact same standardizre behaviour." The TILES ->
Ableton direction used to be a custom SysEx sub-protocol; despite
passing review against Ableton's own real Remote Script source
multiple times, it never had one confirmed successful round-trip on
real hardware.

First rewrite replaced it with plain Note-On, matching how a real
Launchpad sends its own grid (confirmed against Ableton's bundled
`Launchpad.py`). Real feedback caught the real flaw: "you fully broke
how clip lounching works now its just sending regular midi notes for
me to map. thats not how this feature operates ever in any device." A
real Launchpad is a dedicated grid controller that never sends musical
note content at all, so nobody ever enables that port's "Track" MIDI
input in Ableton. TILES is not that -- this exact same USB-MIDI port
also carries real musical Note-On for melodic/chord/guitar/sequencer
play, so the user's own instrument track almost certainly already has
this port's Track input enabled (typically "All Channels," required
for real MPE playback), meaning a Scene Launch "button" Note-On is
ALSO delivered to that track as ordinary playable/recordable content
on top of whatever the Remote Script's own `ButtonElement` does with
it -- being claimed by the Control Surface's Remote path and reaching
a Track's input are not mutually exclusive in Ableton. A CC never has
this problem: Ableton never treats a CC as note/audio content for an
instrument regardless of Track/Remote routing, exactly why the
transport CCs have always been safe on this same port. Second rewrite
moved grid-touch/stop-touch off Note-On entirely, onto CC, matching
everything else in this protocol.

Both rewrites bind real `ButtonElement`s via `add_value_listener()` --
the same mechanism this project's own transport-remote CCs
(`OP_TRANSPORT_PLAY_CC` etc.) already use, with actual confirmed
real-hardware delivery.

| Direction | Transport | Meaning |
|---|---|---|
| TILES -> Ableton | CC `CC_GRID_TOUCH` (108), value = pad, then 0 | Pressure click: fire that pad's clip (track columns 1-5) or launch that pad's whole scene (column 6); an EMPTY slot does nothing |
| TILES -> Ableton | CC `CC_STOP_TOUCH` (109), value = pad, then 0 | Pressure click on a clip that's already playing: stop that one clip (track columns 1-5 only) |
| TILES -> Ableton | CC `CC_RECORD_TOUCH` (111), value = pad, then 0 | Circle held + pressure click on an EMPTY track slot: arm the track and record a new clip into it (the script checks the slot is still empty) |
| TILES -> Ableton | CC `CC_MASTER_STOP` (105), 127 then 0 | Stop all clips (master stop) -- circle + diamond in Ableton mode, toggle transport layout only (the performance layout, on now, sends CC 103 Stop instead; `OP_TRANSPORT_SHIFT_STOP` in `op_mode.c`) |
| TILES -> Ableton | CC `CC_TRACK_OFFSET` (106), value = offset | Visible track window changed -- keeps the session-ring overlay and the pad-to-track mapping in sync |
| TILES -> Ableton | CC `CC_END_CAPTURE` (107), 127 then 0 | Circle + diamond during a live capture (melodic mode opened after circle + an empty slot started a new clip): end that recording, in either transport layout; the firmware returns to Ableton mode itself |
| TILES -> Ableton | CC `CC_DELETE_TOUCH` (110), value = pad, then 0 | Circle held + pad touched 3 seconds on a clip: delete that clip (track columns 1-5 only; the firmware times the hold) |
| Ableton -> TILES | SysEx `F0 7D 01 10 track scene flags r7 g7 b7 F7` | One clip slot's current state |
| Ableton -> TILES | SysEx `F0 7D 01 11 scene flags r7 g7 b7 F7` | One scene's current state |
| Ableton -> TILES | SysEx `F0 7D 01 12 F7` | A track was just armed for a new recording -- open melodic mode (firmware waits until every pad is released) |

A bare capacitive touch sends NOTHING to Ableton -- it's haptics-only on the hardware side (a strong "ready" click on a pad with a clip, a continuous buzz while that clip is playing). Only a pressure click (Hall depth past the same 50% "push to select" threshold the mode menu uses) sends the CCs below.

All TILES -> Ableton messages are plain CC on the DAW port,
`TILES_MIDI_MPE_MASTER_CHANNEL` (channel 1) -- the same channel the
transport CCs use, deliberately never Note-On (see above) -- and every
controller number is in the MIDI spec's "undefined" 102-119 range.
Grid/stop/delete used to be one CC PER PAD (10/40/70 + pad), which put
three of them on standard performance controllers on this same channel:
CC 64 (sustain) was pad 24's stop, CC 11 (expression) pad 1's launch,
CC 74 (MPE slide) pad 4's delete -- with the TILES control surface
active, Ableton routed the sustain pedal to this script instead of the
instrument. Real feedback that pinned it: "equator as strandalone dosnt
have the issues wirthg sustain, it wo4rks flawlesslyt." Now one CC per
action with the pad as its value; see `op_mode.c`'s
`OP_SCENE_CC_GRID_TOUCH` comment. `pad` is
1-24 (`TILES_NUM_PADS`); Ableton-side, `scene_launch.py` derives
`(column, row)` from `pad` exactly like `op_mode.c`'s own
`handle_scene_launch_taps()` does, and derives the real track index
from `column` plus whatever `CC_TRACK_OFFSET` last reported (it has to
track that itself now, mirroring `op_mode.c`'s own
`s_scene_track_offset`).

The Ableton -> TILES SysEx frames are unchanged: manufacturer ID
`0x7D` (MMA-reserved "non-commercial/educational use" -- the correct
placeholder for an unregistered, pre-production product; one constant,
`TILES_SYSEX_MANUFACTURER_ID` in `firmware/src/midi/product_identity.h`,
shared with the MIDI Identity Reply), sub-ID `0x01`,
parsed firmware-side by `firmware/src/midi/midi_in.c` and handled by
`op_mode.c`'s "Scene Launch (Ableton) mode" section. `track` is 0-based, up
to 63 (`OP_SCENE_MAX_TRACKS`/`MAX_TRACKS`, firmware/Python
respectively); `scene` is 0-based, up to 3 (only Ableton's first 4
scenes are ever tracked -- no scene paging in this version). `flags`
bit 0 = has_clip (clip state only), bit 1 = is_playing (clip state
only), bit 2 = is_triggered (both). `r7`/`g7`/`b7` are each 0-127 --
Ableton's own 0-255 color channel halved; the firmware doubles it back
toward 8-bit on receipt, losing the bottom bit, not the top.

Ableton pushes state for every tracked cell once on script connect
(not just whatever's currently scrolled into view on the hardware),
then again on every real change via Live API listeners.

**Confidence**: the Ableton -> TILES SysEx wire format is exact and
firmware-verified. The CC reception mechanism for the other direction
matches this project's own already-confirmed-working transport CCs
exactly, and avoids the real, confirmed flaw the Note-On version hit
(leaking through as playable/recordable note content on any track
with this port's Track input enabled). A real bug in the CC version's
own `_connect()` -- calling a `register_components()` method that
doesn't exist on `ControlSurface` -- silently aborted button binding
on every load until fixed (replaced with the real, public
`set_highlighting_session_component()`); see `scene_launch.py`'s own
module docstring for the full story. The Live API calls themselves
(`add_playing_status_listener`, `song().stop_all_clips()`,
`Clip.stop()`) are each individually confirmed against Ableton's own
bundled Remote Script source or the community AbletonOSC project.

## Not built yet

Everything `docs/protocol/README.md`'s own design notes list beyond
settings: pad remap, guided calibration capture, live sensor streaming,
profile read/write, firmware update, layouts and paid packs
(`docs/architecture/content-packs.md` is the plan), and the real framing/versioning/
schema decisions those need. This document's own scope will need
revisiting, not just extending, once any of those get designed --
they're likely to need actual binary framing and sequencing this
version deliberately does without. Scene Launch above is a separate,
narrower SysEx sub-protocol built alongside this one, not folded into
it -- it talks to Ableton's Remote Script, not the vendor-interface
settings channel this document is otherwise about.
