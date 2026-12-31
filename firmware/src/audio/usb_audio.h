#pragma once

/* USB audio: TILES as a stereo 48 kHz / 24-bit input on the computer, its
 * sound (audio_engine.h) rendered on core 1, and on the First Edition as an
 * output, the computer's sound to the jack. README.md has the design. */

#include <stdbool.h>
#include <stdint.h>

#include "audio_engine.h"
#include "drum_synth.h"

/* Shared with the descriptor (midi/usb_descriptors.c). */
#define TILES_AUDIO_ENTITY_INPUT 0x01u  /* the test voice, a "synthesizer" terminal */
#define TILES_AUDIO_ENTITY_OUTPUT 0x03u /* USB streaming */
#define TILES_AUDIO_ENTITY_CLOCK 0x04u  /* fixed 48 kHz */
#define TILES_AUDIO_EP_IN 0x85u        /* the isochronous stream */
#define TILES_AUDIO_CHANNELS 2u
#define TILES_AUDIO_BYTES_PER_SAMPLE 4u /* 24 bits in a 4-byte subslot */
#define TILES_AUDIO_BITS_PER_SAMPLE 24u
#define TILES_AUDIO_ENTITY_HOST 0x05u /* the computer's sound, from USB */
#define TILES_AUDIO_ENTITY_JACK 0x06u /* where it goes */
#define TILES_AUDIO_EP_OUT 0x05u      /* it, 24 bits in 3 bytes */
#define TILES_AUDIO_EP_FEEDBACK 0x86u /* the rate TILES's clock asks for */
#define TILES_AUDIO_ITF_HOST 7u       /* its streaming interface */
/* Packets are 48 frames; the endpoint allows the 49 an asynchronous
 * 48 kHz endpoint may send. */
#define TILES_AUDIO_MAX_PACKET_FRAMES 49u
#define TILES_AUDIO_EP_SIZE (TILES_AUDIO_MAX_PACKET_FRAMES * TILES_AUDIO_CHANNELS * TILES_AUDIO_BYTES_PER_SAMPLE)

/* First thing at boot (services/device_mode.h): starts core 1, which brings
 * up USB and runs tud_task() every pass (~0.2 ms), next to the engine in
 * standalone mode (`synth`); without it (controller mode, First Edition
 * only) the jack plays just the computer's sound. Returns once USB is up. */
void tiles_usb_audio_start(bool synth);

/* A channel message TILES sends (midi_out.c), queued for core 1. Never
 * waits: a full queue drops the message and counts it. */
void tiles_usb_audio_midi(uint8_t status, uint8_t data1, uint8_t data2);

/* A drum hit for the sampler: slot 0-7 (drum 1-8 of the first bank),
 * velocity 1-127. Queued for core 1 like the messages above. */
void tiles_usb_audio_drum_hit(uint8_t slot, uint8_t velocity);

/* What the drum track plays its hits on: the sampler's slots, one of the
 * drum machine's kits, or, in the mix, each drum on one of those
 * (tiles_usb_audio_set_drum_source()). The drum machine's (drum_synth.h) run
 * from TILES_DRUMS_MACHINE on, in their order. Any core; a hit already
 * ringing rings out. */
enum {
    TILES_DRUMS_SAMPLER = 0,
    TILES_DRUMS_MACHINE,
    TILES_DRUMS_MIX = TILES_DRUMS_MACHINE + TILES_DRUM_SYNTH_KITS,
    TILES_DRUMS_COUNT,
};
void tiles_usb_audio_set_drum_instrument(uint8_t instrument);
uint8_t tiles_usb_audio_drum_instrument(void);
/* The kit a drum's hits play from now on (below TILES_DRUMS_MIX). */
void tiles_usb_audio_set_drum_source(uint8_t drum, uint8_t instrument);

/* A track's sound (0-3, preset slot 0-95, presets.h), in order with the
 * notes around it: core 0 copies the preset, core 1 switches; a sound
 * whose wavetable bank isn't in RAM switches once it is built (~0.3 s,
 * tiles_audio_engine_sound_load()). False outside standalone mode, for an
 * empty slot, while the track's last change is still to be switched to,
 * or when the other tracks' sounds hold every wavetable slot (unless
 * `in_set`: tiles_audio_engine_sound_load_set()). */
bool tiles_usb_audio_set_patch(uint8_t track, uint8_t slot, bool in_set);
/* The track's sound reading wavetable `bank` instead, the same way, in
 * RAM only (tiles_audio_engine_sound_wavetable()); REFUSED outside
 * standalone mode too. */
tiles_sound_load_t tiles_usb_audio_set_wavetable(uint8_t track, uint8_t bank);
/* A DX7 voice (unpacked) as a track's sound, the same way; false outside
 * standalone mode or while the track's last one is still being switched
 * to. */
bool tiles_usb_audio_set_fm_voice(uint8_t track, const uint8_t voice[155], const char *name);

/* Core 0, every main-loop pass: builds wavetable banks a slice at a time
 * (~0.4 ms) and switches the tracks whose sound's bank is ready. */
void tiles_usb_audio_service(void);

/* The tempo the synced LFOs follow; the main loop passes it on. */
void tiles_usb_audio_set_tempo(float beats_per_minute);

