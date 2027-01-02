/* The engine's tracks, voices and guard (audio/audio_engine.c), played
 * with the plain "pure" sound and no effects, and the cross-core ring
 * (audio/audio_ring.h), on the computer. The synth itself: test_synth.c;
 * the effects: test_fx.c. */

#define _DEFAULT_SOURCE /* fork, pipe */
#include "audio_engine.h"
#include "audio_ring.h"
#include "drum_synth.h"
#include "factory_slots.h"
#include "fm_voice.h"
#include "presets.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int s_failures;

#define CHECK(cond, ...)                         \
    do {                                         \
        if (!(cond)) {                           \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                 \
            printf("\n");                        \
            s_failures++;                        \
        }                                        \
    } while (0)

#define SECOND TILES_AUDIO_RATE_HZ
/* The smoothed load passes the ceiling on the 5th slow block; 3 more
 * over it end a voice. */
#define GUARD_TEST_BLOCKS 8u
static int32_t s_buf[2u * SECOND];

static void render(uint32_t frames) {
    tiles_audio_engine_render(s_buf, frames);
}

/* Upward zero crossings of the left channel = cycles of the fundamental. */
static uint32_t cycles(uint32_t frames) {
    uint32_t count = 0;
    for (uint32_t i = 1; i < frames; i++) {
        if (s_buf[2u * (i - 1u)] < 0 && s_buf[2u * i] >= 0) {
            count++;
        }
    }
    return count;
}

static double rms(uint32_t frames) {
    double sum = 0.0;
    for (uint32_t i = 0; i < frames; i++) {
        double s = (double)s_buf[2u * i] / 2147483648.0;
        sum += s * s;
    }
    return sqrt(sum / frames);
}

/* 133 MHz: the voices' budget is 90 % of 2,771 cycles minus the 1,050
 * reserve, 1,443 (the scenarios below: 12 voices of 120 fit, 13 don't). */
static void pure_everywhere(void) {
    for (uint8_t p = 0; p < TILES_PRESET_SLOTS; p++) {
        char name[TILES_PRESET_NAME_MAX + 1u];
        tiles_preset_name(p, name);
        if (strcmp(name, "pure") == 0) {
            for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
                tiles_audio_engine_set_patch(t, p);
                for (uint8_t f = 0; f < TILES_FX_TRACK_PARAMS; f++) {
                    tiles_audio_engine_set_fx(t, f, 0.0f); /* the voices alone: test_fx.c has the effects */
                }
            }
        }
    }
}

static void reset(void) {
    tiles_audio_engine_init(12u, 133u, NULL);
    pure_everywhere();
}

static void costs(uint32_t cycles) {
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        tiles_audio_engine_set_track_cost(t, cycles);
    }
}

static void test_silence_and_format(void) {
    reset();
    render(SECOND / 10u);
    CHECK(rms(SECOND / 10u) == 0.0, "no notes, not silent");
    tiles_audio_engine_midi(0x91, 60, 100);
    render(SECOND / 10u);
    bool low_bits_clear = true;
    for (uint32_t i = 0; i < 2u * (SECOND / 10u); i++) {
        low_bits_clear = low_bits_clear && (s_buf[i] & 0xFF) == 0;
    }
    CHECK(low_bits_clear, "24-bit samples not in the top of the subslot");
    CHECK(s_buf[100] == s_buf[101], "left and right differ");
}

static void test_pitch_and_bend(void) {
    reset();
    tiles_audio_engine_midi(0x92, 69, 100); /* A4 */
    render(SECOND / 10u);                   /* past the attack */
    render(SECOND);
    uint32_t a4 = cycles(SECOND);
    CHECK(a4 >= 437u && a4 <= 443u, "A4 played %u Hz", a4);
    tiles_audio_engine_midi(0xE2, 0x7F, 0x7F); /* full bend up = +12 */
    render(SECOND / 10u);
    render(SECOND);
    uint32_t bent = cycles(SECOND);
    CHECK(bent >= 874u && bent <= 886u, "full bend played %u Hz, want ~880", bent);
    tiles_audio_engine_midi(0xE3, 0x7F, 0x7F); /* another channel's bend leaves it alone */
    render(SECOND);
    CHECK(cycles(SECOND) >= 874u, "bend on another channel moved this note");
}

static void test_release_and_sustain(void) {
    reset();
    tiles_audio_engine_midi(0x91, 60, 100);
    render(SECOND / 10u);
    tiles_audio_engine_midi(0x81, 60, 0);
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_active_voices() == 0u, "note still sounding 0.5 s after release");
    render(SECOND / 10u);
    CHECK(rms(SECOND / 10u) == 0.0, "not silent after release");

    tiles_audio_engine_midi(0xB1, 64, 127); /* sustain down */
    tiles_audio_engine_midi(0x91, 64, 100);
    render(SECOND / 10u);
    tiles_audio_engine_midi(0x91, 64, 0); /* note on velocity 0 = off */
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_active_voices() == 1u, "sustain didn't hold the note");
    tiles_audio_engine_midi(0xB1, 64, 0); /* sustain up */
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_active_voices() == 0u, "sustain up didn't release");

    tiles_audio_engine_midi(0x91, 67, 100);
    tiles_audio_engine_midi(0xB1, 123, 0); /* all notes off */
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_active_voices() == 0u, "all notes off left a voice");
}

static void test_pressure_and_velocity(void) {
    reset();
    tiles_audio_engine_midi(0x91, 60, 100);
    render(SECOND / 10u);
    render(SECOND / 10u);
    double light = rms(SECOND / 10u);
    tiles_audio_engine_midi(0xD1, 127, 0);
    render(SECOND / 10u);
    render(SECOND / 10u);
    double hard = rms(SECOND / 10u);
    CHECK(hard > light * 1.4, "pressure didn't raise the level (%.4f -> %.4f)", light, hard);

    reset();
    tiles_audio_engine_midi(0x91, 60, 20);
    render(SECOND / 5u);
    double soft = rms(SECOND / 10u);
    reset();
    tiles_audio_engine_midi(0x91, 60, 127);
    render(SECOND / 5u);
    double loud = rms(SECOND / 10u);
    CHECK(loud > soft * 1.5, "velocity didn't set the level (%.4f vs %.4f)", soft, loud);
}

/* Status bytes by part (channel nibbles from services/midi_channels.h). */
#define ON(nib) ((uint8_t)(0x90u | (nib)))
#define OFF(nib) ((uint8_t)(0x80u | (nib)))
#define MELODIC 1u /* the MPE pool: track 2 */
#define DRUMS 9u
#define PHYSICS 10u /* track 4 */
#define CHORDS 11u  /* track 3 */
#define LANE4 12u
#define LANE3 13u
#define LANE2 14u
#define LANE1 15u

