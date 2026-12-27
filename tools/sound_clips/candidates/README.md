# Candidates: new sounds, heard before they go in

Sounds waiting for the owner's ear, each beside the closest one TILES has
today: the same notes, played by the same hand (pressure, tilt, bend), at
the same loudness. TILES's own engine plays them on the computer, over a
few factory slots of a copy; `firmware/` isn't touched. None waiting now:
the last twelve went in on 2026-12-25 (`docs/architecture/factory-presets.md`).

```
tools/sound_clips/candidates/build.sh <work folder>
tools/sound_clips/candidates/audition.py <work folder> dist/sound_clips/candidates
```

Needs a C compiler, numpy and ffmpeg. The page is one file
(`dist/sound_clips/candidates/index.html`, not in git) that opens on its own.

To choose what makes room for them, every sound as TILES shows it, four
pages of pads in their groups' colours, each beside its closest two:

```
tools/sound_clips/candidates/build.sh <other folder> today
tools/sound_clips/candidates/picker.py <work folder> <other folder> dist/sound_clips/picker
```

"Closest" is measured (loudness over pitch and time, struck soft and hard,
leaned on, tilted, an octave away), not heard: a guide for where to listen.

- `sounds.inc`: the sounds (`//== sounds`), FM voices of their own
  (`//== fm`) and layers (`//== layers`).
- `play.c`: plays a score from its input: `sound <track> <slot>`,
  `level`, `tempo`, then `<seconds> midi a b c`, `<seconds> drum <drum>
  <velocity> [kit]`, `<seconds> end`; 48 kHz stereo floats out.
- `audition.py`: the pairs (`SOUNDS`), their phrases and short songs
  (`SONGS`); clips at -18 LUFS. `page.html`: the page.
- `picker.py`, `picker.html`: the four pages.

A sound that is kept moves to `firmware/src/audio/factory_presets.c`,
then leaves `sounds.inc`.
