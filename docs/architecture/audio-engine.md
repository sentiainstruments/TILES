# TILES's own sound

The plan for the sound TILES makes itself, on the chip it already has
(RP2350 on the Pico 2). It runs in standalone mode only; controller mode
leaves core 1 off and USB without audio (`firmware/src/services/README.md`,
"Controller and standalone mode"). Built so far: the plumbing and a placeholder
test voice streamed as a USB audio input (Alpha 7,
`firmware/src/audio/README.md`). TILES v1 (First Edition) adds a stereo
DAC and one phones/line jack (`../hardware/audio-output.md`).

Agreed 2026-11-11. Cycle figures are **measured on unit 2** the same day
(the DSP stress test, below), not estimates.

## Budget

| | Today | Notes |
|---|---|---|
| CPU | core 1 only: 3,125 cycles per sample at 150 MHz / 48 kHz; voices are let in up to 90 % and the live guard holds 95 % (Guardrails) | core 0 scans the pads and stays as it is (its loop measured the same, 2.2 ms, during the test; flash reads from core 1 slow it, see Drum samples) |
| RAM | ~6 KB free of 512 KB (2026-12-24) | where it goes: `firmware/README.md`, "RAM" |
| Flash | ~258 KB free of 4 MB (2026-12-27) | drum sample slots 1,536 KB, the recorded piano 723, code 537, the built-in drum kit 510, saved data 256, imported wavetables 160, the factory sounds and tables 115 |

## Tracks

Four tracks plus drums play at once, each track one engine (its own
sound). A sequencer lane plays on its track; a mode played live takes
over a track and borrows its lane's voices.

| Track | Sequencer lane | Played on it (and takes the lane's voices) |
|---|---|---|
| 1 | lane 1 | nothing: the sequencer's own |
| 2 | lane 2 | melodic, Duet's melody, bass guitar (the MPE channels) |
| 3 | lane 3 | Prism, Duet's chord columns, the chord strip (channel 12) |
| 4 | lane 4 | the physics modes, bouncing notes, games (channel 11) |
| Drums | the drum lanes | drum mode and Volca mode: the sampler, 8 sample slots, 5 ringing at once |

How many synth voices sound at once is set by what they cost, not by a
count: see Guardrails. At most 6 on one track. A one-note sound still plays
a chord whole: a chord pad's (Prism, Duet), or a loop's notes that start
together.

## The master (2026-11-28)

Everything ends in `master.c`: glue compression (2:1, 6 dB soft knee,
10 ms attack, 200 ms release, threshold -15 dBFS; the detector's 90 Hz
high-pass keeps the kick from pumping the mix), +2 dB of makeup, a
gentle cubic saturation for colour (~0.3 % on a loud single sound, 1-3 %
on a full mix's peaks; no anti-aliasing average: that would take 2 dB at
10 kHz off the whole mix) and a 0.5 ms look-ahead limiter at -1 dBFS, the
usual true-peak margin: the output never passes it, and a plain clamp
behind it never engages. It replaced a soft clip that coloured
everything above -20 dBFS (~1 % at -6). Everything is 0.5 ms later.

The levels follow the usual practice for an instrument's output: the
dynamics stay open and a limiter is a safety net, not the sound
(2026-11-29, measured on the computer with the soak's four-track
arrangement, BS.1770 loudness). Busy four-track mixes leave at -11 to
-12.5 LUFS with peaks 10-11 dB over that, the compressor gluing by up to
1.3 dB and the limiter idle; spiky ones (chopped and zipping sounds)
leave near -16 LUFS, the limiter taking their transients (over 1 dB 3 %
of the time). A single sound keeps its dynamics: lower than -15 the
compressor squeezes a loud sound's pressure under the expression test's
+2.5 dB (`test/test_mpe.c`). Tried and dropped: -12 dB with +6 dB of
makeup, where the compressor never worked and the limiter did (-8 LUFS,
peaks 8 dB over, 0.3-0.9 dB down on average and up to 4.5). Unit 4 (`synth bench`,
`fx-master`): 87 cycles a sample, its state kept in registers across a
call, its peak and delay line handled a block at a time and its dB from a
fast log (within 0.015 dB); with the half-band (155) the effects and
master stay inside the 1,050 reserved (644 the most measured live before
them).

## Guardrails

Every engine and effect pushed as far as the core allows, and the sound
never breaks up.

1. **Reserved first: the effects and 5 drums.** Reverb, delay, chorus,
   the inserts and the master, plus 5 drum samples ringing, are kept
   1,050 cycles a sample (the shared effects measure ~415 since the
   plate and delay run at 24 kHz, plus ~120 a driven track; drum samples
   ~65 each; at most 644 live in a soak with four driven tracks). Voices never take it,
   so the effects stay at full quality. The sampler rings 5 at most
   (`TILES_AUDIO_DRUM_VOICES`). The reserve follows the live timing of
   the effects and the drums when they measure more: their recent most
   plus the rest of a pass, up at once, down 200 cycles a second. The rest
   (the master, USB, notes coming in) is what core 1's loop took beyond
   all that was timed (`tiles_audio_engine_pass()`), 200 cycles at least.
   It was once a fixed 200 and is really about 800 with four tracks
   played: a cello or a piano on all four, chords changing at once, went
   past the core's end while the guard read 90 % (FE-01, 2026-12-27: 50 to
   340 late blocks in 18 s; none since). A string sound's body is counted
   once a track (`s_body_cost`: 600 cycles bowed, then
   measured), not in its notes' cost. The drums are timed because a
   synthesized kit costs several times the sampled one. The overnight soak of 2026-11-29 measured the
   effects up to 1,279 with four driven tracks; voices filled the fixed
   reserve's room, core 1 peaked at 94 % and fell behind 8 times in
   2.5 hours (`audio.underruns`). The same arrangement for 2 hours with
   the reserve following (unit 4, 96dab8f): 0 underruns, a 82 % peak
   (p99 80 %), the effects up to 1,247; the cost is fewer voices
   (7.1 on average, from 8.1) and the guard ending more (113 an hour,
   from 63), most in pads and long tails (dust, gong, brass, whisper,
   halo, keys).