static void test_tracks(void) {
    bool lane;
    CHECK(tiles_audio_engine_track(LANE1, &lane) == 0u && lane, "lane 1 not on track 1");
    CHECK(tiles_audio_engine_track(LANE2, &lane) == 1u && lane, "lane 2 not on track 2");
    CHECK(tiles_audio_engine_track(LANE3, &lane) == 2u && lane, "lane 3 not on track 3");
    CHECK(tiles_audio_engine_track(LANE4, &lane) == 3u && lane, "lane 4 not on track 4");
    CHECK(tiles_audio_engine_track(MELODIC, &lane) == 1u && !lane, "melodic not on track 2");
    CHECK(tiles_audio_engine_track(0u, &lane) == 1u && !lane, "MPE master not on track 2");
    CHECK(tiles_audio_engine_track(CHORDS, &lane) == 2u && !lane, "chords not on track 3");
    CHECK(tiles_audio_engine_track(PHYSICS, &lane) == 3u && !lane, "physics not on track 4");
    CHECK(tiles_audio_engine_track(DRUMS, &lane) == TILES_AUDIO_TRACK_DRUMS, "drums not on the drum track");
}

/* A drum hit: its sound, and what is left half a second after it ended. */
static void drum_hit(float *hit, float *tail) {
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, 1u, 120u); /* the snare */
    render(SECOND / 10u);
    *hit = (float)rms(SECOND / 10u);
    render(SECOND / 2u);
    render(SECOND / 4u);
    *tail = (float)rms(SECOND / 4u);
    for (uint32_t i = 0; i < 12u; i++) { /* the reverb out */
        render(SECOND / 2u);
    }
}

/* The drums' own effects: dry until set, then heard, and no other track's. */
static void test_drum_effects(void) {
    float dry, dry_tail, wet, wet_tail, driven, x;
    reset();
    drum_hit(&dry, &dry_tail);
    tiles_audio_engine_set_fx(1u, TILES_FX_TRACK_REVERB, 1.0f);
    drum_hit(&wet, &wet_tail);
    CHECK(fabsf(wet - dry) < 0.05f * dry && wet_tail < 1.5f * dry_tail, "a track's reverb took the drums: %f %f", (double)wet,
          (double)wet_tail);
    tiles_audio_engine_set_fx(TILES_AUDIO_TRACK_DRUMS, TILES_FX_TRACK_REVERB, 1.0f);
    drum_hit(&wet, &wet_tail);
    CHECK(wet > 0.8f * dry && wet_tail > 10.0f * dry_tail, "drums' reverb: hit %f tail %f, dry %f %f", (double)wet,
          (double)wet_tail, (double)dry, (double)dry_tail);
    tiles_audio_engine_set_fx(TILES_AUDIO_TRACK_DRUMS, TILES_FX_TRACK_REVERB, 0.0f);
    tiles_audio_engine_set_fx(TILES_AUDIO_TRACK_DRUMS, TILES_FX_TRACK_DRIVE, 1.0f);
    render(SECOND);
    drum_hit(&driven, &x);
    CHECK(driven > 0.3f * dry && fabsf(driven - dry) > 0.05f * dry && x < 10.0f * dry_tail, "drums' drive: %f, dry %f", (double)driven,
          (double)dry);
    tiles_audio_engine_set_fx(TILES_FX_TARGET_BUS, TILES_FX_BUS_FEEDBACK, 0.38f);
    CHECK(tiles_audio_engine_fx(TILES_AUDIO_TRACK_DRUMS, TILES_FX_TRACK_DELAY) == 0.0f, "the shared settings reach the drums");
    CHECK(tiles_audio_engine_master().rescues == 0u, "rescues");
}

static float left(uint32_t i) {
    return (float)s_buf[2u * i] / 2147483648.0f;
}

/* A tom against the last one: how much of it changed. */
static float tom_change(uint32_t frames) {
    static float s_was[SECOND];
    tiles_drum_synth_rest();
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, 4u, 120u); /* little noise */
    double diff = 0.0, all = 0.0;
    render(frames);
    for (uint32_t i = 0; i < frames; i++) {
        double x = left(i), d = x - s_was[i];
        diff += d * d, all += x * x;
        s_was[i] = (float)x;
    }
    return all > 0.0 ? (float)sqrt(diff / all) : 1.0f;
}

/* A drum with effects of its own leaves the kit's, alone, and comes back. */
static void test_one_drums_effects(void) {
    float change, hit, tail, dry, dry_tail;
    reset();
    drum_hit(&dry, &dry_tail);
    (void)tom_change(SECOND / 4u);
    float usual = tom_change(SECOND / 4u); /* two hits are never quite alike */
    for (uint32_t i = 0; i < 12u; i++) {
        render(SECOND / 2u);
    }
    /* Its own, the same as the kit's: the same sound. */
    for (uint8_t k = 0; k < TILES_DRUM_FX_COUNT; k++) {
        tiles_audio_engine_set_drum_fx(4u, k, 1u);
    }
    render(SECOND / 10u);
    change = tom_change(SECOND / 4u);
    CHECK(change < 1.5f * usual, "a path of its own changed the drum: %f, usually %f", (double)change, (double)usual);
    render(SECOND);
    /* The snare's reverb: heard on it, not on the tom. */
    tiles_audio_engine_set_drum_fx(1u, 0u, TILES_DRUM_FX_FULL);
    render(SECOND / 10u);
    change = tom_change(SECOND / 4u);
    CHECK(change < 1.5f * usual, "the snare's reverb took the tom: %f, usually %f", (double)change, (double)usual);
    drum_hit(&hit, &tail);
    CHECK(hit > 0.8f * dry && tail > 10.0f * dry_tail, "the snare's own reverb: hit %f tail %f, dry %f %f", (double)hit,
          (double)tail, (double)dry, (double)dry_tail);
    /* The kit's reverb on: the snare's own off keeps it dry; given back, it follows. */
    tiles_audio_engine_set_fx(TILES_AUDIO_TRACK_DRUMS, TILES_FX_TRACK_REVERB, 1.0f);
    tiles_audio_engine_set_drum_fx(1u, 0u, 1u);
    render(SECOND);
    drum_hit(&hit, &tail);
    CHECK(tail < 1.5f * dry_tail, "its own off: tail %f, dry %f", (double)tail, (double)dry_tail);
    tiles_audio_engine_set_drum_fx(1u, 0u, TILES_DRUM_FX_KIT);
    CHECK(tiles_audio_engine_drum_fx(1u, 0u) == TILES_DRUM_FX_KIT, "not given back");
    render(SECOND);
    drum_hit(&hit, &tail);
    CHECK(tail > 10.0f * dry_tail, "given back, it doesn't follow the kit: tail %f", (double)tail);
    /* Set and given back while it rings: no step. */
    tiles_drum_synth_hit(TILES_DRUM_KIT_DEEP, 0u, 127u);
    render(SECOND / 20u);
    float last = left(SECOND / 20u - 1u), worst = 0.0f;
    for (uint32_t i = 0; i < 20u; i++) {
        tiles_audio_engine_set_drum_fx(0u, 3u, i % 2u == 0u ? 60u : TILES_DRUM_FX_KIT);
        render(SECOND / 100u);
        for (uint32_t k = 0; k < SECOND / 100u; k++) {
            worst = fmaxf(worst, fabsf(left(k) - last));
            last = left(k);
        }
    }
    CHECK(worst < 0.05f, "a step of %f as a drum's drive goes on and off", (double)worst);
    CHECK(tiles_audio_engine_master().rescues == 0u, "rescues");
    reset();
    CHECK(tiles_audio_engine_drum_fx(4u, 0u) == TILES_DRUM_FX_KIT, "kept over an init");
}

