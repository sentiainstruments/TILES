# Audio output (TILES First Edition)

**Actual released hardware:** PCB1 V2, 2026-11-29. Supersedes the November 17 audio design proposal. Rev A0 has USB audio but no physical stereo audio DAC/phones jack; its DAC80502 is reserved for CV.

The [physical signal paths](first-edition-signal-paths.md#exact-stereo-path) show every pin and analog connection, including the actual left/right filter, divider and coupling components. The [First Edition specification](first-edition.md#6-stereo-audio-signal-path) contains the supply, gain, clocking, mute, load and qualification requirements. The [BOM](first-edition-bom.json) and [routed netlist](first-edition-netlist.json) are authoritative for parts and connections.

| Ref | Part / role | Actual implementation |
|---|---|---|
| U17 | PCM5102APWR (C107671) stereo DAC | DIN GP9, BCK GP18, LRCK GP19, XSMT GP28. CPVDD and AVDD dedicated AUDIO_3V3; DVDD Pico 3V3_OUT. SCK/FMT/FLT/DEMP ground. |
| U18 | TPS7A2033PDBVR (C2862740) | Dedicated 3.3 V DAC analog LDO from +5 V |
| U19 | PAM8908JER (C33233) | PVDD +5 V; internal charge-pump rails HPVDD/HPVSS decoupled; gain +6 dB from G0/G1 high, EN GP28. Not the earlier proposed TPA6132A2. |
| J1 | PJ-611E (C309282) | One 6.35 mm stereo phones/line jack, switched contact → U16 TCA9555 P07 with 10 kΩ pull-up. |
| R181 | RK09K1110A0J (C209767) | 10 kΩ linear, no switch, ADC1 GP27 through R182 and C95. Digital gain, not analog audio attenuation by pot. |

The PCM5102A generates its own system clock from the bit clock. PIO I2S uses GP18/GP19 as adjacent clock pins and GP9 for data. Start with 48 kHz and 64 BCK cycles per frame; verify actual I2S timing, load and audio quality. Earlier clock/overclock targets in architecture notes are firmware proposals/configurations, not hardware specifications. A 230.4 MHz system clock yields 75 sysclk periods per BCK period at 64fs, not equal half-periods by default. Do not assume another BCK ratio is supported just because its system-clock divider is exact. Keep a rated-clock fallback and qualify any overclock.

GP28 low disables the headphone amplifier and mutes the DAC together; R172 4.7 kΩ holds it low at reset. Establish zero audio samples and stable clocks before raising it, then ramp gain; ramp down before disabling. Test actual jack detection sense, pop suppression, maximum safe headphone gain, line-level compatibility, simultaneous haptic/RGB loads and power-source switching. The nominal divider/amp gain calculation is not a guarantee of loaded swing or noise. USB audio is still a separate digital path.
