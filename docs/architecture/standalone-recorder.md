# Standalone mode: the Deck, a tape recorder (design)

Status: **design 2026-11-21; first build 2026-11-24** (below: "Built");
**controls and navigation redesigned 2026-11-29** ("Controls and
navigation", which replaces the earlier key tables).
"Owner" marks the owner's decisions; the rest is proposed and open to
change. Controller mode stays as it is.

## Built (2026-11-24)

On Rev A0 (`firmware/src/services/deck.c`, `deck_core.c`; keys in
`services/README.md`, "The Deck"): the Deck's home (launches and stops on
the bar, scenes, copy, delete, rows 5-8 on "-"/"+"), a tape's steps and
pages, recording from a layout or the Deck's drum pads (circle + "+",
count-in clicks, growing tapes, overdub, the take closing at the bar),
undo (circle + "-"), layouts playing the selected track, the brush,
saving to flash (a track a group, while quiet). The sequencer, drums,
Ableton and Volca left standalone's menu. Unit 2: tapes play their
tracks in time, a drum tape joins on the next bar, stops land on the
bar, tapes survive a restart.

Not yet, or not as designed:
- Shift is held, never latched (owner, 2026-11-24): circle or the
  encoder's push (it has one). A double click on the push is the
  metronome. Circle's click stays tap tempo on Rev A0.
- Timing in MIDI clock pulses (1/24 of a beat): a note's offset is up to
  half a step in pulses, not 1/96 of a beat.
- Holding a step (2026-11-24): the grid becomes its layout to set its
  notes, the held step's depth its velocity, the encoder its pitch.
- The First Edition's controls as built 2026-11-24 (wheel: rows and
  pages; encoder: tempo; a volume-pot click that records) are replaced
  by "Controls and navigation" below: the released board's pot has no
  click (`../hardware/first-edition.md`).
- Mute and solo: not yet (owner, 2026-11-24: not on shift + "-"/"+",
  which stay record and undo everywhere; a key keeps one job). Copying a
  page, swing: not built.
- The drum track records from the Deck's own 8 drum pads (rows 3-4,
  columns 1-4), not drum mode's view.
- A take opens the last layout played in standalone (melodic first);
  each tape doesn't remember its own yet.

## The idea (owner)

Standalone mode becomes a **4-track tape recorder with a drum track**.
Its home screen is the **Deck** (it takes Song mode's place). The
sequencer and drums leave standalone's menu: the Deck does their jobs.
They stay in controller mode, and Ableton and Volca move there only
(owner, 2026-11-21). Song mode was removed from both modes (owner,
2026-11-23). Each track holds
**tapes** (clips); a track plays one tape at a time, so up to 4 synth
tapes and 1 drum tape play together, launched like clips. A tape is a
step sequencer: 16 steps a page, up to 8 pages. You fill a tape step by
step, or open it in a layout (melodic, bass guitar, ...) and record by
playing.

The reference studied was Ableton Move (internal only; summary at the
end). User-facing text describes TILES in its own terms.

## Three screens

### The Deck (home)

| Columns | 1-4: synth tracks 1-4 · 5: drums · 6: scenes |
|---|---|
| Rows | tape slots 1-4; the wheel in Select scrolls to rows 5-8 |

The pads are the transport: there is no play key (owner, 2026-11-21: no
keys added for it).

- A pad is a tape. Empty: dark. Holds a tape: its track's colour, dim.
  Playing: bright, breathing with the beat. Waiting for the bar to start
  or stop: blinking. Recording: red.
- **Tap a tape:** it starts at the next bar (that track's other tape
  stops); tap it again and it stops at the bar end. When nothing plays,
  a tap starts the clock with it.
- **Hold a tape** (or an empty slot) **½ s:** open it.
- **Touch any pad:** it's the selected slot (a white edge): shift + "+"
  records into it, the sound menu and the macros set its track.
- **Scene pad (column 6):** starts that row on every track at the next
  bar; a track whose pad in the row is empty stops. **Shift + a scene
  pad:** everything stops.
- **Shift + a tape, then another pad:** copy it there. **Shift + hold a
  tape 2 s:** delete (it flashes red twice).

### A tape: steps (owner)

| Columns 1-4 | the page's 16 steps (row by row) |
|---|---|
| Columns 5-6 | the 8 page pads: row 1 = pages 1-2 ... row 4 = pages 7-8, in their own colour, not the track's |

- Page pads: the page shown bright, pages that count dim, pages off dark.
  The page the head is on pulses with the beat.
- **A page that's off reads empty and doesn't count** (owner); hold its
  page pad 2 s to switch it on, or off again. Writing a step on it
  switches it on too (owner). A page switched off keeps its notes and
  they're back when it's on again (owner). The tape plays only the pages
  that are on.
- **Tap a page pad** to show it; **the wheel** in Select steps through
  the pages (owner).
- **Tap a step:** on or off. A new step plays the **brush**: the last
  note or chord played in this tape's layout (a new tape: the track's
  root; the drum track: the last drum played).