static void test_voices(void) {
    /* A track holds TILES_AUDIO_TRACK_VOICES at most. */
    reset();
    for (uint8_t i = 0; i < 10u; i++) {
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(48u + i), 100);
    }
    render(SECOND / 50u);
    CHECK(tiles_audio_engine_track_voices(1u) == TILES_AUDIO_TRACK_VOICES, "track 2 holds %u",
          tiles_audio_engine_track_voices(1u));

    /* Melodic playing takes lane 2's voice, never its own first. */
    reset();
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(ON(LANE2), (uint8_t)(60u + i), 100);
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(70u + i), 100);
    }
    tiles_audio_engine_midi(ON(MELODIC), 80, 100);
    render(SECOND / 50u); /* the cut ones' fades */
    CHECK(tiles_audio_engine_track_voices(1u) == TILES_AUDIO_TRACK_VOICES, "track 2 holds %u",
          tiles_audio_engine_track_voices(1u));
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(OFF(MELODIC), (uint8_t)(70u + i), 0);
    }
    tiles_audio_engine_midi(OFF(MELODIC), 80, 0);
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_track_voices(1u) == TILES_AUDIO_TRACK_VOICES - 5u, "lane 2 kept %u notes, want %u",
          tiles_audio_engine_track_voices(1u), TILES_AUDIO_TRACK_VOICES - 5u);

    /* A lane note never takes a played one: skipped. */
    reset();
    for (uint8_t i = 0; i < 8u; i++) {
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(60u + i), 100);
    }
    tiles_audio_engine_midi(ON(LANE2), 40, 100);
    for (uint8_t i = 0; i < 8u; i++) {
        tiles_audio_engine_midi(OFF(MELODIC), (uint8_t)(60u + i), 0);
    }
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_active_voices() == 0u, "the lane note took a played voice");

    /* A full budget (12 voices at 120 cycles) gives a tail first, then a
     * sequencer note on any track, before anyone's played notes. */
    reset();
    costs(120u);
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(ON(LANE1), (uint8_t)(40u + i), 100);
        tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(60u + i), 100);
        tiles_audio_engine_midi(ON(PHYSICS), (uint8_t)(80u + i), 100);
    }
    CHECK(tiles_audio_engine_active_voices() == 12u, "the budget holds %u", tiles_audio_engine_active_voices());
    tiles_audio_engine_midi(OFF(CHORDS), 61, 0);
    tiles_audio_engine_midi(ON(MELODIC), 70, 100);
    CHECK(tiles_audio_engine_track_voices(2u) == 3u && tiles_audio_engine_track_voices(0u) == 4u,
          "a full pool didn't give the tail first");
    tiles_audio_engine_midi(ON(MELODIC), 71, 100);
    CHECK(tiles_audio_engine_track_voices(0u) == 3u && tiles_audio_engine_track_voices(2u) == 3u &&
              tiles_audio_engine_track_voices(3u) == 4u && tiles_audio_engine_track_voices(1u) == 2u,
          "a full pool didn't give lane 1's note (tracks %u %u %u %u)", tiles_audio_engine_track_voices(0u),
          tiles_audio_engine_track_voices(1u), tiles_audio_engine_track_voices(2u),
          tiles_audio_engine_track_voices(3u));
    /* A sequencer track keeps its last note (a chord never silences the
     * bass); then the busiest track gives its oldest. */
    reset();
    costs(120u);
    for (uint8_t i = 0; i < 6u; i++) {
        tiles_audio_engine_midi(ON(PHYSICS), (uint8_t)(80u + i), 100);
    }
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(60u + i), 100);
    }
    tiles_audio_engine_midi(ON(LANE1), 40, 100);
    tiles_audio_engine_midi(ON(LANE1), 41, 100);
    tiles_audio_engine_midi(ON(MELODIC), 70, 100);
    tiles_audio_engine_midi(ON(MELODIC), 71, 100);
    CHECK(tiles_audio_engine_track_voices(0u) == 1u, "lane 1 kept %u notes, want its last", tiles_audio_engine_track_voices(0u));
    tiles_audio_engine_midi(ON(MELODIC), 72, 100);
    CHECK(tiles_audio_engine_track_voices(3u) == 4u && tiles_audio_engine_track_voices(2u) == 4u &&
              tiles_audio_engine_track_voices(1u) == 3u,
          "the busiest track didn't give its oldest");
    tiles_audio_engine_midi(ON(LANE2), 50, 100);
    CHECK(tiles_audio_engine_track_voices(1u) == 3u, "a lane note took a played voice in a full pool");
    render(SECOND / 10u);
    double level = rms(SECOND / 10u);
    CHECK(level > 0.0 && level < 1.0, "full polyphony level %.3f", level);

    /* A heavy note takes as many light ones as it needs. */
    reset();
    costs(100u);
    tiles_audio_engine_set_track_cost(1u, 300u);
    for (uint8_t i = 0; i < 5u; i++) {
        tiles_audio_engine_midi(ON(LANE1), (uint8_t)(40u + i), 100);
    }
    for (uint8_t i = 0; i < 3u; i++) {
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(60u + i), 100);
    }
    tiles_audio_engine_midi(ON(MELODIC), 63, 100); /* 1,700 > 1,443: three light voices give way */
    CHECK(tiles_audio_engine_track_voices(0u) == 2u && tiles_audio_engine_track_voices(1u) == 4u,
          "a heavy note took %u light voices", 5u - tiles_audio_engine_track_voices(0u));

    /* A note that can't fit is skipped and takes nothing. */
    reset();
    costs(280u);
    for (uint8_t i = 0; i < 5u; i++) {
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(60u + i), 100);
    }
    tiles_audio_engine_midi(ON(LANE1), 40, 100);
    CHECK(tiles_audio_engine_track_voices(0u) == 0u && tiles_audio_engine_track_voices(1u) == 5u,
          "a lane note that couldn't fit took a voice");

    /* Drum hits wait for the drum engine. */
    reset();
    tiles_audio_engine_midi(ON(DRUMS), 36, 100);
    CHECK(tiles_audio_engine_active_voices() == 0u, "a drum hit took a voice");
    test_drum_effects();
    test_one_drums_effects();

    reset();
    tiles_audio_engine_midi(0x91, 60, 100);
    tiles_audio_engine_midi(0x91, 60, 100);
    CHECK(tiles_audio_engine_active_voices() == 1u, "same note twice took two voices");
}

/* A clock that makes every track's voices look slow: each timing takes
 * 100 us (15,000 cycles a track, ~234 a voice-sample for 4 voices; 60,000
 * a 16-frame block), over the 95 % ceiling but short of a pause. */
static uint32_t s_fake_us;
static uint32_t slow_clock(void) {
    s_fake_us += 100u;
    return s_fake_us;
}

