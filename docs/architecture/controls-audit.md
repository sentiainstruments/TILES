# Controls audit (2026-12-22)

Every key and combination, and where it should live: standalone first, then
controller mode. **The
owner approved the changes below and they are built (2026-12-22, not yet
tried on a board);** how they work now: `firmware/src/services/README.md`,
"Settings" and "The Deck".

## The rules it is measured against

From published accessibility and controller guidelines, and from what
players report about instruments with few keys:

1. A control does one job on every screen.
2. Everything can be reached with single presses; combinations are only
   shortcuts to something that also has a place.
3. One way in, the same way out, on every menu.
4. The lights always say which screen this is and what is set now, by
   place as well as by colour.
5. Nothing is lost by one wrong press: it can be undone.

## The settings menus: the main problem

Holding square opened the Feel menu. Three things made it confusing:

- **Four rows that looked the same.** Haptics, bend, pressure and LED level
  were all magenta; nothing said which row was which.
- **Two menus nobody could find.** Light effects and note layouts opened
  only from inside the Feel menu, by a short press of shift with square or
  triangle.
- **Each behaved differently.** Feel picked on a touch and stayed open; the
  other two picked on a press and closed.

Also, "layouts" meant two things: the instruments under triangle (melodic,
Duet, Prism...) and the note arrangements hidden in here.

**Now: one Settings menu.** Hold square to open it. "-"/"+" turn its
pages, as they do in Sounds:

| Page | Colour | On the pads |
|---|---|---|
| Feel | a colour a row | haptics, bend, pressure, LED level; each row a bar filled up to its level, and the row just set shows itself (the pad knocks, the lights change) |
| Scale | magenta | the scales |
| Notes | cyan | the seven note arrangements, the old "layouts" |
| Light | amber | the twelve light effects |

On every page a press picks, a resting finger previews the notes and
lights, the menu stays open to compare, and triangle or square closes it.
Shift + triangle stays as the shortcut to Scale. "Layouts" only means the
instruments under triangle.

## Which track is this?

The light under the pads is the selected track's colour in every layout
(rose, blue, green, yellow, the colours of Home's columns), red while a
take records. It used to be the layout's, which the pads already say.

## Every control

| Control | Before | Now |
|---|---|---|
| Turn | the track; Clock: tempo; a step or drum held: its pitch | keep; in Sounds, the sound (owner, 2026-12-23) |
| Shift + turn | the next screen | keep |
| Triangle | Home, and back to playing | keep |
| Triangle, held 0.4 s | the layout menu | keep; on the drum track it shows only the drum layouts (owner, 2026-12-23) |
| Shift + triangle | the scale picker | keep, as the shortcut to Settings' Scale page |
| Triangle, held 10 s | controller / standalone | keep |
| Diamond | Sounds | keep |
| Shift + diamond | Effects | diamond held 0.4 s (owner, 2026-12-23), as triangle and square hold for their menus; shift + diamond records (owner, 2026-12-23) |
| Square | bend on/off, off at power-up; in the physics modes, the mode's other physics | keep: "the layout's own switch"; bend starts on (owner, 2026-12-23) |
| Square, held 1 s | the Feel menu | Settings, after 0.4 s like triangle |
| Square held, "-"/"+" | haptics down / up | removed: it is the first row of Feel |
| Shift + square or triangle, inside Feel | Light effects; note layouts | removed: they are pages |
| Shift + square, held 2 s | MPE on/off | keep (owner) |
| "-" / "+" in a layout | octave; bass: frets; Orbits and Bouncing notes: stop / play | keep; Cradle, Sand and Ripples stop / play too |
| "-" / "+" on Home, Mix, Clock, steps, the drum track | stop / play | keep |
| "-" / "+" in Sounds | pages | keep |
| "-" / "+" in Effects | the track, which the encoder also did | stop / play, to hear an effect on the running song |
| "-" and "+" together | transpose | keep |
| Shift + "-" | undo | keep; undo also brings back a tape deleted or copied over, or the four sounds a set replaced |
| Encoder, a click | nothing | confirms the sound or the track being picked (owner, 2026-12-23) |
| Shift, double click | metronome | keep where a click confirms nothing (it is also a pad on Clock) |
| Shift, held 4 s and 8 s | screensaver; panic and sleep | keep (owner) |
| Home: tap, hold 0.5 s | start or stop at the bar; its steps | keep |
| Home: shift + a tape, then another | copy | keep |
| Home: shift + hold 2 s | delete | keep; undo brings it back |
| Home: scene; shift + scene | start the row; stop all | shift + scene removed: "-" does it |
| Steps: an empty step | a tap wrote the last note played | a press opens its note picker (owner, 2026-12-23) |
| Steps: a step with notes | a tap clears it, held it opens its notes | keep |
| Steps: picking a note | held 1/4 s | a press picks it and goes back (owner, 2026-12-23) |
| Steps: hold a page 2 s | page on/off | keep; the drum track: with shift, the drums being where the pages were |
| The drum track | 8 drum pads to play; a step's picker to choose its drum | one sequencer screen: the drums at the right, touched to select and pushed to play, the selected one's steps at the left (owner, 2026-12-23) |
| Mix: a pad; shift + a column | the level; mute | keep |
| Sounds: a pad | picks | keep; pressed again it confirms and closes, as the encoder's click (owner, 2026-12-23) |
| Sounds: shift + a pad, columns 1-4 | a set: all four tracks' sounds | keep; undo brings them back |
| Physics: strike; shift + tap; shift + hold 1 s | make or remove; remove; clear all | keep |
| The four keys together, 0.7 s; three of them, 8 s | games; debug | keep: hidden on purpose |

## The menu under triangle

From pad 1 on, row by row, with no gaps: Melodic, Duet, Bass guitar, Prism,
Bouncing notes, Cradle, Sand, Ripples, Orbits, Arp, then controller mode's own
(Sequencer, Drums, Volca, Ableton). A mode is on the same pad in both device
modes. A custom order set from the companion app is kept. Show desk ships
off the menu (owner, 2026-12-22); `menu modes 15 show` puts it there. The
drum track's menu holds the drum layouts alone, from pad 1: the drum
sequencer, for now.

## Controller mode

Same rules, same Settings. Fixed:

| Where | Before | Now |
|---|---|---|
| Sequencer capture | every key dark | diamond pulses while it records, circle on the beat |
| Sequencer capture, no tempo yet | the press did nothing | starts at 120 BPM, as "+" does |
| "+" after the computer's clock went away | could do nothing | always plays |
| Triangle | pulsed for music playing elsewhere in Melodic, Duet and Bass only | in every mode (drums: its other page) |
| Bass guitar, Ableton | "-"/"+" dark | "+" lit while the frets or the track window are past the first |

New jobs (owner, 2026-12-22), each the same in every mode:

- **Circle, four taps:** the tempo, in every mode but Show desk. With
  nothing playing it only sets the tempo; the clock stays stopped.
- **The encoder's turn** (First Edition): the tempo, 1 BPM a detent. A clock
  coming in rules. With shift held it does nothing.
- **"-" / "+" in all four physics modes, standalone too:** stop and play,
  as Orbits and Bouncing notes. Stopped, everything stands still and what's struck waits;
  "+" carries on whole beats later. The octave is the one set in Melodic.

A tempo just tapped or turned shows on the shift light, green on its beat,
for 3 seconds.

## Known gaps

- Bouncing notes shows six of its twelve lanes in standalone: the keys
  that scrolled to the others are undo and record there.
- Home's rows 5-8, a drum's decay and the space control wait for the side
  wheel.
