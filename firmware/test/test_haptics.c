/* The motors (services/haptics.c, feel_core.c) over a faked sound, power
 * and motor chips: a pad moves as its note does, the knock its sound wants,
 * drums, beats, and never more motors or starts than the power allows. */

#include "audio_engine.h"
#include "buttons.h"
#include "feel_core.h"
#include "haptics.h"
#include "pad_config.h"
#include "power.h"
#include "usb_audio.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

uint32_t g_now_ms = 1000u;

/* ---- the faked board ---- */
static float s_motor[TILES_NUM_PADS + 1u];
static uint32_t s_writes, s_start_at[256], s_starts;
static uint8_t s_most = 4u;
static tiles_pca9685_t s_chip[2] = {{NULL, 0x40u}, {NULL, 0x41u}};

tiles_pca9685_t *tiles_buttons_pca9685_for_addr(uint8_t addr) { return &s_chip[addr == 0x41u]; }
static void wrote(tiles_pca9685_t *d, uint8_t channel, float level) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        const tiles_pad_config_t *c = board_pad_config(pad);
        if (c->haptic.pca9685_i2c_addr == d->addr && c->haptic.channel == channel) {
            if (s_motor[pad] == 0.0f && level > 0.5f && s_starts < 256u) {
                s_start_at[s_starts++] = g_now_ms;
            }
            s_motor[pad] = level;
        }
    }
    s_writes++;
}
bool tiles_pca9685_set_channel_full(tiles_pca9685_t *d, uint8_t ch, bool on) { return wrote(d, ch, on ? 1.0f : 0.0f), true; }
bool tiles_pca9685_set_pwm(tiles_pca9685_t *d, uint8_t ch, uint16_t on, uint16_t off) {
    return (void)on, wrote(d, ch, (float)off / 4095.0f), true;
}
tiles_power_state_t tiles_power_get_state(void) { return (tiles_power_state_t){.max_haptic_voices = s_most}; }

/* ---- the faked sound ---- */
static bool s_synth = true, s_sounds = true;
static float s_level, s_routes, s_drum_level;
static tiles_feel_t s_feel = {1.0f, 1.0f, 0.5f};
bool tiles_usb_audio_started(void) { return s_synth; }
bool tiles_audio_engine_feel(uint8_t channel, uint8_t note, float *e, float *routes) {
    (void)note;
    *e = s_sounds && channel == 2u ? s_level * s_level : 0.0f;
    *routes = s_sounds && channel == 2u ? s_routes : 0.0f;
    return s_sounds;
}
tiles_feel_t tiles_audio_engine_feel_sound(uint8_t channel) { return (void)channel, s_feel; }
float tiles_audio_engine_feel_drum(uint8_t drum) { return (void)drum, s_drum_level * s_drum_level; }

static void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 2u) {
        g_now_ms += 2u;
        tiles_haptics_scan();
    }
}
static uint8_t turning(void) {
    uint8_t n = 0u;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        n += s_motor[pad] > 0.0f ? 1u : 0u;
    }
    return n;
}
/* In motors at full power. */
static float power(void) {
    float sum = 0.0f;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        sum += s_motor[pad];
    }
    return sum;
}
/* No more than four motors' worth and a little: a pass over it, as notes make room for
 * others, never two. */
static bool within(void) {
    static uint32_t over;
    over = power() > 4.3f ? over + 1u : 0u;
    return over < 2u && power() <= 5.5f;
}
static void fresh(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        tiles_haptics_stop(pad);
    }
    run(200u);
    assert(turning() == 0u);
    s_starts = s_writes = 0u;
    s_level = s_routes = s_drum_level = 0.0f;
    s_feel = (tiles_feel_t){1.0f, 1.0f, 0.5f};
    s_most = 4u;
    s_synth = s_sounds = true;
}
static void starts_apart(uint32_t together) {
    for (uint32_t i = together; i < s_starts; i++) {
        assert(s_start_at[i] - s_start_at[i - together] >= 14u);
    }
}

