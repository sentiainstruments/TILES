# TILES's synth engines

How TILES's own synth sounds are built: the sound we aim for, the techniques,
what is built, what it measures, and what comes next. The plumbing (tracks,
voices, guardrails, USB audio, drums) is `audio-engine.md`; the code is
`firmware/src/audio/`.

Decided with Mats2000 on 2026-11-14.

## Decisions

| Question | Decision |
|---|---|
| Sound direction | The inspiration's world: Oklou's glossy trance arps and airy pads, late-90s/2000s trance and Eurodance supersaws, 90s breakbeat and rave (hoovers, Reese, acid, stabs), bass music (wobbles, growls). **Glossy by default, grit per patch**: clean and tightly tuned (arps and unison stay crisp), space from the effects; a patch adds drive, drift or crush. |
| Code | **Our own code** after published techniques (below). Nothing copied from other projects, so nothing to ship with the firmware; sources are credited here only. |
| First engine | Wavetable (built). |
| Quality vs voices | **Balanced** at 150 MHz: filter coefficients at 6 kHz, B-spline table reads (cubic for one copy, quadratic for unison), ~12 voices + 5 drums + reverb and delay as the target. |
| Expression | Pressure opens the filter and sweeps the wavetable, with a little level; slide (CC74) moves the timbre; bend is pitch. |
| Unison | Up to 3 copies a voice. |
| Voice modes | Per patch: poly, mono, legato (glide only on overlapping notes, as on the classic acid box). |
| Bass music | Tempo-synced wobble LFO, drive and wavefold, FM growls (with the FM engine). |
| Mix effects | Built (2026-11-15): a modulated plate (at 24 kHz from 2026-11-23), a ping-pong delay, an ensemble, a sidechain pump, and per-track overdrive and bit-crush. Amounts per sound, a track can change its own. Their memory is shared with the pad capture (a capture quiets them). |
| FM | Six operators that **load DX7 patch files** (.syx), first through `tools/tiles_control.py`, later the companion app. |
| Patches | A factory set first; a patch format in `shared/` once the engines settle. |
| Track sounds at power-up | The ones left there, with their effects (2026-12-27); a new TILES starts on the first set (`factory-presets.md`, "The sets"). |
| Clock | 150 MHz (rated). |

## Techniques

Each from a public paper, book or open project, written fresh for TILES.

- **Band-limited wavetables (mip-maps).** Every frame is stored once per
  octave, each copy holding only the harmonics that stay inside the audio
  band for the notes it plays; built at boot from spectra by inverse FFT.
  The top harmonic may pass Nyquist up to 28 kHz, since what folds back
  lands above 20 kHz. Copies are 8 to 16 times longer than their harmonic
  count so linear interpolation stays clean.
- **State-variable filter, trapezoidal (TPT/ZDF):** A. Simper (Cytomic),
  "Solving the continuous SVF equations using trapezoidal integration";
  V. Zavalishin, *The Art of VA Filter Design*. Exact cutoff to Nyquist,
  stable under fast modulation.
- **4-pole ladder, zero-delay feedback:** Zavalishin ch. 5, the loop
  solved each sample with a saturator on its input (squelch without
  blowing up; self-oscillates at full resonance).
- **Analog-style envelopes:** exponential segments; the attack aims past
  full scale like an RC charging to a higher rail.
- **Fast maths that stays in RAM:** 2^x by exponent bits and a short
  series, sine by its series after folding, tan by Lambert's continued
  fraction (control rate only).
- **Cortex-M33 specifics** (each measured with `SYNTH BENCH`): frames
  stored interleaved, so one 32-bit load gives both frames a voice
  crossfades and `SMUAD` (the DSP extension's dual 16-bit multiply-add)
  crossfades them; interpolation and unison gains by `SMMUL`/`SMMLA`, in
  integers until one conversion a channel; no fused multiply-add (3
  cycles against 2 for a multiply then an add, `-ffp-contract=off`);
  clamps by `VMAXNM`/`VMINNM` (no branches); no division per sample
  (the saturator is a 5th-order polynomial, the ladder's loop gain is
  inverted at control rate) nor in the control step (without fast-math
  GCC keeps `x * 8 / 48000` as a division); pitch and cutoff worked out
  again only when they move; the stereo filters side by side in one
  loop, so the FPU never waits on one chain.
- Studied for the engines to come: Mutable Instruments' open firmware (MIT)
  for oscillators, strings and reverb structure; the DX7 engine behind
  Dexed (Apache 2.0) and K. Shirriff's DX7 chip analysis for exact DX7
  envelopes and log-sine/exp tables; J. Dattorro, "Effect Design" (1997)
  for the plate reverb.

## Built (2026-11-14)

- `synth_dsp.h`: the SVF, ladder, envelope, LFO, shapers.
- `wavetable.c/.h`, `wavetable_banks.c`: the mip-mapped banks, 8 frames
  each: CLASSIC (sine, triangle, soft saw, saw, square, pulses 30/15/7 %),
  GLASS (sine to glassy partials), VOICE (four vowels, four hard-sync
  sweeps). 38 KB each in RAM, frames interleaved. Six more since, and
  only four in RAM at once ("Wavetable library").
- `synth_voice.c/.h`, `synth_patches.c`: the voice and 13 factory sounds:
  acid, pluck, haze, glass, reese, hoover (now *swoop*), stab, wobble,
  air, choir, sub, lead, pure.
- `audio_engine.c`: a patch per track, MPE (pressure, CC74 slide, bend),
  mono/legato note stacks, click-free steals (a voice given away fades
  over 5 ms), stereo mix.
- `SYNTH LIST | PATCH | MIDI | BENCH` on the settings link and
  `tiles_control.py synth ...`: pick a track's sound, play the engine
  from the computer, time one voice of each sound.

Measured on the computer (`test/test_synth.c`): saw aliasing below 18 kHz
-70 dB at A3, -73 dB at A5, -61 dB at A7; SVF -3.0 dB at cutoff, -24 dB two
octaves up, exact at 12 kHz; ladder -48 dB two octaves up, bounded at full
resonance; envelope times within 5 %; every factory sound plays a chord
with pressure and slide without clipping and falls silent after release.

## Effects (2026-11-15)

`audio/fx.c` (`fx.h`, `fx_memory.c`). Per track, at the mix level: the
inserts, then the pump, then the sends (mono) to the shared effects;
their returns, the drums and the master's soft clip follow.

| Effect | Design | Cycles a sample (unit 2) |
|---|---|---|
| Plate | J. Dattorro's figure-eight tank (*Effect Design*, 1997) at 24 kHz (from 2026-11-23; 48 kHz before), his lengths scaled from 29,761 Hz: four input diffusers, two halves with a modulated allpass (quadrature LFO, his 16-sample excursion), damping, his seven output taps a side. Decay 0.97-2.85 s over the range (1.6 s by default), L/R correlation -0.01, echo density 0.92 (Abel & Huang's measure, 1 = diffuse). | 206 (473 at 48 kHz) |
| Ping-pong delay | Two lines crossing over, each echo one feedback down, a 120 Hz-2.5..12 kHz band filter in the loop, a 0.75-sample wobble (at 24 kHz) against metallic repeats; time in sixteenths of the tempo (dotted 1/8 by default), halved until it fits 0.5 s; glides to a new tempo's time. Feeds the plate a little. | 71 (118 at 48 kHz) |
| Ensemble | Three taps 120 degrees apart, each moved by a slow (0.3-1.2 Hz) and a fast (4.5-7.5 Hz) LFO, as the string ensembles' bucket-brigade lines; L/R correlation -0.18. | 103 |
| Overdrive (insert) | Up to +28 dB into synth_sat's polynomial with first-order antiderivative anti-aliasing (Parker, Zavalishin, Le Bivic 2016): aliases of a hard-driven 4.7 kHz sine -26 dB against -12.5 dB plain; a bias for even harmonics, removed after; a tone low-pass 18 kHz-1.5 kHz; level matched. | 122 a driven track |
| Bit-crush (insert) | 16 down to 5 bits and 48 kHz down to 2.1 kHz together, sample and hold. | 29 |
| Pump | Ducks the tracks that ask (depth per sound) on every kick (drum slot 1), and on every beat of a running clock unless a kick just did; down in 6 ms from wherever it is, back along a smooth S over 0.7 beat. | 6 |