static void test_guard(void) {
    tiles_audio_engine_init(12u, 150u, slow_clock);
    pure_everywhere();
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(60u + i), 100);
    }
    uint32_t cost_before = tiles_audio_engine_track_cost(1u);
    render(16u * (GUARD_TEST_BLOCKS - 1u));
    CHECK(tiles_audio_engine_shed_count() == 0u, "the guard acted before %u blocks", GUARD_TEST_BLOCKS);
    render(16u);
    CHECK(tiles_audio_engine_shed_count() == 1u, "the guard ended %u voices after %u slow blocks",
          tiles_audio_engine_shed_count(), GUARD_TEST_BLOCKS);
    CHECK(tiles_audio_engine_track_cost(1u) > cost_before + 10u, "track 2's cost didn't follow the timing (%u)",
          tiles_audio_engine_track_cost(1u));
    render(SECOND / 10u);
    CHECK(tiles_audio_engine_track_voices(1u) < 4u, "an ended voice still sounds");
}

/* The effects and the kit timed at 100 us a block each (937 cycles a sample
 * at 150 MHz): the reserve becomes 2 x 937 + 200, so voices of 120 fit 6
 * (90 % of 3,125 is 2,812, minus 2,075), not the fixed reserve's 14. */
static void test_reserve_follows_effects(void) {
    tiles_audio_engine_init(12u, 150u, slow_clock);
    pure_everywhere();
    render(SECOND / 2u);
    costs(120u);
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(ON(LANE1), (uint8_t)(40u + i), 100);
        tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(60u + i), 100);
        tiles_audio_engine_midi(ON(PHYSICS), (uint8_t)(80u + i), 100);
    }
    CHECK(tiles_audio_engine_active_voices() == 6u, "slow effects and drums left room for %u voices, want 6",
          tiles_audio_engine_active_voices());
}

static uint32_t stopped_clock(void) {
    return 0u;
}

/* What a pass takes besides (1,500 cycles a sample here) leaves the voices
 * less: 10 of 120 fit. A flash write's pause isn't counted. */
static void test_reserve_counts_the_pass(void) {
    tiles_audio_engine_init(12u, 150u, stopped_clock);
    pure_everywhere();
    for (uint32_t i = 0; i < 600u; i++) {
        render(16u);
        tiles_audio_engine_pass(i % 50u == 49u ? 5000u : 160u, 16u);
    }
    costs(120u);
    for (uint8_t i = 0; i < 5u; i++) {
        tiles_audio_engine_midi(ON(LANE1), (uint8_t)(40u + i), 100);
        tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(60u + i), 100);
        tiles_audio_engine_midi(ON(PHYSICS), (uint8_t)(80u + i), 100);
    }
    render(SECOND / 50u);
    CHECK(tiles_audio_engine_active_voices() == 10u, "a long pass left room for %u voices, want 10",
          tiles_audio_engine_active_voices());
}

/* With the core full, a chord over a held one waits for its cut notes to
 * fade, all together; with room it starts at once. */
static void test_fades_wait_when_full(void) {
    for (uint32_t full = 0; full < 2u; full++) {
        reset();
        costs(240u);
        for (uint8_t i = 0; i < 6u; i++) {
            tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(60u + i), 100);
        }
        uint32_t fades = 0, blocks = 0;
        for (uint32_t i = 0; i < 100u; i++) {
            render(16u);
            tiles_audio_engine_pass(full ? 320u : 160u, 16u); /* of 333 us */
        }
        for (uint8_t i = 0; i < 3u; i++) {
            tiles_audio_engine_midi(OFF(MELODIC), (uint8_t)(60u + i), 0);
        }
        for (uint8_t i = 0; i < 3u; i++) {
            tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(70u + i), 100);
        }
        CHECK(!tiles_audio_engine_busy(), "a chord of three filled the wait");
        CHECK((tiles_audio_engine_track_voices(2u) == 0u) == (full != 0u), "core %s: %u notes of the chord began at once",
              full ? "full" : "half free", tiles_audio_engine_track_voices(2u));
        while (tiles_audio_engine_track_voices(2u) < 3u && blocks < 60u) {
            render(16u);
            uint32_t on = tiles_audio_engine_active_voices();
            fades = on > fades ? on : fades;
            tiles_audio_engine_pass(full ? 53u * on : 160u, 16u);
            blocks++;
        }
        CHECK(blocks < 24u, "the chord took %u blocks to sound", blocks); /* 8 ms */
        CHECK(!full || fades <= 7u, "%u voices at once in a full core", fades);
    }
}

/* The left channel's slopes: how bright it is. */
static double slopes(uint32_t frames) {
    double sum = 0.0;
    for (uint32_t i = 1; i < frames; i++) {
        double d = ((double)s_buf[2u * i] - (double)s_buf[2u * (i - 1u)]) / 2147483648.0;
        sum += d * d;
    }
    return sqrt(sum / frames);
}

/* A second sound at no level until a lean isn't rendered, and comes in with
 * the lean; its note's end takes it along. */
static void test_silent_layer_rests(void) {
    reset();
    tiles_audio_engine_set_patch(1u, slot_of("brassorgan"));
    tiles_audio_engine_midi(ON(MELODIC), 60, 100);
    render(SECOND / 5u);
    CHECK(tiles_audio_engine_active_voices() == 2u && tiles_audio_engine_resting() == 1u, "%u voices, %u rest, want 2 and 1",
          tiles_audio_engine_active_voices(), (unsigned)tiles_audio_engine_resting());
    double before = slopes(SECOND / 5u);
    for (uint32_t i = 0; i < 40u; i++) {
        tiles_audio_engine_midi((uint8_t)(0xD0u | (ON(MELODIC) & 0x0Fu)), 127, 0);
        render(SECOND / 100u);
    }
    render(SECOND / 5u);
    CHECK(tiles_audio_engine_resting() == 0u, "leaned on, the second sound still rests");
    CHECK(slopes(SECOND / 5u) > 1.15 * before, "leaned on, the second sound (brass) isn't heard");
    tiles_audio_engine_midi((uint8_t)(0x80u | (ON(MELODIC) & 0x0Fu)), 60, 64);
    for (uint32_t i = 0; i < 6u; i++) {
        render(SECOND);
    }
    CHECK(tiles_audio_engine_active_voices() == 0u, "let go, %u voices stay", tiles_audio_engine_active_voices());
}

/* A long tail under a loud sound rests; the loud one gone, it is back. */
static void test_buried_tail_rests(void) {
    reset();
    tiles_audio_engine_set_patch(2u, slot_of("halo"));
    tiles_audio_engine_midi(ON(CHORDS), 72, 40);
    render(SECOND);
    tiles_audio_engine_midi((uint8_t)(0x80u | (ON(CHORDS) & 0x0Fu)), 72, 64);
    render(SECOND / 5u);
    CHECK(tiles_audio_engine_resting() == 0u, "a tail alone rests");
    tiles_audio_engine_set_level(2u, 0.02f);
    for (uint8_t i = 0; i < 4u; i++) {
        tiles_audio_engine_midi(ON(LANE1), (uint8_t)(48u + 7u * i), 127);
    }
    render(SECOND / 2u);
    CHECK(tiles_audio_engine_resting() == 1u, "%u voices rest under a loud chord, want the tail", (unsigned)tiles_audio_engine_resting());
    tiles_audio_engine_midi(0xB0u | (ON(LANE1) & 0x0Fu), 120, 0);
    render(SECOND);
    CHECK(tiles_audio_engine_active_voices() == 1u && tiles_audio_engine_resting() == 0u, "bare again, %u of %u voices rest",
          (unsigned)tiles_audio_engine_resting(), tiles_audio_engine_active_voices());
}