2. **Voices share the rest by cost.** Every voice counts its engine's
   cycles per sample, and all of them together stay under 90 % of core 1
   (1,762 cycles for voices at 150 MHz). Each track's cost starts from
   its engine's measured figure and then follows live timing: every
   block, core 1 times each track's voices. An engine people program
   needs no figure up front; it is measured as it plays.
3. **A wide unison note that doesn't fit starts thinner** (owner,
   2026-11-24): 5 copies, then 3, before anything is taken, so a chord
   stays whole, a little less thick in a busy moment. A voice's cost is
   its track's times its share, (3 + copies) / (3 + the sound's copies):
   the 3 a first guess at a voice's work besides its copies. The live
   timing divides by the shares, so thinned notes don't make a sound look
   cheaper than it is. `tiles_audio_engine_thinned_count()`.
4. **A note that doesn't fit takes room**, as many voices as it needs: a
   full track (6) gives from itself first, so a played note takes its
   lane's voice. Otherwise a releasing tail anywhere, this track's oldest
   sequencer note, the oldest sequencer note anywhere, then (for a played
   note) the oldest played note on the busiest track, never its lowest
   while others are held (a chord keeps its bass). A sequencer note
   never takes a played one; if it can't fit it is skipped and takes
   nothing. A heavy FM note may take two wavetable voices' room. A taken
   voice fades over 5 ms.
   **Nothing starts, stops or jumps in one sample** (2026-12-23): every
   voice of every engine comes in over 2 ms (up to 5 on low notes) and goes
   over 5; a note struck again starts in a fresh voice while the old one
   fades (slow and gliding sounds carry on in place); with every slot
   sounding, a note waits the few milliseconds a fade takes. Levels, mutes
   and effect amounts glide, and a track's effects and a string's body ring
   on after its last voice.
