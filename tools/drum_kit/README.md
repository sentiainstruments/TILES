# tools/drum_kit/

- `make_kit.py`: the drum & bass kit built into the firmware, below.
- `levels.py`, `render_kits.c`: loudness, peak and length of every drum of
  the synthesized kits (`firmware/src/audio/drum_kits.h`); `--set` writes
  the gains that match them, so a beat keeps its level from kit to kit
  (within 2 dB). Run it twice after changing a drum's settings. Needs numpy.

The drum & bass kit built into the firmware: 8 drums made by
`make_kit.py` from sines, noise and filters, no recordings. The sampler
plays them from any slot without a sample of its own.

| Pad | Drum | Length |
|---|---|---|
| 1 | kick | 340 ms, mono |
| 2 | snare, tuned to ~190 Hz with a wide crack | 400 ms, stereo |
| 3 | closed hat | 95 ms, stereo |
| 4 | ghost snare | 170 ms, mono |
| 5 | open hat | 400 ms, stereo |
| 6 | rim | 120 ms, mono |
| 7 | ride | 1050 ms, stereo |
| 8 | sub drop, landing on F | 920 ms, mono |

```
python3 tools/drum_kit/make_kit.py            # the firmware's files
python3 tools/drum_kit/make_kit.py --wav DIR  # and a WAV a drum
```

It writes `firmware/src/audio/factory_kit.bin` and `.h`; the same run always
gives the same bytes. Needs numpy. Levels are set so a beat is as loud on
this kit as on the drum machine (within 1 LUFS through the engine).
`test_sampler.c` checks that every drum starts and ends without a click and
fits its slot.