- **Hold a step:** the grid turns into the tape's layout (as built, owner
  2026-11-30: it latches into melodic's grid, lit as melodic lights it;
  a tap there previews a note, a note or chord held and let go becomes
  the step's and the grid goes back; the held step tapped again leaves
  it unchanged). Before that:
  play the step's notes, let go to keep them (Song mode's step editor did
  works this way). Or hold a step and **turn encoder 1**: its pitch, in
  the scale; press the held step deeper: its velocity.
- **Shift + a page pad, then another:** copy the page.

### A tape: playing a layout (owner)

A layout plays the selected track: melodic, Duet, bass guitar, Prism, the
physics modes (Ripples, Sand, Orbits, Newton's cradle, bouncing notes,
recording into the tape once built), the drum track's drum pads, or its
synthesized kit. As built (owner, 2026-12-01): the drum track has two
instruments, the sampler and the drum machine (eight synthesized models),
each its own entry in the layout menu; both play the same drum pads.
As built (owner, 2026-12-01): a touch on a drum pad selects that drum,
shown blue (the rest in the instrument's colour, the sampler orange, the
drum machine amber); the wheel and the encoder then shape it (below, "The
macros"). Each instrument keeps its own settings, saved with the mode and
scale. Each track remembers its layout. In a layout the whole
grid plays and "-"/"+" are octave (owner).

## Controls and navigation (owner, 2026-11-29)

One job per control, the same on every screen; shift (the encoder's push,
held) is the second layer. Instrument (standalone) mode boots into Play,
the selected track in melodic, as before; Home, the recorder, is one
press away.

### The controls

| Control | Plain | With shift |
|---|---|---|
| Top encoder, turn | **Macro 3** of the selected track | **browse the screens**: each detent previews the next (it sweeps the pads in its colour), letting go of shift lands there |
| Top encoder, push | shift, held (never latched); a double click: metronome | - |
| Side wheel, turn | **Change**: Macro 2 of the selected track (its level unless remapped) | tempo, 1 BPM a detent |
| Side wheel, click | **Select**: the turn now moves the screen's selection (the track; Home: its rows; a tape's steps: its pages); click again: back to Change | - |
| Triangle, click | Home; again: back to where you were | the scale picker |
| Triangle, hold | the layout menu for the selected track | - |
| Diamond | the sound menu | the effects menu |
| Sentia (square) | bend, the Feel menu | MPE on or off |
| "-" / "+" | octave; in a tape's steps: stop at once, keeping the place ("-" twice: back to the start) / play from the place on the next thirty-second (playing: start over from the start) | undo / record |
| Pressure | **Macro 1** | - |
| Volume knob | the output level (read by the chip, applied before I2S) | - |

As built (2026-11-30): the preview lays the six screens out as the six
columns, Play on the left, and the card it leaves lights its screen's
column. Select shows its selection blinking, like an old phone's cursor
(as built: Home's scene column, the open page, Mix's column, elsewhere
the underglow). Clock's tempo (as built): it scrolls by once on
arriving and once it settles after a turn or taps, in 3-wide digits;
while the encoder or the wheel turns, the two digits it moves stand
still (tens and units, or units and tenths). The tap and metronome pads
keep working under it. The
selected track is one choice everywhere: Select in any screen, or a touch
on Home, and the layouts, the sound menu and the macros follow it.

### The screens

Shift + encoder steps through them in this order:

