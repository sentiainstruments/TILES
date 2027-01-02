# audio/

TILES's own sound, streamed to the computer over the same USB-C cable as
MIDI: a stereo 48 kHz / 24-bit USB audio input (UAC2, class compliant on
macOS, Windows 10+, Linux and iPadOS) that a DAW records like any
interface input. The First Edition is an output too: the computer's
sound at its jack ("TILES as a sound card"). A sound is the **wavetable**, **FM**, **granular** or
**bowed engine** (a sound per track, the factory sounds in the 144 preset slots, 100 of them filled); how they are
built and what they measure:
`../../../docs/architecture/synth-engines.md`.

| File | What it is |
|---|---|
| `audio_engine.c/.h` | The four tracks, a sound (patch) each, with the guardrails: voices admitted by measured cost, at most 6 a track, the stealing order and the live load guard (`../../../docs/architecture/audio-engine.md`, "Guardrails"); MPE, mono/legato note stacks, the stereo mix. Plain C, no Pico code, tested on the computer (`test/test_audio_engine.c`). The live track (the Deck's selected one: melodic, Duet, bass guitar and Prism play it), each track's level and the drums' (the Deck's shift + wheel, ramped over a block) and the metronome's click, after the effects. |
| `master.c/.h` | The master, last on everything: glue compression (2:1, soft knee, threshold -15 dBFS: under a full mix, over a single sound's pressure range; a detector that doesn't hear the lowest bass), +2 dB of makeup, a gentle cubic saturation for colour, and a 0.5 ms look-ahead limiter at -1 dBFS the output never passes (levels: `docs/architecture/audio-engine.md`, "The master"). Tested on the computer (`test/test_master.c`: +2.00 dB and 0.0029 % THD+N at -30 dBFS, +12 dBFS bursts held at the ceiling, 50 Hz compressed 0.5 dB where 1 kHz is 3.0, 0.5 ms late). |
| `synth_voice.c/.h` | The wavetable voice: up to 7 unison copies, a second wavetable (oscillator B) mixed in, drive/fold, a sub an octave down and white noise (not driven), SVF or ladder, two envelopes, two LFOs, glide. Tested on the computer (`test/test_synth.c`). |
| `presets.c/.h`, `factory_presets.c` | The 144 preset slots: a slot written from the computer holds its record (below) in flash, one never written plays its factory sound (`factory_presets.c`, const, in flash: eight groups one after another, then page 5's pianos, each sound's group in `patch.tag`, its colour and preview note `tiles_tag_*()`; the 16 sets `g_factory_sets`; TILES's own layers `g_factory_layers`). 8 records a `kv_store` group (two sectors, power-cut safe), 18 groups (`storage/flash_map.h`). A track plays a RAM copy (`tiles_sound_t`): core 0 copies the preset into the track's free one, core 1 switches. Tested on the computer (`test/test_presets.c`). |
| `fm_bank.c/.h` | The DX7 bank in flash: a 32-voice sysex streamed in by `SYNTH BANK PUT`, checked (header, DX7 checksum, CRC-32), voices first and the header last; names and unpacked voices for `SYNTH BANK` / `SYNTH VOICE`. Core 0; tested on the computer (`test/test_fm_bank.c`). |
| `fm_voice.c/.h`, `fm_patches.c` | The FM voice: six operators playing DX7 voice data (32 algorithms, envelopes, scaling, LFO, pitch envelope), pressure and slide brightening the modulators; DX7 bank and voice unpacking; the factory FM voices. Tested on the computer (`test/test_fm.c`). |
| `grain_voice.c/.h`, `grain_patches.c` | The granular voice: up to 8 grains a note from a wavetable bank (a frame a grain, band-limited) or a recording (`grain_tape.c`), each its own pitch, place and side; pressure and slide move size, density, spray and place; the factory sounds' grain settings. Tested on the computer (`test/test_grain.c`). |
| `bowed_string.c/.h` | A string as two waves travelling between the bow, the bridge and the finger, every harmonic there, the bow's friction solved each sample; and the body's dense net, eight short lines fed back on each other. Their memory is one of the wavetable slots (`audio_engine.c`, `BANK_STRINGS`; `test/test_strings.c`). |
| `piano_voice.c/.h`, `piano_set.S`, `piano_set.bin` | The recorded piano (engine 5; below, "The recorded piano"): decoded from flash as it plays. Tested on the computer (`test/test_piano.c`); made by `tools/piano`. |
| `bowed_voice.c/.h`, `bowed_patches.c` | The string voice: a string (`bowed_string.c`), a bar or glass as up to 22 decaying modes, played by a bow that sticks and slips (a friction law each sample); a string's weight is a place inside its window of one slip a period, so it always bows cleanly; pressure is the bow's speed, weight and place nearer the bridge, slide its weight and place, both sharpen its edge; velocity sets how fast it starts, weight before speed; a held note wanders a little and grows the sound's vibrato; let go and it rings out. The body (eight resonances after a violin's measured modes and the dense net above them, all through the bridge's low-pass) is the track's, run once on all its notes (`tiles_bowed_body_render()`, from `audio_engine.c`). The factory sounds' strings and bows. Tested on the computer (`test/test_bowed.c`). |
| `bubble_voice.c/.h`, `bubble_patches.c` | The bubble voice (engine 4): up to 6 bubbles a note, each a sine rising in pitch as it decays (after van den Doel 2005), or a glass one that rises onto its note and rings there; the strike sets the first ones and a hard one splashes, pressure the stream, tilt and morph their size and a glide up to a fifth; strays land on octaves and fifths. A sound's stream may climb the held notes or the key, and come in time (`tiles_bubble_world_t`: the song's place, the key, the track's held notes, filled each block by `audio_engine.c`). The nine factory kinds. Tested on the computer (`test/test_signature.c`). |
| `feel.h` | How a sound is felt: its three settings (strike, follow, edge), the energy a voice or a drum leaves for the motors (read by core 0, `tiles_audio_engine_feel()`); the motors' side is `../services/feel_core.h`. |
| `synth_dsp.h` | The building blocks: filters, envelope, LFO, shapers, fast maths. |
| `grain_tape.c/.h` | The recordings granular sounds play: the sample slots, read straight from flash. Plain 16-bit, or long ones (6.5 s) packed at 4 bits a sample in blocks of 128 a grain can start at (`../../../tools/grain`), decoded two samples at a time. Tested on the computer (`test/test_grain_tape.c`). |
| `fx.c/.h` | The effects (`../../../docs/architecture/synth-engines.md`, "Effects"): per track overdrive (anti-aliased), bit-crush and the sidechain pump; shared plate reverb, ping-pong delay, ensemble, clear chorus and the in-key strings (14 resonators on the scale's notes, `tiles_fx_set_scale()`) fed by sends. Plain C, tested on the computer (`test/test_fx.c`). |
| `fx_memory.c/.h` | The effects' 91 KB (the plate and the delay at 24 kHz), lent to the pad capture (`diagnostics/capture.c`): core 1 lets go between two blocks and the effects go quiet until `CAPTURE RELEASE`. |
| `wavetable.c/.h`, `wavetable_banks.c` | Band-limited (mip-mapped) wavetables built from spectra, whole or a step at a time; the library of fourteen banks (four in RAM at once, `audio_engine.c` builds the others when a sound wants one: `docs/architecture/synth-engines.md`, "Wavetable library"). |
| `audio_hot.h` | `TILES_AUDIO_HOT()`: audio code in RAM on the board (and `TILES_AUDIO_COLD`: rare code of a RAM-placed file left in flash). Everything core 1 touches per block is in RAM, data too (patches are not `const`): a flash read from core 1 stalls behind core 0's code fetches, which doubled the voices' cost. |
| `drum_synth.c/.h`, `drum_kits.h` | The drum machine, the drum track's kits beside the sampler: six kits of eight drums synthesized on core 1, no samples, a pad each in the sampler's slot order. One drum voice plays them all from a row of settings (`drum_kits.h`): two sines held then swept down, noise and metal squares through a filter with a hold, bursts or a tail, in the middle and to the sides, with a slower, wider room of the same noise, a click, then drive, a second filter and a coarse sample's grain; a part a drum doesn't use costs nothing. The first kit is kick, snare, hat, clap, tom, rim, cymbal, zap; the others kick, snare, closed hat, clap, open hat, rim or bell, cymbal, low drum, the closed hat ending the open one. A hit restarts its drum without a step. A drum's tune scales its frequencies (the first filter's too) and its decay its times, from the next hit (`tiles_drum_synth_shape()`, from `services/drum_kit.c`). `usb_audio.c` sends each drum's hits to it or to the sampler (`tiles_usb_audio_set_drum_source()`: one kit for all, or the mix's own for each); both render into the drums' mix, or, a drum with effects of its own (`tiles_audio_engine_set_drum_fx()`), into a path beside it: its own drive, crush and sends, the rest from the kit's. Levels: `tools/drum_kit/levels.py`. Plain C, tested on the computer (`test/test_drum_synth.c`). |
| `sampler.c/.h` | The drum sampler's 5 voices on core 1: a slot's first 1 KB waits in RAM so a hit starts at once, the rest streams into a 2 KB ring per voice; a drum hit again while it rings fades out under the new hit (3 ms: cut shorter, a low drum clicks), a sixth takes the oldest. A slot's tune is its playback rate (0.5-2, between two frames) and its decay a fade that ends it sooner (`tiles_sampler_shape()`); an untouched slot plays its frames exactly, as before. An octave up streams twice as fast: watch `audio.drum_underruns` on the board. Plain C, tested on the computer (`test/test_sampler.c`). |
| `sample_slot.c/.h` | One slot's format in flash: a 256-byte header (written last), then 48 kHz audio: 16-bit, mono up to 2 s or stereo up to 1 s; or long, up to 6.5 s packed, for the granular sounds. |
| `slot_store.c/.h` | Slots in a flash region, each a header page then its data: loading (page by page, each sector erased as the data reaches it, CRC checked against flash before the header goes on), deleting and finding them. One store each for the drum samples and the imported wavetables. Plain C over flash ops, power-cut tested on the computer. |
| `sample_store.c/.h` | The drum samples' store (a `slot_store`): the 8 slots, each change handed to the sampler and the granular sounds. An empty slot, or a long one, plays the built-in kit's drum (`tiles_sample_store_set_factory()`). |
| `factory_kit.bin/.h/.S` | The built-in drum & bass kit: 8 drums, 16-bit 48 kHz, ~510 KB in the application image, streamed like the slots. Generated by `tools/drum_kit/make_kit.py`; don't edit by hand. |
| `wt_store.c/.h` | Imported wavetables (`WAVETABLE PUT`): 8 slots of 8 single cycles, 1024 samples each, 16-bit mono (16 KB), 20 KB each in flash below the drum slots. They play as banks 16-23 (`TILES_WT_USER_FIRST`; 11-15 kept for factory banks): `wavetable_banks.c` reads a frame through the store's hook and analyses it like a drawn one, so they build and play exactly like the factory banks, in the wavetable and granular engines. An empty one plays the classic bank; one imported over or deleted is rebuilt or let go (`audio_engine.c`). Read back for the app's pictures (`WAVETABLE GET`). Tested in `test/test_wt_store.c`. |
| `sample_stream.c/.h` | The board side: the drum and wavetable slots' flash ops, and streaming by DMA from the XIP stream FIFO (flash idle cycles, no cache pollution), stopped around every flash write. |
| `audio_ring.h` | The lock-free single-producer/single-consumer ring the two cores talk through. |
| `host_audio.c/.h` | The computer's sound on its way to the jack: when to take a block from USB's buffer, and its sum with TILES's own. Tested on the computer (`test/test_host_audio.c`). |
| `usb_audio.c/.h` | Starts core 1, feeds it TILES's MIDI, and answers TinyUSB's audio callbacks. The volume knob's curve is here: the turn to the 5/3, evenly louder all the way round (half way -10 dB, a tenth -33 dB). The descriptor is in `midi/usb_descriptors.c`, the TinyUSB options in `midi/tusb_config.h`. |
| `i2s_out.c/.h`, `i2s_out.pio` | The First Edition's stereo out: PIO I2S to the PCM5102A (GP9/18/19), a ring of 8 blocks of 16 frames (0.33 ms each) that one DMA channel goes round for good and core 1 keeps filled ahead (`out_queue.h`, tested): 2.3-2.7 ms of output latency, and a block that takes longer than it lasts (chords, bass and drums on one step) isn't heard. `audio.out_underruns` counts blocks reached before they were filled, each a pop; `audio.out_slow` those that took longer than they last, then, since last asked, the longest, the longest between two (USB, notes starting) and the fewest ready ahead. `audio.out_stalls` counts times the DAC's clock stood still. Measured on TILES-FE-01 (2026-12-24), bass, chords and drums looping under drone and silk chords leaned on, slid and bent: none late, 0.45 ms the longest, 1 or more always ready. Test with a moving hand: still chords hid up to 158 late blocks in 8 s. A flash write, which pauses core 1, leaves it looping on silence. The volume knob's gain is ramped per block. It owns its pins: it starts (core 1) before board init, which leaves them alone. GP28 turns the DAC and amp on with a pad's touch (before its note, `main.c`) or a note, hit or click, the sound waiting 3 ms on zeros (the amp starts in 0.4 ms, the DAC unmutes over ~104 samples), and off after a second of exact zeros with nothing sounding, every tail done: off, the supply's LED noise doesn't reach the jack. While on, each sample carries 1 LSB of 24 (-138 dB): all zeros, the PCM5102A mutes itself with a click and can't be told not to. The amp's own turn-off still ticks faintly (one pin for both: they can't be sequenced). Not on Rev A0. |
| `dsp_bench.c/.h` | The DSP stress test: high-quality prototypes of every planned engine, drum and effect, timed on core 1. Only in `-DTILES_DSP_BENCH=ON` builds (`tools/tiles_control.py bench`); results in `../../../docs/architecture/audio-engine.md`. |