/* The metronome's click, in order with the notes (beat 1: `accent`). */
void tiles_usb_audio_click(tiles_click_t kind, bool accent);
/* A track's level, 0-1 (0-3, or 4: the drums), in order with the notes. */
bool tiles_usb_audio_set_level(uint8_t track, float level);
/* tiles_audio_engine_set_bend_reach(). */
void tiles_usb_audio_set_bend_reach(uint8_t semitones);
/* A track's Macro 2, -1..1 (tiles_audio_engine_set_macro()), in order
 * with the notes. */
bool tiles_usb_audio_set_macro(uint8_t track, float value);
/* The track live play goes to (tiles_audio_engine_set_live_track()). */
void tiles_usb_audio_set_live_track(uint8_t track);

/* True once core 1 runs the engine (standalone mode). */
bool tiles_usb_audio_started(void);

/* An effect setting (audio_engine.h's TILES_FX_*) to core 1: false if the
 * queue is full or the sound isn't running. */
bool tiles_usb_audio_set_fx(uint8_t target, uint8_t param, float value);

/* Every main-loop pass with the MIDI clock: each new beat while it runs
 * ducks the pump (unless a kick just did). */
void tiles_usb_audio_follow_clock(bool running, uint32_t song_pulse);

typedef struct {
    bool streaming;       /* a host has the input open */
    uint32_t packets;     /* sent since boot */
    uint32_t late_frames; /* USB frames with no packet (their audio is lost) */
    uint32_t underruns;   /* packets padded with silence: core 1 behind */
    uint32_t midi_drops;  /* messages lost to a full queue */
    uint8_t voices;       /* sounding now */
    uint8_t load_pct;     /* core 1 time spent rendering, last second */
    uint32_t resting;     /* voices nobody could hear now, not rendered */
    uint32_t shed;        /* voices the load guard ended */
    uint16_t cost[4];     /* each track's measured cycles per voice-sample */
    uint8_t drum_voices;  /* drum samples ringing now */
    uint32_t drum_underruns; /* blocks a drum voice ran out of streamed data */
    bool host_on;         /* the computer is playing through the jack */
    uint32_t host_gaps;   /* times its sound ran dry */
    uint32_t host_low, host_high; /* frames of it ready after a packet, since last asked */
    uint32_t usb_gap_us;  /* core 1's longest tud_task() to tud_task(), streaming */
    uint32_t fx_cost;     /* the effects' cycles per sample */
    bool fx_lent;         /* their memory lent to the pad capture: quiet */
    uint8_t load_peak_pct; /* the busiest second since boot */
    uint32_t stack_free;  /* core 1's stack never reached, bytes (of PICO_CORE1_STACK_SIZE) */
    uint32_t help_stack_free; /* the same of the helping core's own for it */
    tiles_audio_master_t master; /* the mix before its soft clip, since boot */
} tiles_usb_audio_info_t;

tiles_usb_audio_info_t tiles_usb_audio_get_info(void);

/* A glance at it for the crash record (diagnostics/fault.h): starts none of
 * INFO's counts over. */
typedef struct {
    uint8_t load_pct, voices, drums;
    bool host_on;
} tiles_usb_audio_glance_t;
tiles_usb_audio_glance_t tiles_usb_audio_glance(void);

/* True while nothing TILES plays itself can be heard: no host has the
 * input open, or no voice sounds and no tail rings. Flash writes (core 1
 * paused, up to tens of ms) wait for this. */
bool tiles_usb_audio_is_quiet(void);
/* What was last heard as a pop (INFO audio.last_pop): a late block, to the
 * second, or a flash write over a sound. */
typedef struct {
    uint32_t ms; /* since boot; 0: never */
    uint8_t load_pct, voices;
    bool cut;
} tiles_audio_pop_t;
tiles_audio_pop_t tiles_usb_audio_last_pop(void);
uint32_t tiles_usb_audio_out_cuts(void);
/* Core 0, as a flash write begins. */
void tiles_usb_audio_flash_write(void);

/* The volume knob's position, 0-1 (core 0): what you hear's level, the
 * jack on the First Edition (from -3 dB at the top), USB on Rev A0. */
void tiles_usb_audio_set_output_level(float knob);
/* Core 0: a pad is touched, its note on the way: the First Edition's DAC
 * and amp come on now, so the note doesn't wait for them. */
void tiles_usb_audio_wake(void);
/* The First Edition's stereo out: times core 1 was late for it (0 on Rev A0). */
uint32_t tiles_usb_audio_out_underruns(void);
/* Blocks that took core 1 longer than they last; since last asked, the
 * longest, the longest between two (us), and the fewest ready ahead. */
void tiles_usb_audio_out_slow(uint32_t *blocks, uint32_t *longest_us, uint32_t *between_us, uint32_t *low);
/* The First Edition's stereo out started (its PIO and DMA); false on Rev A0. */
bool tiles_usb_audio_out_running(void);

#if TILES_DSP_BENCH
#include "dsp_bench.h"
/* Bench builds: core 1 runs the DSP stress test (a few seconds). */
void tiles_usb_audio_bench_start(void);
/* NULL until the last run finished. */
const tiles_dsp_bench_t *tiles_usb_audio_bench_result(void);
/* Core 1 streams the 8 sample slots from flash for `ms` (dsp_bench.h). */
void tiles_usb_audio_bench_soak(uint32_t ms, bool cached);
#endif