5. **The live guard holds 95 %.** The voices' load, smoothed over ~8
   16-frame blocks (2.7 ms, so a USB interrupt in one block isn't an
   overload), over it three blocks running ends the quietest voice over
   5 ms: the worst case is a shortened tail, never a click in a
   recording. A voice fading out is left out of the load (counted, the
   guard ended another while it faded: a 7-voice chord lost 6). The
   engine's cost follows, so fewer voices are let in after. A block a
   flash write paused is neither counted nor learned from. `audio.shed`
   and `audio.cost` in INFO show it working.
   **Core 0 helps** (2026-12-24), in its lowest interrupt (TIMER1's, raised
   by core 1): it starts each new note (its voices off until done) and
   renders voices of any engine: those fading out, and past 45 % of the
   budget others too, the dear ones first, up to 22 % of its time (33 %
   when nearly full). A job it hasn't taken core 1 does itself, so nothing
   waits and the sound is the same bit for bit (`test_help()`). It works on
   a 2 KB stack of its own, with the stack limit at its end. Core 1 starts
   one note a pass, and none while the cut ones' fades take over a fifth of
   the core or, with the core full (a pass over 92 % of its time), while
   any fades: a chord's cut notes go out together, then its own start, at
   most about 5 ms later (`fades_first()`).
   **A note's slow part is done when its sound is picked**
   (`synth_voice_prepare()`): the copies' tuning, levels and places, the
   LFO steps. The rest of a start runs from RAM.
6. **Unheard voices rest** (2026-12-26). Detail follows what can be heard:
   a resting voice's envelopes, pitch and phases go on, but nothing is
   rendered, so it costs about a fifth and comes back in place.
   - A second sound at no level (it waits for a lean or a tilt) rests
     until its level leaves zero. Nothing is lost, and the budget still
     holds its full cost, so a lean can't overload.
   - A tail let go rests once it is 40 dB under the mix, in its whole
     energy and in its slopes' (the highs) both. It fades out over 5 ms
     and comes back when the mix leaves it within 34 dB, or on a lean, if
     there is room. Grains and bubbles are measured 0.7 s first, the rest
     0.1 s. A held note never rests this way, nor a bowed string.

   Checked against the same engine with every voice rendered, by a model of
   hearing (masking by Bark band): nothing over hearing in the 96 sounds
   alone or in 24 arrangements of four tracks (playing, stopping at once,
   leaning). On TILES (FE-01, a line over ringing tails, both cores'
   voice work): 2,747 to 2,140 cycles a sample with gum, honey, anthem and
   silk, 3,087 to 2,040 with four layered sounds. Bowed strings gain
   nothing. What it saves shows on the second core first
   (`audio.load_pct` is the first one's). `audio.resting`.
7. **Saves never break the sound.** No erase while the clock runs or the
   sound rings; pages go out at least 8 ms apart, so at 90 % core 1
   refills its 3 ms of audio between them.
8. **A bad number can't stick.** Each track, and the mix, is checked every
   block: a NaN, an infinity or a runaway is silenced and what made it
   starts over (`audio.rescues`), before the master could hold it at full
   level (`test/test_rescue.c`).

Built in `firmware/src/audio/audio_engine.c` (with the test voice),
tested in `test/test_audio_engine.c`.

**What fits: measured on unit 2, 150 MHz**, voices dealt over the four
tracks, 5 stereo drum samples ringing, reverb + delay + chorus + master,
at 85 % (`cap_*` in the stress test; samples from RAM):

| Every voice | Voices at once | Each costs |
|---|---|---|
| FM, 6 operators | 7 | ~215 |
| Regular (analog, filter at control rate) | 8 | ~188 |
| Wavetable | 14 | ~105 |
| A third each of the three | 9 | ~169 |

What raises it, roughly a voice per ~105-215 cycles freed:

- **Chorus off:** ~230 cycles (+1-2). It stays optional per sound.
- **Faster FM** (fixed-point operators, envelopes at control rate):
  untested.
- **Clock:** 153.6 MHz (v1) gives voices 1,620 cycles (about FM 7,
  regular 8, wavetable 15, mixed 9); a qualified 200 MHz gives 2,442
  (about FM 11, regular 12, wavetable 23, mixed 14). Worked out from the
  cycle counts, not run.

## Engines

The engines, their sound direction and techniques, and what they measure:
`synth-engines.md`. The wavetable engine is built (2026-11-14), FM
(2026-11-16) and granular (2026-11-21). The web
player's sampled grand piano (hundreds of MB) doesn't fit; 17 notes of
one, looped, do (`firmware/src/audio/README.md`, "The recorded piano"). Sound names stay Sentia's own (no instrument or
product names).

## Measured cost

Cycles per output sample at 150 MHz, measured on unit 2 with the
instrument loop running on core 0, two runs within 2 % of each other (a
third run, adding six-operator FM and sample drums, repeated the earlier
scenes within 1 %).
High-quality float prototypes (`firmware/src/audio/dsp_bench.c`), run
from RAM.

