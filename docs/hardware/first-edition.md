# SENTIA TILES — First Edition hardware

**Release:** PCB1 V2, `TILES MAIN V2 FIRST RELEASE`, export 2026-11-29; PCB2 `TILES-PAD Rev A1`, export 2026-11-27.

**Build:** 10 instruments; 10 main PCBs and 240 nominal pad PCBs ordered 2026-11-29.

**Evidence:** production EasyEDA project, Gerber, BOM, CPL and schematic/netlist review; JLCPCB order/placement review. Assembly and performance remain to be qualified on physical First Edition units.

This is the hardware authority for the First Edition board. The [machine-readable board map](sentia_tiles_board_map_first_edition.json) includes the exact 24-pad routing, GPIO/net names, I2C addresses, manufacturing dimensions and source-file SHA-256 hashes. The [component BOM](first-edition-bom.json) records all 434 main-board designator placements (82 distinct BOM lines) and all six populated components per pad board. The [physical signal paths](first-edition-signal-paths.md) document the hardware revision delta and wiring for every subsystem; the [main netlist](first-edition-netlist.json) records all 1,591 main-board pins, 313 connected nets and per-net layer/width/via routing metrics. The [pad netlist](first-edition-pad-netlist.json) records the nine daughterboard copper groups. The [Rev A0 handoff](SENTIA_TILES_FIRMWARE_HANDOFF.md) and [Rev A0 map](sentia_tiles_board_map_v1.json) remain valid only for the preceding prototype; [prototype current measurements](current-measurements.md) are historical baselines, not First Edition measurements.

## 1. Product architecture

TILES is a 24-pad multidimensional performance instrument, with a 6-column × 4-row grid, individual Hall position sensing, capacitive touch, per-pad RGB and independently driven haptic motors. It retains USB MIDI/MPE, 3.5 mm TRS MIDI input/output, pitch and modulation CV, gate and an analog pedal input. The First Edition adds native stereo audio output, a pushable Shift/BPM rotary encoder, a lateral scroll-and-click wheel and a dedicated analog volume control. The transparent layered enclosure, white PCBs, translucent 20 mm pads and black hardware are industrial-design intentions, not evidence of completed enclosure qualification.

| Change from Rev A0 | Released implementation |
|---|---|
| Shift/circle function button | Alps EC12D1524403 push encoder; RGB indicator on the underglow chain |
| Scroll | Alps SRBE110301 lateral scroll wheel with inward click |
| Button expander | TCA9555PWR (16-bit); not TCA9554 on this address |
| Stereo audio | PCM5102A I2S DAC + PAM8908 headphone amplifier + dedicated TPS7A20 3.3 V analog LDO |
| Volume | 10 kΩ linear Alps RK09K1110A0J potentiometer read by ADC; no push/mute switch |
| Audio connector | Side 6.35 mm stereo TRS with switched-contact detection; shared phones/line output |
| Pedal connector | Rear 3.5 mm jack, separate from audio output |
| RGB lighting | 24 pad pixels + four underglow pixels + one Shift pixel |

## 2. Pico 2 pin assignment

All numbers below refer to RP2350 GPIO numbers on the Raspberry Pi Pico 2 module. No unused broken-out application GPIO remains. Keep pin ownership in the board/HAL layer.

