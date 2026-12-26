# Warm and glossy sounds: research and what came of it

Status: **2026-12-25: the engine additions and the twelve sounds are in
TILES's source.** On TILES-FE-01 (`synth bench`, 2026-12-26) they cost 168
(lacquer) to 821 (beacon) cycles a voice-sample. The owner's request: not
enough robust, warm analog-polysynth sounds, or glossy produced ones, for
playing live. References are internal: no sound is named after or
described by them.

"(est.)" marks an estimate nobody has measured.

## What the 96 sounds were

Read from their settings, and each rendered on the computer holding a
four-note chord (C3 G3 C4 E4, velocity 96) for 2.5 s.

| Group | Sounds | 4-pole filter | Driven | Chord still within 6 dB at 2.5 s | Nearly unrelated left and right (correlation under 0.3) |
|---|---|---|---|---|---|
| Bass | 15 | 6 | 13 | - | 1 |
| Keys and chords | 12 | 0 | 0 | 4 | 5 |
| Plucks and mallets | 13 | 0 | 0 | 0 | 9 |
| Leads | 13 | 0 | 3 | 12 | 2 |
| Strings | 5 | 0 | 0 | 4 | 0 |
| Pads | 16 | 2 (tunnel, haze) | 0 | 14 | 11 |

- The parts for warmth exist (4-pole ladder, drive, sub, second
  oscillator) but only the basses use them.
- Chords that start at once and hold: jelly, future, brassorgan, velvet.
- `brass` is FM and dark (-70 dB above 2 kHz at this strike); there is no
  saw brass, no synth strings (the strings are bowed), no moving pulse
  width, no sync lead.
- Wide sounds put one copy hard left and the other hard right: the centre
  is thin, and in mono they lose body.
- Textures and bubbles take 22 of the 96 slots.

## What makes the reference sound the way it does

- **Voice:** two oscillators (saw and pulse with variable width, B also
  triangle), noise, a four-pole low-pass, an envelope each for filter and
  level ([review][sos]).
- **Voices that differ:** the maker puts "warm, organic, and alive" down to
  small differences between voices in the filters, envelopes and
  amplifiers ([manual][man], "Using the Vintage Knob"); the review credits
  the same, plus noise and distortion in the path, for its size.
  Emulations go to +-12-15 cents an oscillator, +-0.6 octaves and +-55 % of
  the envelope times at their loosest ([one][p67]; design choices, not
  measurements). TILES: +-2 cents a note, both oscillators together,
  +-0.03 octaves, +-3 %.
- **Poly Mod:** the filter envelope and oscillator B, to oscillator A's
  pitch, its pulse width and the cutoff ([manual][man]).
- **Brass** ([manual][man]): two saws slightly detuned, the filter nearly
  closed, a little resonance, a large envelope amount with a slow-ish
  attack, full key tracking, velocity on; a small envelope blip on A's
  pitch only.
- **String pad:** the same, no blip, the filter open, slow envelopes,
  more detune. The review: pulse-width strings are what it does best.
- **Sync lead:** A synced to B, the filter envelope sweeping A's pitch.

## What makes a sound glossy

- **It has no effects of its own;** the review says to add a stereo chorus
  and delay. Four of five published recipes for the same family of sounds
  end in a chorus or a short delay ([recipes][jp8]).
- **The classic chorus** ([analysis][juno]): one triangle LFO at ~0.51 or
  ~0.86 Hz, 1.7-5.4 ms, the right side moving opposite to the left, over the
  dry signal. TILES's is a three-tap string ensemble, thicker and blurrier.
- **Bright reverb as part of the sound, and restraint with saturation**
  ([80s pop][ni], tutorials: opinion, not measurement).

## Built

### In the wavetable voice and the effects

How each works: `synth-engines.md`, "Pulse, sync, loose voices and the
clear chorus".

| Change | For | Measured on the computer |
|---|---|---|
| Looseness a sound | every warm sound | drawn at the note's start |
| True pulse width, moved by LFO 1 or the mod envelope | strings, soft keys, bass | harmonics as theory, -73 dB between them |
| Hard sync, swept by envelope, pressure and tilt | sync lead | the same: made of shifted reads, it doesn't alias |
| The pitch envelope on A alone | a brass's blip | - |
| A clear chorus beside the ensemble | gloss, and width around a solid centre | 6.5 cents a side, exactly opposite; lows kept out |

With the additions alone, the 96 sounds and 24 sets rendered bit for bit
as before. Free RAM on the
First Edition 6.5 -> 3.4 KB: code that must run from RAM. Cycles a voice
on the board: not measured yet.

### Twelve sounds

A mono voice (two saws or a pulse into the 4-pole ladder, a little drive)
through the clear chorus: a solid centre with width around it, for less
than a stereo voice costs.

| Warm | | Glossy | |
|---|---|---|---|
| sunrise | brass that swells open | lacquer | electric piano; a lean swells a chord behind it |
| honey | the all-round soft chord | mirror | bright pop chord |
| ribbon | moving pulse-width strings | porcelain | a bell in a soft saw chord |
| wool | dark, heavy pad | sheer | airy, sung pad |
| walnut | round two-oscillator bass | twig | clean muted pluck |
| anthem | big stacked lead | beacon | sync lead, leaning climbs |

Within 1 dB of their group's loudness; strike, lean and tilt are each
heard on all twelve. The owner kept all of them; what they replaced:
`factory-presets.md`.

## Open

- Their cost on the board (`synth bench`).
- Pad 96 is free: a thirteenth sound.
- **Next for a more complex engine,** the most useful first: one
  oscillator bending the other's pitch or the filter at audio speed
  (Poly Mod, above); bending a wavetable's shape; a second filter a voice
  (vowel, comb); envelopes with more steps and LFOs drawn in steps.

## Sources

[sos]: https://www.soundonsound.com/reviews/sequential-prophet-5-prophet-10
[man]: https://analoguehaven.com/sequential/prophet-5/manual.pdf
[p67]: https://github.com/swtdr34mz-afk/PROPHET-67
[jp8]: https://articles.roland.com/sound-design-jupiter-8-model-expansion-poly-presets/
[juno]: https://github.com/pendragon-andyh/Juno60/blob/master/Chorus/README.md
[ni]: https://blog.native-instruments.com/iconic-synth-sounds

- [Review of the 2021 reissue][sos] and its [manual][man]
- [Emulation with its ranges written down][p67]
- [Five polysynth recipes][jp8]
- [Chorus analysis][juno]
- [80s synth sounds][ni]