## Preset record

508 bytes, version 2 (2026-12-21: the engine's block at 188, then the
group, layer, resonator send, balance, lean and tilt at 352 and 8 routes at
360; `docs/architecture/synth-engines.md`, "The signature"); from
2026-12-25 bytes 392-401 hold A's form, looseness and the chorus's kind (0,
as in older records: off); from 2026-12-26 a bubble sound's block holds 15
more floats after its first 12 (0, as in older records: a plain bubble,
coming freely); from 2026-12-29 bytes 402-423 hold routes 9-16, one after
another in 22 bits each, low bits first: source (4 bits), destination (4),
the amount in steps of 4 thousandths (14, signed); 0, as in older records:
none. Older firmware plays the first 8. From 2027-01-01 bytes 355, 359 and
427 hold the feel: strike, follow and edge, 1 + 200ths each; 0, as in older
records: as the sound's kind is felt. Version 1 records still load. The layout is the contract
with the companion app, in `../../../shared/protocol/README.md` ("Presets",
version 2 still to go in its own pull request). `presets.c` holds
each float's range (out of range: clamped) and refuses a record whose
marker, version, name, enums or floats aren't valid. Commands: PRESET
LIST / GET / PUT / CLEAR (`tools/tiles_control.py preset`); writes only
while TILES is quiet.