How they were made cheap enough: 16-bit storage in the lines' own units
(no scaling per access), as IEEE half floats (2026-12-16; one VCVTB each
way): their rounding is a share of the sound, -66 dB, so it fades with a
tail. 16-bit integers left a fixed floor that hissed at full volume on the
First Edition's jack (-81 dBFS at x 8192, -87 at x 16384, their most
without clipping); with half floats the hiss under a note measures -103
dBFS on the board. Inputs are held to +-2 (x 1024 in the lines: subnormal
below -144 dB, overflow past 64). The plate's lines in two
power-of-two rings (4 K and 16 K at 24 kHz, Mutable Instruments' FxEngine approach)
so a wrap is one AND, with every offset a constant; the delay's ramps as
running sums (a per-sample division hid in one). The plate stays at its
seven taps a side: they are what makes it wide and dense, and nearly all
of its cost is its 42 memory accesses a sample. The compiler's early
scheduling is off for it: that pass worked out ~30 ring addresses ahead
and kept them on the stack (2026-11-29, 247 -> 206).

**At half the rate** (2026-11-23): the plate and the delay run at 24 kHz,
their sends down and returns up through a 7-tap half-band
((-1 0 9 16 9 0 -1)/32, ~10 cycles a sample for the four). Half the
memory and the cycles; the delay's loop filter tops out at 12 kHz
anyway and the plate's damping rolls its highs off. The one-poles keep
their frequencies (one 24 kHz step = two 48 kHz ones), the plate
measures as before (RT60 0.97 / 1.61 / 2.79 s, L/R correlation -0.01,
echo density 0.96), and the delay's time gives back the half-band's 9
samples so echoes land on the beat.

Memory: 91 KB (plate 40, delay 47, ensemble 4; 182 KB at 48 kHz), lent
to the pad capture (`diagnostics/capture.c`, now 3,300 records, ~6.5 s)
and used as the wavetables' working space at boot. The voices' budget
leaves the effects and drums 1,050 cycles a sample (1,200 before; all
the effects live at most 644 in a soak with four driven tracks).

Measured live: the effects took 525 cycles a sample during a demo (pumped
pads under kicks, a pluck through the delay, an overdriven acid line, a
crushed wobble), with no late frame, underrun or shed voice.

## FM (built 2026-11-16)

Six operators playing DX7 voice data (`firmware/src/audio/fm_voice.c`,
tested on the computer by `test/test_fm.c`). Studied: the DX7 engine
behind Dexed (Google's *Music Synthesizer for Android*, Apache 2.0),
written fresh for TILES. What it settled:

- **Algorithms:** 32 routings, computed operator 6 first; each operator
  reads bus 1 or 2 (or nothing), writes bus 1, bus 2 or the output, and
  adds or overwrites. Algorithms 4 and 6's three-operator feedback loops
  are approximated as operator 6's own feedback, as Dexed does.
- **Units:** phase 1 << 24 = one cycle; a modulator's output (Q24) is
  added to its carrier's phase, so full scale = +-1 cycle; levels are log2
  Q24, gain = 2^(level - 14 octaves), at most 2.0 (+-4 pi of modulation).
  Feedback: the mean of the last two outputs >> (8 - feedback).
- **Envelope:** levels 0.75 dB a step (`scaleoutlevel`: below 20 a table,
  else 28 + level); rate step (4 + (q & 3)) << (q >> 2) per sample at
  44.1 kHz, q = rate x 41 / 64 + rate scaling; decay linear in dB; attack
  jumps to 1716 << 16, then climbs by (17 - level in octaves) x step.
- **Pitch:** coarse 0 = x0.5, else x coarse; fine x(1 + fine/100); detune
  0.0209 e^(-0.396 octaves) / 7 x (detune - 7) of the log pitch; fixed mode
  10^(coarse & 3 + fine / 100) Hz. Keyboard level scaling in groups of 3
  notes from break point + 17 (linear: group x depth x 329 >> 12;
  exponential from a 33-entry table); rate scaling (sens x clamp(note/3 -
  7, 0, 31)) >> 3; velocity from a 64-entry curve.
- **LFO** speeds 0.06-49 Hz (a 100-entry table), six waves, pitch depth up
  to an octave; **pitch envelope** levels up to +-4 octaves.
- **Bank format:** F0 43 0n 09 20 00, 32 x 128 packed bytes, checksum
  (128 - sum) & 127, F7 (4,104 bytes).

How it is built:

- **Integer operators:** a 4,096-entry 16-bit sine (8 KB of RAM), SMULWB
  gains, 16-sample blocks with the gains ramped across each; the
  envelopes, LFO, pitch and gains are worked out once a block. An
  operator below -84 dB isn't computed (a bass using two of its six
  pays for two). Measured on unit 2 (`synth bench`, 2026-11-17): tine
  191, chime 194, solid 157 cycles a voice (solid plays 4 operators).
  The operator loops were ~17 cycles an operator-sample and every
  operator's control each block ~90 a sample; cut since (one pitch
  exponential a voice, each operator its ratio of it; integer gains from
  a 64-step table; envelope steps per block precomputed; operators no
  stage of which is audible never computed; the loop fixed at 16 samples,
  a shorter block taking a generic path). Same sound (loudness within
  0.3 dB of before). Then (bit-identical): an unbent held note keeps its
  steps, a held level its gain, and the output loop knows left and right
  don't overlap. Unit 2, 2026-11-17: tine 158, solid 125, chime 160 (from
  191 / 157 / 194). Per sample, profiled (tine): operator loops ~95,
  their control ~39, output ~18, pitch and LFO 7; at 230.4 MHz about 17
  voices fit, so FM no longer limits a track.
- **Any sound is wavetable or FM:** `synth_patch_t.engine`; an FM sound
  points at its DX7 voice and keeps from the patch only the voice mode,
  glide, levels and effects. The engine's voices are a union of the two
  (`audio_engine.c`); a voice that last played the other engine starts
  clean.
- **Expression:** pressure and slide (CC74) raise the modulators by
  `pressure_db` / `slide_db` at full (brighter, as on the wavetable
  sounds); bend moves every operator but a fixed-frequency one; the
  carriers follow the patch's level, velocity and pressure shares.
- **A voice ends** when its carriers fall below -84 dB with the key up:
  DX7 release times are kept (rate 50 is ~1.3 s from full).
- **Factory FM sounds** (`fm_patches.c`, our own): *tine* (electric
  piano, algorithm 5, a x14 strike pair), *solid* (sine plus sub bass,
  algorithm 1, legato with glide), *chime* (bell, inharmonic x3.5 /
  x7.07 / x1.41 pairs). In the sound menu: basses, plucks and bells rows.
  Of these three only chime keeps a slot since 2026-11-29
  (`factory-presets.md`).