static void test_ring(void) {
    uint32_t storage[8];
    tiles_spsc_t r;
    tiles_spsc_init(&r, storage, 8u);
    uint32_t in[6] = {1, 2, 3, 4, 5, 6}, out[8];
    CHECK(tiles_spsc_push(&r, in, 6u), "push into an empty ring failed");
    CHECK(!tiles_spsc_push(&r, in, 3u), "push past capacity accepted");
    CHECK(tiles_spsc_pop(&r, out, 4u) == 4u && out[3] == 4u, "pop order");
    CHECK(tiles_spsc_push(&r, in, 6u), "push across the wrap failed");
    CHECK(tiles_spsc_count(&r) == 8u, "count after wrap %u", tiles_spsc_count(&r));
    CHECK(tiles_spsc_pop(&r, out, 8u) == 8u && out[1] == 6u && out[2] == 1u && out[7] == 6u, "wrapped order");
    CHECK(tiles_spsc_pop(&r, out, 1u) == 0u, "pop from empty");
}

/* A DX7 voice as track 2's sound: the two-step switch, its name, its
 * sound, the next one into the other slot, back to a preset; a preset
 * the same way. */
static void test_bank_voice(void) {
    reset();
    uint8_t v[TILES_DX7_VOICE_BYTES];
    memcpy(v, g_fm_factory[TILES_FM_TINE].dx7, sizeof(v));
    CHECK(tiles_audio_engine_fm_load(1u, v, "MY PIANO"), "track 2 refused a voice");
    CHECK(!tiles_audio_engine_fm_load(1u, v, "AGAIN"), "a second voice taken before the switch");
    CHECK(strcmp(tiles_audio_engine_track_name(1u), "pure") == 0, "the track switched before sound_use");
    tiles_audio_engine_sound_use(1u);
    CHECK(strcmp(tiles_audio_engine_track_name(1u), "MY PIANO") == 0 &&
              tiles_audio_engine_patch(1u) == TILES_AUDIO_PATCH_BANK,
          "track 2 is '%s' (%u)", tiles_audio_engine_track_name(1u), (unsigned)tiles_audio_engine_patch(1u));
    tiles_audio_engine_midi((uint8_t)(0x90u | MELODIC), 69u, 100u);
    render(SECOND / 4u);
    double level = rms(SECOND / 4u);
    CHECK(level > 0.005, "the bank voice is silent (%.4f RMS)", level);
    CHECK(tiles_audio_engine_fm_load(1u, v, "SECOND") , "the next voice refused");
    tiles_audio_engine_sound_use(1u);
    CHECK(strcmp(tiles_audio_engine_track_name(1u), "SECOND") == 0, "the second voice isn't the track's");
    render(SECOND / 10u);
    const uint8_t acid = slot_of("acid"), pluck = slot_of("pluck");
    tiles_audio_engine_set_patch(1u, acid);
    CHECK(tiles_audio_engine_patch(1u) == acid, "back to a factory sound failed");
    CHECK(tiles_audio_engine_sound_load(1u, pluck), "pluck refused");
    CHECK(!tiles_audio_engine_sound_load(1u, slot_of("rumble")), "a second sound taken before the switch");
    CHECK(tiles_audio_engine_patch(1u) == acid, "the track switched before sound_use");
    tiles_audio_engine_sound_use(1u);
    CHECK(tiles_audio_engine_patch(1u) == pluck && strcmp(tiles_audio_engine_track_name(1u), "pluck") == 0,
          "track 2 is '%s'", tiles_audio_engine_track_name(1u));
    CHECK(!tiles_audio_engine_sound_load(1u, TILES_PRESET_SLOTS), "a slot past the last loaded");
}

/* Trying wavetables on: track 2's sound reads another one (built, then
 * switched to) and plays it, keeping its name; its own is current; a
 * number no wavetable has and an FM sound refuse; choosing the slot again
 * brings the stored sound back. */
static void test_try_wavetable(void) {
    reset();
    tiles_audio_engine_set_patch(1u, slot_of("pluck"));
    int own = tiles_audio_engine_track_wavetable(1u);
    CHECK(own >= 0, "pluck reads no wavetable");
    CHECK(tiles_audio_engine_sound_wavetable(1u, (uint8_t)own) == TILES_SOUND_CURRENT, "its own wavetable isn't current");
    tiles_sound_load_t r = tiles_audio_engine_sound_wavetable(1u, TILES_WT_BANK_FOLD);
    CHECK(r == TILES_SOUND_READY || r == TILES_SOUND_BUILDING, "fold refused (%d)", (int)r);
    for (uint32_t k = 0; r == TILES_SOUND_BUILDING && k < 400u && !(tiles_audio_engine_service(2000u) & 2u); k++) {
    }
    tiles_audio_engine_sound_use(1u);
    CHECK(tiles_audio_engine_track_wavetable(1u) == (int)TILES_WT_BANK_FOLD &&
              tiles_audio_engine_patch(1u) == TILES_AUDIO_PATCH_BANK && strcmp(tiles_audio_engine_track_name(1u), "pluck") == 0,
          "track 2 reads %d as '%s' (slot %u)", tiles_audio_engine_track_wavetable(1u), tiles_audio_engine_track_name(1u),
          (unsigned)tiles_audio_engine_patch(1u));
    tiles_audio_engine_midi((uint8_t)(0x90u | MELODIC), 57u, 100u);
    render(SECOND / 4u);
    double level = rms(SECOND / 4u);
    CHECK(level > 0.005, "pluck on fold is silent (%.4f RMS)", level);
    tiles_audio_engine_midi((uint8_t)(0x80u | MELODIC), 57u, 0u);
    render(SECOND / 2u); /* rung out: a voice still sounding keeps its wavetable in RAM */
    CHECK(tiles_audio_engine_sound_wavetable(1u, TILES_WT_BANK_COUNT) == TILES_SOUND_REFUSED, "a number no wavetable has");
    /* RAM holds four, whichever they are: one a track fits. */
    static const uint8_t k_track[4] = {1u, 0u, 2u, 3u};
    static const uint8_t k_bank[4] = {TILES_WT_BANK_CLASSIC, TILES_WT_BANK_GROWL, TILES_WT_BANK_BITS, TILES_WT_BANK_ORGAN};
    for (uint32_t i = 0; i < 4u; i++) {
        tiles_sound_load_t q = tiles_audio_engine_sound_wavetable(k_track[i], k_bank[i]);
        CHECK(q != TILES_SOUND_REFUSED && q != TILES_SOUND_FULL, "track %u refused wavetable %u", k_track[i] + 1u, k_bank[i]);
        for (uint32_t k = 0; q == TILES_SOUND_BUILDING && k < 400u && !(tiles_audio_engine_service(2000u) & (1u << k_track[i])); k++) {
        }
        tiles_audio_engine_sound_use(k_track[i]);
    }
    r = tiles_audio_engine_sound_wavetable(1u, TILES_WT_BANK_SWEEP);
    CHECK(r == TILES_SOUND_READY || r == TILES_SOUND_BUILDING, "four tracks' own wavetables don't fit (%d)", (int)r);
    for (uint32_t k = 0; r == TILES_SOUND_BUILDING && k < 400u && !(tiles_audio_engine_service(2000u) & 2u); k++) {
    }
    tiles_audio_engine_sound_use(1u);
    /* A sub reads classic besides its sound's own: a fifth has no room. */
    tiles_audio_engine_set_patch(1u, slot_of("pluck"));
    tiles_audio_engine_set_patch(0u, slot_of("yawn"));
    CHECK(tiles_audio_engine_sound_wavetable(1u, TILES_WT_BANK_SWEEP) == TILES_SOUND_FULL,
          "a fifth wavetable found room (tracks read %d %d %d %d)", tiles_audio_engine_track_wavetable(0u),
          tiles_audio_engine_track_wavetable(1u), tiles_audio_engine_track_wavetable(2u), tiles_audio_engine_track_wavetable(3u));
    tiles_audio_engine_set_patch(1u, slot_of("punch")); /* FM */
    CHECK(tiles_audio_engine_track_wavetable(1u) == -1 &&
              tiles_audio_engine_sound_wavetable(1u, TILES_WT_BANK_GLASS) == TILES_SOUND_REFUSED,
          "an FM sound took a wavetable");
    tiles_audio_engine_set_patch(1u, slot_of("pluck"));
    CHECK(tiles_audio_engine_patch(1u) == slot_of("pluck") && tiles_audio_engine_track_wavetable(1u) == own, "the stored pluck isn't back");
}

