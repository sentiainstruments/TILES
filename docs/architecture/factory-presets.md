# Factory presets: the sound design (planning)

Status: **pages 2-4 built, 2026-11-23** (below): every page holds factory sounds (96, every slot; 2026-11-29 batch below). The owner's brief: high-quality sounds
for techno, hard techno, EDM, dubstep, pads, plucks, melodic and harmonic
playing, with a sound of our own. The slots, store and browsing are
decided in `sound-roadmap.md` ("Presets: 96 slots in 4 pages"); this note
is what goes in them and what the engines need first. Nothing here is
decided yet unless marked.

## The Sentia sound (proposal)

- **Pressure is part of every sound.** Every preset gives pressure a job
  (opens, thickens, drives, moves the wave, adds grains), slide a colour,
  bend the pitch. A preset that ignores the hand isn't finished; this is
  what no other instrument's presets do.
- **Glossy by default, grit per patch** (decided 2026-11-14): clean and
  tightly tuned, space from the plate and the ping-pong delay; drive,
  fold and crush where the genre wants them.
- **Built for the grid:** a chord on one track stays clear (pads keep
  their lows in check), basses are mono or legato with glide, leads
  glide too.
- **Named in our own words:** one or two plain words, at most 10
  characters; never an instrument, an artist, a track or a product. One
  factory name breaks this today and gets a new one in the preset pass:
  *reese* (an artist's alias); *hoover* (a brand) became *swoop*.

## The pages (proposal)

The same row is the same role on every page, so the hand learns one map:
row 1 basses, row 2 chords and stabs, row 3 leads, plucks and arps,
row 4 pads, textures and effects.

| Page | Genre | Row 1 | Row 2 | Row 3 | Row 4 |
|---|---|---|---|---|---|
| 1 | Techno, hard techno | rumble, acid, squelch, offbeat, pound, deep | dub chord, rave stab, hard stab, organ stab, howl, metal | bleep, arp, sync lead, siren, pulse, acid lead | drone, fog, wash, ritual, tunnel, riser |
| 2 | EDM | house bass, saw bass, pluck bass, sub, bounce, fm bass | supersaw chord, future chord, piano chord, stab, brass, vox chop | supersaw lead, big lead, pluck, bell pluck, arp, glide lead | trance pad, wide pad, air, sweep, riser, impact |
| 3 | Bass music, dubstep | wobble, growl, yoi, neuro, rift, sub | talk, formant stab, metal stab, horn, chop, tear | screech, laser, fm lead, sync lead, saw lead, siren | dark pad, drone, scatter, dust, noise, downlift |
| 4 | Pads, keys, melodic, harmonic | sub, round, pluck bass, solid, upright, sine | tine, keys, organ, choir, strings, chord | pluck, harp, glass, chime, kalimba, music box | cloud, shimmer, haze, air, swell, halo |

The names are working titles; the sounds get their own words when made.
Today's 20 factory sounds fill a third of it already.

## Page 2 (built 2026-11-23)

24 sounds on the new wavetable banks and three new FM voices, after the
owner's brief to follow the archetypes the best-known commercial preset
libraries are built on (studied: the big wavetable synths' and the
classic FM synths' factory banks, and techno, EDM and dubstep production
practice; internal only, nothing copied, the values ours; no product is
named anywhere a player reads). Same rows as page 1:

| Row | Sounds | The archetype |
|---|---|---|
| Basses | yoi, growl, bounce, pound, deep, punch | the vowel "yoi" scoop; the wavetable growl wobbling in eighths; riddim's mid chopped in sixteenth triplets over a whole sub; the hard-techno folded hit; the dub-techno sweep; the plucky FM bass |
| Plucks, leads | future, organ, dub, sync, screech, brass | future-bass chords (seven saws scooping up, pumped); the house organ; the dub chord into the delay; the rave stab; the gliding growl lead; FM brass |
| Pads | drift, bow, tunnel, whisper, riser, pulse | the evolving wavetable pad; the warm seven-saw pad, filter opening; the dark techno pad over two bars; vowel grains; the riser (an octave in four seconds, noise rising); soft drawbars |
| Bells, keys | mallet, metal, bleep, drops, ember, keys | the FM mallet; a metallic bell; the techno bleep; water drops; a folded bell; percussive drawbars |

Levels set by render so each row sits with page 1's (within ~2 dB while
sounding). Unit 2 (`synth bench`, cycles a voice): future 437, warm 399,
growl 379, riser 374, yoi 335, drift 327, tunnel 287, rave 246, riddim
227, halo 214, screech 203, pound 191, dub 188, ember 170, whisper 168,
brass 162, punch 144, deep 143, keys 130, organ 127, drops 120, metal
108, mallet 106, bleep 106. The renders are the owner's to judge; the
names are working titles.

