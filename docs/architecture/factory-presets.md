# Factory presets: the sound design (planning)

Status: **100 sounds: 96 in eight groups, then four pianos on page 5
(2026-12-27, "The pianos"); 144 slots, six pages.** 2026-12-26: three
bubble sounds that play in time (below), after 2026-12-25's twelve warm and glossy ones; the
16 sets of the 2026-12-14 pages kept as sets. The slots, store and browsing are in
`sound-roadmap.md` ("Presets: 96 slots in 4 pages").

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

## The pianos (2026-12-27)

Owner: a realistic piano, electric pianos and tape keyboards, on two more
pages, with nothing thrown out. Two takes of each on a listening page at
equal loudness; the owner picked by ear:

| Slot | Sound | What plays it | Leaned on, tilted |
|---|---|---|---|
| 97 | piano | a grand, recorded (`firmware/src/audio/README.md`, "The recorded piano") | sings on, louder; its top opens |
| 98 | felt | wavetable bank 11, a soft hammer up close | the note is held; the felt lifts |
| 99 | tines | bank 12, a tine past its pickup, sweet to barking | tremolo; brighter |
| 100 | reeds | bank 13, a reed near its plate, hollow then growling | tremolo; brighter |

The first piano, a modelled struck string, sounded bad to the owner on the
instrument; the recorded one replaced it the same day, the most natural of
three takes, with 17 recorded notes (picked without being told, against
13).

A chord at velocity 100 is -17 dB on all four, as the other keys. The first tape flutes, strings and choir
(a wavetable held still) were turned down.

## The groups (2026-12-21)

Owner: group the sounds one after another, a colour a group; the companion
app can add the player's own groups (tags 16 and up). Each sound carries
its group (`patch.tag`, saved in the record); the sound menu lights a pad
in its sound's group colour and previews it on the group's note
(`factory_presets.c`, `k_tags`). In slot order:

| Group | Pads | Note | Sounds |
|---|---|---|---|
| Bass (15) | magenta | E2 | gum punch acid rumble pound chug growl wobble neuro reese sub drop bass yawn walnut |
| Keys and chords (15) | violet | C4 | organ dub stab gate future brass ember brassorgan velvet dewkeys sunrise honey lacquer mirror porcelain |
| Plucks and mallets (13) | blue | C4 | pluck stutter glass chime musicbox clang ping bleep harp kalimba blossom marble twig |
| Leads (13) | teal | C5 | flute alarm swoop screech siren laser pure whistle vowel fiddle sparkle anthem beacon |
| Strings (6) | orange | C4 | violin cello bowpluck glassbow drone ribbon |
| Pads (15) | periwinkle | A3 | silk tunnel doom air drift halo haze chapel snowfall hush inhale flicker starlight wool sheer |
| Textures and effects (9) | lime | A3 | shimmer cloud fog ritual riser void whisper frost tide |
| Bubbles (10) | pink | C5 | fizz droplet boil pebble soda lagoon puddle seltzer lava icicle |

## Bubbles in time, 2026-12-26

Owner: TILES must stand apart by its playing style and a sound of its own,
glassy and bubbly. Trial sounds were heard beside the closest ones, one
question a screen; the owner's picks: quiet until leaned on, then on the
beat; bubbles that bounce in octaves; softer glass. Lagoon, seltzer and
the other bubbles stayed as they were. In: pebble (for beads), puddle (for
gulp, also in Bubbly 3) and icicle, on slot 96. How they are made:
`synth-engines.md`, "Bubbles".

| Sound | Is | Lean | Tilt |
|---|---|---|---|
| pebble | a soft glass note | bubbles bounce in octaves and fifths, in time | they glide up a fifth |
| icicle | an icy pluck | climbs the held chord, or the key by thirds | climbs higher |
| puddle | a round bass, a wet drop on every note | drops bounce off it, in time | they climb higher; the bass opens |

## Warm and glossy, 2026-12-25

Owner: not enough robust, warm sounds, nor glossy, produced ones, for
playing live. Heard beside the closest ones (`tools/sound_clips/candidates/`),
all twelve stay, and the owner chose what goes: plum, jelly, glasstine,
chop, bubble, yoi, choir, warble, feather, blast, fall, pop, jellyfish.
Thirteen for twelve: that left slot 96 free until icicle.
How the twelve are made: `warm-sounds-research.md`.

| Sound | Is | Lean |
|---|---|---|
| walnut | round, woody bass | growls |
| sunrise | brass that swells open | blares |
| honey | the all-round soft chord | glows |
| lacquer | shining electric piano (FM) | a chord swells behind |
| mirror | bright pop chord | lifts |
| porcelain | a bell in a soft chord | the chord comes forward |
| twig | clean muted pluck | rings |
| anthem | big stacked lead | opens and shakes |
| beacon | tearing sync lead | climbs and cries |
| ribbon | moving strings | digs in |
| wool | dark, heavy pad | light comes in |
| sheer | airy sung pad | opens to the top |