| Screen | What it is |
|---|---|
| **Play** | the selected track in its layout (boot lands here, in melodic) |
| **Home** | the recorder: tapes, scenes (below); hold a tape for its steps |
| **Mix** | columns 1-4 the synth tracks, 5 the drums, each column its level as a bar: a pad sets it in four steps by row, the wheel finely; shift + a column mutes it; column 6 is free (later: the shared effects' returns) |
| **Sound** | the sound menu (diamond's) |
| **Effects** | the effects menu (shift + diamond's) |
| **Clock** | the tempo in the pixel font: the encoder 1 BPM a detent, the wheel 0.1; a pad for tap tempo, one for the metronome |

### The macros

Every sound has three, each mappable from the companion app to any of
the engine's parameters (stored in the sound's preset):

- **Macro 1**, pressure: the level always, and the sound's own tone moves
  (`factory-presets.md`, "Macro 1 is pressure").
- **Macro 2**, the side wheel: by default the track's level; a bowed
  sound's is its bow's place (owner, 2026-12-09: away from you near the
  bridge, glassy; toward you over the fingerboard, warm), its level then
  on Mix.
- **Macro 3**, the top encoder: by default its space (the reverb and delay
  sends).
- **The drum track** (owner, 2026-12-01): its two move the selected drum
  (a touch on the drum pads): the wheel its decay, a sixth of an octave
  of time a detent (away from you: longer; the sampler's only shortens,
  0 is as recorded), the encoder its tune, a semitone a detent; ±12 each.
  The drum track's level is on Mix.

Steps are relative, so a macro moved to another parameter never jumps.
In controller mode the wheel and the encoder send MIDI CCs (proposed:
CC 1 and CC 2, settable).

### Recording

Shift + "+" records into the open tape, or on Home into the selected slot
(opening it in its layout): stopped, a bar of count-in clicks first and
the clock starts; playing, from the next bar. Again: the take ends at
that bar. Shift + "-": undo the last take. A new tape grows a page a bar
as it rolls (owner, 2026-11-21); on a tape with pages on, a take
overdubs inside them until it's ended.

**What a take keeps** (owner): each note lands on its step but keeps its
timing offset (up to half a step either way, 1/96 of a beat), its length
and its velocity. Bend, pressure and slide aren't kept for now. Each
track's head runs on its own.

While a step is held, the encoder sets its pitch in the scale and the
held step's depth its velocity (owner, 2026-11-29: the one place the
encoder isn't Macro 3).

### The metronome (owner)

- Two clicks made on core 1, outside the tracks and the effects: beat 1
  higher and brighter, beats 2-4 lower and softer (4/4).
- A double click of the encoder's push, or its pad on Clock: on or off,
  remembered. The count-in always clicks.
- To the phones / line out and USB audio; never onto a tape (tapes keep
  notes, not sound). Its level: the setting `metronome.level`.

### The shift light (owner, 2026-11-29)

The First Edition's RGB pixel by the encoder (the fifth on the underglow
chain), dim, the first that applies:

| State | Light |
|---|---|
| Shift held | white |
| Count-in | orange, flashing on the beat |
| Recording | red, flashing on the beat |
| Playing | green, flashing on the beat |
| Asleep | Sentia magenta, pulsing slowly |
| Otherwise | off |

The virtual control page and the companion app show the same colour.

### Rev A0 (the pre-production units 1-4)

The same firmware behaviour, built for Rev A0's pins: the encoder, the
wheel and the volume knob come from the virtual control page
(`tools/controls/`), circle is the encoder's push, and circle's
single-colour LED shows the shift light by brightness (lit while shift
is held, flashing on the beat while counting in, recording or playing, a
slow pulse asleep). Rev A0 keeps its own GPIO map; the First Edition has
its own build (`../../firmware/README.md`, "Two builds").

## Storage

- **A tape** = a short header (which pages are on, its layout, its brush)
  and a list of notes: step, offset, pitch, velocity, length (6 bytes).
  Up to 256 notes a tape (1.5 KB); a step tape is far smaller.
- **RAM (as built):** every tape's notes share a pool of 1,536 (8 bytes
  each, 12 KB), plus an undo copy of up to 256 notes: ~15 KB; ~38 KB
  free after.
- **Flash (as built):** a track's 8 tapes in a kv_store group (two
  sectors, power-cut safe), five groups; a note packs to 5 bytes, so a
  track holds ~800. Saved while stopped and silent, two seconds after
  the last change.

## Open questions

1. Projects: how many recorders, how you pick one, auto-save.
2. Song: chaining scenes into a song (repeat counts, or scene launches
   recorded as you play them).
3. The companion app: recorders to and from the computer (a `shared/`
   file format, with Sam).
4. The double click: two clicks within ~300 ms (to try on the board).

## Order of work (2026-11-29)

1. The board layer: the First Edition build (its pins, the TCA9555 keys,
   the encoder and the wheel, the volume knob, the jack sense, the shift
   pixel, the stereo output), Rev A0 kept on its own.
2. The shift light on both boards and the virtual control page.
3. Navigation: triangle, the screens and the ring, the wheel's Change and
   Select, recording on shift + "+".
4. Macros 2 and 3; Mix and Clock.
5. The macros' mapping in the preset record and the companion app.
6. Then: the synthesized drum kit (a drum track layout), physics modes
   into tapes, a bowed string engine, capture to tape.

## The reference, in short (internal: Ableton Move manual, 2026-11)

- 32 pads (4 x 8), 16 step buttons, 4 track buttons, 9 encoders, a wheel,
  a small screen, ~15 buttons (Play, Record, Loop, Capture, Copy, Delete,
  Mute, Undo, Shift, ...).
- 4 tracks, each an instrument or kit with two effects.
- Session: a row per track, a column per scene, up to 8 clips a track; a
  press launches at the next bar.
- Steps: 16 steps, pages beyond; hold a step + wheel for length.
- Recording: Record with a 1-bar count-in; overdub; Capture keeps what
  you just played; undo / redo.
- No song mode (a common request): room for TILES to do better.