## Pages 3 and 4 (built 2026-11-23)

The owner asked for more in the style of the big wavetable synths'
dubstep presets, and heavy techno. Two banks came first (neuro, hard:
`synth-engines.md`, "Wavetable library"), then 48 sounds on the same
rows, levels matched by render to pages 1 and 2.

| Page | Basses | Plucks, leads | Pads, effects | Bells, percussion |
|---|---|---|---|---|
| 3: dubstep, bass music | neuro (sixteenth steps), tear (eighth-triplet gate), wub (the first wobble), rip (scoop and tear), snarl (a growl played by pressure and slide), drop (a falling sine) | laser, horn (vowel brass), chop (vocal chop), siren, zap, whistle | doom, fall (downlifter), impact (boom), void, wind, swell (the build) | glint, spark, musicbox, steel, arp, glow |
| 4: heavy techno | thump (a tuned kick), gravel (offbeat), chug (gated in sixteenths), grind, roll (ducked), brawl (big beat: phase modulation folded hard, a narrow honk near 1 kHz over a weak low end, crushed; fitted to a reference recording) | slam, alarm (octaves in sixteenths), melt, clang, gate (chopped chord), ping | dread (four-bar drone), yawn, ritual, fog, cathedral, wash | frost, anvil, glitch, gong, zip, blast |

A slot written from the computer takes the factory sound's place;
clearing it brings it back. The heaviest on the engine's cost: blast and
swell (seven copies), like super.

## The 2026-11-29 batch

The owner asked for basses and pads in the wonky, pumped future-bass
style, the classic rave lead (the two hoover-like sounds made one), and
no two sounds alike. Drafted on the computer, rendered as phrases at
140 BPM, then placed by the owner:

| Slot | Was | Now |
|---|---|---|
| p1 pad 5 | solid (FM bass) | *wonk*: detuned saws wobbling in pitch after the attack, gliding, pumped |
| p1 pad 10 | hoover | *swoop*: pulse-width-swept saws over a square an octave down, five copies in a deep chorus, swooping up an octave into each note |
| p1 pad 11 | tine (FM piano) | *bloom*: a pumped chord pad, five saws scooping into each chord, a slow pitch wobble |
| p1 pad 24 | (empty) | *warble*: a pad off a warped tape, wavering pitch, a little hiss |
| p4 pad 9 | scream (the second hoover) | *melt*: five wide saws bending up into each note, saturated, the lows in a sub |
| p4 pad 14 | hiss | *yawn*: a talking bass, pressure opening its vowel |
| p4 pad 19 | tick | *frost*: long glass grains, octaves and fifths above, a third backwards |

Every one keeps the expression rule (`test/test_mpe.c`); levels by
render with their kind (basses about -18 dBFS loudest 0.1 s, pads about
-24, swoop 2 dB over its row). Unit 4 (`synth bench`, cycles a voice):
wonk 648 (the heaviest sound: its vibrato retunes every copy each step),
melt 558, swoop 552, frost 526, bloom 474, yawn 474, warble 394. tine and
solid's FM voices stay in `fm_patches.c` (tine is a test's voice).

**Alike:** a held note's spectrum shape, envelope, pitch movement and
stereo, compared over every pair (scratch tool). Two drafts were dropped
as near-copies (a square drop-bass of *yoi*, a vowel pad of *choir* and
*ghost*).