static void test_follows(void) {
    /* A chop: the drive is strong on each note of it and gone between. */
    fresh();
    tiles_haptics_trigger_note(8u, 100u, 2u, 48u);
    assert(s_motor[8] == 1.0f); /* the knock */
    run(60u);
    tiles_haptics_set_sustain_level(8u, 64u);
    for (uint32_t k = 0; k < 16u; k++) {
        float on = 0.0f, off = 1.0f;
        s_level = 0.3f;
        for (uint32_t i = 0; i < 31u; i++) { run(2u), on = fmaxf(on, s_motor[8]); }
        s_level = 0.002f;
        for (uint32_t i = 0; i < 31u; i++) { run(2u), off = fminf(off, s_motor[8]); }
        assert(k == 0u || (on > 0.5f && off == 0.0f));
    }
    starts_apart(1u);
    /* A tail that has died away: nothing, whatever the finger does. */
    s_level = 0.0f;
    tiles_haptics_set_sustain_level(8u, 127u);
    s_feel.follow = 0.5f;
    run(600u);
    assert(s_motor[8] == 0.0f);
    /* Let go: off at once. */
    s_level = 0.3f;
    run(300u);
    assert(s_motor[8] > 0.3f);
    tiles_haptics_stop(8u);
    assert(s_motor[8] == 0.0f);
    printf("  follows: a chop pulses the pad, a dead tail leaves it still\n");
}

static void test_hand(void) {
    /* A steady sound: pressing harder is felt, and it is never held at more than the heat allows. */
    fresh();
    s_level = 0.3f;
    tiles_haptics_trigger_note(8u, 100u, 2u, 48u);
    run(800u);
    float light = s_motor[8];
    tiles_haptics_set_sustain_level(8u, 127u);
    run(1000u);
    assert(light > 0.2f && s_motor[8] > light + 0.1f && s_motor[8] <= 0.61f);
    /* No sound of its own (controller mode): the hand's, as ever. */
    fresh();
    s_synth = false;
    tiles_haptics_trigger_note(8u, 127u, 2u, 48u);
    run(60u);
    tiles_haptics_set_sustain_level(8u, 127u);
    run(300u);
    assert(fabsf(s_motor[8] - 0.6f) < 0.01f);
    printf("  the hand: harder is stronger; controller mode as it was\n");
}

static void test_settings(void) {
    /* Strike: none, a little, all. */
    uint32_t lasted[3];
    for (uint32_t i = 0; i < 3u; i++) {
        fresh();
        s_feel.strike = 0.5f * (float)i;
        tiles_haptics_trigger_note(8u, 100u, 2u, 48u);
        uint32_t t0 = g_now_ms;
        while (s_motor[8] > 0.0f) {
            run(2u);
        }
        lasted[i] = g_now_ms - t0;
    }
    assert(lasted[0] == 0u && lasted[1] > 20u && lasted[1] < 36u && lasted[2] >= 44u && lasted[2] <= 48u);
    /* A route alone moves it; trying a feel reaches a held note. */
    fresh();
    s_feel = (tiles_feel_t){0.0f, 0.0f, 0.0f};
    s_level = 0.3f;
    tiles_haptics_trigger_note(8u, 1u, 2u, 48u);
    run(300u);
    assert(s_motor[8] == 0.0f);
    s_routes = 0.8f;
    run(300u);
    assert(s_motor[8] > 0.4f);
    s_routes = NAN;
    run(300u);
    assert(s_motor[8] == 0.0f);
    s_routes = 0.0f;
    tiles_haptics_try_feel(&(tiles_feel_t){0.0f, 1.0f, 0.0f});
    run(300u);
    assert(s_motor[8] > 0.2f);
    tiles_haptics_try_feel(NULL);
    printf("  settings: the knock from none to whole, a route's own, a feel tried live\n");
}