- **RAM:** ~21 KB (the sine, the render loop's eight operator variants,
  the voices' larger union); ~22 KB stays free.

- **DX7 banks** (built 2026-11-17): `tiles_control.py synth bank put
  file.syx` loads a 32-voice bank (the 4,104-byte sysex, checked here and
  on the board: header, DX7 checksum, CRC-32) into its own 2-sector
  region (`firmware/src/audio/fm_bank.c`, the voices first, the header
  last); `synth bank` lists the names, `synth voice 2 11` gives track 2
  voice 11. A track's bank voice is unpacked into one of two RAM slots it
  owns (the old sound's voices keep the other while they fade): ~3 KB.
  Its level follows its carrier count (0.6 / sqrt(carriers), first
  guess), pressure and slide brighten as on the factory FM sounds. The
  bank stays across restarts; which voice a track plays doesn't yet (nor
  does a factory choice).

Next: more factory FM sounds (a pluck, a stab); bank voices in the sound
menu; the tracks' choices saved.

## Wavetable extras (built 2026-11-23)

For the genres in `factory-presets.md`: a **sub** (a CLASSIC sine or
square an octave down, at its own mip level, so it never aliases) and
**white noise**, both added after the drive so the low end stays clean;
a **second LFO** (its own shape, rate, sync) to cutoff, wave, pitch and
level (tremolo); **unison up to 7** (copies evenly from -d to +d; 1-3
keep their layout and sound). Over 3 copies always go through their
gains (seven bare Q14 sums would overflow) in one out-of-line loop, a
copy at a time: specialised like the 1-3 copy loops, it cost ~4 KB of
RAM. Unit 2 (`synth bench`): *super* (7 saws, wide) 418, *rumble* (sine,
sub, noise, drive) 209, *throb* (glass, LFO 2 tremolo in eighths) 198;
sounds without the extras within ~3 % of before (the LFO 2 checks are
worked out once a note). New factory sounds in the empty slots: rumble
(basses), super (plucks and leads), throb (bells).

## Shaping a note (built 2026-11-24)

For sounds whose character is the filter moving under each note (owner,
2026-11-24). The mod
envelope, which already moves the cutoff and the wave, can now also move
the **drive** (`drive_env`, adding up to 8), the **fold** (`fold_env`)
and the **resonance** (`res_env`): one swell that opens, drives and rings
a note together, then lets it settle. A **12 dB high-pass** before the
filter (`hp_hz`, 0 off; `hp_resonance`) takes the low end out of leads,
and with `hp_follow` (its share of the filter's movement) the two
filters move together into a moving band. The band-pass's **body**
(`body`, 0..1) mixes its own low-pass back under it: the honk and the
note's low end from one filter, one multiply a sample (a saw's harmonic
at 1 kHz is ~16 dB under its fundamental, so 0.1-0.2 already balances
them). All seven are 0 in every sound
that doesn't use them, so those sound and cost as before; the drive and
fold are set each control step, the high-pass costs a first-guess 25
cycles a sample mono (40 wide) until the engine measures it. Velocity
setting each note's cutoff (`velocity_oct`) and pressure moving it while
held (`pressure_oct`) do the rest. In the preset record at 456
(`shared/protocol/README.md`). First sound to use them: brawl (page 4).
brawl was fitted to a reference recording the owner supplied (kept out
of the repo): the riff it was made for, rendered through the engine on
the computer in the record's key, register and tempo, both measured note
by note (harmonics, the spectral envelope, brightness from attack to
tail, attack, decay, grit) and the settings searched for the smallest
difference. Tuning by ear from descriptions didn't get there; measuring
did, once the pitch check stopped reading a weak fundamental an octave
high. On unit 2 (`synth bench`, 2026-11-24) brawl costs 495 cycles a
voice-sample, the dearest sound (super 419): two copies spread, so the
fold, the filter and the high-pass run on both channels. It plays mono,
one voice a track.

## Wavetables: 256 harmonics, the long copies read with a B-spline (2026-11-28)

The mip-map's longest copy held 128 harmonics, so every note under
~110 Hz lost its top: A1 stopped at 7 kHz, E2 at 10.5 kHz (a saw's
10-20 kHz band 60 and 10 dB under what it should be). Nine copies now
(256 harmonics down to 1). The three longest (256, 128, 64: notes under
~435 Hz) are 4x their harmonics instead of 8x and are read with a cubic
B-spline, whose images fall as sinc^4 (the top harmonic's -38 dB, a
half-way one's -68, where linear at 8x managed -34); the table holds
each harmonic over the spline's own droop, so the response stays flat.
Measured on the computer over every bank, three wave positions and
notes A1-A4 (energy off the harmonics): better everywhere the B-spline
reads, by 2-15 dB (neuro's worst -42 -> -51, classic's -54 -> -62),
and the bright banks keep 14-23 dB more above 10 kHz on A1 and E2. The
shorter copies (notes from ~435 Hz) are as they were. The granular
voice reads the long copies the same way. Each copy carries a guard
point before and two after. Cost: 4.4 KB more per bank slot.

On the chip a cubic read takes about twice a linear one, so the rule is
by copies: a single copy reads its long copies with the cubic B-spline,
unison (2-7 copies, whose detuning masks what slips through) with a
quadratic one (three points, images as sinc^3: about the old 8x linear
copies' aliasing, within a few dB, bank by bank), each Horner step one
SMMLA. Unit 4 (`synth bench`, note 48, 2026-11-28): every sound 5-23 %
dearer on notes under ~435 Hz (super 390 -> 479, acid 216 -> 250, brawl
494 -> 518), unchanged above; cubic on every copy had cost the wide
sounds 50-70 %.

A single copy reads every copy, short ones too, with the cubic B-spline
(every table holds its harmonics over the spline's droop; unison's
linear reads of the short copies come out at most 0.45 dB bright up
top). Notes A4-C7 on every bank: the bright ones' worst off-harmonic
energy -41..-58 dB -> -63..-77 dB (neuro -43 -> -67, glass -46 -> -67).

Unison reads the short copies with the quadratic B-spline too
(2026-12-17): their linear reads let images through at C5-C8, a saw's
three copies (no detune, the worst case) -55 dB at C8, the hard bank's
-43; now -78 and -70, and -67..-87 dB from C3 to C8 on every bank tried
(single copies -68..-91). Cubic on every copy reached -79..-88 but cost
the computer's render 24-46 % more for unison; the quadratic +7-10 %
for two or three copies at C4, up to +21 % at C6, and seven copies none
(one unison loop instead of two: 1.8 KB of RAM back). On the chip
(TILES-FE-01, a four-note chord, cycles a voice-sample): high notes now
cost what low ones always did (pluck C6 247 -> 297, wonk 386 -> 434; C3
unchanged, 298 and 440), so the dearest case, which sets how many voices
fit, is the same.

A sounding note that moves to another copy (a bend, vibrato near a
boundary, a pitch envelope's rise) crossfades from the one it left over
16 samples (2026-12-17): the copies differ by a bright wave's top octave,
measured up to 12 % of a saw's peak at the hop, a step heard as a pop.
Only the hop's two control steps read both copies.

## Voices that differ a little (2026-11-28)

Each new note draws its own pitch (+-2 cents, every engine:
`VOICE_DETUNE` in audio_engine.c), and a wavetable voice its own cutoff
(+-0.03 octaves, 2 %) and envelope times (+-3 %): an analog polysynth's
voices differ by +-5-10 cents and their filters too (Sequential's
figures); this is kept to a third of that, enough that a chord is rich
and never out of tune (owner, 2026-11-28). A glide keeps its note's
offsets. ghost's pressure level 1.016 -> 1.45 to stay
in the expression rule.

## Filters that run out of headroom (2026-11-29)

The voices' state-variable filter saturates its band integrator, and
the ladder its first stage, besides the loop input it already did:
x - x^3/27, under 1 % off at 0.5, flat at +-2 from +-3, as an analog
filter's integrators run out of headroom (the early stages carry most of
a ladder's character: DAFx 2026, "nonlinear ladder stages"). The high-
pass before the filter stays linear. Measured against the linear
filters: clean sounds didn't move (pluck, haze: -40 / -50 dB of
difference), the resonant and driven basses squash at their loudest
(acid, wobble, riddim, snarl: -15..-26 dB of difference, 0.4-1 dB
quieter), a pushed resonance's peak 0.3-0.7 dB lower, nothing more off
the harmonics.

## The supersaw (2026-11-28)

Four or more unison copies are a supersaw after Roland's (A. Szabo's
measurements of the JP-8000): the copies' detune bunched toward the
middle (spread^1.56: seven copies at +-0.18, 0.53 and 1 of the detune,
his 0.18, 0.57, 1) instead of evenly spaced, and the side copies at 0.8
of the centre, the level kept by power (over 4 s and three notes:
0 to -0.8 dB). Its high-pass at the note was tried and left out: it
cleaned up the original's naive saws, aliasing below the note that
band-limited tables don't make, and here only took 1-6 dB of body.

## An envelope hold (2026-11-28)

The amp and mod envelopes can hold the top (`hold_ms`, 0-1000) before
the decay: the standard punch for plucks and basses (20-30 ms). The 18
fast-starting, decaying basses, plucks and stabs on the first two rows
of every page hold 25 ms, and their filter envelope too where it moves
the cutoff (thump, laser, zap and organ left out; FM keeps its DX7
envelopes). pluck's pressure and slide amounts went up (pressure_oct
2.79 -> 3.6, slide_oct 2.49 -> 3.2) to stay in the expression rule with
its filter held open longer. In the preset record's shaping block.

## The effects' half rate, filtered properly (2026-11-28)

The plate and the delay run at 24 kHz. Their sends went down and the
returns came up through a 7-tap half-band that cut only 13 dB at 15 kHz
and sagged 2.2 dB at 9 kHz: a bright sound's top octave folded into the
tails as inharmonic tones (a 16 kHz tone came back at -17 dB from the
plate, -21 dB from the delay) and the tails came back up with images.
Now a 27-tap half-band (Kaiser, beta 5), flat to 9 kHz and -54 dB
from 15 kHz: the same tone comes back at -58 / -60 dB
(`test/test_fx.c`, test_resample). It adds 29 samples (0.6 ms) down and
up; the delay's loop keeps the tempo's time exactly, so every echo is
that late and they stay evenly spaced. Unit 4 (`synth bench`,
`fx-resample`): 155 cycles a sample while the sends play (a 35-tap one
took 190; an earlier 136 was the bench's own copy of the code, specialised
for it, and the live path now has the only copy), nothing while a send and
its history are silent.

## Wide unison, three copies at a time (2026-11-24)

The 4-7 copy loop reads three copies per pass with the frame weights
worked out once a step, instead of one copy per pass recomputing them and
reloading the sums: the same samples bit for bit (integer sums). Unit 2
(`synth bench`): blast 534 -> 508, super 418 -> 390, swell 420 -> 392,
tide 333 -> 307 (4-8 % on every wide sound, nothing else moved). What's
left is the table reads themselves, two per copy a sample.

## Wavetable library (built 2026-11-23)

Fourteen banks a preset can name, 8 frames each, dark to bright (or, for
talk, closed to open) so pressure sweeping the wave opens the sound:

| # | Bank | Frames |
|---|---|---|
| 0 | classic | sine, triangle, soft saw, saw, square, pulses 30/15/7 % |
| 1 | glass | sine to glassy organ partials |
| 2 | voice | four vowels as sung at C3, four hard-sync sweeps |
| 3 | talk | eight vowels (oo oh aw ah ae eh ih ee) as spoken at C2, narrow peaks: talking basses |
| 4 | growl | phase modulation, gentle to harsh (ratios 1-3, index 0.6-4, a second modulator): growls, metal leads |
| 5 | fold | a sine folded harder and harder (gain 1 to 7.2, a bias for even harmonics past frame 4): grit |
| 6 | bits | a sine held at 64 down to 6 steps a cycle and rounded to 24 down to 2 levels: digital, lo-fi |
| 7 | sweep | a saw through a resonant 4-pole low-pass at harmonic 2 to 70: a filter sweep in the wave, no filter cost |
| 8 | organ | drawbar registrations (8' to 1', 3 dB a step), flute to full |
| 9 | neuro | fed-back FM, synced saws, folds and ring modulation, harsher by frame: neuro, tearout, riddim |
| 10 | hard | saws and squares driven into clipping, then rings: heavy techno |
| 11 | piano | a struck string: 0-3 its partials 1-7 at C8, C6, C4, C2, 4-7 the high ones, for an oscillator each |
| 12 | tine | what a pickup gives for a tine swinging wider past it, 0.08 to 2: electric piano, bells to bark |
| 13 | reed | a reed swinging nearer its plate, 0.25 to 0.98 of the gap: the other electric piano |

Designs are code, ours (spectra, or one cycle drawn and analysed); a
bank's number never moves, so a preset keeps its sound. The renders on
2026-11-23 (pluck opened up, pressure through the frames) come out at
the same loudness, -24 dBFS.

Pages 2-4 of the factory sounds are built on them (`factory-presets.md`).

**Only 4 banks are in RAM** (`TILES_AUDIO_WT_SLOTS`, 42 KB each),
whichever the tracks' sounds want: A's, B's, a layer's, and classic for a
sound with a sub (it reads it) or an empty user bank (it plays it). Bowed
strings keep their memory in one too ("Bowed"). They are built on core 0
when one is needed, a step at a time (a frame's design, or one mip level
of it) for ~0.4 ms each main loop pass:

- **A sound on a bank not in RAM waits for it** (`tiles_audio_engine_sound_load()`
  says BUILDING): the track plays its old sound until the bank is ready,
  then switches; the sound menu previews it then. Unit 2: 0.10-0.16 s
  from the pick (44 ms of work), the longest step 1.3-1.8 ms.
- **The bank to go** is the one wanted longest ago that no track's sound
  wants and no voice plays. Its pointer is unhooked first, and its slot
  rewritten only once core 1 is past any render that could hold it, so
  no voice ever reads a half-built bank.
- **When the only room is the track's own old bank** the track switches
  at once and is silent until the new one is built.
- **When the other three tracks hold every slot** (four different banks)
  the sound is refused: the sound menu leaves the track
  as it was, `SYNTH PATCH` answers `ERR busy`.
- At boot the tracks' banks are built, then the library in order fills
  the empty slots (classic, glass, voice, talk with the factory tracks).
- INFO `audio.wt` lists the slots (`+` building), `audio.wt_build` the
  last build's time and longest step.

Unit 2, 2026-11-23: a pad held on track 3 while track 1 swapped through
all six new banks (7 builds): no gap, no click, no underrun. A fifth slot
(38 KB) would make every combination of four tracks fit.

**Choosing wavetables from the computer** (2026-12-09, for the companion
app's selector; `shared/protocol/README.md`, "Wavetables"):
`WAVETABLE BANKS` lists every bank a sound can name, factory and
imported, with its number and name; `WAVETABLE GET` reads an imported
one back (to draw it); `SYNTH WAVETABLE <track> <bank>` gives the
track's sound that bank now, in RAM only (`tiles_audio_engine_sound_wavetable()`:
the sound copied with the new bank, loaded the way a preset is), until
the track's sound changes; saving it is a `PRESET PUT` with byte 14.
When the other tracks hold every slot it answers `ERR full` (the engine's
`TILES_SOUND_FULL`), apart from `ERR busy` (the last change still
switching). Unit 4, 2026-12-09, eight imported tables: all 19 banks in
turn on a held chord, a bank in RAM read within ~0.1 s of the command, a
new one ~0.27 s (round trips included); forty switches back to back all
taken; four tracks on four new banks: the fourth `ERR full`; deleting the
bank a track reads: it plays classic. No underrun, no shed voice, no
fault; the main loop's longest pass 4.1 ms while building (1.9 without).

## Granular (built 2026-11-21)

A cloud of short grains a note (`firmware/src/audio/grain_voice.c`,
tested on the computer by `test/test_grain.c`): asynchronous granular
synthesis after C. Roads, *Microsound* (2001), our own code. On the First
Edition's spec sheet (owner, 2026-11-21).

- **A grain** is a windowed slice of a source at its own pitch, place and
  side: up to 8 a voice, started at the sound's density (grains a
  second), the spacing jittered from even to random. The window is a
  smoothstep on a triangle, a Hann-like bell whose peak `skew` moves
  forward (a strike and a tail); worked out each control step, ramped
  between.
