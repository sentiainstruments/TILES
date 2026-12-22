# Sound clips: TILES's factory sounds as audio files

For the website and anywhere else TILES's sounds should be heard without
one in hand. The clips aren't recordings: TILES's own engine
(`firmware/src/audio`, the code the board runs, built for the computer as
the host tests build it) plays each factory sound and writes what comes
out, the sound's own effects included.

```
tools/sound_clips/make_clips.sh        # every sound, ~20 s
tools/sound_clips/make_clips.sh 15     # slot 15 only
```

Writes `dist/sound_clips/` (not in git): `NN-name.wav` (48 kHz, 24-bit
stereo), `NN-name.mp3` (192 kbps, needs `ffmpeg`), `clips.txt` (each
clip's kind, length, loudest peak, group, and LIMITED if the master's
limiter had to work) and `index.html`, a page with a player a sound,
group by group as the sound menu has them, to choose from
(open it from a local server, e.g. `python3 -m http.server -d
dist/sound_clips`).

Each sound plays its group's phrase (`render.c`), in C minor at 120 BPM:
basses a riff, keys chords, pads and textures two held chords, the rest a
melody. Every note gets a pressure swell (pressure is Macro
1, so the sound's own tone moves) and some end with a bend, so the clips
show what playing TILES does to a sound. Change a phrase in `render.c`.

Not rendered: a sound that plays a drum slot's sample (granular "tape"
sounds, e.g. slot 18) has no samples on the computer; the script drops
its silent clip.

## Onto the website (Squarespace)

The site is built with Squarespace. The plainest way: an Audio Block a
sound, its MP3 uploaded to it, for a chosen handful. A page with many
players in TILES's own layout (like `index.html`) needs a Code Block
(Squarespace's Business plan or above) or an embedded page hosted
elsewhere (start.sentiainstruments.com). Only Mats2000 publishes.
