# Controls: Rev A0 host simulation of proposed controls

This host page simulates the original control proposal over USB on Rev A0
TILES, so the Deck can be tested before the new board is available. It
still exposes an artificial volume-click event. The [released First Edition hardware](../../docs/hardware/tiles-v1.md)
has a clicking wheel and Shift encoder, with a no-click ADC volume pot.
Do not use the simulation as a physical input specification. A desktop
page in the browser.

```
~/.venvs/tiles-tools/bin/python tools/controls/controls.py      # then open http://localhost:8771
```

Needs the `tiles-tools` venv with pyusb (`../README.md`). It holds the
settings interface while it runs: close it before flashing or using
`tiles_control.py`, the studio or the companion app. `TILES_CONTROLS_PORT`
picks another port; `TILES_SERIAL` a board when several are connected.

| Control | Does |
|---|---|
| Simulated wheel (turns only in this UI) | the Deck's rows at home, a tape's pages |
| Scroll wheel with shift | the selected track's level |
| Rotary encoder (turns) | tempo, a BPM a detent (with shift a tenth), or a held step's pitch in the scale |
| The encoder's push | shift, held; a double click is the metronome |
| Legacy simulated pot-click event (a button here) | records into the selected tape; with shift, undoes |

The hardware volume control is an ADC voltage for digital gain, and has
no push switch. This simulation does not read its turn. Scroll or drag on the wheel or the knob to turn it; click the knob
for its push; click the button. Keys: up/down the wheel, `[` `]` the
encoder, `\` its push, Shift held the push held, Enter the pot's click.
Turns are summed and sent every 60 ms. The right column shows the Deck
(`TEST DECK STATE`): its screen, rows, page, tempo, shift, metronome, the
take, saves, and what each track plays at what level.

Firmware side: `firmware/src/services/controls.h` takes the turns and
presses (`INPUT`, `shared/protocol/README.md`); the board's own drivers
will call the same two functions.