/* Wide unison notes leave room for the ones to come: of a four-note chord
 * of three-saw notes at 380 each (budget 1,443) the first are whole and the
 * last starts thinner, so all four sound. */
static void test_thinning(void) {
    reset();
    tiles_audio_engine_set_patch(1u, slot_of("future"));
    costs(380u);
    uint32_t thinned = tiles_audio_engine_thinned_count();
    tiles_audio_engine_midi(ON(MELODIC), 48, 100);
    CHECK(tiles_audio_engine_thinned_count() == thinned, "the first note thinned with the budget free");
    for (uint8_t i = 1; i < 4u; i++) {
        tiles_audio_engine_midi(ON(MELODIC), (uint8_t)(48u + 4u * i), 100);
    }
    CHECK(tiles_audio_engine_track_voices(1u) == 4u, "4 supersaw notes: %u sound", tiles_audio_engine_track_voices(1u));
    CHECK(tiles_audio_engine_thinned_count() > thinned, "no note of the chord thinned");
    printf("  thinning: a supersaw chord of 4 sounds whole, %u of it thinner\n",
           tiles_audio_engine_thinned_count() - thinned);
}

/* The live track changes under held keys (the encoder, while playing): each
 * note ends where it began, on mono sounds too, and nothing comes back. */
static void test_chords(void) {
    /* A chord on a one-note sound sounds whole, beside its one played note. */
    static const char *const SOUNDS[] = {"gum", "anthem", "pound"};
    for (uint32_t s = 0; s < 3u; s++) {
        reset();
        tiles_audio_engine_set_live_track(1u);
        tiles_audio_engine_set_patch(1u, slot_of(SOUNDS[s]));
        while (tiles_audio_engine_service(1000000u) != 0u) {
        }
        costs(20u);
        uint8_t layers = 0u;
        tiles_audio_engine_midi(ON(MELODIC), 72, 100);
        render(SECOND / 10u);
        layers = tiles_audio_engine_track_voices(1u); /* what one note takes */
        for (uint8_t i = 0; i < 4u; i++) {
            tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(48u + 4u * i), 100);
        }
        render(SECOND / 10u);
        CHECK(tiles_audio_engine_track_voices(1u) == 5u * layers, "%s: %u voices for a chord and a note, want %u", SOUNDS[s],
              tiles_audio_engine_track_voices(1u), 5u * layers);
        tiles_audio_engine_midi(ON(MELODIC), 74, 100); /* the one note moves, the chord stays */
        tiles_audio_engine_midi(OFF(MELODIC), 74, 0);
        tiles_audio_engine_midi(OFF(MELODIC), 72, 0);
        render(SECOND);
        render(SECOND);
        CHECK(tiles_audio_engine_track_voices(1u) == 4u * layers, "%s: the note took %u of the chord", SOUNDS[s],
              4u * layers - tiles_audio_engine_track_voices(1u));
        for (uint8_t i = 0; i < 4u; i++) {
            tiles_audio_engine_midi(OFF(CHORDS), (uint8_t)(48u + 4u * i), 0);
        }
        render(SECOND);
        render(SECOND);
        render(SECOND);
        CHECK(tiles_audio_engine_track_voices(1u) == 0u, "%s: a chord note hangs", SOUNDS[s]);
        tiles_audio_engine_set_live_track(TILES_AUDIO_TRACKS);

        /* From a loop: notes that start together are a chord, a run isn't. */
        for (uint32_t round = 0; round < 3u; round++) {
            for (uint8_t i = 0; i < 4u; i++) {
                tiles_audio_engine_midi(ON(LANE2), (uint8_t)(48u + 4u * i + round), 100);
            }
            render(SECOND / 10u);
            CHECK(tiles_audio_engine_track_voices(1u) == 4u * layers, "%s: a loop's chord has %u voices, want %u", SOUNDS[s],
                  tiles_audio_engine_track_voices(1u), 4u * layers);
            for (uint8_t i = 0; i < 4u; i++) {
                tiles_audio_engine_midi(OFF(LANE2), (uint8_t)(48u + 4u * i + round), 0);
            }
            render(SECOND);
            render(SECOND);
            render(SECOND);
            CHECK(tiles_audio_engine_track_voices(1u) == 0u, "%s: a loop's chord hangs", SOUNDS[s]);
        }
        for (uint8_t i = 0; i < 4u; i++) {
            tiles_audio_engine_midi(ON(LANE2), (uint8_t)(48u + 4u * i), 100);
            render(SECOND / 50u);
        }
        CHECK(tiles_audio_engine_track_voices(1u) == layers, "%s: a run on a one-note sound has %u voices", SOUNDS[s],
              tiles_audio_engine_track_voices(1u));
    }

    /* Past a track's voices the lowest held note stays, the oldest other goes. */
    reset();
    for (uint8_t i = 0; i < 10u; i++) {
        tiles_audio_engine_midi(ON(CHORDS), (uint8_t)(36u + 5u * i), 100);
        render(480u);
    }
    for (uint8_t i = 1; i < 10u; i++) {
        tiles_audio_engine_midi(OFF(CHORDS), (uint8_t)(36u + 5u * i), 0);
    }
    render(SECOND);
    CHECK(tiles_audio_engine_active_voices() == 1u, "the chord's lowest note gave way");
}

