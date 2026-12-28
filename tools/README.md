# tools/

Host-side helper scripts: `flash.sh` (flash a running board),
`tiles_control.py` (the settings CLI over USB), `studio/` (the calibration
studio), `controls/` (the First Edition's encoder and volume knob,
played from a page until that board exists, and TILES's USB audio heard
there), `sound_clips/` (the factory sounds rendered as audio files by
TILES's own engine), `drum_kit/` (makes the built-in drum & bass kit, levels the synthesized ones),
`piano/` (makes the recorded piano), `grain/` (packs long recordings),
`current_test.py` (guided current measurement),
`bringup.py` (a First Edition board's first test) and
`bootloader_watchdog.sh`. Planned: codegen from `shared/board-map/` and
`shared/protocol/` into the firmware's C headers and the companion app's
TypeScript types, and manufacturing scripts once they're needed.

## bootloader_watchdog.sh

Host-side (Mac) script, not firmware -- watches for a TILES board that has
spontaneously landed in the RP2350's own ROM USB bootloader instead of a
normal watchdog reboot back into the app, and kicks it back into the app
automatically via `picotool reboot -a`. See the script's own header comment
for the full context: this is a real, confirmed RP2040/RP2350 hardware
failure mode (current board REV:01 has no stronger pull-up on the RUN pin,
a documented mitigation for exactly this) that no firmware fix can touch,
since the app isn't running at all while the chip sits in the ROM
bootloader.

Run it manually before an actual playing/practice/performance session:

```
./tools/bootloader_watchdog.sh
```

Stop it (Ctrl+C) before deliberately reflashing a board -- it will otherwise
race with `picotool load`, kicking the board back into the app before the
flash tool gets to touch it.

## update_tiles.sh and make_update_kit.sh

For someone updating their own TILES without the toolchain:
`tools/make_update_kit.sh` builds the firmware once per unit number
(`firmware/build-unit1` .. `4`, via `cmake -DTILES_UNIT=N`) and zips
`dist/TILES-update-<version>.zip`: those four `.uf2`s, `update_tiles.sh`,
`tiles_control.py` and a README. On their Mac (needs `brew install
picotool` and Python 3):

```
bash update_tiles.sh            # update every TILES plugged in
bash update_tiles.sh --check    # only list chip ID, unit, firmware
```

Each board gets the build for its own unit, worked out from its chip ID
(the four pre-production boards are listed in the script), else what the
board reports (`unit=`, its USB name), else by asking. Running boards are
sent to BOOTSEL one by one through the settings interface (old firmware
without it: picotool's reset, with one board plugged in); boards already in
BOOTSEL are flashed as they are, unknown ones only if given a unit number.
Each is checked afterwards (`unit=` and `firmware=` from INFO). Settings and
saved patterns survive.

## flash.sh

Flashes a board that's running the app -- no BOOTSEL button:

```
tools/flash.sh                                   # default build output, one board connected
TILES_SERIAL=F1A60E66E44C9D4B tools/flash.sh     # one of several boards (serial = chip ID)
```

With several boards running, picotool can't reboot just one, so given
`TILES_SERIAL` the script first sends that board to BOOTSEL through
`tiles_control.py` (needs its pyusb venv, below).

The bootloader comes up without its USB disk (`firmware/src/midi/usb_device.c`),
so a Mac has nothing to call "not ejected properly". The first time, macOS
may ask to allow the accessory: click Allow. A board on older firmware,
or put there with its BOOTSEL button, still shows the disk: the script unmounts
it as it appears.

It's `picotool load -f` with the board's USB ID spelled out (`--vid/--pid`).
Without the ID, picotool only recognizes boards using Raspberry Pi's stock
product IDs, which is why a plain `picotool load -f` never found board 2. See
the script's header and `firmware/AGENTS.md`'s "Flash" section.

## bringup.py

A First Edition board's first test, pads not connected
(`docs/hardware/first-edition.md`, section 9). Build and flash the First
Edition firmware (`cmake -S firmware -B firmware/build-fe
-DTILES_BOARD=first_edition -DTILES_UNIT=5`; a blank Pico 2 comes up in
BOOTSEL and `tools/flash.sh firmware/build-fe/src/sentia_tiles_firmware.uf2`
loads it), then:

```
~/.venvs/tiles-tools/bin/python tools/bringup.py           # every step
~/.venvs/tiles-tools/bin/python tools/bringup.py --check   # chips and sensors only
```

It asks the firmware which chips answer (`PROBE`: the three Hall muxes, both
touch chips, the LED select, both haptic drivers, the key expander, the 24
Hall sensors), then walks through the Hall sensors (press each switch or hold
a magnet), the keys, the encoder (count and direction), the volume
knob's range, the jack sense, the lights, a tone on the stereo out and the
12 V switch-over. A pass/fail report goes to `dist/bringup/`.

## tiles_control.py

Host-side, not firmware -- exercises the USB vendor control protocol's
first version end-to-end (real feedback: "keep cv gate implemented but off
rn. we need the control software"). See `../shared/protocol/README.md` for
the wire format and the full settings catalog.

**Setup (macOS).** Needs `pyusb` and the `libusb` library. Homebrew's
Python refuses a system-wide `pip install` (PEP 668, "externally managed
environment"), so install it in a virtualenv once:

```
brew install libusb        # usually already there -- picotool pulls it in
python3 -m venv ~/.venvs/tiles-tools
~/.venvs/tiles-tools/bin/pip install pyusb
```

Then run the script with that interpreter:

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py list
~/.venvs/tiles-tools/bin/python tools/tiles_control.py get cv_gate.enabled
~/.venvs/tiles-tools/bin/python tools/tiles_control.py set cv_gate.enabled 1
TILES_SERIAL=D8D37A03B3B6CE95 ~/.venvs/tiles-tools/bin/python tools/tiles_control.py info   # one of several boards
```

Settings apply immediately and are saved to flash automatically. Ones
worth knowing about:

- `pedal.sustain_style` -- `synth` (default: the pedal sends standard
  CC 64 and the synth sustains) or `hold` (TILES keeps real notes on
  itself until the pedal lifts and sends no CC 64, so harmonic plucks
  ring out instead of being sustained). See `daw-integration/README.md`'s
  "Sustain pedal and MPE".
- `features.harmonics.press_depth` / `.confirm_ms` / `.arm_ms` -- the
  balance between playing chords and plucking harmonics (defaults 128 /
  40 / 150, set from a recorded playing session). Raise `press_depth` if
  light harmonic touches get missed, lower it if chords leak harmonics;
  see `firmware/src/services/HISTORY.md` for the data behind the defaults.
- `color.root` / `.fifth` / `.third` / `.note` / `.accidental` -- the
  colour scheme for idle melodic pads (`RRGGBB` before the power ceiling,
  or `none`); `color.custom_pads 1` plus `color.pad.01`...`24` paints
  single pads. `reset color.root` brings back a default. See
  `shared/protocol/README.md` ("Colour schemes and pad colours").

**Custom scales** (firmware 0.2.7+), into the scale picker's 9 custom
slots (pads 16-24), saved to flash before the `OK`:

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py scale put 1 Hirajoshi 0,2,3,7,8 pack=japan item=hirajoshi version=1
~/.venvs/tiles-tools/bin/python tools/tiles_control.py scales          # what's on the device
~/.venvs/tiles-tools/bin/python tools/tiles_control.py scale delete 1
~/.venvs/tiles-tools/bin/python tools/tiles_control.py content list    # every record, with its pack
```

**Controller or standalone mode** (`firmware/src/services/README.md`):
`mode` shows it, `mode standalone` / `mode controller` switches; TILES
saves it and restarts into it (a few seconds). Tapping triangle during
the boot animation does the same on the device.

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py mode standalone
```

**Drum samples** (the sampler's 8 slots, drum 1-8 of drum mode's first
bank; an empty one plays the built-in kit's drum). `sample put` converts a WAV the way the computer side of a hardware
sampler does, then loads it: 48 kHz 16-bit (band-limited resampling,
dithered), silence below -60 dBFS trimmed from both ends, a stereo file
with identical sides stored as mono, and capped at 2 s mono / 1 s stereo
with a 10 ms fade. Options: `--mono` (mix down, for up to 2 s),
`--normalize` (peak to -0.3 dBFS), `--keep-silence`, `--name NAME`. The
device checks the CRC against what flash holds before the slot counts.
Stop playback first (it answers `playing` otherwise). About 3 s a full
slot. The conversion is `tools/tiles_sample.py` (plain Python).

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py sample put 1 kick.wav
~/.venvs/tiles-tools/bin/python tools/tiles_control.py sample put 8 crash.wav --mono
~/.venvs/tiles-tools/bin/python tools/tiles_control.py sample put 8 pad.wav --long    # up to 6.5 s, for the granular sounds only
~/.venvs/tiles-tools/bin/python tools/tiles_control.py sample list
~/.venvs/tiles-tools/bin/python tools/tiles_control.py sample play 1 127
~/.venvs/tiles-tools/bin/python tools/tiles_control.py sample delete 1
```

**Wavetables** (standalone mode): import your own as banks 16-23, played
by any wavetable or granular sound whose bank is set to one (the
companion app's Wavetable choice, or a preset record's byte 14).
`wavetable put` reads a WAV of single cycles, cycle after cycle (2048
samples each, the common format; `--cycle N` for another length), picks
8 evenly from first to last (blending between them when there are fewer),
resamples each to 1024 and normalises; mono, any rate or depth. Stop
playback first. The conversion is `tools/tiles_wavetable.py`. `wavetable
banks` lists every wavetable a sound can read (factory 0-10, imported
16-23), `wavetable get` reads an imported one back, and `synth wavetable`
tries one on a track's sound now, in RAM only (`ERR full` when the other
tracks hold every wavetable TILES can keep at once: classic and three).

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py wavetable put 1 morph.wav
~/.venvs/tiles-tools/bin/python tools/tiles_control.py wavetable put 2 single.wav --cycle 600 --name glassy
~/.venvs/tiles-tools/bin/python tools/tiles_control.py wavetable list
~/.venvs/tiles-tools/bin/python tools/tiles_control.py wavetable banks
~/.venvs/tiles-tools/bin/python tools/tiles_control.py wavetable get 1 morph.bin
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth wavetable 2 16
~/.venvs/tiles-tools/bin/python tools/tiles_control.py wavetable delete 1
```

**The synth** (standalone mode): list the sounds, give a track one, and
play notes on a track from the computer (`docs/architecture/synth-engines.md`);
`bench` times one voice of each sound (cycles per sample, out of 3,125 a
sample at 150 MHz) and is the number to check after any engine change:

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth list
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth patch 2 haze
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth play 2 57,60,64 100 3 90
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth bench
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth fx
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth fx 3 reverb 60
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth fx bus decay 80
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth bank put rom1a.syx
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth bank
~/.venvs/tiles-tools/bin/python tools/tiles_control.py synth voice 2 11
```

`synth bank put` takes a DX7 32-voice bank (.syx, 4,104 bytes; checked
before sending); `synth voice <track> <n>` plays one of its voices on a
track.

`synth fx` lists each track's effects (sends, drive, dark, crush, pump,
0-100; a sound change resets them to the sound's) and the shared ones'
settings (`decay damping predelay mod time feedback tone echo-verb
chorus-rate chorus-depth pump-release`; predelay in ms, time in
sixteenths).

**Recording a pad's sensor data** for tuning pitch bend on the computer:
records one pad for a few seconds (about 8 at most) while you play it, and
saves a CSV that `firmware/test/bend_replay.c` replays (gestures and file
names: `firmware/test/captures/README.md`):

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py capture 8 6 firmware/test/captures/unit2-pad8-straight-press.csv
```

**Rebooting into the bootloader for flashing**, no BOOTSEL button --
`flash.sh` (below) is the usual way now; this still works as a fallback:

```
~/.venvs/tiles-tools/bin/python tools/tiles_control.py reboot bootsel
sleep 2 && picotool load -x -v --ignore-partitions firmware/build/src/sentia_tiles_firmware.uf2
```

The tool finds the board by its USB ID (`firmware/src/midi/product_identity.h`
-- the pid.codes test ID `1209:0001` while TILES is pre-production) and also
accepts the ID firmware used before 2026-09-29 (`2E8A:100A`, which turned out
to belong to another product), so an older board can still be updated.

Each command first discards any reply an earlier, interrupted run left
queued on the device -- a `schema` piped through `grep` right after a
reboot once left ~2 KB there, which the next command read as its own
reply and the one after timed out on (the device takes no new command
while its reply buffer is full). If the board has only just booted, give
it a couple of seconds before the first command.

Not the real companion app (`companion-app/` -- not built yet) -- this is
the plain script that proves the protocol and USB vendor interface
actually work before investing in that.

## studio/

The calibration studio: each key's Hall reading and what velocity, pressure
and pitch bend make of it, live in a browser, with all three bend modes side
by side; a guided calibration that suggests changes; live tuning of every
feel constant (`TUNE`). Sources: a board (Alpha 6.8 or later to tune), a
simulated key (no hardware), or a capture file. Its state is also JSON at
`/api/state`, and reports and captures are saved in the repo. See
`studio/README.md`.

```
~/.venvs/tiles-tools/bin/python tools/studio/studio.py
```

## sound_clips/

Every factory sound played through a short phrase by TILES's own engine on
the computer, as WAV and MP3, with a page to audition them: for the
website. See `sound_clips/README.md`.

```
tools/sound_clips/make_clips.sh
```

## drum_kit/

Makes the drum & bass kit the firmware ships with, from maths alone. See
`drum_kit/README.md`.

```
python3 tools/drum_kit/make_kit.py --wav /tmp/kit
```

## grain/

Packs a long recording for the granular sounds; `sample put --long` runs
it. See `grain/README.md`.

## piano/

Makes the firmware's recorded piano from recordings of a grand, which are
not in the repo. See `piano/README.md`.

```
python3 -I tools/piano/make_piano.py RECORDINGS
```

## current_test.py

Guided supply-current measurement with an inline USB-C meter between the
computer and the unit. It steps the unit through fixed states with the
settings shell's bench tests and asks for the meter reading at each,
saving a CSV:

```
TILES_SERIAL=D8D37A03B3B6CE95 ~/.venvs/tiles-tools/bin/python tools/current_test.py results.csv
TILES_SERIAL=D8D37A03B3B6CE95 ~/.venvs/tiles-tools/bin/python tools/current_test.py results.csv --recheck
```

The full pass covers LED brightness steps, 1 and 4 motors, and the USB
worst case; `--recheck` repeats just the combined steps, holding each 3 s
so a motor's start-up current is over before you read. Leave the pads
alone while it runs. The bench tests themselves (firmware 0.2.6+):

```
tiles_control.py test leds 50        # every LED white at 50% of full scale
tiles_control.py test motors 4 100   # pads 1-4's motors at 100% for 8 s (capped at the power mode's voices)
tiles_control.py test motor 17 80    # pad 17's motor alone at 80% for 1 s: a dead motor or a firmware fault?
tiles_control.py test off            # back to normal
```

Results and what they changed: `docs/hardware/current-measurements.md`.

