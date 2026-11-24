# Controls: the First Edition's wheel, encoder and pot click, on the computer

Until the First Edition board exists, this page plays its scroll wheel,
rotary encoder and the volume pot's click on a Rev A0 TILES over USB, so
the Deck and anything else that will use them can be built and tried now.
A desktop page in the browser.

```
~/.venvs/tiles-tools/bin/python tools/controls/controls.py      # then open http://localhost:8771
```

Needs the `tiles-tools` venv with pyusb (`../README.md`). It holds the
settings interface while it runs: close it before flashing or using
`tiles_control.py`, the studio or the companion app. `TILES_CONTROLS_PORT`
picks another port; `TILES_SERIAL` a board when several are connected.

| Control | Does |
|---|---|
| Scroll wheel (turns, no click) | the Deck's rows at home, a tape's pages |
| Scroll wheel with shift | the selected track's level |
| Rotary encoder (turns) | tempo, a BPM a detent (with shift a tenth), or a held step's pitch in the scale |
| The encoder's push | shift: held, or latched by a click; a double click is the metronome |
| The volume pot's click (a button here) | records into the selected tape; with shift, undoes |

The pot's turn is analog volume on the audio out, so only its click is
here. Scroll or drag on the wheel or the knob to turn it; click the knob
for its push; click the button. Keys: up/down the wheel, `[` `]` the
encoder, `\` its push, Shift held the push held, Enter the pot's click.
Turns are summed and sent every 60 ms. The right column shows the Deck
(`TEST DECK STATE`): its screen, rows, page, tempo, shift, metronome, the
take, saves, and what each track plays at what level.

Firmware side: `firmware/src/services/controls.h` takes the turns and
presses (`INPUT`, `shared/protocol/README.md`); the board's own drivers
will call the same two functions.