Slots moved, since the groups stay together: a sound saved over a slot, and
an order of the sound menu's pads set in the companion app, go by slot
number. A removed sound's layer stays in `g_factory_layers`: saved copies
name layers by number.

## The signature sounds (2026-12-21)

Playable first, a trick each: most are a sound and a second engine under it
(a hybrid). Leaning past the strike crossfades into the second engine
(`layer_balance`, `layer_pressure`); tilting the key away moves
the second engine's morph (`layer_tilt`, slide); a few add routes (velocity,
a physics mode's motion). Heavy layers (bowed strings) only on sounds
played a note at a time or few: a hybrid note is two voices.

| Sound | Is | Lean | Tilt / other |
|---|---|---|---|
| brassorgan | organ | saws open into brass | a hard strike grits it (drive) |
| velvet | soft saw chords | into an FM piano | the piano's brightness |
| dewkeys | FM piano + bubbles | more bubbles, louder | bubbles glide up |
| harp | plucked triangle | sustains | strings in key ring after (resonator) |
| kalimba | FM mallet | its tines hum (glass) | rings in key |
| blossom | pluck | blooms into an FM bell | the bell's brightness |
| marble | FM mallet + a drop | more drops | the drop glides up |
| vowel | sung wavetable lead | breath comes in (grains) | shapes the vowel; hard strike grits |
| fiddle | synth lead | becomes a violin (bowed) | the bow's place |
| sparkle | glass lead + fizz | fizzes more | fizz glides up |
| bowpluck | pluck | the bow takes over (cello) | the bow's place |
| glassbow | bowed glass | the bow digs in | a hard strike rings a bell in it |
| drone | bowed drone | the bow digs in | strings in key answer it |
| halo | glass pad | opens | a physics mode's motion opens it |
| tide | swell | the water comes in (bubbles) | motion brings the water in |
| fizz, droplet, boil, seltzer, lava | bubbles (engine 4) | more bubbles | bubbles glide up a fifth, smaller, brighter |
| soda | pluck | fizzes | the fizz glides |
| lagoon | glass pad | a slow boil rises | the boil glides |

Glass and grit only on a few (brassorgan, vowel). The in-key strings
(`fx.resonator`, a send a track) on harp, kalimba, drone, halo, hush and
others: 14 resonators on the scale's notes, so any note played rings the
key's strings, never a wrong note.

## The ethereal pads (2026-12-23)

Owner: some sounds were still alike, and there weren't enough ethereal pads
for chords. Every sound was rendered (held, then leaned on) and compared,
band by band over time; of the closest pairs the plainer one went: wonk
(near reese), coo (vowel), cellobell (cello), breath (choir), aurora
(warble), comet (cloud), raindrop (droplet), and bloom, close to five pads
at once. In their place, eight pads for chords, each further from every
other sound than those pairs were (one, feather, left on 2026-12-25):

| Sound | Is | Lean | Tilt |
|---|---|---|---|
| haze | a warm, dark wash | the sun comes through | opens |
| chapel | soft pipes in a very large room | more stops are drawn | more pipes |
| snowfall | a still, dark chord, flakes of glass over it (grains) | it snows harder | the flakes' glass |
| hush | a chord made of tuned wind | voices murmur in it (grains) | the wind an octave up |
| inhale | drawn in like breath to a peak, then let go | it stays open | opens |
| flicker | glass trembling in time | it trembles faster | the glass's place |
| starlight | far bells (FM), a warm chord rising behind | the chord swallows the bells | brighter |

Bubbly 3 is puddle, stutter, sparkle and a pad.

## The sets (2026-12-14)

The 2026-12-14 pages became 16 sets (`g_factory_sets`): four sounds made to
play together, one a track. The first set is what a new TILES starts on;
after that each track keeps its sound, effects and volume over a power-off
(`firmware/src/services/play_state.c`). In the sound menu, shift + a pad
of the first four columns loads
set (page - 1) x 4 + column, a row a track, wherever the sounds sit.

| Sets | Track | Set 1 | Set 2 | Set 3 | Set 4 |
|---|---|---|---|---|---|
| 1-4 Bubbly | bass | gum | walnut | puddle | punch |
| | chords | honey | glass | stutter | pluck |
| | lead | anthem | flute | sparkle | musicbox |
| | air | silk | shimmer | sheer | cloud |
| 5-8 Club | bass | acid | rumble | pound | chug |
| | chords | organ | dub | stab | gate |
| | lead | bleep | ping | alarm | swoop |
| | air | tunnel | fog | ritual | riser |
| 9-12 Heavy | bass | growl | wobble | neuro | reese |
| | chords | future | mirror | clang | brass |
| | lead | screech | beacon | siren | laser |
| | air | doom | void | wool | ribbon |
| 13-16 Dream | bass | sub | drop | bass | yawn |
| | chords | lacquer | ember | chime | porcelain |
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