static void test_power(void) {
    /* Ten notes at once on USB: four motors' power at most, and in the end
     * all ten turn, as strongly as each other. */
    fresh();
    s_level = 0.3f;
    for (uint8_t pad = 1u; pad <= 10u; pad++) {
        tiles_haptics_trigger_note(pad, 127u, 2u, 48u);
        tiles_haptics_set_sustain_level(pad, 127u);
    }
    float most = 0.0f;
    for (uint32_t i = 0; i < 400u; i++) {
        run(2u);
        for (uint8_t pad = 1u; pad <= 10u; pad++) {
            tiles_haptics_set_sustain_level(pad, 127u);
        }
        most = fmaxf(most, power());
        assert(within());
    }
    assert(most > 3.0f && turning() == 10u);
    for (uint8_t pad = 2u; pad <= 10u; pad++) {
        assert(fabsf(s_motor[pad] - s_motor[1]) < 0.05f && s_motor[pad] > 0.3f);
    }
    /* One more: its whole knock, the others down for it and back. */
    float held = s_motor[1];
    tiles_haptics_trigger_note(11u, 127u, 2u, 48u);
    assert(s_motor[11] == 1.0f && s_motor[1] > 0.5f * held && power() <= 4.1f);
    run(200u);
    assert(fabsf(s_motor[1] - held) < 0.06f);
    /* The same with the sound made elsewhere. */
    fresh();
    s_synth = false;
    for (uint8_t pad = 1u; pad <= 10u; pad++) {
        tiles_haptics_trigger_note(pad, 127u, 2u, 48u);
    }
    for (uint32_t i = 0; i < 300u; i++) {
        run(2u);
        for (uint8_t pad = 1u; pad <= 10u; pad++) {
            tiles_haptics_set_sustain_level(pad, 127u);
        }
        assert(within());
    }
    assert(turning() == 10u && fabsf(s_motor[10] - s_motor[1]) < 0.02f);
    fresh();
    s_level = 0.3f;
    for (uint8_t pad = 1u; pad <= 4u; pad++) {
        tiles_haptics_trigger_note(pad, 127u, 2u, 48u);
    }
    run(400u);
    /* Four pads pulsing together: small changes one write a pass, and cold
     * motors never start on top of each other. */
    s_writes = s_starts = 0u;
    for (uint32_t i = 0; i < 1000u; i++) {
        uint32_t before = s_writes;
        s_level = i / 125u % 2u != 0u ? 0.3f : 0.0f;
        run(2u);
        assert(s_writes - before <= 4u);
    }
    starts_apart(1u);
    /* No power, no motors. */
    fresh();
    s_most = 0u;
    tiles_haptics_trigger_note(8u, 127u, 2u, 48u);
    tiles_haptics_beat(0xFFu, 0u, true);
    run(100u);
    assert(turning() == 0u);
    printf("  power: 4 motors' worth on USB, shared evenly by ten, their starts apart\n");
}

static void test_drums(void) {
    /* A hit: full power until up to speed, over by itself, as strong each time. */
    fresh();
    tiles_haptics_set_intensity(0.72f);
    float speed = 0.0f, low = 1.0f, top = 0.0f;
    for (uint32_t hit = 0; hit < 8u; hit++) { /* sixteenths at 166 BPM */
        tiles_haptics_trigger_drum(5u, 100u, 2u);
        assert(s_motor[5] == 1.0f);
        top = 0.0f, low = 1.0f;
        for (uint32_t i = 0; i < 45u; i++) {
            run(2u);
            speed += (s_motor[5] - speed) * 2.0f / 30.0f;
            top = fmaxf(top, speed), low = fminf(low, speed);
        }
        assert(top > 0.64f && low < 0.4f * top);
    }
    assert(s_motor[5] == 0.0f);
    tiles_haptics_set_intensity(1.0f);

    /* Then it turns as long as the drum rings, a long one long, a short one short, ever softer. */
    uint32_t lasted[2];
    for (uint32_t d = 0; d < 2u; d++) {
        fresh();
        tiles_haptics_trigger_drum(13u, 110u, (uint8_t)d);
        uint32_t t0 = g_now_ms, last = t0;
        float was = 1.0f;
        s_drum_level = 0.05f; /* a quiet one as strong */
        for (uint32_t i = 0; i < 500u; i++) {
            run(2u);
            s_drum_level *= d == 0u ? 0.99f : 0.8f;
            last = s_motor[13] > 0.0f ? g_now_ms : last;
            assert(s_motor[13] <= was + 0.03f);
            was = s_motor[13];
        }
        lasted[d] = last - t0;
    }
    assert(lasted[0] > 300u && lasted[1] < 80u && lasted[1] >= 40u);

    /* The finger leaves: never the knock, but the tail ends. */
    fresh();
    s_drum_level = 0.3f;
    tiles_haptics_trigger_drum(13u, 110u, 0u);
    run(10u);
    tiles_haptics_drum_over(13u);
    assert(s_motor[13] > 0.6f);
    run(20u);
    assert(s_motor[13] > 0.6f);
    run(60u);
    assert(s_motor[13] == 0.0f && tiles_haptics_pad_stats(13u).phase == 0u);
    tiles_haptics_trigger_drum(13u, 110u, 0u);
    run(150u);
    assert(s_motor[13] > 0.5f);
    tiles_haptics_drum_over(13u);
    assert(s_motor[13] == 0.0f);

    /* The tape plays it too: the hand's own only dies away. */
    fresh();
    s_drum_level = 0.3f;
    tiles_haptics_trigger_drum(13u, 110u, 0u);
    for (uint32_t i = 0; i < 60u; i++) { run(2u), s_drum_level *= 0.985f; }
    float before = s_motor[13];
    tiles_haptics_drum_replayed(13u);
    s_drum_level = 0.3f;
    run(100u);
    /* its speed holds, so its drive comes back up from leading the fall, no more */
    assert(before > 0.2f && s_motor[13] > 0.0f && s_motor[13] <= before + 0.15f);
    /* And on another screen it's over. */
    tiles_haptics_set_screen(9u);
    run(4u);
    assert(s_motor[13] == 0.0f && tiles_haptics_pad_stats(13u).phase == 0u);
    tiles_haptics_set_screen(0u);
    s_drum_level = 0.0f;
    printf("  drums: a long one %u ms, a short one %u ms\n", (unsigned)lasted[0], (unsigned)lasted[1]);
    printf("  drums: a hit to %.2f of full speed, down to %.2f between sixteenths\n", (double)top, (double)low);
}
static void test_its_own(void) {
    /* Another screen: a held note is quiet there and back with its own. */
    fresh();
    s_level = 0.3f;
    tiles_haptics_trigger_note(8u, 100u, 2u, 48u);
    run(200u);
    assert(s_motor[8] > 0.2f);
    tiles_haptics_set_screen(9u);
    run(4u);
    assert(turning() == 0u);
    run(500u);
    assert(turning() == 0u);
    tiles_haptics_set_screen(0u);
    run(200u);
    assert(s_motor[8] > 0.2f);
    /* The same for the hand's own, and what begins on the new screen is felt there. */
    fresh();
    tiles_haptics_trigger_kick(8u, 100u);
    tiles_haptics_set_sustain_level(8u, 100u);
    run(300u);
    assert(s_motor[8] > 0.1f);
    tiles_haptics_set_screen(9u);
    run(4u);
    assert(turning() == 0u);
    tiles_haptics_trigger_kick(7u, 100u);
    tiles_haptics_set_sustain_level(7u, 100u);
    run(300u);
    assert(s_motor[7] > 0.1f && s_motor[8] == 0.0f);
    tiles_haptics_set_screen(0u);
    printf("  a pad's own: whole on its screen, still on any other\n");
}

