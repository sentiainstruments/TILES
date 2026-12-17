# Factory presets: the sound design (planning)

Status: **four curated pages, 2026-12-14** (below). The slots, store and
browsing are in `sound-roadmap.md` ("Presets: 96 slots in 4 pages").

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

## The pages (2026-12-14)

Owner: banks that make sense instead of a flood of sounds; curate, then
organize. 96 sounds became 64, and the grid means something:

- **A page is a world:** Bubbly, Club (techno), Heavy (bass music), Dream
  (breath, strings, glass).
- **A row is a role, the same on every page,** top to bottom: bass, chords,
  lead, air.
- **A column is a set:** its four sounds are made to play together, one a
  track. The first set is the tracks' sounds at power-up; shift + a pad in
  the sound menu loads a whole set, a row a track.
- **Four sets a page; the last two columns are empty,** the player's own.

| Page | Row | Set 1 | Set 2 | Set 3 | Set 4 |
|---|---|---|---|---|---|
| 1 Bubbly | bass | gum | plum | wonk | punch |
| | chords | jelly | glass | stutter | pluck |
| | lead | bubble | flute | coo | musicbox |
| | air | silk | shimmer | choir | cloud |
| 2 Club | bass | acid | rumble | pound | chug |
| | chords | organ | dub | stab | gate |
| | lead | bleep | ping | alarm | swoop |
| | air | tunnel | fog | ritual | riser |
| 3 Heavy | bass | growl | wobble | neuro | reese |
| | chords | future | chop | clang | brass |
| | lead | screech | yoi | siren | laser |
| | air | doom | void | blast | fall |
| 4 Dream | bass | sub | drop | bass | yawn |
| | chords | warble | ember | chime | bloom |
| | lead | pure | violin | whistle | cello |
| | air | air | whisper | drift | frost |

Page 1 is finished sound by sound. Page 2, Club, has its first pass
(2026-12-14, waiting on the owner's ear): a set a style, each sound one job
leaned on.

| Set | Style | Bass | Chords | Lead | Air |
|---|---|---|---|---|---|
| 1 | acid | acid: squelches | organ: the rotor spins up | bleep: rings on, steps down | tunnel: opens |
| 2 | dub | rumble: swells back | dub: thrown into the delay | ping: rings, brighter | fog: swirls faster |
| 3 | warehouse | pound: rings on, grits | stab: rings open | alarm: screams | ritual: the voice opens |
| 4 | rave | chug: the roll doubles | gate: opens bright and wide | swoop: churns | riser: floods the room |

Page 3, Heavy, the same (2026-12-14, waiting on the owner's ear); growl,
yoi and brass kept their jobs.

| Set | Style | Bass | Chords | Lead | Air |
|---|---|---|---|---|---|
| 1 | future | growl: speeds up and bites | future: wubs in triplets | screech: screams | doom: opens and sings |
| 2 | wobble | wobble: roars open | chop: sings "ee" again | yoi: says "yoi" | void: stirs |
| 3 | neuro | neuro: stutters | clang: rings like a bell | siren: speeds up | blast: holds |
| 4 | reese | reese: churns faster, opens | brass: brighter | laser: echoes away | fall: falls into the room |

Page 4, Dream, the same (2026-12-14, waiting on the owner's ear); the
bowed strings (bow pressure is their job), chime, pure, whisper and frost
kept theirs.

| Set | Style | Bass | Chords | Lead | Air |
|---|---|---|---|---|---|
| 1 | haze | sub: warms | warble: the tape warps | pure: turns to glass | air: shimmers |
| 2 | strings | drop: holds and growls | ember: glows on | violin: the bow digs in | whisper: the voices come closer |
| 3 | chamber | bass: the bow digs in | chime: brighter | whistle: more breath | drift: drifts faster (struck harder, it opens) |
| 4 | lullaby | yawn: says "aah" | bloom: blooms | cello: the bow digs in | frost: brightens |

A bowed note costs as much as four others (~960-1,170 cycles on unit 4),
so its sets' other sounds are light: ember and bloom one copy, drift two.

**What a set must pass** (`test/test_sets.c`): its wavetables, layers' too,
fit the slots (three besides classic); a bass note, a four-note chord, a
lead note and a three-note chord held together all sound, bass first or
air first (every set on unit 4 too, struck together; all four tracks
leaned on at once, load at most 83 %, no voice lost but one on Bubbly's
first set and one to three on Dream's second); each role sits at
its loudness (K-weighted: bass -19, chords -20, lead -21, air -21.5 dB,
within 2); and loaded over any other set as shift + a pad does, every
track takes its sound.

**What was cut** (37, near-duplicates by measurement or a role already
filled; the last table with them is commit ae13610): lead, super, sync (one
saw lead three times), steel, anvil, glint, spark, zap, zip (metal and blips near
clang, stab and musicbox), keys (near organ), mallet, throb, dust,
scatter (silent without the player's sample), pulse, swell, dread,
cathedral, wash (pads near bloom, air and ritual), wub, rip, snarl, tear,
gravel, grind, roll, thump, slam, bounce, brawl, melt, glitch, gong,
impact, vibes, rubbed, drone (bowed, three or four notes of them are over
the budget).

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