| GPIO | Pico physical pin | Production net | Function |
|---:|---:|---|---|
| 0 | 1 | `MIDI_OUT_GP0` | MIDI OUT line A |
| 1 | 2 | `MIDI IN RX` | MIDI IN RX |
| 2 | 4 | `MIDI_OUT_GP2` | MIDI OUT line B |
| 3 | 5 | `PAD_LED_DATA` | Pad RGB data |
| 4 | 6 | `I2C0_SDA` | Hall/touch SDA |
| 5 | 7 | `I2C0_SCL` | Hall/touch SCL |
| 6 | 9 | `I2C1_SDA` | PWM/expander SDA |
| 7 | 10 | `I2C1_SCL` | PWM/expander SCL |
| 8 | 11 | `UNDERGLOW` | Four underglow pixels + Shift RGB |
| 9 | 12 | `DAC_DIN` | Audio I2S SDATA |
| 10 | 14 | `SCLK` | CV DAC SPI clock |
| 11 | 15 | `SDIN` | CV DAC SPI MOSI |
| 12 | 16 | `GATE_PWM` | Gate driver, active high |
| 13 | 17 | `SYNC` | CV DAC active-low chip select |
| 14 | 19 | `SHIFT_A` | Shift encoder phase A |
| 15 | 20 | `SHIFT_B` | Shift encoder phase B |
| 16 | 21 | `SCROLL1` | Scroll phase 1 |
| 17 | 22 | `SCROLL4` | Scroll phase 4 |
| 18 | 24 | `DAC_BCK` | Audio I2S bit clock |
| 19 | 25 | `DAC_LRCK` | Audio I2S word clock |
| 20 | 26 | `HAPTIC_OE_N` | Shared PCA9685 active-low OE |
| 21 | 27 | `TOUCH_IRQ` | Shared active-low MPR121 IRQ |
| 22 | 29 | `GP22` | TPS2121 status; low = external selected |
| 26 | 31 | `PEDAL_ADC` | Pedal ADC0 |
| 27 | 32 | `VOLUME` | Volume ADC1 |
| 28 | 34 | `DAC_XSMT` | Shared audio DAC mute / amplifier enable |

Pico VSYS (pin 39) is supplied by the selected 5 V rail, VBUS (pin 40) is NC, and the Pico 3V3_OUT (pin 36) supplies the logic rail; ADC_VREF is not externally connected. USB data goes through Pico test pads TP2 (D−) and TP3 (D+); USB connection state comes from TinyUSB. External 12 V selection comes from GP22, not USB mount state.

## 3. I2C topology

| Bus | Address (7-bit) | Ref | Part / function |
|---|---|---|---|
| I2C0 | `0x70` | U3 | TCA9548APWR, Hall mux 1 |
| I2C0 | `0x71` | U4 | TCA9548APWR, Hall mux 2 |
| I2C0 | `0x72` | U5 | TCA9548APWR, Hall mux 3 |
| I2C0, one mux branch | `0x35` | U_HALL01…24 | TMAG5273A1QDBVR |
| I2C0 | `0x5A`, `0x5B` | U_TOUCH1, U_TOUCH2 | MPR121QR2, 12 electrodes each |
| I2C1 | `0x20` | U12 | TCA9554PWR, LED mux selection |
| I2C1 | `0x21` | U16 | TCA9555PWR, button and jack inputs |
| I2C1 | `0x40`, `0x41` | U_HAPTIC1, U_HAPTIC2 | PCA9685PW,118, haptics and function LEDs |

Start with conservative bus speed; the shared devices support up to 400 kHz. Only one Hall channel across **all three** muxes may be open at a time because every Hall sensor has the same I2C address. TCA9548A reset is hardware-pulled high. GP20 is PCA9685 OE, not an address strap: its 10 kΩ R66 pull-up disables both devices at boot. Leave the GPIO high impedance until all outputs have been initialized, then drive low; return to high impedance to disable. Never actively drive it high. U12 P0–P2 select the LED channel and P3–P5 enable the respective CD74HCT4051 banks (active low). Disable all banks before changing selection.

## 4. Physical controls and lighting

U16 is **TCA9555**, with A0 high, A1/A2 low. The input register for Port 0 is `0x00`; configuration registers are `0x06`/`0x07`. Configure the used pins as inputs, and keep unused Port 1 pins as inputs. INT# is NC: poll the input byte. Do not reuse TCA9554 register addresses or assume that its firmware driver is drop-in compatible.