static void test_live_track_change(void) {
    tiles_audio_engine_init(12u, 307u, NULL);
    tiles_audio_engine_set_patch(0u, slot_of("gum"));  /* legato */
    tiles_audio_engine_set_patch(1u, slot_of("walnut")); /* legato */
    tiles_audio_engine_set_live_track(0u);
    tiles_audio_engine_midi(0x91, 40, 100);
    render(SECOND / 10u);
    tiles_audio_engine_set_live_track(1u);
    tiles_audio_engine_midi(0x92, 47, 100);
    render(SECOND / 10u);
    tiles_audio_engine_midi(0x81, 40, 0); /* held on track 1, let go on track 2 */
    tiles_audio_engine_midi(0x82, 47, 0);
    render(SECOND);
    render(SECOND);
    CHECK(tiles_audio_engine_active_voices() == 0u, "a note held through a track change still sounds");
    tiles_audio_engine_set_live_track(0u);
    tiles_audio_engine_midi(0x93, 45, 100);
    render(SECOND / 10u);
    tiles_audio_engine_midi(0x83, 45, 0);
    render(SECOND);
    render(SECOND);
    CHECK(tiles_audio_engine_active_voices() == 0u, "the note let go earlier came back");
    /* The worlds' channel plays the track it's given, whatever is live. */
    bool lane;
    tiles_audio_engine_set_world_track(1u);
    CHECK(tiles_audio_engine_track(10u, &lane) == 1u && !lane, "the worlds' notes on another track");
    tiles_audio_engine_set_world_track(3u);
    tiles_audio_engine_set_live_track(TILES_AUDIO_TRACKS);
}

/* Notes the other core helps with: the same sound, bit for bit, whichever
 * core renders them, in every engine. */
static uint32_t s_asked, s_every;
static void ring(void) {
    if (tiles_audio_engine_busy() || (s_every != 0u && s_asked++ % s_every == 0u)) {
        tiles_audio_engine_help();
    }
}

/* `cost` a voice: room for six either way, enough to share from four on. */
static uint32_t chord_hash(const char *sound, void (*helper)(void), uint32_t every, int notes, float *helped) {
    const uint32_t cost = 300u;
    reset();
    tiles_audio_engine_set_patch(1u, slot_of(sound));
    while (tiles_audio_engine_service(1000000u) != 0u) {
    }
    costs(cost);
    tiles_audio_engine_set_helper(helper);
    s_every = every;
    s_asked = 0u;
    uint32_t hash = 2166136261u;
    for (int i = 0; i < notes; i++) {
        tiles_audio_engine_midi((uint8_t)(0x90u | MELODIC), (uint8_t)(48 + 5 * i), 100);
    }
    for (int b = 0; b < 100; b++) {
        if (b == 60) {
            for (int i = 0; i < notes; i++) {
                tiles_audio_engine_midi((uint8_t)(0x80u | MELODIC), (uint8_t)(48 + 5 * i), 64);
            }
        }
        render(480u);
        for (uint32_t k = 0; k < 960u; k++) {
            hash = (hash ^ (uint32_t)s_buf[k]) * 16777619u;
        }
    }
    *helped = tiles_audio_engine_helped();
    tiles_audio_engine_set_helper(NULL);
    return hash;
}

/* Each in a process of its own: the notes' chance starts the same. */
static uint32_t chord_alone(const char *sound, void (*helper)(void), uint32_t every, int notes, float *helped) {
    struct {
        uint32_t hash;
        float helped;
    } got = {0u, -1.0f};
    int ends[2];
    if (pipe(ends) != 0) {
        return 0u;
    }
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        got.hash = chord_hash(sound, helper, every, notes, &got.helped);
        _exit(write(ends[1], &got, sizeof(got)) == (ssize_t)sizeof(got) ? 0 : 1);
    }
    close(ends[1]);
    CHECK(read(ends[0], &got, sizeof(got)) == (ssize_t)sizeof(got), "no answer from the other run");
    close(ends[0]);
    waitpid(child, NULL, 0);
    *helped = got.helped;
    return got.hash;
}

static void test_help(void) {
    /* strings, bars, supersaws, FM, a cloud, bubbles, a hybrid, a pulse, a loose sound */
    static const char *const k_sounds[] = {"drone", "glass", "silk", "ember", "future", "brass", "frost", "droplet", "chapel", "honey", "sunrise"};
    for (uint32_t k = 0; k < sizeof(k_sounds) / sizeof(k_sounds[0]); k++) {
        for (int notes = 1; notes <= 6; notes++) {
            float never, always, half;
            uint32_t a = chord_alone(k_sounds[k], ring, 0u, notes, &never);
            uint32_t b = chord_alone(k_sounds[k], ring, 1u, notes, &always);
            uint32_t c = chord_alone(k_sounds[k], ring, 2u, notes, &half);
            CHECK(a == b && b == c, "%s: %d notes sound different with help", k_sounds[k], notes);
            CHECK(notes < 5 || (always > 0.95f && never < 0.05f), "%s: helped %.2f, %.2f when never", k_sounds[k],
                  (double)always, (double)never);
        }
    }
    float helped;
    CHECK(chord_alone("drone", ring, 0u, 2, &helped) != chord_alone("drone", ring, 0u, 3, &helped),
          "the test can't tell two chords apart");
}