## How it runs

- **Core 1 makes the sound.** Core 0 keeps the instrument loop as it was;
  core 1 (idle until now) runs the engine. It keeps 3 ms of audio
  rendered ahead in a ring and sleeps in between.
- **The engine hears what TILES plays.** `midi_out.c` copies every
  channel message it sends into a queue for core 1, except drum hits
  (sent between `tiles_midi_out_drums_begin/end`, any channel in Volca
  mode). The channel says the track (`tiles_audio_engine_track()`). The
  same messages go to USB MIDI and DIN, so recording MIDI and audio
  together lines up.
- **Drums are the sampler.** Drum mode (`services/drum_seq.c`) sends each
  hit of its first bank's 8 drums to `tiles_usb_audio_drum_hit()`, a
  queue of its own to core 1. Slots are loaded over the settings link
  (`SAMPLE BEGIN`, `shared/protocol/README.md`; `tools/tiles_control.py
  sample put`); an empty one plays the built-in kit's drum. The engine mixes the drums in stereo next to the voices.
- **USB runs on core 1.** TinyUSB re-arms the isochronous endpoint only
  inside `tud_task()`, and the 1 ms frame won't wait for core 0's ~2 ms
  pass. So in standalone mode core 1 starts USB (the RP2350 driver wants
  its interrupt and `tud_task()` on one core) and runs `tud_task()` every
  ~0.2 ms, between render blocks too. TinyUSB's pico OS layer
  (`CFG_TUSB_OS OPT_OS_PICO`) locks its queue and the class FIFOs, so
  core 0 still writes MIDI and talks on the settings interface; its own
  calls go through `tiles_usb_task()`, which does nothing then, and the
  console is a small stdio driver without pico_stdio_usb's `tud_task()`.