| Port 0 bit | Net | Control | Function LED PWM |
|---:|---|---|---|
| 0 | `BTN_MINUS_LED` | SW2, the right key: **Plus** | `0x40` ch 1 |
| 1 | `BTN_PLUS_LED` | SW1, the left key: **Minus** | `0x40` ch 0 |
| 2 | `BTN_TRIANGLE_LED` | SW3 Triangle | `0x41` ch 2 |
| 3 | `BTN_ROMBUS_LED` | SW4 Diamond | `0x41` ch 3 |
| 4 | `BTN_SENTIA_LED` | SW5 Sentia | `0x41` ch 4 |
| 5 | `BTN_CIRCLE_LED` | Shift encoder push (legacy net name) | RGB LED5 instead |
| 6 | `BTN_WHEEL` | Side wheel push | — |
| 7 | `AUDIO_DTCT` | Audio jack switched contact | — |

The nets of bits 0 and 1 are named the other way round from the keys' jobs: the firmware goes by the job (owner, on TILES-FE-01, 2026-12-23). Buttons/clicks are active low; verify actual insertion sense for the jack before defining its public state. Function LED outputs are active low; the former circle LED circuit on `0x41` ch 5 is unused. The five illuminated function switches are TPB01-140L50 (C2761317).

| Control | Released part | Electrical and mechanical behavior |
|---|---|---|
| Shift | EC12D1524403 (C112349) | GP14/15 quadrature; 2.2 kΩ external pull-ups, including push; 30 detents/15 pulses per revolution; nominal 3 N push, 0.5 mm switch travel |
| Scroll | SRBE110301 (C160861) | GP16/17 quadrature; 10 kΩ phase and click pull-ups; 12 detents/6 pulses per revolution; inward click, nominal 3.5 N, 0.2 mm travel; 8.05 × 11 × 2.35 mm component body |
| Volume | RK09K1110A0J (C209767), R181 | 10 kΩ linear, no click; 6 mm knurled shaft, nominal 20 mm shaft length, ~280° travel; pins 1/3 to ground/3.3 V, wiper through R182 1 kΩ to GP27, C95 100 nF to ground |

Debounce switches and decode both phases with a quadrature state machine. Verify rotation direction, usable counts per detent and ADC direction on hardware; do not bind a particular transition count or clockwise ADC sign without testing. Volume is a control voltage sampled by the RP2350, not a series audio potentiometer. Apply smoothing, digital attenuation and gain ramps in firmware.

24 independently addressed SK6805-EC15 pad LEDs use GP3 and three CD74HCT4051 banks. GP8 instead drives a five-pixel serial chain: LED1 → LED2 → LED3 → LED4 → LED5 (Shift/BPM). The final wire between LED4 and LED5 is `SHIFT_LED`, not an encoder phase. Use GRB, nominal 800 kbit/s and a conservative 300 µs low reset/latch. There are 29 addressable RGB pixels and five separately PWM-driven function LEDs. Budget approximately 16 mA per RGB pixel at full white as an initial estimate (~464 mA total RGB alone); verify current on the new board.

## 5. Pad assembly and magnetic sensing

All 24 pad-to-Hall, touch, LED mux and haptic assignments, including center coordinates, were extracted from the First Edition CAD and checked to be identical to the Rev A0 map. Use the new map's full 24-entry table rather than inventing a sequential mapping. Pad numbering is 1–6 across the top row, then 7–12, 13–18 and 19–24. The nominal pitch is 26 mm.

| Flex contact | Main-board net/function |
|---:|---|
| 1 | `TOUCHxx` — capacitive electrode |
| 2 | GND |
| 3 | `Lxx` — LED data |
| 4 | +5 V — RGB supply |
| 5 | `MOTOR_V+` — nominal 3.3 V |
| 6 | `MOTORxx-` — switched motor return |
| 7, 8 | Grounded connector mounting tabs, not flex signal contacts |

