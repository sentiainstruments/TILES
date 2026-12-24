# First Edition — physical signal paths and wiring

**PCB1 V2 (2026-11-29) / PCB2 Rev A1 (2026-11-27).** This is the released circuit, not the earlier concept. See the [hardware specification](first-edition.md), [exact BOM](first-edition-bom.json), [board map](sentia_tiles_board_map_first_edition.json) and [full netlist with routed copper metrics](first-edition-netlist.json). Designators and pin identifiers below match the EasyEDA production project. A number after a designator denotes its physical device/connector pin, not a GPIO number. The code currently running on a Rev A0 prototype must not be assumed compatible with this wiring.

## Revision delta — every affected Pico GPIO

| GPIO / Pico pin | Rev A0 function | First Edition function and endpoint |
|---|---|---|
| GP8 / 11 | Four underglow RGBs | U14 level shifter → LED1–LED4 → new Shift LED5 |
| GP9 / 12 | Unused | `DAC_DIN` → U17 pin 14 |
| GP6/7 / 9/10 | I2C1 haptics and LED mux | Same bus, adds U16 TCA9555 at `0x21` |
| GP14 / 19 | Circle button | `SHIFT_A` → SHIFT A, R170 2.2 kΩ pull-up |
| GP15 / 20 | SW5 | `SHIFT_B` → SHIFT B, R168 2.2 kΩ pull-up |
| GP16 / 21 | Triangle button | `SCROLL1` → SCROLL pin 1, R171 10 kΩ pull-up |
| GP17 / 22 | Diamond button | `SCROLL4` → SCROLL pin 4, R148 10 kΩ pull-up |
| GP18 / 24 | SW2 right capsule | `DAC_BCK` → U17 pin 13 |
| GP19 / 25 | SW1 left capsule | `DAC_LRCK` → U17 pin 15 |
| GP27 / 32 | Unused | `VOLUME` ← R181 wiper through R182 1 kΩ, C95 100 nF |
| GP28 / 34 | Unused | `DAC_XSMT` → U17 pin 17 + U19 pin 13, R172 4.7 kΩ pull-down |

