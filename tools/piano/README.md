# tools/piano/

`make_piano.py` makes the firmware's recorded piano
(`firmware/src/audio/piano_set.bin`) from recordings of a grand: 17 notes
from C1 to G#7, each struck loud and medium. The recordings (286 MB) are
not in the repo; ask Mats2000 for them. The same recordings always give the
same bytes. Needs numpy and cc.

```
python3 -I tools/piano/make_piano.py RECORDINGS              # the firmware's set
python3 -I tools/piano/make_piano.py RECORDINGS --out FILE   # another file, to compare
```

1. **Cleaned:** rumble and the room's hiss off, started 3 ms before the
   strike. The low overtones' two sides are brought within 35 degrees of
   each other, so the bass keeps its weight on one speaker.
2. **Looped:** the first 0.25 to 1.7 s stay as recorded; then a loop of 0.1
   to 0.7 s in which nothing fades and every overtone turns whole times, so
   it has no seam. How the note went on fading and darkening is measured,
   and the voice does it.
3. **Matched:** image, brightness and loudness drawn to smooth lines along
   the keys, 3 dB of air over 2.5 kHz (the owner's pick of three), tuned as
   a piano is, a little wide at the ends.
4. **Packed** at 3 bits a sample (`encode.c`): blocks of 32, each with one
   of the recording's own 8 predictors and a scale. 437 KB for the loud
   notes, 280 for the medium ones.

A note covers its two neighbours each way. 13 recorded notes (560 KB)
measured within 0.2 dB and 0.1 octave of brightness on average; the owner,
not told which was which, picked the 17 (2026-12-27).

`firmware/test/test_piano.c` checks the set: tuning, evenness from key to
key, touch, and that each loop repeats to the bit.