The six-contact FPC connector is FH34SRJ-6S-0.5SH(50), C224194, at both ends. Each daughterboard has an SK6805-EC15 (C2890035), R1 150 Ω LED DIN series, R2 10 kΩ DIN pull-down, R3 1 kΩ touch series resistor, and C1 100 nF. The electrode is PCB copper, and each motor is physically attached and soldered to the MOTOR pads separately. Observe marked motor polarity. Main-board motor drivers are AO3400A low-side MOSFETs, SS14 flyback diodes, 100 Ω gate resistors and 100 kΩ gate pull-downs. Begin with 1 kHz PWM, all outputs zero, staggered starts and bounded duty; remeasure motor start/running/stall current through the real ribbon assembly.

Design inputs carried over from the prototype: Gateron KS-20UO10B045NW-X14 dual-rail Magnetic Orange switch, N pole toward PCB, nominal travel 4.1 ± 0.2 mm; 20 × 20 mm keycaps; 0.1 mm two-layer flex with 18 µm rolled-annealed copper, 0.15 mm traces, ~1.4 mm narrow section and ~56.657 mm developed length. Limit each flex motor contact to 0.35 A continuous as a conservative design derating. Final enclosure stack, magnet position and flex bend/drop must be measured with First Edition assemblies. Start at ±80 mT Hall range; measure every pad's actual rest/half/bottom/tilt XYZ endpoints, signs, dead zones and cross-axis response rather than treating switch datasheet flux as a calibrated sensor reading.

## 6. Stereo audio signal path

```text
RP2350 I2S (GP9 DIN, GP18 BCK, GP19 LRCK)
    → PCM5102APWR stereo DAC (U17)
    → each channel: 470 Ω / 2.2 nF filter, 4.7 kΩ:4.7 kΩ divider
    → AC-coupled PAM8908JER headphone amplifier (U19, +6 dB)
    → 6.35 mm stereo TRS PJ-611E (J1), phones/line
```

| Ref | Part | Exact released supply/control |
|---|---|---|
| U17 | PCM5102APWR, C107671 | CPVDD/AVDD = AUDIO_3V3; DVDD = Pico 3V3_OUT; SCK, FMT, FLT and DEMP tied to GND; XSMT on GP28 |
| U18 | TPS7A2033PDBVR, C2862740 | +5 V → dedicated 3.3 V audio analog rail |
| U19 | PAM8908JER, C33233 | PVDD pin 14 = +5 V; HPVDD pin 12 and HPVSS pin 8 are internal charge-pump outputs with C90/C89; EN = GP28, G0/G1 high (+6 dB), exposed pad grounded |
| R173/R174, C84/C85 | 470 Ω, 2.2 nF | DAC output low-pass stage |
| R175–R178 | 4.7 kΩ | Per-channel attenuating dividers |
| C91–C94, R179/R180 | 2.2 µF, 2.49 kΩ | AC-coupled differential amplifier input network |
| R172 | 4.7 kΩ | Shared mute/enable pull-down; audio held off during reset |
| J1 | PJ-611E, C309282 | Pin 2 GND; 3 detection (R183 10 kΩ to 3.3 V); 4 right; 6 left (CAD net `OUR_L`); pins 5/7 NC |

The DAC makes its own system clock using BCK; there is no wired MCLK. Standard I2S format, 48 kHz is the initial firmware target, with 64 BCK cycles per stereo frame (3.072 MHz BCK). Select and verify a PCM5102A-supported clock ratio with a logic analyzer. An overclock is a firmware configuration, not a hardware spec: a proposed 230.4 MHz system clock yields 75 system clocks per BCK period, which does not by itself guarantee a symmetric I2S clock. Keep a rated-clock fallback, verify actual timing and sample rate, and qualify any clock above the module's rated maximum across load, voltage and temperature.