static void test_beat(void) {
    /* On USB: four pads, a finger's own first, the middle of them on the beat. */
    fresh();
    tiles_haptics_beat(1u << 2, 62u, false); /* a finger rests on pad 3 */
    uint32_t beat = g_now_ms + 62u, first = 0u, last = 0u;
    uint8_t most = 0u;
    for (uint32_t i = 0; i < 100u; i++) {
        run(2u);
        if (turning() > 0u) {
            first = first == 0u ? g_now_ms : first;
            last = g_now_ms;
            assert(i > 60u || s_motor[3] > 0.0f || g_now_ms > first + 38u);
        }
        most = turning() > most ? turning() : most;
    }
    assert(most >= 3u && most <= 4u && s_starts == 4u && first >= beat - 46u && first < beat && last > beat + 20u);
    starts_apart(1u);
    /* Over a held note: full on the beat, then the note again. */
    fresh();
    s_level = 0.3f;
    tiles_haptics_trigger_note(8u, 100u, 2u, 48u);
    run(800u);
    float before = s_motor[8];
    tiles_haptics_beat(1u << 7, 0u, true);
    run(30u);
    assert(s_motor[8] == 1.0f);
    run(200u);
    assert(fabsf(s_motor[8] - before) < 0.05f && turning() == 1u);
    /* Notes on every motor there is: only those a finger is on. */
    for (uint8_t pad = 9u; pad <= 11u; pad++) {
        tiles_haptics_trigger_note(pad, 100u, 2u, 48u);
    }
    run(800u);
    tiles_haptics_beat(0xFu << 7, 62u, true);
    for (uint32_t i = 0; i < 100u; i++) {
        run(2u);
        assert(within());
    }
    /* Notes struck into a beat: it lets go of its pads, the notes get theirs. */
    for (uint32_t when = 0; when < 90u; when += 6u) {
        fresh();
        s_level = 0.3f;
        tiles_haptics_beat(0u, 62u, true);
        run(when);
        for (uint8_t pad = 2u; pad <= 5u; pad++) {
            tiles_haptics_trigger_note(pad, 110u, 2u, 48u);
            assert(within());
        }
        for (uint32_t i = 0; i < 150u; i++) {
            run(2u);
            assert(within());
        }
        assert(s_motor[2] > 0.0f && s_motor[3] > 0.0f && s_motor[4] > 0.0f && s_motor[5] > 0.0f);
    }
    /* With no motor free on its time a beat is left out: never late and short. */
    fresh();
    for (uint8_t pad = 2u; pad <= 5u; pad++) {
        tiles_haptics_trigger_note(pad, 110u, 2u, 48u);
    }
    tiles_haptics_beat(0xFu << 8, 0u, false);
    uint32_t felt[4] = {0u, 0u, 0u, 0u}, some = 0u;
    for (uint32_t i = 0; i < 100u; i++) {
        run(2u);
        for (uint32_t k = 0; k < 4u; k++) {
            felt[k] += s_motor[9u + k] > 0.0f ? 2u : 0u;
        }
    }
    for (uint32_t k = 0; k < 4u; k++) {
        assert(felt[k] == 0u || (felt[k] >= 38u && felt[k] <= 42u));
        some += felt[k] != 0u ? 1u : 0u;
    }
    assert(some >= 1u && some < 4u);
    /* On the adapter: eight, in pairs. */
    fresh();
    s_most = 12u;
    tiles_haptics_beat(0u, 62u, true);
    run(260u);
    assert(s_starts == 8u && turning() == 0u);
    starts_apart(2u);
    /* Asleep: silent, and at once. */
    tiles_haptics_beat(0u, 0u, true);
    run(20u);
    assert(turning() > 0u);
    tiles_haptics_set_sleep_silenced(true);
    assert(turning() == 0u);
    run(100u);
    tiles_haptics_beat(0u, 0u, true);
    run(100u);
    assert(turning() == 0u);
    tiles_haptics_set_sleep_silenced(false);
    printf("  beat: under the fingers first, on time, over notes, 4 on USB and 8 on the adapter\n");
}

