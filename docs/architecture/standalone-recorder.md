# Standalone mode: the Deck, a tape recorder (design)

Status: **design 2026-11-21; first build 2026-11-24** (below: "Built");
**controls and navigation redesigned 2026-11-29** ("Controls and
navigation", which replaces the earlier key tables); **the side wheel
taken out 2026-12-22** ("Without the side wheel"); **the encoder picks
the track and "-"/"+" stop and play the song, 2026-12-22** ("The encoder
and "-"/"+""); **one Settings menu and a wider undo, 2026-12-22**
(`controls-audit.md`).
"Owner" marks the owner's decisions; the rest is proposed and open to
change. Controller mode stays as it is.

## Built (2026-11-24)

On Rev A0 (`firmware/src/services/deck.c`, `deck_core.c`; keys in
`services/README.md`, "The Deck"): the Deck's home (launches and stops on
the bar, scenes, copy, delete), a tape's steps and
pages, recording from a layout or the drum sequencer (circle + diamond,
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
- A step's note picker (2026-12-23): "A tape: steps" below.
- The First Edition's controls as built 2026-11-24 (wheel: rows and
  pages; encoder: tempo; a volume-pot click that records) are replaced
  by "Controls and navigation" below: the released board's pot has no
  click (`../hardware/first-edition.md`).
- Mute and solo: not yet (owner, 2026-11-24: not on shift + "-"/"+",
  which stay record and undo everywhere; a key keeps one job). Copying a
  page, swing: not built.
- The drum track records from its own sequencer screen ("The drum track"
  below), not drum mode's view.
- A take opens its track's layout; each tape doesn't remember its own yet.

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
| Rows | tape slots 1-4 (5-8 have no control yet) |

The pads are the transport: there is no play key (owner, 2026-11-21: no
keys added for it).

- A pad is a tape. Empty: dark. Holds a tape: its track's colour, dim.
  Playing: bright, breathing with the beat. Waiting for the bar to start
  or stop: blinking. Recording: red.
- **Tap a tape:** it starts at the next bar (that track's other tape
  stops); tap it again and it stops at the bar end. When nothing plays,
  a tap starts the clock with it.
- **Hold a tape** (or an empty slot) **½ s:** open it.
- **Touch any pad:** it's the selected slot (a white edge): shift + diamond
  records into it, the sound menu and the macros set its track.
- **Scene pad (column 6):** starts that row on every track at the next
  bar; a track whose pad in the row is empty stops. "-" stops everything.
- **Shift + a tape, then another pad:** copy it there. **Shift + hold a
  tape 2 s:** delete (it flashes red twice). Shift + "-" brings back a
  tape deleted or copied over.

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
- **Tap a page pad** to show it.
- **Press an empty step** (owner, 2026-12-23): its note picker opens at
  once, melodic's grid lit as melodic lights it. The drum track's steps
  have no picker ("The drum track" below).
- **A step with notes:** a tap clears it; **held** 0.35 s, its picker
  opens and its notes sound.
- **In the picker a press picks** (owner, 2026-12-23): the note sounds, is
  the step's, and letting go goes back to the steps. A touch or a light
  press does nothing. Pads pressed together are a chord, up to 4 notes,
  the deepest press its velocity. The **encoder** moves the step's notes in
  the scale, heard at each detent. The step's own pad again: back,
  unchanged; still held from opening it, pressed deeper: its velocity.
- **Hearing the notes** while picking is a setting, `steps.hear_pitch` (on).
- **Shift + a page pad, then another:** copy the page.

### A tape: playing a layout (owner)

A layout plays the selected track: melodic, Duet, bass guitar, Prism, the
physics modes (Ripples, Sand, Orbits, Newton's cradle, bouncing notes;
a take keeps their notes too), Arp, or the drum track's sequencer. Each
track remembers its layout. In a layout the whole grid plays and "-"/"+"
are octave (owner); in Bouncing notes and the physics modes, stop and play.

**Arp** (owner, 2026-12-23) is melodic's grid with the pads held played one
at a time, from the lowest up and round again, an eighth apart: on the
song's grid while it runs, else at the tempo from the first press, which
sounds at once. The rate stays 1/8 until the side wheel is there to turn
it. Its colours are its own: roots green, fifths aqua, the rest white; the
pads held green, the one sounding white.

### The drum track (owner, 2026-12-23)

One screen does it all, and it is what the track opens in: playing it,
holding one of its tapes on Home, and its one entry in the layout menu,
which shows only drum layouts on this track.

- **The right two columns are the 8 drums.** A touch selects one, shown
  blue; a push plays it, into a take too. A finger on it, the encoder tunes
  it (below, "The macros"). Every hit is measured over the same few
  milliseconds, so the same hit gives the same velocity, and a pad is ready
  again once its key is half way back up, the finger still on it
  (`firmware/src/services/drum_strike.h`).
- **The left four are the selected drum's 16 steps.** A touch turns one on
  or off.
- **A held hit sets the steps' strength** (owner, 2026-12-26): hit a drum,
  keep the finger on it and touch steps, and they go in as strong as that
  hit; the drum's steps stay that strong until another held hit. A step
  that's already on takes the new strength; touched again at the same, it
  goes off.
- **Shift held** shows the 8 pages in the drums' place: tap one to show it,
  hold it 2 s to switch it on or off.
- **The page shown follows what plays** (owner, 2026-12-23). Touching a step
  or picking a page holds it still for 4 s, so it can be edited.
- Steps are in the kit's colour, the drums in amber (orange beside a kit
  near it; in the mix, each its own kit's), brighter with steps, and white
  as they sound.

Eight kits, picked in the sound menu, play the same 8 drums (owner,
2026-12-26): the **sampler**, which a new unit starts on, with a drum & bass
kit built in that a loaded sample replaces drum by drum, the **drum
machine's** six, synthesized, and the **mix**, each drum from any of the
others (in the sound menu, hold a drum and press a kit). Each keeps its own
tunes. All go through the track's own effects (owner, 2026-12-23): Diamond
held, as on the other tracks, all but the pump. With a drum held too, the
effects are that drum's alone (`firmware/src/services/README.md`, "Sound
menus"). All of it is saved with the mode and scale.

## Controls and navigation (owner, 2026-11-29)

One job per control, the same on every screen; shift (the encoder's push,
held) is the second layer. Instrument (standalone) mode boots into Play,
the selected track in melodic, as before; Home, the recorder, is one
press away.

### The controls

| Control | Plain | With shift |
|---|---|---|
| Top encoder, turn | **the selected track**, 1-4 then the drums; in the sound menu the sound ("The encoder and "-"/"+"") | **browse the screens**: each detent previews the next (it sweeps the pads in its colour), letting go of shift lands there |
| Top encoder, push | held with something else: shift (never latched). A click: that sound, that track ("The encoder and "-"/"+""); with nothing to confirm, a double click: metronome | - |
| Triangle, click | Home (from a tape's steps too); on Home: the selected track in its layout | the scales (a page of Settings) |
| Triangle, hold | the layout menu for the selected track; the drum track's: the drum layouts | - |
| Diamond, click | the sound menu; with a menu of its open, closes it | - |
| Diamond, hold 0.4 s | the effects menu (owner, 2026-12-23); with a drum held, that drum's | - |
| Sentia (square) | bend, on at every start (owner, 2026-12-23); held 0.4 s: Settings | held 2 s: MPE on or off |
| "-" / "+" | octave; in Bouncing notes and the physics modes: stop / play; in a tape's steps: stop at once, keeping the place ("-" twice: back to the start) / play from the place on the next thirty-second (playing: start over from the start); on Home, Mix, Effects and Clock the same for the whole song | undo / record |
| Pressure | **Macro 1** | - |
| Volume knob | the output level (read by the chip, applied before I2S) | - |

As built (2026-11-30): the preview lays the six screens out as the six
columns, Play on the left, and the card it leaves lights its screen's
column. Clock's tempo (as built): it scrolls by once on arriving and once
it settles after a turn or taps, in 3-wide digits; while the encoder
turns, its tens and units stand still. A press on any pad ends it and
does its job. The selected track is one choice everywhere: a press on
Home or Mix sets it, and the layouts, the sound menu and the macros follow.

### Without the side wheel (owner, 2026-12-22)

The side wheel isn't fitted, so it does nothing for now: the encoder and
its push are the only turning control. What only the wheel did, and what
is left:

| It did | Now |
|---|---|
| change the track from any screen | the encoder |
| Home's rows 5-8 | none: their tapes stay saved but can't be reached |
| a drum's decay | none (saved decays still apply) |
| the space (reverb and delay sends), the encoder's own job until then | the effects menu |
| tempo in 0.1 BPM, and from any screen | Clock, 1 BPM a detent, or tap |
| a track's level between the quarter steps | none |
| a bowed sound's bow place | tilting the key away |
| a tape's pages | the page pads |

The rest waits for the side wheel (owner, 2026-12-22).

### The encoder and "-"/"+" (owner, 2026-12-22)

One rule each, so nothing has to be looked up:

- **The encoder is the track.** It starts and changes nothing.
  In Play the track comes up in its own layout; Home and Mix light its
  column; in a tape's steps its tape of the same row opens; Effects shows
  it. Off Home and Mix a card shows the tracks for under half
  a second, on the columns they have there. Three exceptions: Sound (the
  sound, one a detent, page after page; owner, 2026-12-23), Clock (the
  tempo) and a step's picker or a drum with a finger on it (its pitch). While a take is on or
  waiting it does nothing: a take keeps its track.
- **A click of the encoder confirms** (owner, 2026-12-23): in Sound and
  Effects it keeps what shows and closes the menu, back to what was under
  it; on Home and Mix it goes and plays the selected track; elsewhere it
  puts the track's card away. It is a click when let go within 0.35 s (first
  guess) with nothing done meanwhile; a turn, a key or a pad under the push
  makes it shift. Such a click never counts toward the metronome's two:
  those are for Play, a tape's steps and Clock.
- **A pad confirms too** (owner, 2026-12-23): in Sound the first press on a
  pad picks and plays it; pressing the one already picked keeps it and
  closes the menu.
- **"-" stops, "+" plays** what the screen is about, at once: the tape in
  its steps, the drums' on the drum track, the balls or the physics mode in
  its layout, everything on Home, Mix, Effects and Clock. "+" brings back
  what "-" stopped, in step with each other; before anything was stopped,
  the selected row. The balls and the physics modes stop and go on with
  the song.
- **The physics modes and Bouncing notes are layouts like the others:**
  they play the selected track's sound and a take keeps their notes.
- **The drum track's sounds** are its eight kits, in the sound menu.
- **A new First Edition starts in this mode;** the mode chosen last is
  remembered.

### The screens

Shift + encoder steps through them in this order:

| Screen | What it is |
|---|---|
| **Play** | the selected track in its layout (boot lands here, in melodic) |
| **Home** | the recorder: tapes, scenes (below); hold a tape for its steps |
| **Mix** | columns 1-4 the synth tracks, 5 the drums, each column its level as a bar: a pad sets it in four steps by row; shift + a column mutes it; column 6 is free (later: the shared effects' returns) |
| **Sound** | the sound menu (diamond's): a pad or the encoder picks the sound |
| **Effects** | the effects menu (diamond held) |
| **Clock** | the tempo in the pixel font: the encoder 1 BPM a detent; blocks of pads for tap tempo, the metronome's click, its ticks on the pads, the bar's beats (the signature) and the count-in, each its colour (`firmware/src/services/README.md`) |

### The macros

Every sound has three, each mappable from the companion app to any of
the engine's parameters (stored in the sound's preset):

- **Macro 1**, pressure: the level always, and the sound's own tone moves
  (`factory-presets.md`, "Macro 1 is pressure").
- **Macro 2**: no control moves it for now. A bowed sound's is its bow's
  place (owner, 2026-12-09: up near the bridge, glassy; down over the
  fingerboard, warm).
- **Macro 3**: by default its space (the reverb and delay sends). No
  control moves it for now; the effects menu sets both.
- **The drum track** (owner, 2026-12-01): with a finger on a drum pad the
  encoder is that drum's tune, a semitone a detent, ±12. Its decay (a
  sixth of an octave of time a step; the sampler's only shortens, 0 is as
  recorded) has no control for now. The drum track's level is on Mix.

Steps are relative, so a macro moved to another parameter never jumps.
In controller mode the encoder sends a MIDI CC (proposed: CC 1, settable;
not built).

### Recording

Shift + diamond (owner, 2026-12-23) records into the open
tape, or on Home into the selected slot (opening it in its layout):
stopped, the count-in's clicks first and the clock starts; playing, from
the next bar. Again: the take ends at that bar; before it has begun, it's
called off. Shift + "-": undo the last take, or whatever came after it: a
tape deleted or copied over, a set of sounds. A new tape grows a page a bar
as it rolls (owner, 2026-11-21); on a tape with pages on, a take
overdubs inside them until it's ended.

**What a take keeps** (owner): each note lands on its step but keeps its
timing offset (up to half a step either way, to 1/192 of a beat), its
length and its velocity. Tapes play quantized to the sixteenth (owner,
2026-12-23): `record.quantize` works as they play, so changing it changes
every tape at once and loses nothing. Near 100 % a roll faster than
sixteenths falls onto one step. The same note twice within a 1/128 (a take
played over itself, a pad that bounced) plays once: struck twice, it clicks.
A note hit up to half a step before a take
begins is its first step's. Bend, pressure and slide aren't kept for now. Each
track's head runs on its own.

In a step's picker the encoder sets its pitch in the scale, and the step's
pad, still held, its velocity by depth (owner, 2026-11-29).

Four settings, from the computer (owner, 2026-12-23):

| Setting | Values | |
|---|---|---|
| `record.count_in` | 0-4 bars (1) | before a take from stopped; 0: at once |
| `record.time_signature` | 4/4 (default), 3/4, 5/8, 6/8, 7/8 | the bar everywhere in the recorder: count-in, launches, takes, pages |
| `record.metronome` | on (default), off | clicks through a take; the count-in clicks either way. Three clicks (owner, 2026-12-26): a beep while playing, a tight tick through a take, a soft low one until it begins (counting in, or waiting for the bar) |
| `record.quantize` | 0-100 % (80) | how much of a played note's distance from its step is taken off |

**A page is one bar**, so in 3/4 and 6/8 it plays its first 12 steps, in
7/8 14, in 5/8 10; the pads past them are dark and do nothing, and what was
on them is kept for 4/4. 5/4 would need 20 steps, more than a page holds.
A new signature waits until nothing plays.

### The metronome (owner)

- Two clicks made on core 1, outside the tracks and the effects: beat 1
  higher and brighter, the others lower and softer. A beat is the
  signature's lower number: quarters in 4/4 and 3/4, eighths in the others.
- It clicks through every take (`record.metronome`) and stops as the loop
  closes. A double click of the encoder's push, or its pads on Clock: on or
  off, in a take that take's only; on, it starts a stopped clock; off again
  after a restart.
- The clock stops with the last tape, however it went: stopped, deleted,
  copied over or undone, TILES asleep or not. The metronome alone keeps
  running until "-" or until it's off.
- To the phones / line out and USB audio; never onto a tape (tapes keep
  notes, not sound). A level of its own (proposed): not built.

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

The same firmware behaviour, built for Rev A0's pins: the encoder and the
volume knob come from the virtual control page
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
   Select, recording on shift + diamond.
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