**Voices** (per voice)

| Kernel | Cycles |
|---|---|
| Wavetable: 8 frames x 2048, morph by pressure, SVF low-pass | ~112 |
| Analog: 2 anti-aliased saws, zero-delay 4-pole ladder, 2 envelopes, LFO; filter worked out every sample | ~325 |
| The same analog voice, filter worked out every 8 samples (6 kHz control rate) | ~192 |
| The same analog voice run from flash instead of RAM | ~670 |
| FM: 4 operators in two stacks with feedback (not yet optimized) | ~190 |
| FM: 6 operators (DX7-style), one algorithm written out, envelopes every sample | ~267 |
| FM: 6 operators, any algorithm from a routing table, one operator over a 32-sample block at a time, envelopes per block | ~222 |
| Plucked string: Karplus-Strong with allpass tuning | ~69 |
| Granular: one grain (window, interpolated read) | ~75 |

**Drums** (per sounding hit): kick ~155 (~135 with its state in
registers), snare ~160, clap ~125; hat from six anti-aliased squares
~460, from filtered noise ~130. **Sample drums** (per sounding slot,
16-bit mono, tuned by linear interpolation): ~65 from RAM, ~113 read
straight from flash through the XIP cache, ~126 from flash uncached.

**Effects** (per 48 kHz sample): the prototypes, plate reverb run at
24 kHz ~400, ping-pong delay at 24 kHz ~160, chorus ~210, master (clip
and 24-bit output) ~100-130. The built effects (`synth-engines.md`,
"Effects"): plate at 48 kHz 473, delay 118 (at 24 kHz since 2026-11-23: 242 and 71), ensemble 103, overdrive 122
a driven track.

**Everything at once** (the real test; the parts overlap a little, so
this is less than their sum)

