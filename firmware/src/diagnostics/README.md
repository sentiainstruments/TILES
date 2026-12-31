# diagnostics/

Bring-up and calibration tools, over the USB-CDC serial console
("SENTIA TILES Diagnostics"). They never depend on MIDI or other
higher-level services, so a failed sensor can't take them down.

| File | What it does |
|---|---|
| `i2c_scan` | At boot, probes every expected I2C0/I2C1 address and prints pass/fail per device. `tiles_diag_i2c_full_scan()` lists every address that answers. |
| `capture` | Records one pad's raw Hall readings (in the effects' memory, `audio/fx_memory.h`: TILES's reverb and delay are quiet from the first `CAPTURE START`/`WATCH` until `CAPTURE RELEASE`, which `tools/tiles_control.py` and the studio send when done) and what the expression code made of them (strokes, note-on with velocity and strike timing, pressure, bend, note-off with release velocity), per pass, into RAM (`CAPTURE` over the settings interface) for replaying on the computer; `CAPTURE WATCH` keeps streaming for the studio (`tools/studio/`). |
| `fault` | A hard fault or `panic()` on either core, or core 1 standing still for a second (core 0 rings it a doorbell to learn where it is stuck), is recorded in RAM a reset keeps and the chip restarts; the next boot reports it in INFO (`fault=`, `fault.callers=`, `fault.message=`), pulses the underglow red like a watchdog restart, sends all notes off, and copies the record to flash (its own 2-sector region, `storage/flash_map.h`) so it outlives unplugging: INFO `fault.saved=` (build, count since cleared) until `tiles_control.py fault clear`. With it goes what TILES was doing (`fault_record.h`, noted twice a second by `main.c`): `fault.saved_doing=` how long it had been on and untouched, the loop's part and the last save; `fault.saved_power=` the supply, core voltage, temperature and `dips`; `fault.saved_sound=` the mode, load, voices and each track's sound. `fault.code=` is the instruction in RAM where it stopped and `flash=` the same one in flash: different, that code was overwritten; the same on an undefined instruction (`cfsr=00010000`), the chip misread it (clock, voltage). Its restart is a `watchdog_reboot()`, which `watchdog_enable_caused_reboot()` doesn't count, so the rest of the boot is a fresh one (animation, I2C scan). |
| `boot_stage` | The last stage `main()` reached before a watchdog reset (INFO `boot.hang=`). |
| `chip` | What a clock above the RP2350's 150 MHz rating is qualified on: INFO `clk_khz`, `vreg_mv`, `temp_c`, `dips` (which of the chip's four glitch detectors have seen the core's timing slip since the start, as in a dip of the supply too short to restart it; they are read, never armed), and `FLASH CRC` (the program read back through the uncached window, compared with the build's `.bin` by `tiles_control.py flash crc <bin>`). The clock itself is a build setting, 230.4 MHz by default: `cmake -DTILES_CLK_KHZ=150000` for the rated speed (also 153600, and 268800 / 288000 as margin steps; `-DTILES_VREG=1_20` overrides the core voltage); each step sets the PLL, the core voltage and, above 160 MHz, the flash at a third of the clock (`src/CMakeLists.txt`). `main()` sets the build's exact core voltage first thing: the SDK only raises it, and a reset keeps the last one. Above 150 MHz `main()` moves the UART and SPI to the USB PLL's 48 MHz. |
| `calibration` | Single-key serial commands for Hall calibration: `r` recaptures the rest baseline, `m` prints each pad's strong-strike depth against it (`f`, a "regular press" snapshot, is not part of the procedure). |

## Calibration rule

Two values per pad: **rest** and **one strong strike**. A "regular"
press isn't repeatable (unit 2, pad 1: 33 for a normal press, 1697 for a
hard strike); "as hard as it goes" is. Sample a few pads (the corners 1,
6, 19, 24), not all 24.

Data so far:

- First unit, all 24 pads: full press measured 784-1184 raw depth,
  average 918, which was already the mechanical bottom-out. That set
  `expression.c`'s aftertouch full scale to 900 (now adjustable from the
  Settings menu).
- Unit 2, pad 1: rest z=384, strong strike 1697. The other corners are
  still to do before trusting constants derived from unit 2.
- First Edition FE-01 (2026-12-23), as hard as it goes, held a second, three
  times a corner, averages: pad 1 2181, pad 6 2277, pad 19 1755, pad 24
  1917 (rest z 649, 588, 553, 616); all 24 rests within 17 of the stored
  baseline. The rest field doesn't predict the hard press here, so
  `key.depth_gain` would even out little (1.30x apart, 1.24x with it at 1).
  A full press set there (1750, what the shallowest corner reaches) took
  the whole hand: see the next one.
- FE-01, the owner's playing (2026-12-26), three settings a question, tried
  live and picked by hand: full pressure 1350 rather than 1750 or 1050.
  Hard hits reached 850-1050 deep, while velocity was full from 700: 134 of
  164 notes came out at 125 or more. Picked: full at 1000 and nothing under
  velocity 45, over a lifted curve and an even one from 8. These are the
  defaults on every unit. Drum pads kept their own full hit (1225 here,
  1015 on Rev A0) and their floor of 30.
- FE-01's tilts (2026-12-23), one comfortable tilt each way on a held key,
  as the bend's cosine delta held 0.3 s:

  | Pad | left | right | away | towards |
  |---|---|---|---|---|
  | 1 | 0.083 | 0.108 | 0.063 | 0.097 |
  | 6 | 0.062 | 0.084 | 0.042 | 0.067 |
  | 19 | 0.093 | 0.112 | 0.059 | 0.056 |
  | 24 | 0.074 | 0.045 | 0.045 | 0.066 |

  Medians 0.084 sideways, 0.061 along the key. Set on this unit:
  `expression.pitch_bend_sensitivity` 0.055, `expression.tilt_sensitivity`
  0.045 and `expression.tilt_away_gain` 1.4 (full at 0.064 sideways, 0.054
  towards and 0.039 away, the deadzone and noise included). Open: a
  really hard straight press wasn't recorded, and pad 19 stayed 0.05 to the
  right after its tilt.
- The bend's dead zone, 2026-12-27: 0.025 to 0.020, the owner's leans asked
  for too much. In the recordings above every tilt still reaches the full 3
  notes, and the bend starts sooner (pad 6 is bent 51 % of the time, was
  43 %). Straight presses in `test/captures/` (Rev A0): three of four stay
  within 6 cents down to 0.018, the other went from 23 to 71 cents (108 at
  0.015); strikes stay within 4. The slide kept 0.025.
- `TILES_STANDBY_HALL_WAKE_DEPTH` needs a light-touch data point that
  hasn't been captured, so Hall wake stays disabled.

Nothing is saved or applied automatically; the numbers are for picking
constants by hand. Per-pad stored calibration is future work (through
the companion app and `storage/`).
