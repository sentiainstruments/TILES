# First Edition audio tests

What to measure on a First Edition board's stereo out and sound, with a
Mac, an audio interface and the settings interface (`tools/`). Each test
says how, what passes, and whether it runs unattended or needs hands.
Results per unit go at the end, dated.

## Setup

- The board on USB (settings interface + its USB audio input), in
  standalone mode, plus the 12 V supply when a test says so.
- The jack into an interface input. A mono (TS) cable shorts the right
  channel: fine for a short measurement of the left, not for stereo or
  long runs. A stereo (TRS) cable into a stereo input for everything else.
- Recording: `ffmpeg -f avfoundation` drops whole 512-frame buffers
  (clicks every few hundred ms at the buffer grid); analyse within 512-frame
  blocks aligned to the file, or treat clicks on that grid as the Mac's.
- Levels: the USB copy is the mix before the volume knob (exact digital);
  the jack is after the knob's gain and the analog chain. The knob can't be
  set from the computer on this board (the ADC is re-read every pass).

## Unattended (the computer drives the board)

| # | Test | How | Passes when |
|---|---|---|---|
| U1 | Pins and clocks | `PROBE` `dac.pins` while a note plays | LRCK ~192 edges / 2 ms, BCK and DIN moving, XSMT 1/1 |
| U2 | Clock accuracy | a held sine on the jack, its frequency against the interface's clock | within 100 ppm |
| U3 | Frequency response | sine notes C1-C8, jack level against the USB copy's | flat +-1 dB 30 Hz-16 kHz |
| U4 | Distortion | a ~1 kHz sine, jack THD+N against the USB copy's | under 0.1 % (-60 dB) |
| U5 | Noise floor | amp off (idle); amp on with 1 LSB (the second after a note) | amp on within a few dB of amp off |
| U6 | LED whine | `TEST LEDS` 1 / 25 / 50 / 75 / 100 % and normal, amp on, tones and level | no tone over the amp-on floor |
| U7 | Motor noise | `TEST MOTORS 24 100`, amp on | no change |
| U8 | Amp ticks | ten notes each after the amp sleeps: tick at on and off | none at on; off tick logged |
| U9 | Clicks in playing | the preset cycle on the jack: jumps off the 512 grid | none |
| U10 | Levels | each sound's phrase loudness on the USB copy | within +-6 dB of the median, outliers listed |
| U11 | Limiter | loud chords + drums: USB copy peaks | never over -1 dBFS |
| U12 | Drums | hits every 100 ms for 30 s | `audio.drum_underruns` 0 |
| U13 | Soak | the cycle, heavy chords and drums for an hour, `INFO` every 10 s | no underrun, fault or MIDI drop; temperature steady |

## Needs hands

| # | Test | How |
|---|---|---|
| H1 | Stereo | TRS cable: left/right each alone, crosstalk, right channel level |
| H2 | Knob | taper (levels at 0, 25, 50, 75, 100 %) and the top's clean ceiling into 16, 32 and 250 ohm headphones (grit at full volume on loud sounds) |
| H3 | Jack | plug and unplug with sound and silence: pops; jack sense reads |
| H4 | Power | the same noise tests on USB only, 12 V only, both; then the amp-supply rework (ferrite + 47-100 uF at U19 pin 14) before/after |
| H5 | Pads | (pads connected) touch wakes the amp before the note; strike to sound time |
| H6 | By ear | every sound at moderate and full volume: noise, aliasing, crackle, harshness (name the sound from the cycle's log) |

## Results

### TILES-FE-01, 2026-12-16

On USB and the 12 V supply, standalone; jack into a Scarlett 2i2 input 2
by a mono cable; knob at 394 (the level referred to the DAC by a tone
of known level on the USB copy). "Below max": under TILES' loudest
output, a full-scale sine at full knob (-3 dBFS at the DAC).

| # | Result |
|---|---|
| U1 | Pass: LRCK 192 edges / 2 ms (48 kHz), BCK and DIN moving, XSMT 1/1 with sound, 0/0 a second after. |
| U2 | Not measured: the recordings' dropped buffers break long fits; 48 kHz within 0.5 % by U1. |
| U3 | Pass: jack against the USB copy flat within +-0.3 dB, 33 Hz-4.2 kHz. |
| U4 | **Fail, to repeat on a TRS cable**: harmonics at the jack -33 to -40 dB (1-2 %) at 130 Hz-1 kHz, against -61 to -70 on the USB copy. Suspect: the mono cable shorts the right channel, so the amp drives a short. |
| U5 | Pass: amp off -96 dBFS, amp on in silence -97 dBFS (20 Hz-20 kHz, both at the interface's floor and its 200 Hz hum): 93-94 dB below max. |
| U6 | **Whine**: pad LEDs at 1-50 % white add tones at 935-946 Hz, the noise -87 to -89 dBFS (84-86 dB below max) on the 12 V supply; 75-100 % white (no dimming) back at the floor. The normal look dims, so it whines. |
| U7 | Pass: 12 motor channels at 100 % (24 asked, the power mode's cap) change nothing. |
| U8 | No tick at turn-on. At turn-off one tick every time, -64 to -66 dBFS peak (about 62 dB below max). |
| U9 | Pass: no clicks in a full cycle of the 64 sounds (the few spikes found are notes' attacks and releases). |
| U10 | Phrase loudness on the USB copy, median -25.8 dBFS RMS; outside +-6 dB: acid -8.3, jelly -6.7, fog -6.1, brass +6.6, silk +6.7, gum +8.0. |
| U11 | Pass: the USB copy's highest peak -1.49 dBFS over the cycle; the limiter worked only under four heavy tracks with drums. |
| U12, U13 | Pass, one hour (sounds changing under phrases; four heavy tracks' chords at full pressure with a drum hit every 100 ms; silences): no underrun on the jack, USB or drums, no MIDI drop, no fault, no voice shed; load at most 79 %, 25-27 °C, core 0's longest loop 7.3 ms. **Gain staging**: under the heavy tracks with drums the mix passed full scale before the master 155,407 times (the limiter held it at -1 dBFS). |

Also measured: four heavy tracks' chords at full pressure, 80-84 % load
with the 32-frame output buffer, the Mac recording too: no underrun.

### Engines on the computer, 2026-12-17

Each engine alone (no filter, modulation or effects), notes C3-C8, energy
off the note's harmonics (aliasing rises with the note), DC, first
samples:

| Engine | Result |
|---|---|
| Wavetable, one copy | -68 to -91 dB at every note, every bank tried. |
| Wavetable, unison | Was -43 to -77 dB (linear reads of the short copies: worst at C7-C8, the hard bank's -43); now -67 to -87 with the quadratic read on every copy (`synth-engines.md`). |
| Drive and fold | Clean to C7; drive 4 aliases at C8 (-33 dB), drive 1.5 -57. |
| FM | Onsets rise from zero (no click). Mallet aliases at C7-C8 (-21, -17 dB): sidebands past Nyquist, as FM does unoversampled. The others' off-harmonic energy is their tuning (bells). |
| Grain | Clouds as designed; the short copies are still read linearly (cost: eight grains a note). |
| Bowed | **DC**: the bow's push carried up to 27 % of a bar's level (vibes, glasses), 5 % of a string's: a 10 Hz high-pass on bowed tracks now holds it under 1 %. |