| Scene | Cycles | Core 1 |
|---|---|---|
| Drums (kick, snare, hat) + chorus + delay + reverb, no voices | ~1,380 | 44 % |
| Wavetable 8 + plucked 4 + drums + all effects | ~2,440 | **78 %** |
| Analog (filter every 8 samples) 8 + plucked 4 + drums (noise hat) + all effects | ~2,750 | **88 %** |
| FM 8 + plucked 4 + drums + all effects | ~3,090 | 99 % |
| Analog (filter every 8 samples) 12 + plucked 4 + the same | ~3,480 | 111 % |
| Analog (filter every sample) 8 + plucked 4 + the same | ~4,150 | 133 % |
| FM 6-op 12 + all effects, no drums (a 12-voice FM synth's load) | ~3,290 | 105 % |
| FM 6-op 8 + plucked 4 + drums (noise hat) + all effects | ~2,970 | 95 % |
| FM 6-op 8 + plucked 4 + all 8 sample drums from flash + all effects | ~3,520 | 113 % |
| Analog (filter every 8 samples) 8 + plucked 4 + all 8 sample drums from flash + all effects | ~3,340 | 107 % |

### What that means

- **12 voices across the tracks + drums + reverb + delay fits at
  150 MHz** (the scenes' 8 + 4) with wavetable and plucked sounds (78 %)
  and with the analog voice once its filter runs at control rate (88 %;
  ~80 % without the chorus).
- **FM** needs the same treatment (control-rate envelopes, state in
  registers) to come down to about 85 %.
- **Six-operator FM:** 12 voices with the effects need ~200 MHz (79 %);
  at 150 MHz it is 8 voices with drums at 95 %, about 6 inside the
  guard. Working block-wise saved only 17 %; fixed-point operators are
  the next thing to try (not measured).
- **Sample drums must not play straight from flash.** All 8 sounding
  cost ~900 cycles (29 % of the core), most of it waiting on flash,
  cached or not (8-byte cache lines, a new one every 4 samples), and the
  reads slow core 0: its loop went from 2,232 to ~2,380 us on average
  (max 2,789 to ~3,000-3,090 us) while 8 slots streamed in real time.
  The granular sounds' grains do read flash, 16 samples a cache line when
  packed (`synth-engines.md`, "Tape grains, measured").
- **12 + 4 analog voices don't fit at 150 MHz** (111 %); at ~200 MHz the
  same scene would be about 83 %.
- The effects bus is a quarter to a third of the core; the reverb is the
  biggest single item.

### Rules the test settled

1. **All audio code runs from RAM, never inlined into flash code.** From
   flash the analog voice is 2.1x slower; kernels the compiler had folded
   into flash-resident callers measured about 2x slower too
   (`__no_inline_not_in_flash_func`).
2. **Filter coefficients at control rate** (every 8 samples): -40 % on
   the analog voice.
3. **No per-sample divisions** (a division-free clip), and voice state
   in registers for the block (`restrict` buffers, locals): 5-20 %.
4. **Drums are samples** (the sampler), not synthesized: five ringing
   cost less than three synthesized hits did, a metallic hat alone ~460.
5. A grain cloud is 12-16 grains (~900-1,200 cycles), not 24.
7. **Samples stream from flash into RAM by DMA** (the XIP stream
   FIFO, in long sequential reads), and a slot at its own pitch plays
   without interpolation. Measure both with the soak before settling.

## Effects

One shared bus after the voices, with a send level per sound, and the drum
track's own (dry until set on TILES). Reverb, delay and chorus run once
however many tracks use them; only drive, crush and pump cost per track.

| Effect | RAM |
|---|---|
| Reverb: plate, run at 24 kHz (a tail needs no top octave) | ~73 KB (float lines) |
| Delay: stereo ping-pong, tempo-synced, feedback with tone; 2 s (a bar at 120 BPM) stored at 24 kHz, so repeats darken like tape | 192 KB |
| Chorus (optional) | ~8 KB |

About 270 KB of RAM in all: this is why the capture buffer leaves
release builds.

## Drum sampler

Drum mode is a sampler: every drum is a sample, played on the drum
track, 5 ringing at once. Everything TILES plays comes out in stereo;
a drum sample is stereo or mono (mono is panned per pad).

**8 slots**, one per kit sound, fixed size so any slot can be replaced
on its own: 192 KB each (three 64 KB erase blocks), 1.5 MB in all, at a
fixed place in flash below the saved data (`flash_map.h` gets the
region when the sampler lands). Stored as 16-bit at 48 kHz, so a sample
at its own pitch plays without resampling.

| A slot holds | Length cap |
|---|---|
| a stereo sample | 1 s |
| a mono sample | 2 s |

A longer sample is trimmed at the cap with a short fade; a long crash or
open hat fits best as mono. Typical one-shots: kick 0.6 s, snare and
clap 0.4 s, closed hat 0.15 s, open hat 0.8 s, rim 0.15 s, tom 0.6 s,
crash 2 s. The companion app converts what it loads (rate, depth,
length). Loading erases and writes flash, which pauses core 1, so it
only happens while nothing plays.

**Playing:** a pad's new hit restarts its own sample; a hit with 5
already ringing takes the oldest one's voice. Velocity sets the level
(squared, so soft hits are clearly softer). A slot's first 1 KB waits in
RAM, so a hit starts at once; the rest streams from flash into a 2 KB
ring per voice by DMA from the XIP stream FIFO, which reads in flash
idle cycles and leaves the cache to core 0 (read straight from flash
samples cost ~2x and slow core 0, see Measured cost). The flash-write
helper stops that DMA first. Next: per-slot level, tune (interpolation
only when tuned), pan, start, length and reverse, as playback settings
that never change the stored audio.

**An empty slot plays the built-in kit's drum** (2026-12-23): a drum & bass
kit of 8 (~510 KB), part of the application image and made by
`tools/drum_kit/`. A sample loaded into a slot takes that drum's place;
deleting it brings the drum back.

**Built (firmware side, 2026-11-12):** `firmware/src/audio/` (sampler,
sample_slot, sample_store, sample_stream), loading over the settings
link (`SAMPLE` in `shared/protocol/README.md`) and `tools/tiles_control.py
sample put|list|play|delete`. Tested on the computer, playback frame for
frame and a power cut at every step of a load; on unit 2, loads
(CRC-checked against flash), listing, slots kept through reflashing,
hits reaching core 1 and the stream with no underruns. Not yet heard:
the USB audio input stops on macOS (`firmware/src/audio/README.md`,
"Known issue").

**Data management, from what hardware samplers do:**

- **The computer converts, the instrument stores** (Elektron's Transfer,
  Korg's Librarian): rate, depth, channels and trimming happen before the
  load, so the device never resamples or runs out of time mid-load.
- **Store at the playback rate** (Digitakt: 48 kHz 16-bit): a hit at its
  own pitch is a copy, no interpolation.
- **Fixed slots, not a shared pool.** Volca Sample keeps 100 samples in
  one 4 MB pool and owners clear space before loading or hit "memory
  full"; a fixed slot can always be replaced, never fragments, and its
  cap is plain.
- **Playback settings change how a sample plays, not the sample**
  (Volca Sample's start, length, hi-cut, speed, reverse per part): the
  audio is written once, its settings anywhere.
- **Fail-safe writes** (NOR flash practice): the only copy of a slot is
  never half valid; the header is programmed last, after the CRC of what
  flash holds matches the sender's.
- **Don't waste the space:** silence trimmed at -60 dBFS, a stereo file
  with identical sides stored mono, dither when reducing to 16 bits.

**Cost, measured on unit 2:** 5 stereo samples ringing plus reverb,
delay, chorus and master take 1,074 cycles a sample (mono: 1,052;
5 synthesized drums: 1,210). A stereo voice costs the same as a mono one
(~65-70 cycles): one 32-bit read a frame.

Patches are small next to this: ~512 bytes a synth patch (128 = 64 KB),
~100 bytes a kit, kept with the saved data.

## The DSP stress test

`cmake -DTILES_DSP_BENCH=ON` builds it in (never in a release: it holds
180 KB of RAM); `tools/tiles_control.py bench` runs it on core 1 and
prints the cycles per sample of every kernel and scene, then core 0's
loop time while core 1 streams the 8 sample slots from flash in real
time (`BENCH SOAK`). Rerun it after any engine change and before
settling a voice count.

## Outputs and clocks

- **USB audio** (built): stereo 48 kHz / 24-bit input. On Rev A0 it
  follows the computer: each packet carries the frames the USB frames
  since the last one call for.
- **DAC on v1 (built, not yet run on a board):** GP9 data, GP18 BCK, GP19 LRCK, GP28
  shared mute and U16 P07 jack detect; see the [released audio circuit](../hardware/audio-output.md).
  PIO I2S fed by DMA (`firmware/src/audio/i2s_out.c`, the
  `-DTILES_BOARD=first_edition` build). The crystal becomes the audio
  clock: I2S paces core 1, and USB audio switches to true asynchronous
  packets (48 +- 1 frames by the ring level, TinyUSB's flow control), so
  the jack and the recording stay in step. Both get the same mix.
- **System clock: 230.4 MHz** (48 kHz x 4,800), the Rev A0 build's default
  and First Edition qualification target; **153.6 MHz** is another proposed
  clock, still above the rated 150 MHz. Use a supported I2S frame ratio;
  at 64fs the 230.4 MHz clock gives 75 sysclk periods per bit, not a
  symmetric integer half-period by itself. `i2s_out.pio` runs at divider
  5 and splits each bit's 15 PIO cycles 7 low (data changes) and 8 high
  (the DAC samples on the rising edge): ~152 and ~174 ns. Test the actual
  clock on the new board and retain a rated-clock fallback. The RP2350 is rated
  150 MHz; 230.4 was qualified on unit 2 with margin
  to 288 MHz (`synth-engines.md`, "Next"). DIN MIDI, the LED chains, I2C, SPI and the UART
  compute their dividers from `clock_get_hz()` and follow; timers run
  from the 1 MHz reference, USB and the ADC from their own PLL.
- **Volume** is digital, before the DAC. First Edition R181 is a no-click
  10 kΩ linear pot on GP27/ADC1, read smoothed in `services/controls.c`
  and cubed into the output gain; the output stays muted its first 20 ms
  and ramps to that gain. Rev A0 has no pot: the computer's controls page
  sets the same level (`INPUT POT`), applied to USB.

## Order of work

1. ~~Measure on a board~~: done 2026-11-11 (above).
2. Engine framework: an engine per track (the tracks and guardrails are
   built, with the test voice), the effects bus and per-sound sends,
   following the rules above.
3. Port the engines one at a time, wavetable first: built 2026-11-14
   (`synth-engines.md`, which has the next steps).
4. The drum sampler: built (firmware side and `sample put`). Left: per-slot
   playback settings, loading from the companion app, and hearing it once
   USB audio streams on macOS.
5. v1 bring-up: I2S, the clock change, mute and headphone detect.
