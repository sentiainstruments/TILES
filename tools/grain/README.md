# tools/grain/

`pack.c` packs a long recording for TILES's granular sounds: mono, 48 kHz,
up to 6.5 s in one sample slot. `tiles_sample.py` compiles it with `cc` and
runs it for `sample put --long`; `firmware/src/audio/grain_tape.c` plays the
result.

- **The bytes:** 160 of head (16 predictors of 4 taps, 16-bit Q12, the
  oldest sample's first; the recording's RMS level, u16; 30 spare), then 80
  a block of 128 samples: the four samples before it (two pairs, the nearer
  first, each its older sample first), eight scales of 5 bits and the
  predictor's number in the top 4, then the codes, 4 bits a sample. All
  little-endian.
- **A sample** is its predictor's sum over the last four, plus an odd
  number (2 x code + 1) times the scale (1/2 x 2^(s/2), one every 16
  samples), rounded and held to 16 bits. A block carries its own past, so a
  grain can start at any of them.
- **The predictors** are the recording's own, fitted over its loud and
  quiet parts alike. Every one is tried on every block with the player's
  own sums; the least error wins.
- **Its noise** (2026-12-27): 63 dB under our own synth clips, 59 under a
  single piano note, 27 under drums, which are noise themselves.

`firmware/test/test_grain_tape.c` checks that the player gives what the
packer weighed, to the bit, wherever it starts to read.