The amp output is shared between the headphone and line use cases; it is not a separately buffered balanced professional line output. At the DAC's nominal 2.1 Vrms full-scale value the unloaded, idealized divider and +6 dB gain imply about 2.0 Vrms before amplifier/headphone load limitations. This is not a guaranteed output level or power. The PAM8908 datasheet specifies typical output powers of 77 mW/16 Ω and 61 mW/32 Ω at 5 V and 1% distortion; actual clipping depends on supply, load, layout and gain. Start headphone qualification at reduced digital gain (e.g. −6 dB maximum initially and a low starting user volume), and measure distortion/output level before raising limits. Use a stereo TRS connection or stereo breakout for pro gear; an ordinary balanced mono line input is not a stereo input. Do not assume a TS plug is safe without checking how it loads/shorts the ring.

GP28 low means DAC muted **and** amplifier disabled; there is no separate enable for sequencing. At boot hold it low, initialize I2S, transmit zero samples and establish stable clocks, then raise GP28 and gradually ramp digital gain from silence. On shutdown, ramp to zero before driving GP28 low; for jack insertion/removal, debounce detection and choose safe gain/mute behavior. This is a pop-minimization strategy, not a proven pop-free result. Confirm startup, shutdown, plug/unplug, supply switching, volume changes, noise under haptic/LED loads and clipping on line and headphone loads. GP28 is unrelated to USB audio; USB audio streaming, if implemented, is a separate firmware feature.

## 7. MIDI, pedal, CV and power

The original MIDI input/output and CV architecture is retained: H11L1M optoisolator at TRS MIDI input, U_CV_DAC DAC80502DRXR (dual 16-bit SPI) and U10 OPA2990IDR output amplifier. GP10/11/13 are SPI clock/data/chip-select; both CV outputs are nominally 0–10 V (0–2.5 V DAC followed by 4× gain). GP12 drives the active-high gate. The existing 3.5 mm PJ-342CB-TG-SMT jack family is used for MIDI, pedal, gate and CV, with pedal on GP26/ADC0. Calibrate pedal range and verify jack compatibility; CV and gate must remain off without external 12 V.

| Supply / selection | Released hardware |
|---|---|
| External input | 12 V DC, 3 A adapter, center positive; F3 3 A resettable fuse and SMBJ15A TVS |
| External 5 V | U7 TPS563201, nominal ~4.984 V using 54.9 kΩ/10 kΩ feedback; 3 A-rated regulator |
| USB 5 V | U6 TPS259470ARPWR eFuse; nominal ~6.02 V OVLO, ~2.95 A fault-current setting; not permission to draw that from a host |
| Source selection | U1 TPS2121RUXR, external input preferred, GP22 status low when external input selected |
| Motor 3.3 V | U9 TPS563201 nominal ~3.302 V, 33 kΩ/10 kΩ feedback; 3 A-rated regulator; R160 motor rail link, C50 470 µF bulk |
| Logic | Pico 2 3V3_OUT |
| Audio analog rail | U18 quiet 3.3 V LDO from selected +5 V; U19 amplifier directly on +5 V |

Use a 2.5 A total selected-5 V **operating target** for the external-power profile until thermal/current measurements establish usable headroom, notwithstanding the 36 W adapter rating. For unknown USB sources start with a conservative 500 mA operating governor (obey the actual USB enumeration/source limits); higher budgets only for explicitly qualified sources/cables. LED, motor, audio and logic loads all count. Do not equate a 3 A regulator rating or eFuse setting to a guaranteed continuous board current. Measure load transients, per-rail current, source handover, temperature and USB behavior. Test all pad LEDs and haptics together with stereo audio at maximum permitted load before enabling the full performance profile.

Safety-critical boot defaults: GP20 high-Z/OE disabled; GP3/GP8 low; GP12 low; GP28 low; GP13 inactive high prior to CV SPI use. Hardware 4.7 kΩ pull-downs on gate/LED data/underglow/audio mute are the released defaults. Keep all motor channels zero until initialized, RGB limited, and CV/gate disabled in USB-only mode. Firmware must explicitly handle the RP2350 revision and pin leakage, not assume overclocking or a particular chip stepping makes startup defaults safe.