/* At the strength a board starts with: full power until the motor is up to
 * speed, then the strength; and no click where a finger lands while the
 * beat is felt. */
static void test_starts(void) {
    fresh();
    tiles_haptics_set_intensity(0.72f);
    tiles_haptics_trigger_kick(4u, 127u);
    run(8u);
    assert(s_motor[4] == 1.0f);
    run(6u);
    assert(fabsf(s_motor[4] - 0.72f) < 0.01f);
    fresh();
    tiles_haptics_beat(1u << 3, 0u, true);
    uint32_t full = 0u, rest = 0u;
    for (uint32_t i = 0; i < 100u; i++) {
        run(2u);
        full += s_motor[4] == 1.0f ? 2u : 0u;
        rest += s_motor[4] > 0.0f && s_motor[4] < 1.0f ? 2u : 0u;
        assert(s_motor[4] == 0.0f || s_motor[4] == 1.0f || fabsf(s_motor[4] - 0.72f) < 0.01f);
    }
    assert(full >= 36u && full <= 42u && full + rest >= 72u && full + rest <= 78u && turning() == 0u);
    /* A low strength: a shorter start. Off: nothing. */
    tiles_haptics_set_intensity(0.24f);
    tiles_haptics_beat(1u << 3, 0u, true);
    run(6u);
    assert(s_motor[4] == 1.0f);
    run(6u);
    assert(s_motor[4] < 0.25f && s_motor[4] > 0.2f);
    run(200u);
    tiles_haptics_set_intensity(0.0f);
    tiles_haptics_beat(1u << 3, 0u, true);
    tiles_haptics_trigger_kick(9u, 127u);
    run(6u);
    assert(turning() == 0u);
    tiles_haptics_set_intensity(1.0f);
    fresh();
    tiles_haptics_touch_clicks(false);
    tiles_haptics_trigger_touch_pulse(5u);
    assert(turning() == 0u && tiles_haptics_pad_stats(5u).phase == 0u);
    tiles_haptics_trigger_kick(5u, 100u); /* a strike goes on */
    assert(s_motor[5] == 1.0f);
    fresh();
    tiles_haptics_touch_clicks(true);
    tiles_haptics_trigger_touch_pulse(5u);
    assert(s_motor[5] == 1.0f);
    run(40u);
    printf("  starts: %u ms at full power, then the strength; no click under the beat\n", (unsigned)full);
}

int main(void) {
    tiles_haptics_init();
    test_follows();
    test_hand();
    test_settings();
    test_power();
    test_drums();
    test_its_own();
    test_beat();
    test_starts();
    printf("haptics: OK\n");
    return 0;
}
