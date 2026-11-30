# Controls: the First Edition's wheel, encoder and volume knob, on the computer

The pre-production units (Rev A0, units 1-4) have no side wheel, no
encoder and no volume knob. This page plays them on one over USB, so they
run the same firmware behaviour as the First Edition, and shows the shift
light the First Edition has by its encoder. A desktop page in the browser.
It stands in for the controls; what they physically are is in the
[released hardware](../../docs/hardware/first-edition.md).

```
~/.venvs/tiles-tools/bin/python tools/controls/controls.py      # then open http://localhost:8771
```

Needs the `tiles-tools` venv with pyusb (`../README.md`). It holds the
settings interface while it runs: close it before flashing or using
`tiles_control.py`, the studio or the companion app. `TILES_CONTROLS_PORT`
picks another port; `TILES_SERIAL` a board when several are connected.

| On the page | Is |
|---|---|
| Side wheel | its turn and its click (`docs/architecture/standalone-recorder.md`, "Controls and navigation") |
| Encoder | its turn; its push is shift, held; a double click is the metronome. Circle on the unit is the same push |
| Shift light | the colour the First Edition's pixel shows: white shift, orange count-in, red recording, green playing (flashing on the beat), Sentia magenta asleep. On the unit, circle's LED shows it by brightness |
| Volume | the knob's level, 0-100 % (on these units it sets USB, their only output) |
| Listen | TILES's USB audio played on this computer: the browser opens TILES as an audio input (it asks once to use it as a microphone) and plays it out, with no processing, stereo, and a level meter a side. Standalone mode only (controller mode has no USB audio). Expect tens of ms behind the pads: it's for hearing the sounds, not for timing. Use Chrome or Safari: an app's built-in browser pane has no audio inputs |

Scroll or drag on the wheel or the encoder to turn it; click either for
its click or push. Keys: up/down the wheel, Enter its click, `[` `]` the
encoder, `\` its push, Shift held the push held. Turns are summed and sent
every 60 ms. The right column shows the screen, the wheel's mode and the
selected track (INFO's `nav=` line, every second; while shift is held,
where letting go lands) and the Deck (`TEST DECK STATE`): rows, page,
tempo, shift, metronome, the take, saves, and what each track plays at
what level.

Firmware side: `firmware/src/services/controls.h` takes the turns, presses
and the knob (`INPUT WHEEL|ENC TURN n|DOWN|UP|CLICK`, `INPUT POT 0-1000`,
`usb_vendor.c`); the First Edition's drivers call the same functions.