GP0/2 MIDI TX, GP1 MIDI RX, GP3 pad RGB, GP4/5 I2C0, GP10/11/13 CV SPI, GP12 gate, GP20 haptic OE, GP21 touch IRQ, GP22 power status and GP26 pedal ADC retain their original roles. No free application GPIO remains. See the full 26-GPIO table in the [hardware specification](first-edition.md#2-pico-2-pin-assignment). The old proposed GP27 BCK / GP28 LRCK / GP18 mute / GP19 detect are **not wired that way**.

## New controls, audio and lighting

| Physical part | Released signal path |
|---|---|
| SHIFT EC12D1524403 | A/B → GP14/GP15; C/E → GND; D → `BTN_CIRCLE_LED` → U16 pin 9 (P05), R169 2.2 kΩ to 3.3 V; mounting tabs 6/7 NC. Push is Shift input, not a sixth discrete illuminated button. |
| SCROLL SRBE110301 | Pin 1 → GP16, pin 4 → GP17; pin 3 → `BTN_WHEEL` → U16 pin 10 (P06), R149 10 kΩ to 3.3 V; pins 2/5/6 ground. Six bottom SMD lands, no drills. |
| R181 RK09K1110A0J | Pin 1 GND, pin 3 3V3_OUT, pin 2 → R182 → GP27/ADC1; C95 filters ADC input. Pins 4/5 NC mechanical. No push switch, no audio signal on the pot. |
| U16 TCA9555PWR | Pin 22 SCL ← GP7; 23 SDA ↔ GP6; 24 3V3_OUT; 12 GND; A0 pin 21 high, A1/2 pins 2/3 low; INT# pin 1 NC. Address `0x21`. Read register 0x00; Port 1 unused inputs. |
| SW1…SW5 | Five physical LED switches TPB01-140L50; Minus, Plus, Triangle, Diamond, Sentia. Their switch signals go to U16, not directly to Pico. |
| Shift RGB LED5 SK6805-EC15 | GP8 → U14 (74AHCT1G126GV) → R117 330 Ω → LED1 DIN → LED2 → LED3 → LED4 → `SHIFT_LED` → LED5 DIN; LED5 DOUT NC. 5 V LED supply. |
| J1 PJ-611E 6.35 mm TRS | Pin 3 `AUDIO_DTCT` → U16 pin 11 (P07), R183 10 kΩ to 3.3 V; pin 2 sleeve/GND, pin 4 R, pin 6 L; pin 5/7 NC. Validate detection polarity with a real plug. |

U16 input pins mapped directly to the released hardware:

| U16 bit / pin | Input | Net | Pull-up |
|---|---|---|---|
| P00 / 4 | SW2, the right key (Plus; net named Minus) | BTN_MINUS_LED | 3.3 V via button circuit |
| P01 / 5 | SW1, the left key (Minus; net named Plus) | BTN_PLUS_LED | 3.3 V via button circuit |
| P02 / 6 | SW3 Triangle | BTN_TRIANGLE_LED | 3.3 V via button circuit |
| P03 / 7 | SW4 Diamond | BTN_ROMBUS_LED | 3.3 V via button circuit |
| P04 / 8 | SW5 Sentia | BTN_SENTIA_LED | 3.3 V via button circuit |
| P05 / 9 | Shift push | BTN_CIRCLE_LED | 2.2 kΩ R169 |
| P06 / 10 | Wheel push | BTN_WHEEL | 10 kΩ R149 |
| P07 / 11 | Audio detect | AUDIO_DTCT | 10 kΩ R183 |

The original TCA9554 U12 at `0x20` still controls pad RGB muxes; it has not been replaced with a TCA9555. U16 is the **additional** expander. U16 Port 0 is all inputs; write configuration `0xFF` to `0x06` and `0x07`, read input `0x00`; do not use the TCA9554 configuration-register index for U16.

### Exact stereo path

```text
GP9  (Pico 12) → DAC_DIN  → U17 pin 14 (DIN)
GP18 (Pico 24) → DAC_BCK  → U17 pin 13 (BCK)
GP19 (Pico 25) → DAC_LRCK → U17 pin 15 (LRCK)
GP28 (Pico 34) → DAC_XSMT → U17 pin 17 (XSMT) + U19 pin 13 (EN)

LEFT:  U17.6 OUTL → R173 470Ω → node with C85 2.2nF to GND
       → R175 4.7k → L_DIV (R176 4.7k to GND)
       → C91 2.2µF → U19.2 INL+ → U19.16 OUTL → J1.6
       U19.1 INL− → C93 2.2µF → R180 2.49k → GND

RIGHT: U17.7 OUTR → R174 470Ω → node with C84 2.2nF to GND
       → R177 4.7k → R_DIV (R178 4.7k to GND)
       → C92 2.2µF → U19.3 INR+ → U19.5 OUTR → J1.4
       U19.4 INR− → C94 2.2µF → R179 2.49k → GND
```

- U17 PCM5102APWR (C107671): CPVDD pin 1 and AVDD pin 8 on `AUDIO_3V3`; DVDD pin 20 on Pico `3V3_OUT`; SCK pin 12 grounded (no wired MCLK), FMT pin 16, FLT pin 11 and DEMP pin 10 grounded. C73 across CAPP/CAPM pins 2/4, C74 at VNEG pin 5, C75 LDOO pin 18; charge-pump/analog/digital decoupling stays in the circuit. Ground pins 3/9/19.
- U18 TPS7A2033PDBVR (C2862740): IN pin 1 and EN pin 3 at +5 V; GND pin 2; OUT pin 5 supplies `AUDIO_3V3`; NC pin 4. This is not the supply for the headphone amp.
- U19 PAM8908JER (C33233): +5 V at PVDD pin 14 only; gain pins 6/7 high (+6 dB); EN pin 13 shared with DAC XSMT; C88 between CAP+ pin 11 and CAP− pin 9, C89 at HPVSS pin 8 and C90 at HPVDD pin 12. HPVSS and HPVDD are internally generated charge-pump rails, not external supplies. Grounds PGND 10, SGND 15 and exposed pad 17. Output is stereo, ground-referenced, not differential balanced mono. CAD left-out net is spelled `OUR_L`. See the [PAM8908 pin descriptions](https://www.diodes.com/datasheet/download/PAM8908.pdf).
- GP27 volume is separate from analog audio; digital gain before I2S. GP28 low at startup/reset mutes DAC and disables the amplifier simultaneously. Establish clocks and zero samples before enabling, ramp digital gain, and qualify pop/noise and headphone clipping on hardware. No independent enable or GP19 jack detection exists.

### Routed audio, USB and ADC signals (CAD measurements)

All widths below are 0.254 mm for the indicated audio nets. Layer names match the production four-layer Gerbers. Lengths are summed trace centerlines, not propagation/impedance measurements; the netlist file preserves the unrounded data per selected endpoint.

| Net | Top (mm) | Inner 2 (mm) | Bottom (mm) | Physical vias |
|---|---:|---:|---:|---:|
| DAC_BCK | 3.94 | 96.93 | 33.93 | 3 |
| DAC_LRCK | 12.18 | 80.71 | 41.09 | 3 |
| DAC_DIN | 0 | 46.80 | 76.92 | 2 |
| DAC_XSMT | 18.34 | 92.86 | 40.63 | 5 |
| OUR_L | 0 | 0 | 17.44 | 0 |
| OUT_R | 0 | 0 | 19.60 | 0 |
| VOLUME | 72.05 | 26.39 | 23.90 | 3 |

Nominal DAC output-to-filter walks: left 4.31 mm, right 2.76 mm. Amp-to-jack walks: left 17.44 mm, right 19.60 mm. U17 BCK and LRCK walks are about 134.67 and 133.69 mm; DIN 123.73 mm. G1 is primarily ground; all these I2S paths are routed without an open/short in the checked Gerber. This is layout evidence, **not** a guarantee of zero coupling or jitter. Measure first-unit I2S, sample rate, noise with haptics/LEDs active, audio load performance and startup/shutdown. Use 48 kHz I2S and a supported BCK/frame ratio; do not blindly use the old proposed 48fs or assume 230.4 MHz overclock is guaranteed.

## Existing subsystem signal paths (retained, checked in release)

| Subsystem | Physical circuit |
|---|---|
| USB data | USB2 A6/B6 → `TP3` → Pico TP3 (D+); A7/B7 → `TP2` → Pico TP2 (D−); D26 TPD2EUSB30DRTR ESD protection. R2/R3 5.1 kΩ CC pull-downs. Pico VBUS pin 40 NC. |
| USB power | USB2 A4B9/B4A9 → USB_VBUS_RAW → U6 TPS259470ARPWR pin 5; U6 pin 6 → USB_5V_SAFE → U1 pin 7 (IN1). |
| External power | DC barrel → EXT_DC_RAW → F3 3 A PTC → EXT_12V_SAFE (U8 SMBJ15A TVS) → U7 TPS563201DDCR + L2 → EXT_5V_SAFE → U1 pin 2 (IN2). |
| Source mux | U1 TPS2121RUXR output pins 1/8 → selected +5 V → Pico VSYS pin 39, LED supply, motor buck and audio rails. ST pin 9 → GP22, low when external selected. |
| Digital logic/Hall rail | Pico pin 36 3V3_OUT → logic, I2C pull-ups, U16 and DAC DVDD; L1 MPZ2012S601AT000 ferrite → HALL_3V3 (24 TMAG5273 supply pins). Pico RUN pin 30 pulled high with R167 10 kΩ. |
| Hall sensing | GP4 SDA/GP5 SCL (I2C0) → U3/U4/U5 TCA9548APWR (`0x70`/`0x71`/`0x72`) → HALLxx_SDA/SCL → U_HALLxx TMAG5273A1QDBVR pin 6 SDA/pin 1 SCL, pin 4 Hall 3.3 V, pins 2/3 GND, pin 5 NC. Sensor `0x35`; only one selected branch globally. |
| Touch | Pad electrode → pad R3 1 kΩ → flex pin 1 → FPCxx.1 → TOUCHxx → U_TOUCH1/U_TOUCH2 MPR121QR2 (`0x5A`/`0x5B`); both I2C0, IRQ pin 1 wired together to GP21. |
| Pad RGB | GP3 → U13 (74AHCT1G126GV) → R156 330 Ω → common input of MUX_LED_1…3 CD74HCT4051M96 pin 3. U12 TCA9554 on I2C1 `0x20` selects channels (P0/P1/P2) and one active-low bank (P3/P4/P5). Per-pad Lxx → FPCxx.3 → pad R1 150 Ω → LED1 DIN, R2 10 kΩ to ground; no serial chain between pads. |
| Motor supply | +5 V → U9 TPS563201DDCR → L3 → R160 0 Ω isolation link → MOTOR_V+ to all FPCxx.5. C50 470 µF bulk. |
| Haptics | GP6/GP7 I2C1 → U_HAPTIC1/U_HAPTIC2 PCA9685PW,118 `0x40`/`0x41` → HAPTIC_PWMxx → 100 Ω gate series, 100 kΩ pull-down → Q1…24 AO3400A low-side → FPCxx.6 MOTORxx−; D1…24 SS14 across each motor power path. GP20 → both pin 23 OE, R66 10 kΩ to 3.3 V (off while high-Z). |
| Function LEDs | PCA9685 `0x40` channels 0/1 → SW1/SW2; `0x41` channels 2/3/4 → SW3/SW4/SW5; active low. Old circle channel `0x41` ch5 NC. |
| MIDI IN | Rear 3.5 mm TRS MIDI_IN pins 3/6 → D25 MB6S bridge → R134 220 Ω and U11 H11L1M optocoupler pins 1/2 → U11 pin 5 → GP1 RX. Isolated input sleeve NC. |
| MIDI OUT | GP0 and GP2 → U15 74AHCT2G125DC,125 inputs 2/5 → outputs 3/6 → R137/R136 220 Ω → rear TRS MIDI_OUT pins 6/3. GP polarity determines MIDI TRS wiring polarity. |
| CV output | GP10 SCLK, GP11 SDIN, GP13 SYNC → U_CV_DAC DAC80502DRXR pins 6/8/7; pin 2 → R165 → U10 pin 3 → U10 pin 1 → R9 1 kΩ → J_PITCH_CV.3; pin 9 → R166 → U10 pin 5 → U10 pin 7 → R126 1 kΩ → J_PRESSURE_EXPR_CV.3. OPA2990 dual op amp, feedback 30 kΩ/10 kΩ, nominal gain 4 ×. External 12 V required. |
| Gate | GP12 GATE_PWM → Q_GATE1 gate → Q_GATE2 (R125 10 kΩ pull-up on interstage) → R124 1 kΩ → J_GATE.3. Active-high control; external 12 V required. |
| Pedal | J_PEDAL pin 6 biased from 3V3_OUT through R150 1 kΩ; pin 3 pulled up through R151 100 kΩ, through R152 1 kΩ to GP26/ADC0; C57 100 nF to GND. Pins 2/5 GND. Separate back jack; calibrate expression/sustain polarity. |

The five rear 3.5 mm interface jacks plus the pedal are PJ-342CB-TG-SMT (C2885048); the side stereo output is the distinct larger PJ-611E (C309282). See netlist for the other power-path resistors, clamps, pull-ups, decoupling, transistor pins and deliberate NCs, and BOM for exact supplier numbers/values. Do not route external 12 V or 5 V into Pico GPIOs.

## Pad routing (top view, row-major)

Every pad's mapping includes distinct Hall, touch, LED and haptic channel choices. Address/channel pairs are **not sequential**. Compare with the machine-readable board map when updating firmware. Hall sensor address behind each mux = `0x35`; FPCn has 1 touch, 2 GND, 3 RGB, 4 +5 V, 5 MOTOR_V+, 6 switched motor−, 7/8 grounded mounting tabs.

| Pad | Connector | Hall mux / channel | Touch / electrode | LED bank / channel | Haptic / channel |
|---|---|---|---|---|---|
| 01 | FPC1 | `0x70` / 4 | `0x5A` / 11 | 1 / 4 | `0x40` / 3 |
| 02 | FPC2 | `0x70` / 3 | `0x5A` / 10 | 1 / 2 | `0x40` / 4 |
| 03 | FPC3 | `0x71` / 4 | `0x5A` / 8 | 2 / 4 | `0x40` / 5 |
| 04 | FPC4 | `0x71` / 3 | `0x5B` / 3 | 2 / 2 | `0x41` / 0 |
| 05 | FPC5 | `0x72` / 4 | `0x5B` / 2 | 3 / 4 | `0x41` / 1 |
| 06 | FPC6 | `0x72` / 3 | `0x5B` / 1 | 3 / 2 | `0x41` / 6 |
| 07 | FPC7 | `0x70` / 5 | `0x5A` / 9 | 1 / 6 | `0x40` / 2 |
| 08 | FPC8 | `0x70` / 2 | `0x5A` / 6 | 1 / 1 | `0x40` / 15 |
| 09 | FPC9 | `0x71` / 5 | `0x5A` / 7 | 2 / 6 | `0x40` / 7 |
| 10 | FPC10 | `0x71` / 2 | `0x5B` / 5 | 2 / 1 | `0x41` / 15 |
| 11 | FPC11 | `0x72` / 5 | `0x5B` / 4 | 3 / 6 | `0x41` / 14 |
| 12 | FPC12 | `0x72` / 2 | `0x5B` / 0 | 3 / 1 | `0x41` / 7 |
| 13 | FPC13 | `0x70` / 6 | `0x5A` / 3 | 1 / 7 | `0x40` / 14 |
| 14 | FPC14 | `0x70` / 1 | `0x5A` / 4 | 1 / 0 | `0x40` / 13 |
| 15 | FPC15 | `0x71` / 6 | `0x5A` / 5 | 2 / 7 | `0x40` / 8 |
| 16 | FPC16 | `0x71` / 1 | `0x5B` / 6 | 2 / 0 | `0x41` / 13 |
| 17 | FPC17 | `0x72` / 6 | `0x5B` / 8 | 3 / 7 | `0x41` / 11 |
| 18 | FPC18 | `0x72` / 1 | `0x5B` / 10 | 3 / 0 | `0x41` / 9 |
| 19 | FPC19 | `0x70` / 7 | `0x5A` / 0 | 1 / 5 | `0x40` / 12 |
| 20 | FPC20 | `0x70` / 0 | `0x5A` / 1 | 1 / 3 | `0x40` / 11 |
| 21 | FPC21 | `0x71` / 7 | `0x5A` / 2 | 2 / 5 | `0x40` / 9 |
| 22 | FPC22 | `0x71` / 0 | `0x5B` / 7 | 2 / 3 | `0x41` / 12 |
| 23 | FPC23 | `0x72` / 7 | `0x5B` / 9 | 3 / 5 | `0x41` / 10 |
| 24 | FPC24 | `0x72` / 0 | `0x5B` / 11 | 3 / 3 | `0x41` / 8 |

### Daughterboard (PCB2 Rev A1)

The [complete pad netlist](first-edition-pad-netlist.json) contains all nine copper groups, 20 component-pin identifiers, both motor pads and the trace metrics from the release Gerber.

| Net in pad Gerber | Actual connections |
|---|---|
| TOUCH01 | Top touch electrode copper → R3 pin 1; R3 pin 2 returns through `$1N10` to FPC25 pin 1 |
| $1N4 (ground) | FPC25 pins 2/7/8, LED1 pin 4, C1 pin 2, R2 pin 2 |
| $1N8 (RGB source) | FPC25 pin 3 → R1 pin 2 |
| $1N7 (RGB DIN) | R1 pin 1 → LED1 pin 1 + R2 pin 1 (10 kΩ to GND) |
| $1N3 (+5 V) | FPC25 pin 4, LED1 pin 2, C1 pin 1 |
| MOTOR_V+ | FPC25 pin 5 → positive motor solder pad |
| MOTOR01- | FPC25 pin 6 → negative motor solder pad |
| NET_1 | LED1 pin 3 DOUT isolated, not connected to another pad |

The custom 6-contact flex is point-to-point between FPCxx and FPC25; it does not daisy-chain pads. Exact Gerber group names have been retained even though the same daughterboard is used on all 24 positions. PCB1/PCB2 ordering and layout checks do not validate mechanical travel, flex fatigue or motor current; test those using the completed assemblies.