## 8. Fabrication and assembly as ordered

| | Main PCB1 V2 | Pad PCB2 Rev A1 |
|---|---|---|
| Nominal board body | 171.577 × 143.828 mm | 17.6 × 17.6 mm |
| Material / thickness | FR4 TG135, 1.6 mm | FR4 TG135, 1.6 mm |
| Copper | 4 layers; outer 1 oz, inner 0.5 oz | 2 layers, outer 1 oz |
| Layer order | Top / G1 ground / G2 internal / bottom | Top / bottom |
| Appearance | White mask, black silkscreen, ENIG 1 µin | White mask, black silkscreen, ENIG 1 µin |
| PCB test and via cover | Full flying-probe, plugged | Full flying-probe, tented |
| Outline tolerance | ±0.2 mm regular | ±0.2 mm regular |
| Assembly | Standard both sides, 10 boards | Standard bottom-side, 10 panels of 24 |
| Supplier tooling | Two 5 mm temporary rails, displayed size 171.58 × 153.83 mm | 6 × 4 panel, four 5 mm rails, 115.6 × 80.4 mm |

Temporary tooling rails are not part of the circuit-board body or enclosure interface. Pads are delivered panelized; depanel with care to avoid stressing solder joints or chipping close-fit edges. X-out boards were accepted in the pad order, so 240 usable assemblies must be confirmed, not assumed. Main production-file and assembly placement confirmation were selected. The JLC placement preview corrections for U6 and D6 were made at ordering; these order-side corrections are not changes to the source CAD. Verify their orientations on the approved manufacturing placement file and arriving PCB. The scroll encoder was left for separate sourcing/installation due to stock. Confirm Pico 2 U2 population before bring-up: its footprint was blank in the checkout view. Design BOM counts include parts not populated at the factory; check the actual assembled BOM and hand-install list.

## 9. First-unit qualification and firmware handoff

This release is an electrical design record; it does not assert that the new hardware or firmware has passed production tests.

1. Inspect placement, connector orientation and polarity, check power rails for shorts, and verify supply selection/current-limited startup before installing all pad assemblies.
2. Verify safe boot defaults, I2C device identities, all eight TCA9555 inputs and the actual Shift/scroll directions and click counts; confirm audio jack sense and volume ADC endpoints.
3. Run the full 24-pad Hall/touch/LED/haptic mapping test, one pad at a time; calibrate magnetic travel and touch with the real enclosure.
4. Measure I2S and audio output with zero, sine and dynamic test signals; qualify both stereo line and headphones, noise at load, mute/pop behavior and USB/external transition. Establish safe volume ceilings.
5. Measure thermal/current headroom with lighting/haptic/audio simultaneous; confirm motor contact/flex limits, and only then expand performance/demo budgets. Separately verify CV/gate calibration, TRS MIDI, pedal and USB.

Keep revision selection explicit in firmware so Rev A0 can continue working without these new pin/expander assignments. Drivers/services for the new encoder, wheel, audio, volume and detection can be developed modularly with independent feature switches. No change to the firmware or shared wire protocol is implied by this hardware documentation alone.

### Primary component references

- [TI TCA9555](https://www.ti.com/lit/ds/symlink/tca9555.pdf), [PCM5102A](https://www.ti.com/lit/ds/symlink/pcm5102a.pdf), [TPS7A20](https://www.ti.com/lit/ds/symlink/tps7a20.pdf).
- [Diodes PAM8908](https://www.diodes.com/datasheet/download/PAM8908.pdf).
- Alps Alpine [EC12D1524403](https://tech.alpsalpine.com/e/products/detail/EC12D1524403/), [SRBE110301](https://tech.alpsalpine.com/e/products/detail/SRBE110301/), [RK09K1110A0J](https://tech.alpsalpine.com/e/products/detail/RK09K1110A0J/).
- [PJ-611E connector datasheet](https://www.lcsc.com/datasheet/C309282.pdf).