- **Every packet is 48 frames.** A frame with no packet loses its audio
  (`audio.late_frames`); packets of 96 to make one up stopped macOS.
- **Core 1's USB path runs from RAM.** TinyUSB, its RP2350 driver, this
  folder's USB and note-handling code and the float maths are kept out of
  flash (`src/link/default_text_excludes.incl`). From flash they waited
  behind core 0's fetches through the shared 16 KB XIP cache: a
  `tud_task()` took up to 0.34 ms, packets missed their frame and macOS
  restarted the stream (a second of silence at a time). In RAM:
  `tud_task()` at most ~30 us, `audio.usb_gap_us` ~0.2 ms, no late frame
  through a recorded tour of every sound. Core 1 waits between passes
  without `sleep_us()` (its alarm is core 0's interrupt).
- **Flash writes pause core 1.** XIP is off while flash is erased or
  programmed, so no core may run from flash. Every write goes through
  `tiles_flash_write_begin()/end()` (`storage/storage_flash.h`), which
  locks core 1 out (`multicore_lockout`) and masks interrupts; the USB
  stream stops for that time too (an erase is tens of ms), and the
  stereo out plays silence: heard as a pop. So every save waits until this
  sound is silent (`tiles_usb_audio_is_quiet()`: no voice, and no tail
  over about -86 dB for 50 ms), and an erase until the clock has stopped
  too: the autosaves, settings and pattern bank. With the sound made
  elsewhere (controller mode) they still save as the clock runs, one
  256-byte page at a time, at least 8 ms apart (under a millisecond each).
  Custom scales from the companion app still save at once.
- **Latency** added by TILES: the 3 ms ring plus one packet, about 4 ms,
  on top of the host's own input buffer.

## The recorded piano

`piano_voice.c` plays 17 notes of a grand, each struck loud and medium,
out of flash (`piano_set.bin`, 723 KB; how it is made: `tools/piano`). No
RAM but the voice's own.

- **A note** takes the nearest key's recording, two semitones away at most.
  Over the patch's `wave` (velocity 0.63) it is the loud one, under it the
  medium one, and a two-pole filter closes on either as the strike gets
  softer: measured on the piano, a medium strike is a loud one closed to
  1.8 kHz, a soft one a medium one closed to 800 Hz.
- **Its start is as recorded,** then a loop in which nothing fades; the
  voice fades it as that recording did, a share quickly and the rest slowly,
  its top closing on the way. The loop repeats to the bit.
- **3 bits a sample:** blocks of 32, each with a scale and one of the
  recording's 8 predictors, decoded as the note reaches them.
- **The hand:** pressure holds the note up (the fade nearly stops), lifts
  it and gives it more room; the tilt away opens its top; bend moves the
  pitch. Let go, a damper stops it, slower for a low string; none from E6
  up, as in a piano.
- **Cost:** 149 cycles a note on FE-01 (2026-12-27; felt 345, tines 315,
  reeds 252). Four piano tracks and the drums, played hard: 73 % load,
  nothing late.

## TILES as a sound card

The First Edition is a stereo 48 kHz / 24-bit output on the computer as
well, "SENTIA TILES n" like its input, in both modes: what the computer
plays comes out of the jack, through the volume knob, mixed with TILES's
own sound. Rev A0 has no stereo out and stays an input only.

- **TILES's clock is the master**, for both directions. The jack's DAC
  can't follow the computer, so the endpoint is asynchronous with a
  feedback endpoint: TinyUSB keeps its 288-frame buffer half full by
  asking for a little more or less than 48 frames a packet. Nothing is
  resampled. 3 ms of buffer and 2.7 ms of the out's blocks: about 6 ms
  after the computer's own.
- **Bit for bit** when alone and while the two sounds fit together; past
  full scale both are turned down for a moment instead of clipping
  (`host_audio.c`). Checked on a board with the output looped into the
  input: 42 s of noise came back as sent, but for 4-8 frames in a
  recording's first second that the Mac read from its buffer too early.
- **Only to the jack.** The USB input stays TILES's own sound, so a DAW
  that monitors it hears no loop. Monitoring TILES's track in the DAW
  plays TILES twice at the jack: turn the monitor off.
- **macOS opens both directions** as soon as an app opens one, so the
  output costs time even when it only carries silence. Hence the reading
  straight from TinyUSB's buffer, the way out for silence, and the USB
  driver's copy loop compiled for speed (`src/CMakeLists.txt`): both
  directions open take 3.4 % of core 1, 3.8 % with sound.
- **Feedback comes in two formats**: macOS wants 10.14 in a 3-byte
  endpoint polled every ms (it won't start with 8 ms), Windows 16.16 in 4
  bytes. The computer that asks for a string before the configuration is
  a Mac (`usb_descriptors.c`). Checked on macOS only so far.
- **Saves wait for it** like for TILES's own sound, but 30 s at most
  (`TILES_HOST_AUDIO_WAIT_US`); then it's cut for the tens of ms a save takes.

## The two modes

In standalone mode (`services/device_mode.h`) core 1 runs the engine and
USB. In controller mode the First Edition's core 1 runs USB and the sound
card, no engine (its effects' memory holds the patterns); Rev A0 has no
audio there, and its core 1 isn't started.

## Checking it

`tools/tiles_control.py info` lists `audio.*`:

| Field | Healthy |
|---|---|
| `audio.streaming` | 1 while an app has the input open |
| `audio.late_frames` | 0: each one is a frame of lost audio (the stream's first few packets, before the host polls, aren't counted) |
| `audio.fx` | `on`, or `lent` while the pad capture holds the effects' memory |
| `audio.fx_cost` | the effects' cycles per sample, followed live (~500-800 while they ring) |
| `audio.host` | the computer's sound to the jack: `playing` while its stream is open, 0 gaps, and the frames ready after a packet since last asked: 128-160 |
| `audio.usb_gap_us` | core 1's longest stretch between `tud_task()` calls while streaming; ~200-300, under 1,000 or packets miss frames |
| `audio.underruns` | 0 (core 1 never fell behind) |
| `audio.last_pop` | `never`; else how long ago, whether a late block or a save over a sound, and the load and voices then. **Start here when someone hears a pop**: `never` means it wasn't core 1 or a save |
| `audio.out_underruns` | 0: blocks the stereo out reached before they were filled, each a pop (not the refill after a save on silence) |
| `audio.out_cuts` | 0: flash writes while something was heard, each a pop |
| `audio.out_slow` | blocks that took longer than they last (333 us); then, since last asked, the longest, the longest wait between two, and the fewest ready ahead (of 7) |
| `audio.midi_drops` | 0 |
| `audio.load_pct` | core 1 time rendering in the last second |
| `audio.load_peak_pct` | the busiest second since boot |
| `audio.stack_free` | core 1's stack (4,096 bytes) never reached, painted at its start: under the heaviest stress test (every sound, every effect at 100, all tracks) 2,576 |
| `audio.help_stack_free` | the same of core 0's 2,048 bytes for helping (past its end: a fault, `fault` in INFO) |
| `audio.drums` | drum samples ringing now |
| `audio.drum_underruns` | 0 (the stream from flash never ran dry) |
| `audio.cut` | notes that gave way to a new one (a 5 ms fade) |
| `audio.helped_pct` | of the string notes offered to core 0, how many it took |
| `audio.resting` | of `audio.voices`, those nobody could hear now, so not rendered (docs/architecture/audio-engine.md, "Unheard voices") |
| `audio.shed` | voices the load guard ended; 0 unless the sounds asked for more than the core has |
| `audio.mix_peak` | the mix's loudest sample before the master (`master.c`), since boot (1.000 = full scale) |
| `audio.knee` | samples (per channel) the master's limiter turned down: a few on hits is fine, a steady count means the mix runs hot |
| `audio.clips` | samples (per channel) over full scale before the master: the limiter caught them, but the mix runs very hot |
| `audio.rescues` | 0. Blocks silenced for a bad number (NaN, infinity, runaway) in a track or the mix: its notes end and its state starts over, where it would have stuck on the output |
| `audio.cost` | each track's measured cycles per voice-sample (150 until it has played) |
| `flash.lockout_fails` | 0 |
| `audio.patch` | each track's sound |
| `fault` | `none`; else the last boot ended in a panic or hard fault (`fault.message`, `fault.callers`; `diagnostics/fault.h`); `fault.saved` keeps the last one across power cycles |

On a Mac: Audio MIDI Setup shows "SENTIA TILES N" with 2 inputs at
48 kHz (none in controller mode) and, the First Edition, 2 outputs. In Live, pick it as the audio input device, arm an audio track
with input 1/2, and play. If macOS shows the old device without audio
after flashing, delete the greyed SENTIA TILES in Audio MIDI Setup >
MIDI Studio and replug (the same cache as the Parts port).

## Next

The plan (voices, engines, effects, budgets, clocks) is
`../../../docs/architecture/audio-engine.md`; TILES v1 (First Edition)
adds the DAC and jack (`../../../docs/hardware/audio-output.md`,
`tiles-v1.md`).