- **Two sources.** *Wave:* a wavetable bank, each grain one of its 8
  frames (between two, either, by nearness) at the mip level for its own
  pitch, so octave grains don't alias; no memory needed. *Tape:* a
  recording in a sample slot, read from flash as the grains move
  (`grain_tape.c`), so it takes no RAM and the delay plays on. The slot
  plays at its own speed on the sound's root note; each tape sound has its
  own slot, and an empty one falls back to the last slot loaded.
- **A recording** is a drum sample (16-bit, 2 s mono or 1 s stereo, mixed
  to mono) or a long one: mono, up to 6.5 s, packed at 5 bits a sample all
  told. Long ones are the granular sounds' only: that slot's pad keeps the
  built-in drum. `tools/grain/README.md` has the packing.
- **The place** is the patch's wave position and everything that moves
  it (pressure, slide, envelope, LFO), plus `scan`: the tape crossed at a
  multiple of its own speed (0.25 = stretched four times), or the frames
  swept so many times a second. `spray` scatters each grain's place.
- **Each grain's pitch:** `scatter_cents` at random, and chances of an
  octave up, an octave down, a fifth; a chance of playing backwards. A
  bend moves grains already playing (a tape grain about to leave the tape
  turns back).
- **Expression:** pressure lengthens or shortens grains
  (`size_pressure`, octaves), thickens the cloud (`density_pressure`),
  spreads it (`spray_pressure`); slide spreads it and scatters pitch;
  the filter (SVF, stereo), the envelopes and levels are the wavetable
  voice's.
- **Level:** unrelated grains add by power, so the voice is scaled by 1 /
  sqrt(grains overlapping): measured within 0.1 dB from 1 grain to 7.5.
- **Factory sounds** (`grain_patches.c`, first guesses to tune by ear):
  *cloud* (saw and square grains, octaves above and below; pressure
  shorter and denser), *dust* (short vowel grains at random, drifting),
  *shimmer* (glass grains, octaves and fifths above), *scatter* (drum
  slot 8 stretched to a quarter speed; slide scrubs through it). In the
  sound menu: cloud, dust and scatter on the pads row, shimmer on the
  bells row.
- **Cost, unit 2** (`synth bench`, 2026-11-21, 230.4 MHz; the bench
  holds a granular note 0.5 s first, its cloud full): ~45 cycles a voice,
  ~33 more for its filter while grains or their tail sound, ~26 a grain:
  *cloud* 314, *shimmer* 298 (8 grains each), *dust* 134 (~1.7),
  *scatter* without its tape 47. At the voices' 2,880 cycles about 9
  clouds or 20 dusts. How it got there, from 353 / 334 / 145 for a full
  cloud as first built (measured the same way):
  - the place, size, density and spray worked out only as a grain
    starts, the pitch only when it moves, a grain's mip level only then;
  - 16 samples a step for the grains and the filter (the envelopes still
    step every 8): each grain's own work a step counts half;
  - the grains mixed in integers into one buffer of left/right pairs,
    a grain's two gains packed in one register (SADD16 steps both,
    SMLABB/SMLABT add the sample): ~30 cycles a grain-sample to ~26;
  - no filter between grains once it has rung out.
  Tried and dropped: LDRD/STRD for the pairs (no faster).
- **RAM:** a grain voice fits the voices' union as it was (364 bytes:
  8 grains of 28); the code in RAM and the four sounds ~9 KB, the code
  run once a note, a grain or 16 samples compiled for size (3 cycles a
  voice slower, ~1 KB smaller).
- **Levels:** cloud, dust and shimmer within ~1 dB of the other pads and
  bells (test_synth's chord, loudest 0.1 s). The tape brings any slot to
  one loudness: the sampler sums the squares of what it copies, the gain
  is 0.3 / its RMS, between -12 and +18 dB, so a note of scatter is about
  as loud as one of a pad's whatever the slot holds.
- **Tuned on rendered demos** (2026-11-23, the engine run on the
  computer, `scratchpad/render`): cloud's grains longer and fewer (240 ms
  at 24 a second), no octave-down grains (muddy), a fifth now and then,
  less detune, a darker filter; dust a little denser; shimmer and
  scatter fewer, longer grains. Unit 2: cloud 296, shimmer 294, dust 130.