/* The tracks' sounds and effects kept over a power-off, as play_state.c saves them. */
static void test_kept_sounds(void) {
    static uint8_t kept[TILES_AUDIO_TRACKS][TILES_AUDIO_KEPT_BYTES], again[TILES_AUDIO_TRACKS][TILES_AUDIO_KEPT_BYTES];
    memset(kept, 7, sizeof(kept));
    CHECK(!tiles_audio_engine_kept(0u, kept[0]) && kept[0][0] == 7u, "a sound to keep before any started");
    tiles_audio_engine_init(48u, 307u, NULL);
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        CHECK(tiles_audio_engine_kept(t, kept[t]) && kept[t][0] == g_factory_track_default[t] + 1u, "track %u's first sound", t + 1u);
        for (uint8_t p = 0; p < TILES_FX_TRACK_PARAMS; p++) {
            CHECK(kept[t][1u + p] == 0u, "track %u's own effect %u reads changed", t + 1u, p);
        }
    }
    /* Other sounds, two effects moved: all of it back, and saved the same again. */
    static const char *const PICKED[TILES_AUDIO_TRACKS] = {"pluck", "piano", "cello", "frost"};
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        tiles_audio_engine_set_patch(t, slot_of(PICKED[t]));
    }
    tiles_audio_engine_set_fx(1u, TILES_FX_TRACK_REVERB, 0.77f);
    tiles_audio_engine_set_fx(3u, TILES_FX_TRACK_RESONATOR, 1.0f);
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        CHECK(tiles_audio_engine_kept(t, kept[t]), "track %u: nothing to keep", t + 1u);
    }
    tiles_audio_engine_start_with(kept[0]);
    tiles_audio_engine_init(48u, 307u, NULL);
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        CHECK(strcmp(tiles_audio_engine_track_name(t), PICKED[t]) == 0, "track %u starts on %s", t + 1u, tiles_audio_engine_track_name(t));
        CHECK(tiles_audio_engine_kept(t, again[t]) && memcmp(again[t], kept[t], sizeof(kept[t])) == 0, "track %u isn't kept the same again", t + 1u);
    }
    CHECK(fabsf(tiles_audio_engine_fx(1u, TILES_FX_TRACK_REVERB) - 0.77f) < 0.003f && tiles_audio_engine_fx(3u, TILES_FX_TRACK_RESONATOR) == 1.0f,
          "effects back at %.3f and %.3f", (double)tiles_audio_engine_fx(1u, TILES_FX_TRACK_REVERB),
          (double)tiles_audio_engine_fx(3u, TILES_FX_TRACK_RESONATOR));
    /* A sound no slot holds isn't kept. */
    static const uint8_t VOICE[155] = {0};
    CHECK(tiles_audio_engine_fm_load(1u, VOICE, "sent"), "no voice loaded");
    tiles_audio_engine_sound_use(1u);
    CHECK(!tiles_audio_engine_kept(1u, again[1]) && tiles_audio_engine_kept(0u, again[0]), "a sent voice is kept");
    /* An empty slot and one that never was: the first sounds, their own effects. */
    memset(kept, 0xFF, sizeof(kept));
    kept[0][0] = TILES_PRESET_SLOTS; /* the last slot + 1, empty */
    kept[2][0] = slot_of("silk") + 1u;
    tiles_audio_engine_init(48u, 307u, NULL);
    CHECK(tiles_audio_engine_patch(0u) == g_factory_track_default[0] && tiles_audio_engine_patch(1u) == g_factory_track_default[1],
          "a sound that is gone: slots %u and %u", tiles_audio_engine_patch(0u), tiles_audio_engine_patch(1u));
    CHECK(tiles_audio_engine_kept(0u, again[0]) && again[0][1] == 0u, "a gone sound's effects were used");
    CHECK(tiles_audio_engine_patch(2u) == slot_of("silk") && tiles_audio_engine_fx(2u, TILES_FX_TRACK_REVERB) == 1.0f, "an amount past full");
    /* Every factory sound in some mix of four: right, and none left silent for want of a bank. */
    for (uint32_t s = 0; s < TILES_PRESET_FACTORY_SLOTS; s++) {
        memset(kept, 0, sizeof(kept));
        bool there = true;
        for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            uint32_t slot = (s + t * 29u) % TILES_PRESET_FACTORY_SLOTS;
            kept[t][0] = (uint8_t)(slot + 1u);
            there = there && g_factory_presets[slot].name != NULL;
        }
        if (!there) {
            continue;
        }
        tiles_audio_engine_init(48u, 307u, NULL);
        for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            CHECK(tiles_audio_engine_patch(t) + 1u == kept[t][0], "slot %u isn't back on track %u", kept[t][0] - 1u, t + 1u);
            uint8_t ch = (uint8_t)(0xFu - t);
            tiles_audio_engine_midi((uint8_t)(0x90u | ch), 60u, 110u);
            double loudest = 0.0;
            for (uint32_t k = 0; k < 8u && loudest <= 1e-4; k++) {
                render(SECOND / 16u);
                double now = rms(SECOND / 16u);
                loudest = now > loudest ? now : loudest;
            }
            CHECK(loudest > 1e-4, "%s is silent on track %u", tiles_audio_engine_track_name(t), t + 1u);
            tiles_audio_engine_midi((uint8_t)(0x80u | ch), 60u, 64u);
            tiles_audio_engine_midi((uint8_t)(0xB0u | ch), 120u, 0u);
            render(SECOND / 32u);
        }
    }
    tiles_audio_engine_start_with(NULL);
}

/* What the motors read (feel.h): a played note as loud as it is, chopped
 * with it, gone with it; a sequencer's never; a drum its own. */
static void test_feel(void) {
    static int32_t out[96];
    tiles_audio_engine_init(12u, 307u, NULL);
    tiles_audio_engine_set_live_track(0u);
    float e = 1.0f, routes = 1.0f;
    CHECK(!tiles_audio_engine_feel(1u, 48u, &e, &routes) && e == 0.0f && routes == 0.0f, "felt with nothing played");
    uint8_t gate = 0u, sub = 0u;
    for (uint8_t i = 0; i < TILES_PRESET_FACTORY_SLOTS; i++) {
        gate = strcmp(g_factory_presets[i].name, "gate") == 0 ? i : gate;
        sub = strcmp(g_factory_presets[i].name, "sub") == 0 ? i : sub;
    }
    float swing[2];
    for (uint32_t k = 0; k < 2u; k++) {
        tiles_audio_engine_set_patch(0u, k == 0u ? gate : sub);
        tiles_audio_engine_midi(0x91u, 48u, 100u);
        float lo = 1e9f, hi = 0.0f;
        for (uint32_t ms = 0; ms < 1500u; ms++) {
            tiles_audio_engine_render(out, 48u);
            CHECK(tiles_audio_engine_feel(1u, 48u, &e, &routes), "a played note isn't felt");
            lo = ms > 500u && e < lo ? e : lo;
            hi = ms > 500u && e > hi ? e : hi;
        }
        swing[k] = sqrtf(hi / lo);
        CHECK(!tiles_audio_engine_feel(1u, 50u, &e, &routes), "another note felt");
        CHECK(tiles_audio_engine_feel(1u, TILES_FEEL_ANY_NOTE, &e, &routes), "any note of the channel");
        tiles_audio_engine_midi(0x81u, 48u, 0u);
        tiles_audio_engine_midi(0xB1u, 120u, 0u);
        for (uint32_t ms = 0; ms < 100u; ms++) {
            tiles_audio_engine_render(out, 48u);
        }
    }
    CHECK(swing[0] > 4.0f && swing[1] < 1.3f, "a chop swings %.1f, a steady bass %.1f", (double)swing[0], (double)swing[1]);
    tiles_audio_engine_midi((uint8_t)(0x90u | LANE1), 48u, 100u);
    for (uint32_t ms = 0; ms < 50u; ms++) {
        tiles_audio_engine_render(out, 48u);
    }
    CHECK(!tiles_audio_engine_feel(LANE1, 48u, &e, &routes), "a sequencer's note felt");
    tiles_audio_engine_set_live_track(TILES_AUDIO_TRACKS);
    printf("  feel: a chop %.0f times louder than its gaps, a steady bass level, only what is played\n", (double)swing[0]);
}

int main(void) {
    test_kept_sounds();
    test_live_track_change();
    test_bank_voice();
    test_try_wavetable();
    test_thinning();
    test_chords();
    test_silence_and_format();
    test_pitch_and_bend();
    test_release_and_sustain();
    test_pressure_and_velocity();
    test_tracks();
    test_voices();
    test_guard();
    test_reserve_follows_effects();
    test_reserve_counts_the_pass();
    test_fades_wait_when_full();
    test_silent_layer_rests();
    test_buried_tail_rests();
    test_ring();
    test_help();
    test_feel();
    if (s_failures) {
        printf("test_audio_engine: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_audio_engine: ok\n");
    return 0;
}