**The near-copies made one** (owner: "fuse them"): of each close pair the
first stays, the other's slot gets a new sound that is near nothing.
acid takes burn by pressure (Macro 1: drive +1.6 and fold +0.3 at full,
its own pressure level down to 0.05 so it stays in the rule), slam
takes smash's extra drive by pressure; neuro stays for riddim, swell
for warm, drift for tide, choir for ghost, air for halo, slam for rave.
The new ones, by their rows: *bounce* (p2 pad 3: a short square bass
that boings up into each note), *sync* (p2 pad 10: a lead sweeping down
through the voice bank's sync frames), *bow* (p2 pad 14: a nasal saw
pair through a band-pass, vibrato after), *pulse* (p2 pad 18: a pulse
pad, its width swept slowly), *whistle* (p3 pad 12: a near-sine with
breath, gliding), *wind* (p3 pad 17: noise through a wandering band-pass
tuned to the note), *chug* (p4 pad 3: a folded bass, its filter gated in
sixteenths; gating its level hid the expression under the edges' splatter),
*wash* (p4 pad 18: grains of a saw through a resonant filter, swept).
Unit 4: chug 558, wash 417, slam 361, acid 303, sync 301, bounce 300,
bow 282, pulse 272, wind 200, whistle 181. The closest pairs now sit at
the old 1st percentile: steel and anvil, organ and keys, lead and horn,
glint and slam, super and future.

## Bowed sounds (2026-12-08)

The bowed engine's six sounds (`synth-engines.md`, "Bowed"), each in the
slot of the sound most like it (owner: look-alikes; glass stays track
4's default, the rubbed glass takes glow's slot):

| Slot | Was | Now |
|---|---|---|
| p2 pad 5 | deep | *bass*: a double bass, heavy slow bow, a long ring |
| p2 pad 14 | bow | *cello*: a warm string bowed near the middle, a low body |
| p2 pad 20 | metal | *vibes*: a vibraphone bar under a bow, ringing long |
| p3 pad 8 | horn | *violin*: brighter, bowed nearer the bridge |
| p3 pad 17 | wind | *drone*: a string bowed slow, a very long ring |
| p3 pad 24 | glow | *rubbed*: a glass rim, pure, slow to speak |

All poly, velocity 0.3 of the level; held to the expression rule
(`test/test_mpe.c`) by the bow: pressure and slide make it heavier, nearer
the bridge and sharper-edged, and open the string's edge (strings: cutoff
0.7-1.4 kHz, +2 octaves at full pressure, +1.8 with slide, under the
bridge's fixed roll-off; vibes and rubbed brighter at rest, +1.2). The
violin, cello and bass vibrate after a moment (synth-engines.md, "Bowed").
Levels by render with their rows (loudest 0.1 s). Not yet heard on a
board.

## Recipes by genre (what makes each work)

Techniques as widely taught in synthesis (and as read in open projects'
factory banks, to be studied: Surge XT, Vital's community tables, Helm,
Odin 2, Mutable Instruments' Plaits; internal only, nothing copied: the
values are ours, as with the engines).

- **Techno:** basses short and dry, a filter envelope doing the work, the
  low end mono; *rumble* is a long low sine through the plate, darkened
  and pumped by the kick; dub chords are a detuned saw stack through a
  band-pass, short, drowned in delay; stabs bright and percussive.
- **Hard techno:** everything driven: square and saw through overdrive,
  fold and a little crush; *pound* a distorted bass on every offbeat;
  hard stabs with a fast pitch drop; acid at high resonance into drive.
- **EDM:** the supersaw (7 detuned saws, ~20-50 cents, a high-pass under
  them, wide); future chords pitch-bending into each note, pumped; plucks
  with a fast filter envelope into a long reverb; leads in unison with
  glide.
- **Dubstep, bass music:** the wobble (an LFO on the filter or the wave
  position, synced at 1/8, 1/16, triplets); growls from FM and a moving
  formant (vowel) table through drive and fold; *yoi* a vowel sweep; the
  sub kept clean and separate from the mid bass.
- **Pads:** slow attack, unison or grains, a slow LFO on the wave, chorus
  and plate; pressure opening and thickening them (the granular sounds
  already do).
- **Plucks, keys, melodic, harmonic:** short envelopes with velocity to
  the filter; FM for bells and tines; additive (glass) frames for organs;
  chords that keep their voicing clear.

## What the engines need first

The presets above can't all be made today. In order of what they unlock:

1. **The preset store** (built 2026-11-23): presets live in flash and a
   track plays a RAM copy; ~5 KB of RAM came back.
2. **Four macros per engine** (decided direction, `sound-roadmap.md`):
   what the encoders and the app move, set per preset.
3. **Wavetable engine additions**, cheap ones first:
   - noise, a sub, a second LFO, unison up to 7: built 2026-11-23
     (`synth-engines.md`, "Wavetable extras"; *super* costs 418 cycles);
   - more wavetables: built 2026-11-23, nine banks (talk, growl, fold,
     bits, sweep and organ added), built into one of 4 RAM slots when a
     track's sound needs one (`synth-engines.md`, "Wavetable library").
4. **The drum synth** (planned): kicks for rumble and hard techno.
5. **A formant (vowel) filter** for talking and growling basses.

RAM was the limit for 3 and 5: ~55 KB is free with the wavetable
library's fourth slot (2026-11-23).

## Expression: a job for every movement (2026-12-14)

Before: one rule for every sound, "pressed, louder and brighter", tuned
with pressure rising from zero. Owner: the sounds didn't use the hand. On
recorded hands (`firmware/test/captures`) a firm strike leaves pressure at
60-75 % of the full range, and with Feel's old default (full at depth 900)
at all of it: nothing was left to lean into. Now:

- **Pressure is what the hand adds after the strike**
  (`synth-engines.md`, "Pressure after the strike"); Feel's default is full
  at depth 1450, the hardest lean. A strike alone changes nothing: a sound
  starts as it was made.
- **Leaning in is heard on every sound that lasts**, as more level, another
  tone or movement, and **each sound has its own job for it**: bubble sings
  on, growl's wobble steps up to sixteenths, silk's breath opens, stutter
  chops. New sounds get a job of their own, not a share of everything.
- **What died away comes back** under a leaning finger (`pressure_hold`):
  bells and plucks, 26 of which used to ignore a held hand.
- **Slide** (CC74, 0 to 1) changes a sound's tone, its level within 3 dB.
  (The pads don't send slide yet; external MPE controllers do.)
- **Bend** bends the pitch.
- **The strike** (2026-12-09): a hard one (127 against 32) starts brighter
  (x1.08 over the first 150 ms) or sooner (half its loudest 20% sooner);
  pure tones, open-filtered sounds and hits whose envelope sets their tone
  are named in `test_mpe.c`, and a bowed string's hard strike plucks
  (`synth-engines.md`, "Expression every engine shares").

`test/test_mpe.c` holds every factory sound to this with the recorded
gesture: struck to 65 %, held, then leaned on.

Each sound reaches it through its own controls: the filter
(`pressure_oct`, `slide_oct`), the wave (`wave_pressure`, `wave_slide`)
when the filter is open, the modulators' boost for FM (`pressure_db`,
`slide_db`), and `pressure_level`. Measured over 300 ms from the note's
loudest moment (on a decaying sound a later window only hears the
reverb). A sound played without pressure or slide is unchanged. Short
hits whose tone a held pressure can't reach get the level only: stab,
smash, arp, roll, slam, cathedral (already fully open), anvil, glitch,
and for slide also dub, ember, doom, zip. DX7 bank voices get the
calibrated FM defaults. `test/test_mpe.c` holds every factory sound to
the rule.

**Macro 1 is pressure** (owner, 2026-11-29): besides the level it always
adds, what pressure moves is the sound's own and can be changed per
sound: the cutoff (`pressure_oct`), the wavetable position
(`wave_pressure`), and from 2026-11-29 the resonance, drive and fold
(`pressure_res`, `pressure_drive`, `pressure_fold`, added at full
pressure; granular sounds take the resonance, with their grain size,
density and spray; FM its modulators' brightness). All in the sound's
preset record, so the companion app shows and edits them (PRESET GET,
PUT). The factory sounds keep their tuned moves; a record from before
the three new ones reads as pressure moving none of them.

### How new sounds are designed

Not by copying recordings (owner, 2026-12-14: the results weren't worth
it). What worked: decide the role and the job of each movement first;
build it from two or three simple parts (a body, a layer that says
something else, space); play it with a recorded hand inside a short loop
with drums, next to what it replaces, at the same loudness; the owner picks
by ear. `dist/touch_prototype/` (not in git) holds the first round's tools.

## How a preset is made

1. The recipe in a factory table (our own values).
2. Rendered on the computer through the engine's own code to a WAV
   (`scratchpad` render tool, as the granular tuning on 2026-11-23): a
   phrase per role (chord swell for pads, a line for basses, an arpeggio
   for plucks), pressure and slide moving.
3. The owner listens; tuned; then on the board (`synth bench` for its
   cost, the soak for its load).
4. Its expression to the rule above (`test/test_mpe.c` fails otherwise).

## Open questions

1. The page map: genres by page and roles by row, or another order?
2. Which engine additions first, given the RAM (the store, then noise
   and sub, then the second LFO and the bank library, then unison 7)?
3. A new name for *reese*.