- **Told apart** (2026-12-08, owner: "a lot of the sounds on granular
  sound the same"): all were wide pads of long, overlapping, pitched grains
  in reverb, ~2 dB of grain movement each; shimmer and frost were the
  closest pair of all 95 sounds but a few (a held note's spectrum,
  movement, attack, stereo and harmonics, compared over every pair). Each
  now has its own texture: *dust* particles (12 ms ticks, 14 a second at
  random, pressure pours them into a stream), *shimmer* twinkling (70 ms
  struck grains, 55 a second, half of them an octave up), *frost* slow swells
  (800 ms grains, 2.5 a second, each from its own frame, a quarter of them an
  octave down), *whisper* vowels at the pace of syllables (the talk bank
  scanned 0.6 times a second, voices 30 cents apart); cloud, wash and
  scatter as they were. The closest granular pair is now wash and dust,
  past the 5th percentile of all pairs. Backwards grains of a wavetable
  frame sound the same as forwards (one cycle reversed), so frost lost
  them. Held to the expression rule (`test/test_mpe.c`); not yet heard on
  a board.

**Tape grains, measured** (TILES-FE-01 at 307.2 MHz, `SYNTH BENCH`,
2026-12-27), cycles a voice, the same sounds on a wavetable and on a
recording at its own speed:

| | wavetable | long | long, an octave up | long, all backwards | 16-bit mono | 16-bit stereo |
|---|---|---|---|---|---|---|
| shimmer | 440 | 413 | 546 | 652 | 361 | 470 |
| cloud | 416 | 395 | 523 | 665 | 380 | 481 |
| whisper | 333 | 417 | 530 | 687 | 401 | 464 |
| frost | 193 | 204 | 227 | 267 | 202 | 215 |

Backwards costs more: each step starts again from its block. Those four on
the four tracks with the drums, 20 voices played hard for 22 s: 85 % load
on a long recording (a quarter of the grains backwards), 87 % on
wavetables; nothing late, and core 0's loop no slower (1.23 and 1.45 ms).

High above its root a long recording costs more: every sample passed over
is unpacked, and each stream waits its turn at the flash. A voice went
from ~430 cycles at its own pitch to ~1,000 three octaves up (whisper),
~640 to ~1,400 (shimmer), where the same grains on wavetables stay at
~250-300. Four tracks of chords bent there at once ran the stereo out dry
before the load guard could end a voice (its fade alone outlasts the 7
blocks the out holds). So `tiles_audio_engine_pass()` keeps count of the
blocks the sound is behind; past one, `s_ctx.unpack` says how much a voice
may unpack a sample, and its cloud thins to that in 1.3 ms, its level kept
to match, the grains above 4x slowing towards 4x. It fills again over
~0.3 s. Played without bends to the top it never comes on (TILES-FE-01,
2026-12-27).

Next: a factory sound that plays a recording; a tape sound choosing its
slot from the sound menu or the companion app.

## Expression every engine shares (2026-12-09)

The owner: expressive playing must work on every sound, with strike,
pressure, tilt and the macros (`synth_dsp.h`, "Expression"; held by
`test/test_mpe.c`):

- **The strike** starts a hard note up to 0.75 octave brighter than a
  medium one (a soft one as much darker), fading over 250 ms, and its
  attack up to 0.75 octave shorter (a soft one's as much longer): the
  wavetable and granular engines move their filter, FM its modulators
  (+-6 dB). Before, velocity set only the level (~+3 dB on most sounds).
  Now 71 of the 95 held factory sounds start brighter or sooner struck
  hard; pure tones, sounds with their filter already open and hits whose
  envelope sets their tone still answer with their level only (named in
  the test), and the bowed strings answer with a pluck.
- **The lift** (release velocity, sent by the pads from the speed of the
  lift) sets the tail: a slow lift x0.5, a medium one as the sound was
  made, a quick one x2; a bowed string's quick lift takes the bow off. A
  note-off with none (sequencers, tapes) is as made.
- **Pressure after the strike** (2026-12-14, `synth_press_t`): for the
  first 90 ms, and up to 200 while a slow finger still lands, a sound hears
  none; then what the hand adds over where the strike settled, past 6 % of a
  full press. All of it takes at most 45 % of a full press more, however
  gently the note was struck, and at least 25 %: a hard strike's lean goes
  past full. The place only follows down, so easing off and leaning in swells
  again. On the owner's 76 recorded notes a finger held still moves nothing,
  and leaning in reaches the top as often as before (2026-12-26).
  It rises in 12 ms and falls in 45, and a note let go keeps what it had,
  so a tail doesn't drop. Every engine
  hears the same pressure, the bow included; so does the `aftertouch` MIDI
  mode (`services/press_after.c`).
- **Vibrato widens with pressure** (x1 untouched to x1.5 at full; at x0.7
  untouched the violin's centroid fell under the expression rule:
  vibrato through its body's sharp low peaks), and **gives way to the
  player's own:** once the bend moves (smoothed over 120 ms), the sound's
  vibrato fades out, gone at ~2 semitones a second (~10 cents at 5 Hz).
- **Tilt** bends the pitch; the forward/back slide (CC74) waits until bend
  is solid (`firmware/src/services/README.md`).

## More jobs for pressure, and layers (2026-12-14)

- **Jobs** (`synth_patch_t`; the record's last four bytes): the LFO's rate
  (a synced one steps 1, 1.5, 2, 3, 4 times), a chop at LFO 2's rate, the
  held note's level (bring back what died away, or wait for pressure), the
  track's reverb and delay sends.
- **A layer:** a second wavetable sound under every note of a poly one
  (`patch.layer`, the record's byte 191): a preset slot's, or one of
  TILES's own (`g_factory_layers`). Two voices that start, end and give way
  together; its RAM is the space a wavetable sound leaves unused in
  `tiles_sound_t`. It needs its wavetable in one of the four slots: when
  they run out, layers give theirs up before any sound is refused.
- **Cost** (unit 4, `synth bench`): silk 301, bubble 214, stutter 363, growl
  425, a layer ~150-210 more. To fit four tracks at once: a voice quieter
  than -90 dB makes no samples (a pluck that died away, a layer waiting for
  pressure); pitch and cutoff are worked out again only past a tenth of a
  cent; a note that doesn't fit plays with one copy and no layer before it
  is refused. A four-note chord on silk and on stutter, growl, and bubble
  over them: 76 % peak, no underrun, every note heard.

## Room for every note (2026-12-14)

Four tracks share the voices' budget. The estimates a sound starts from
are fitted to SYNTH BENCH on unit 4 (12 cycles off on average; before, a
third too low, so on the board sets lost up to four notes of nine that
sounded on the computer). Wide voices stop early (over 3 copies at 70 % of
the budget, 2-3 at 88 %), later notes play thinner, and a note never takes
another track's last held sequencer note: a chord doesn't silence the
bass. All sixteen factory sets on unit 4: 7 to 9 of nine notes (all nine on
page 1), 64-85 % peak, no underrun.

## Two wavetables: oscillator B (2026-12-21)

A wavetable sound can run a second wavetable, B, beside the first (A),
mixed before the drive, fold and filter, as on the big software
wavetable synths (`synth_patch_t` `b_*`, `mix*`; the record's FM block,
byte 260, which a wavetable sound leaves unused).

- **What B has:** its own bank and place, its pitch against the note
  (semitones and cents), 1-3 copies (A's and B's share the voice's 7) with
  their own detune, and `b_follow`: how much of A's wave movement it takes
  (1 the same, -1 the other way). It shares A's width and phase reset.
- **The mix:** B's share 0-1, each oscillator by power (1 - m^2 and
  1 - (1 - m)^2); pressure and slide move it. At 0 with nothing moving it B
  isn't made at all: a sound without B plays bit for bit as before (every
  factory sound rendered before and after).
- **One copy each, set apart:** the width puts A left and B right, a wide
  pad without unison copies.
- **On the chip:** one copy each runs in one loop (`osc_two()`), more
  through the gains with the mix folded in; a level hop fading takes the
  slower path (`mix_in()`). SYNTH BENCH on TILES-FE-01: B ~93 cycles a
  voice mono, ~136 stereo.
- **Banks:** B's bank takes a slot like A's. A single sound picked when the
  other tracks hold every slot drops its own B (A plays alone) before it
  is refused, as layers do. A set (shift + a pad, `tiles_audio_engine_sound_load_set()`)
  never waits or is refused: each track switches at once, silent until its
  banks are built (~0.1-0.3 s), its old banks freed for the others; two
  tracks waiting, each old sound holding the room the other needs, waited
  for ever.
- **The factory sounds** (every row of each page's first set but pure):
  bass and lead layer B (an octave, a vowel, a square under a saw), mostly
  brought in by pressure; chords and air keep their unison with B a few
  cents off or an octave up.

## Pulse, sync, loose voices and the clear chorus (2026-12-25)

Four additions for warm and glossy sounds (`warm-sounds-research.md`),
off in every factory sound: with them off a sound plays bit for bit as
before. Not measured on a board yet.

- **Pulse** (`pulse*`): oscillator A as a saw less the same saw a pulse's
  width later, both band-limited reads, so the width can move (LFO 1, the
  mod envelope) without aliasing. Two reads a copy.
- **Hard sync** (`sync*`): a saw of ratio r restarting with the note falls
  at every k/r of the note's cycle, and by what is left of r at its end:
  a sum of saws at the note's own pitch, shifted to each fall and weighted
  by its height. No alias, and continuous as r passes a whole number. Up to
  7 reads (r up to 7), one copy. The envelope, pressure and slide sweep it.
  Meant for the saw (frame 3 of CLASSIC).
- **Loose** (`loose`): each note draws A's and B's pitch apart (up to +-9
  cents each), its cutoff (+-0.25 octaves) and its envelope times (+-25 %).
- **`pitch_env_a`**: the pitch envelope moves A only.
- **The clear chorus** (`fx.clear`, 0 the ensemble, 1 this, between them a
  blend of the send): one triangle LFO, 3.5 +- 1.8 ms, the sides moving
  opposite ways, lows under 180 Hz kept out. It shares the ensemble's
  lines (512 samples each), so it takes no more RAM for them.

The patch keeps the settings in bytes (`SYNTH_SHARE`, `SYNTH_STEPS`): up
to 16 patches are in RAM at once.

## Four tracks at 307.2 MHz (2026-12-21)

The owner's brief: four tracks and drums, effects and sound untouched,
hybrids of any engines, about five notes a track, one pool of voices the
tracks share, the oldest note giving way first.

- **Clock 307.2 MHz** at 1.25 V (`firmware/src/CMakeLists.txt`): the only
  step above 230.4 that divides the DAC's bit clock exactly. The flash
  runs at a quarter, sampled 4 half-cycles late: 76.8 MHz and 6.5 ns, as at
  230.4. The I2S program takes 5 PIO cycles a bit (whole dividers 10, 15,
  20 at 153.6, 230.4, 307.2). TILES-FE-01 ran it (2026-12-21,
  `docs/hardware/first-edition-units.md`): no fault, flash read back
  identical, 0 underruns over a 30 min soak; the stereo out not yet
  listened to.
- **Control steps of 16 samples** (3 kHz): ~45 cycles less a voice on
  TILES-FE-01; every factory sound's spectrogram the same (median 0.03 dB;
  the ones that differ only take another random path).
- **Voices:** 20 slots (24 didn't fit the RAM); a track at most 6 notes (a layered note is one); a
  note takes a releasing tail first, then the oldest sequencer note, then
  the oldest played note on the busiest track, never a track's last held
  note. The budget (90 % of core 1 after the reserve for all else:
  ~4,390 cycles a sample) decides how many sound.
- **Hybrids:** any sound takes a layer of any engine (`patch.layer`, a
  preset slot): FM under a wavetable, strings under FM, granular under
  either; mono and legato sounds too, the layer gliding with its note.
  Each sound carries its layer's engine settings (`tiles_sound_t`); a
  bowed layer gets the track's body, the rest stay dry of it.
- **What fits:** each first set with every row's B, all nine notes struck
  (bass 1, chords 4, lead 1, air 3): 68-87 % of the budget. Every track
  playing the same number of notes at once: 2-4 each for the factory sets
  (five each would take 104-203 %); past that the oldest notes give way.
- RAM: once-a-note code (FM and drum starts, voice start and stealing)
  runs from flash; ~2.9 KB free (the 2 KB heap included) with everything
  below.

## The signature: hybrids that morph, routes, bubbles, in-key strings (2026-12-21)

The owner's brief: distinct, still playable in pop, techno and EDM, tricks
up its sleeve; press to morph, the unused tilt the second engine's morph,
real bubbles, physics as modulation; a routing matrix edited in the
companion app, never on TILES.

- **Press to morph** (`layer_balance`, `layer_pressure`): a sound and its
  layer share the note by a balance b, -1 (the sound) to +1 (the layer);
  the sound plays at 1 - b^2 above 0, the layer at 1 - b^2 below. b is the
  balance plus the lean past the strike (`press.press`, the same for both
  voices) times `layer_pressure`, plus LAYER routes. The strike's own
  pressure doesn't move it: a bowed layer stays silent until leaned on.
- **Tilt moves the second engine** (`layer_tilt`): slide (CC74) adds to the
  layer's morph. Morph is each engine's one big move: a wavetable's place
  (+0.5), FM's brightness (with slide), grains' place (+0.5), the bow's
  place, bubbles' size and pitch.
- **Routes** (`synth_route_t`, 16 a sound since 2026-12-29, 8 before): from velocity, pressure, tilt,
  bend, LFO 1-2, the mod envelope, the amp envelope, motion, a random
  value a note, the key; to pitch, level, morph, the layer's balance,
  cutoff, resonance, wave, B's wave, the mix, drive, fold, the feel (13,
  since 2027-01-01). Amounts in thousandths of the destination's unit. The
  wavetable engine takes them all; the others pitch, morph, level, the
  layer and the feel. Set in the companion
  app (the record), never on TILES. They fill from the first slot (a gap
  in a record closes as it loads), so a sound pays only for those it uses.
- **Feel** (`feel.h`, 2027-01-01): each sound says how its pad moves:
  strike (the knock as a note starts), follow (after it, 0 the hand's
  pressure, 1 the sound itself: its chop, tremolo, bubbles and decay), edge
  (0 smooth, 1 every rise and fall sharpened). Unset, a sound is felt as its
  group is: a bass knocks, a pad swells. Each played voice leaves its energy,
  two samples a block with the highs counting more, smoothed over 12 ms;
  `services/feel_core.c` makes the drive of it. Never heard: the audio is
  the same to the bit.
- **Motion** (MOTION): CC 1 on a track's channel. The physics modes and
  Bounce send theirs: every note they play adds its velocity to an energy
  that decays over 0.7 s, sent as CC 1 at most every 20 ms
  (`services/physics.c`). Rain on water opens a pad.
- **Bubbles** (engine 4, `bubble_voice.c`; after van den Doel, "Physically
  based models for liquid sounds", 2005): a bubble is a sine whose pitch
  rises as it decays; up to 6 a note. The strike sets the first ones (more
  for a hard one, rising faster, brighter, and a splash of small ones an
  octave and more up); pressure sets the stream's rate, which grows
  denser more than louder (the overlap's fourth root); tilt glides the
  ringing ones up to a fifth and makes new ones smaller and brighter.
  `scale_lock` lands stray bubbles on octaves and fifths. Since 2026-12-26
  a sound may also set (all 0: none of it):
  - *what a bubble is*: `settle`, the rise done at once, so it lands on
    its note and rings there in tune, following the bend; `shine`, glass (a
    small FM pair a bubble, brighter struck hard or leaned on, mostly gone
    as it rings, less near the top so it doesn't fold back);
  - *where it lands*: `reach` octaves up through the held notes of its
    track, or, one note held, up the key by `stride`; in steps, down or
    anywhere (`climb`); tilt reaches higher and nothing glides out of key;
  - *when it comes*: `grid`, `hits` in 16 steps spread evenly and
    `hits_pressure` more, each held note's pattern `weave` steps behind the
    one below. `hits` 0 is quiet until leaned on. The grid runs at the
    tempo, lined up with the song's beat while the clock runs
    (`tiles_audio_engine_beat()`; on TILES-FE-01 2-3 ms after the
    metronome's click).

  Nine kinds (`bubble_patches.c`): pop, fizz, drop, boil, pebble, lava,
  seltzer, icicle, puddle.
- **In-key strings** (`fx.resonator`, a send a track; `resonator_decay` on
  the bus, 0.6-6 s): 14 resonators tuned to the scale's notes from C3
  (26 notes), at 24 kHz, alternating left and right. Any note played rings
  the key's strings and never a wrong note; the scale comes from the note
  map every pass (`tiles_note_map_pitch_classes()`).
- **The record, version 2** (508 bytes): the engine's block at 188 (164
  bytes: grain, FM, bowed, B or bubble), then version 2's own: tag, layer,
  the resonator send, the balance, lean and tilt (signed bytes) at 352,
  routes 1-8 at 360 (4 bytes each), A's form at 392, routes 9-16 at 402
  (22 bits each, `audio/README.md`). Version 1 records
  still load (their layer at 191, FM and B at 260; their tilt 1).
  `shared/` gets the contract in its own pull request.
- **Cost** (SYNTH BENCH, TILES-FE-01): a bubble voice ~50 cycles and ~60 a
  bubble (pop 174, seltzer 319), ~105 a glass one (2026-12-26); the estimate
  counts the strike's, a splash and the stream over a bubble's life, at most
  6. Pebble, icicle and puddle leaned on with every track and the drums
  playing (20 notes): at most 84 %, 0 late blocks, up to 3 notes let go. Bowed hybrids cost the
  most (drone ~880). On the board, each new sound over three
  playing tracks, everything leaned and tilted: 0 underruns, at most 84 %;
  only tide (a bubble layer under a 4-note chord) loses
  2 notes there. The resonator isn't benched on its own yet.

## Slide from the key (2026-12-21)

Tilting a key away from the player is slide (CC74, `bend_core.c`), a wheel
that springs back: 0 at rest, up to 127 at a full tilt, nothing for a tilt
towards the player; past the bend's deadzone and over its own range
(`expression.tilt_sensitivity`), through the `expression.curve.tilt` curve. Bend then reads the side tilt only. On
by default (`tiles_expression_set_slide_enabled()`),
in the COSINE and PATH bend modes (LEGACY reads a straight press as a full
slide). Bend needn't be on: slide runs either way. Before a note, its
channel's slide goes back to 0 if a tilt moved it (`tiles_midi_send_note_setup()`).

The recorded captures (straight presses, strikes, side leans, vibrato)
replay with no slide at all in PATH and COSINE. On FE-01 (2026-12-23) Y is
that axis: tilts away and towards read there, at about 0.7 of a side tilt,
and neither way reaches the other's deadzone
(`firmware/src/diagnostics/README.md`).

## Bowed (built 2026-12-08)

A string, a bar or a glass played by a bow (`firmware/src/audio/bowed_voice.c`,
the string and the dense body in `bowed_string.c`; tested on the computer by
`test/test_bowed.c`; asked for by the owner), our own code after the
bowed-string literature (Schelleng's bow-force window, the stick-slip
friction of the physics papers). Until 2026-12-26 a string was 22 modes
like the bar and the glass; the owner heard it as artificial, compared
the two on a page and chose this one.

- **The string** (2026-12-26): two waves, from the bow to the bridge and
  back and from the bow to the finger and back, in 16-bit delay lines, so
  every harmonic is there (22 modes stop at 1.4 kHz on a C2). Each trip
  loses a little, more at the top: under the bow a string rings at most
  3 s, at 5 kHz 0.12 s x `brightness`. Every sample the friction is solved
  against the waves arriving: the string sticks to the bow up to the
  grip, then slides with less friction, and remembers which it was doing.
  In tune with no tuning: 2 to 9 cents sharp from C2 to E6, moving less
  than 5 cents from no pressure to full (the modes moved up to 29).
- **The bar and the glass:** up to 22 modes, each a decaying rotation (a
  complex one-pole: one multiply-add pair a sample): the free bar's
  ratios stretched by `stiffness`, or a bowl's. Modes above 0.4 of the
  sample rate are dropped. Each mode's decay is `decay_s` for the lowest,
  shorter higher up as `brightness` falls. The bow touches at `position`:
  each mode's share there comes from a recurrence, not a sine a mode, and
  the push goes back into every mode by its shape, a sample late. They
  retune every cent of pitch.
- **One slip a period** is what makes a bowed string sound like one; too
  light it slips twice (thin, an octave up), too heavy it sticks or
  chatters. A string's `force` 0-1 is a place inside its playable window,
  so pressure and slide can't push it out: the lightest grip is
  0.14 x (place / 0.08)^0.15, up to 0.4 octaves more from C2 down to C1;
  the heaviest 0.24 x (place / 0.08)^0.6 (`GRIP_*`, measured on the
  computer note by note and place by place). Whatever a hard start adds
  past the window counts a quarter: a scratch, not a squeal. `test_bowed`
  counts the slips (built with `TILES_BOWED_PROBE`): 24 of 24 held
  strings and 324 of 324 low notes, C1 to C3, in one slip a period.
- **The start** (Guettler: a bow's weight must be there before its speed,
  or it slips again and again): velocity sets how fast the bow gets to
  speed, a steady ramp of `attack_ms` x 0.4 at full velocity to x 1.6 at
  none (a violin 16 to 64 ms); while it ramps the grip is the speed it's
  heading for, not the speed it has. A string starts already moving with
  the bow at 0.3 of its speed, so its first period is a clean one. A hard
  note starts heavier (x 1 + 2 velocity squared), held 15 periods
  shedding ~9% but no longer than 40 ms, then settling over 50 ms. To 80%
  of its level, by render: violin 70-100 ms, cello 90-100, bass 140-210,
  the drone slow on purpose.
- **Expression:** pressure is the bow, faster (`speed_pressure`: louder),
  heavier (`force_pressure`, inside the window) and nearer the bridge
  (`position_pressure`: brighter); slide is weight (`force_slide`) and
  place (`position_slide`, at most 0.3 of the way in). A string's *edge*
  lifts what lies above 1.2 kHz (`pulse` x `pulse_pressure` by the
  pressure squared, x `pulse_slide` by slide, whose lift gives its level
  back: a tone change, not a louder note); at rest it does nothing. A
  bar's or glass's `pulse` is the slip's own sharp edge, from the 8th
  harmonic up. The tone filter (the sound's `cutoff_hz`, `pressure_oct`,
  `slide_oct`) opens on top. Bend moves the string's delays in a ramp over
  each block.
- **What's heard:** the wave at the bridge (a bar's or glass's: every
  mode's speed and the bow's pulse), the rosin, then the body.
- **The body** is the track's, once for all its notes, scaled to the
  instrument's lowest resonance (`body_hz`, the air's A0), in two parts.
  Eight band-passes shared by both sides after a violin's measured modes
  (Bissinger 2008, 17 violins: A0 275, CBR 407, B1- 475, B1+ 541 Hz; Q
  25-50, Gough): A0, CBR (x1.48), B1- and B1+ (x1.73, x1.97), the
  transitional cluster (x2.6, x3.6, x4.6) and a broad bridge twist at half
  the hill. And from 1.5 x `body_hz` up a dense net
  (`tiles_body_net_run()`): eight short lines fed back on each other, a
  resonance every ~50 Hz as a real violin has, ringing 0.16 s (0.03 s at
  5 kHz), four to the middle and four to the sides; x1.15 longer for a
  cello or a bass. All through the bridge, a resonant low-pass at the
  hill (a violin's 2.5 kHz, a cello's ~1.9: it moves as the body's size to
  the 0.25). `body_mix` takes the dry path down and brings both parts in;
  `body_res` sharpens the peaks. It dies to exact silence. A bar's or a
  glass's body is one peak, no net, no bridge. Factory bodies: violin
  275 Hz, cello 93, bass 60, drone 180.
- **Rosin:** the hair's unevenness on the bow's speed (`noise`, which
  also starts a still string), and a rasp on the grip while the string
  slips: noise pulsed at the note's pitch, as a real bow's is.
- **Never quite steady:** each voice's own slow wander (lowpassed noise at
  0.6 Hz) in its vibrato's rate (5%) and depth (12%), its bow's weight and
  speed (3% each) and its pitch (1.5 cents): a static held note sounds
  synthetic (Gough). No source measures these, so they're by ear.
- **Vibrato:** the sound's own (`vibrato_cents` at its LFO's rate),
  growing in over 0.35 s after its LFO delay, as a player's does on a held
  note, a little faster (5% an octave) and wider (20% an octave) higher
  up, quickening 12% over three seconds (Prame: ~15% toward a note's
  end), wider with pressure and giving way to the player's own (see
  "Expression every engine shares"). Factory: violin 18 cents (36 peak to peak; measured 34) at 5.8 Hz
  after 0.3 s, cello 14 (28; measured 26) at 5.2 after 0.35, bass 10 at
  4.8 after 0.45; the drone, vibes and rubbed none. 
- **Let go** (2026-12-09): the lift decides. A quick lift (release
  velocity past half) takes the bow off at once and the string rings, up
  to 16 times longer; a slow one keeps the bow on, slowing over
  `release_ms`, and the modes are damped toward a T60 of four times
  `release_ms`, down to half that for the slowest lift. A note-off with no
  lift (sequencers, tapes) is as before. Dry renders, to -40 dB after
  a quick lift and a slow one: a violin pluck 0.7 and 0.2 s, a cello's 1.4
  and 0.3 s.
- **Pizzicato** (owner, 2026-12-09: "a fast velocity with immediate
  release does plucked sound"): a strike past 0.8 plucks the string as it
  lands (pulled aside at 0.23 of its length, +-10% a note, and let go) and
  the bow comes down up to 80 ms later; let go before and the bow never
  touches it. Held, the bow takes over the plucked string (a hard bowed
  note starts with a pluck's edge). A bar or glass struck hard gets a
  mallet's hit instead. Levels at full velocity: a string's pluck peaks
  ~5 dB over a firm bowed note, a bar's or glass's at about its level.
  Waiting for the lift would make every note late; plucking first and
  lifting the bow costs nothing.
- **A player's intonation:** each string note its own offset (+-4 cents)
  and a start from up to 10 cents below (most on a soft start, none on a
  pluck) settling with a 25 ms time constant. First guesses.
- **Bow changes:** a stroke runs out by how fast the bow has gone (2.5 s
  at full speed, +-35%: ~5 s at a typical speed), then the bow turns: its
  speed runs through zero to the other way over ~30 ms, the string freed
  for that moment and caught again, as a real change sounds.
- **Macro 2** (2026-12-09; no control moves it since 2026-12-22) moves a
  string's bow toward 0.12 of the length (near the bridge, glassy) or up
  to 15% farther (over the fingerboard, warm) and its tone filter 1.5
  octaves open or closed; a bar's or glass's place halves or doubles.
- **Factory sounds** (`bowed_patches.c`, first guesses to tune by ear):
  *cello*, *violin*, *bass*, *drone* (strings), *vibes* (a bowed bar,
  6 modes), *rubbed* (a glass rim, 6 modes); slots in
  `factory-presets.md`, "Bowed sounds". Each held to the expression rule
  by `test/test_mpe.c`.
- **The preset record:** engine 3, its block where an FM sound keeps its
  DX7 voice (byte 260: material, modes, two pad bytes, 20 floats in the
  order of `k_bowed` in `presets.c`, `force_slide` last: 0 in a record
  from before it), clamped on the way in.
- **Memory:** the strings' lines and the four bodies' nets live in one of
  the wavetable slots, claimed when a track's sound is a bowed string and
  given back when none is and nothing of it rings (`audio_engine.c`,
  `BANK_STRINGS`; INFO's `audio.wt` says `strings`). So with bowed strings
  on, the four tracks have three slots for their wavetables: a new sound
  that doesn't fit loses its layer, then its second oscillator, then is
  refused, as with a fifth wavetable. The slot holds the nets (1,024
  samples a track) and 20 units of 848: with room to bend four
  semitones down, a note from E2 up takes one, a lower one or a gliding
  sound two, below E1 three; a wider `expression.pitch_bend_range` asks for
  its own room first, and four semitones' if there is none. A note that
  finds none is silent.
  `test/test_strings.c` holds every string to lines of its own while
  sounds come and go. In RAM the string's loop is 1.2 KB, the net 0.5 KB;
  a note's start is in flash. The six sounds' settings stay in flash (a track plays its RAM copy). Built
  with `-ffp-contract=off` like the others.
- **Four samples a pass** (2026-12-24): a bar's or glass's modes turn four
  samples at once, the bow's pushes inside a pass added from their answer.
- **Cost, TILES-FE-01** (`synth bench`, 2026-12-26, 307.2 MHz): a string
  347-359 cycles a voice-sample (682 as 22 modes), a bar or glass 344.
  Bass, cello, violin and drone together, nine notes held and pressed:
  load 79 %, 83 % with drums; page 4's three string sets with drums 69 to
  86 %. No block late; the guard let eight voices go in
  27 s of quartets.

Next: fit the sounds to recordings (a held note of each instrument): the
body's peaks and levels are from published curves. The research behind
this and what's left, ranked: `bowed-strings-research.md` (2026-12-08; its
moves 1-5 are built, and the waves and the dense body after them). Not
done: two polarizations, the other strings ringing along.
Needing the owner's word (new gesture meanings): a bow change on a
pressure dip, slur or portamento chosen by velocity.

## The piano (built 2026-12-27)

Recorded, not modelled: `firmware/src/audio/README.md`, "The recorded
piano". A struck string (a felt hammer on two stiff strings joined at the
bridge, over a soundboard) was built first, measured within 2 dB of the
clip the owner had picked, and turned down by ear on the instrument.

## Fidelity: the shapers anti-aliased (2026-11-24)

The owner heard some sounds as low quality. Measured on the computer
(each sound held, its movement stripped, the energy off the note's
harmonics), two causes:

- **The voice's drive and folder** ran plain at 48 kHz: their harmonics
  past 24 kHz folded back (up to +39 dB off-harmonic, screech; horn +31,
  burn +19). Both now go through first-order antiderivative
  anti-aliasing (Parker, Zavalishin, Le Bivic, DAFx 2016), as the
  effects' overdrive already did, in closed forms with no division: the
  saturator's mean over a step is a short polynomial in the two inputs,
  the folder's a sine times a sinc (`synth_dsp.h`). One copy, G5: horn
  -34 to -54 dB, wobble -32 to -53, reese -45 to -67, burn -39 to -58,
  acid -54 to -71, each near its unshaped floor. Half a sample late,
  ~2.7 dB down at 20 kHz.
- **The bit-crush** held samples at any amount (0.1 held at 35 kHz),
  and fifteen sounds use a little for grit. Its first half now only
  takes bits away (16 to 8), the second also holds samples (48 kHz to
  2.1 kHz, down to 5 bits). At C4 with their inserts: tear -23 to -57
  dB, snarl -55 to -76, growl -60 to -74, rip -53 to -68, wobble -50 to
  -63, neuro -55 to -65.

What is left off-harmonic in the unison sounds (screech, horn, smash) is
the detuned copies driven together, as an analog drive does.

Cost on unit 2 (`synth bench`): a driven mono voice +16 cycles (sub 135,
acid 206), a driven stereo one +38 (reese 319, scream 313), folded and
stereo +80 (growl 462, neuro 458, snarl 437); the effects' overdrive 123
to 105. With the division the folded ones cost +130; unrolling the loop
gained nothing. RAM: ~54 KB free.

## Measured on unit 2

Where a wavetable voice's cycles go, per sample (profiled 2026-11-17 at
230.4 MHz): control (envelopes, LFO, pitch, filter settings every 8
samples) 20-50 on every sound; each unison copy ~32; drive ~15 a
channel, the folder ~50 a channel; the SVF ~31 mono / 46 stereo, the
ladder ~81 / 99 (bound by its chain's FPU latency). What's left would
change the sound, so it waits for listening: the control step every 16
samples (about -20 on every sound), a cheaper ladder saturation or
folder (acid, reese, wobble).

One voice of each sound, cycles per sample (`synth bench`: core 0,
interrupts off, a note held 50 ms; core 1 at 150 MHz has 3,125 a sample,
voices get 1,556). Before: the first build, everything already in RAM.

| Sound | Before | After the optimization pass (2026-11-14) |
|---|---|---|
| pure, glass | 224 | 103, 105 |
| sub | 261 | 116 |
| acid | 356 | 186 |
| choir, air, pluck | 348-354 | 198, 203, 205 |
| lead, haze | 351-352 | 215, 222 |
| stab, hoover | 425, 433 | 239, 253 |
| reese | 570 | 276 |
| wobble | 672 | 354 |

Live, streaming: 7 pluck voices (3 copies, stereo) or 6 haze voices
held at 52-57 % of core 1, none shed; the 40 s tour of all sounds sheds
none (67 before).

## Known issues

- **A restart while playing** (unit 2, 2026-11-16, standalone, melodic
  mode, firmware c901d17): no red pulse, no record (that build kept a
  caught crash only in RAM, lost at the unplug). Thought to be the synth
  engine, maybe headroom; to look at first: core 1's 4 KB stack (its
  deepest use under the heaviest sounds and effects), the load near the
  guard's 95 % ceiling. Caught crashes now pulse red and stay in flash
  (INFO `fault.saved`), so the next one says where; `boot.reset` and
  `uptime_s` tell a crash from a power dip (`bor`) or the reset pin
  (`run`). Not reproduced on 2026-11-17 (firmware with FM): 9.5 minutes
  of stress while streaming (10 sounds, all four tracks, every effect at
  100, full-range MPE bends, note storms; load up to 97 %) and 2.5
  minutes of melodic playing: no restart, no voice shed, no underrun;
  core 1's stack at most 1,584 of 4,096 bytes, so not the stack.

- **Unit 2 left USB mid-soak** (2026-11-21, firmware 6cec4ad, 230.4
  MHz, standalone, streaming): 9.5 minutes into a granular soak (the
  stress tool with cloud, shimmer, dust and scatter alone and mixed,
  drum hits, every effect at 100) it vanished from USB and only came back
  at the next power-on, 26 hours later (`boot.reset=por`, no crash
  record, no watchdog reset). The ROM bootloader entered by itself (Rev
  A0's weak RUN pull-up), a hang the watchdog misses, or USB power can't
  be told apart from that run; the next one watches for a BOOTSEL device.
  Until then it was clean: load median 71 %, peak 98 %; no underrun, late
  frame, MIDI drop or drum underrun; core 1's stack at most 1,680 of
  4,096 bytes; the recording without a gap. The guard ended 62 voices,
  nearly all with cloud or shimmer filling all four tracks under note
  storms (up to 24 voices). The master: the mix peaked at 1.29 before the
  soft clip, 61 samples into its knee (FM and wobble storms with drive at
  100), none at its ceiling; the output peaked at 0.94. Two possible
  clicks, both in legato basses under storms (sub, solid), none in the
  granular sounds. **Rerun** (2026-11-23, the same firmware, a USB
  watcher logging every device every 0.25 s): the full 12 minutes, the
  board never left USB, no restart, 24 program read-backs matched. Load
  median 72 %, peak 97 %, up to 24 voices, stack at most 1,680 bytes,
  29 C; no underrun, late frame, MIDI drop or drum underrun; the
  recording without a gap or a click. The guard ended 144 voices, all
  with granular sounds stacked on three or four tracks under storms.
  The mix peaked at 1.44 before the clip, 58 samples into its knee, none
  at its ceiling; the output at 0.97. The first run's drop didn't come
  back: the watcher (`watch.log` beside the stress tool) stays on for
  the next soaks.

Fixed along the way: late USB packets that made macOS drop
the stream for up to a second (core 1's USB code ran from flash:
`firmware/src/midi/HISTORY.md`), and TinyUSB's RP2350 driver panicking
when a recording app restarted the stream ("ep 85 was already
available"). Any panic, hard fault or stalled core 1 now restarts the
board and is reported by INFO (`fault=`).

## Next, in order

Pinned: **the clock, 230.4 MHz** (decided 2026-11-17), the same on Rev A0
and the First Edition: the DAC's bit clock divides from it exactly
(`../hardware/audio-output.md`), 200 and 250 MHz don't. Voices get 2,880
cycles a sample instead of 1,456 (the effects and drums take the same
cycles); the flash runs at half, 115 MHz, inside its 133 MHz rating.
Qualified on units 1 and 2 before it is the default: margin steps above
it, then a soak (full load, streaming, flash writes, read-back).
**Unit 2, 2026-11-17** (`cmake -DTILES_CLK_KHZ=...`, the stress tool at
~500 MIDI messages a second, every sound, every effect at 100, streaming,
the program read back every 30 s): 230.4 MHz at 1.15 V 10 min, 268.8 and
288 MHz at 1.20 V 10 min each (25 % margin), then a 30 min soak at 230.4:
no restart, no read-back error, nothing shed, no underrun; up to 20
voices at 96-98 % peak load (6 at 150 MHz), 28-33 C. **Every unit runs
230.4 MHz from now on** (the owner, 2026-11-17: no further per-unit test);
it was the build's default until 2026-12-21: now 307.2 MHz ("Four tracks
at 307.2 MHz").

1. **Try the sound and effects menus on the board** (built 2026-11-15,
   `firmware/src/services/sound_menu.c`): diamond = sounds, held =
   effects, in standalone mode outside the sequencer.
2. **Assignable encoders** (First Edition hardware: two, maybe three,
   `docs/hardware/tiles-v1.md`): any parameter while playing in
   standalone mode, by relative steps (no jump when one is reassigned).
   The effects already have numbered parameters (`TILES_FX_TRACK_*`,
   `TILES_FX_BUS_*` in `audio_engine.h`) shared by the settings link and
   the menus; an assignment would point at one of them (and later at sound
   parameters such as cutoff or the wave position).
3. **FM:** measure it on the board (`synth bench`), then DX7 bank
   import (`patch put bank.syx`).
4. **Granular** (built and measured 2026-11-21): listen, tune cloud,
   dust, shimmer and scatter.
5. The patch format in `shared/` for the companion app.
6. More voice speed if needed: the ladder (~80 cycles a channel) and the
   wavefolder are the dearest parts left.