Page 3, Heavy, the same (2026-12-14, waiting on the owner's ear); growl
and brass kept their jobs.

| Set | Style | Bass | Chords | Lead | Air |
|---|---|---|---|---|---|
| 1 | future | growl: speeds up and bites | future: wubs in triplets | screech: screams | doom: opens and sings |
| 2 | wobble | wobble: roars open | mirror: lifts | beacon: climbs and cries | void: stirs |
| 3 | neuro | neuro: stutters | clang: rings like a bell | siren: speeds up | wool: light comes in |
| 4 | reese | reese: churns faster, opens | brass: brighter | laser: echoes away | ribbon: digs in |

Page 4, Dream, the same (2026-12-14, waiting on the owner's ear); the
bowed strings (bow pressure is their job), chime, pure, whisper and frost
kept theirs.

| Set | Style | Bass | Chords | Lead | Air |
|---|---|---|---|---|---|
| 1 | haze | sub: warms | lacquer: a chord swells behind | pure: turns to glass | air: shimmers |
| 2 | strings | drop: holds and growls | ember: glows on | violin: the bow digs in | whisper: the voices come closer |
| 3 | chamber | bass: the bow digs in | chime: brighter | whistle: more breath | drift: drifts faster (struck harder, it opens) |
| 4 | lullaby | yawn: says "aah" | porcelain: the chord comes forward | cello: the bow digs in | frost: brightens |

A bowed string costs ~360 cycles, a little over the average sound (~270;
TILES-FE-01, 2026-12-26). Its sets' other sounds are light all the same,
from when it cost twice as much: ember and porcelain one copy, drift two.

**What a set must pass** (`test/test_sets.c`): its wavetables, layers' too,
fit the slots (three besides classic; a bowed string's memory takes one);
a bass note, a four-note chord, a
lead note and a three-note chord held together all sound, bass first or
air first (every set on unit 4 too, struck together; all four tracks
leaned on at once, load at most 83 %, no voice lost but one on Bubbly's
first set and one to three on Dream's second); each role sits at
its loudness (K-weighted: bass -19, chords -20, lead -21, air -21.5 dB,
within 2); and loaded over any other set as shift + a pad does, every
track takes its sound.

**What was cut** in 2026-12-14 (37, near-duplicates by measurement or a role already
filled; the last table with them is commit ae13610): lead, super, sync (one
saw lead three times), steel, anvil, glint, spark, zap, zip (metal and blips near
clang, stab and musicbox), keys (near organ), mallet, throb, dust,
scatter (silent without the player's sample), pulse, swell, dread,
cathedral, wash (pads near bloom, air and ritual), wub, rip, snarl, tear,
gravel, grind, roll, thump, slam, bounce, brawl, melt, glitch, gong,
impact, vibes, rubbed, drone (bowed, three or four notes of them are over
the budget; back as a strings sound at 307.2 MHz).

## Expression: a job for every movement (2026-12-14)

Before: one rule for every sound, "pressed, louder and brighter", tuned
with pressure rising from zero. Owner: the sounds didn't use the hand. On
recorded hands (`firmware/test/captures`) a firm strike leaves pressure at
60-75 % of the full range, and with Feel's old default (full at depth 900)
at all of it: nothing was left to lean into. Now:

- **Pressure is what the hand adds after the strike**
  (`synth-engines.md`, "Pressure after the strike"); Feel's default is full
  at depth 1350, a comfortable lean. A strike alone changes nothing: a sound
  starts as it was made.
- **Leaning in is heard on every sound that lasts**, as more level, another
  tone or movement, and **each sound has its own job for it**: bubble sings
  on, growl's wobble steps up to sixteenths, silk's breath opens, stutter
  chops. New sounds get a job of their own, not a share of everything.
- **What died away comes back** under a leaning finger (`pressure_hold`):
  bells and plucks, 26 of which used to ignore a held hand.
- **Slide** (CC74, 0 to 1) changes a sound's tone, its level within 3 dB.
  On the pads it is the tilt away.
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

**Two wavetables** (oscillator B, `synth-engines.md`): a bass or lead
layers B in mono (an octave, a vowel, a square under a saw), usually
brought in by pressure; a chord or air sound plays one copy of each, a few
cents apart, A left and B right, instead of unison copies. A set stays
within three banks besides classic, the first set within two (so a
sound picked on one track still finds room), and B costs ~110-140 cycles a
voice: B on every row of a set doesn't fit nine notes.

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
