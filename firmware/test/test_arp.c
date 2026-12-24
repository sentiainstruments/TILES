/* Host test for services/arp.c: the Arp layout's notes out, at the tempo with
 * the clock stopped and on the song's grid, and nothing left sounding.
 * See test/README.md. */
#include "arp.h"

#include "cv_gate.h"
#include "light_effects.h"
#include "midi_out.h"

#include <assert.h>
#include <stdio.h>

uint32_t g_now_ms;
static int s_sounding[128], s_ons, s_last_on, s_lit;
static uint32_t s_on_ms[64];
static tiles_midi_clock_state_t s_clock;

void tiles_midi_note_on(uint8_t channel, uint8_t note, uint8_t velocity) {
    assert(channel == note - 58u && velocity != 0u); /* each pad's own channel */
    s_sounding[note]++;
    s_last_on = note;
    s_on_ms[s_ons++ % 64] = g_now_ms;
}
void tiles_midi_note_off(uint8_t channel, uint8_t note, uint8_t release_velocity) {
    (void)release_velocity;
    assert(channel == note - 58u);
    s_sounding[note]--;
    assert(s_sounding[note] >= 0);
}
void tiles_cv_gate_note_on(uint8_t note, uint8_t velocity) { (void)note, (void)velocity; }
void tiles_cv_gate_note_off(uint8_t note) { (void)note; }
void tiles_fx_playback_hit(uint8_t pad, uint8_t velocity, uint32_t now_ms) { (void)velocity, (void)now_ms, s_lit = pad; }
float tiles_midi_clock_get_ms_per_beat(void) { return 500.0f; } /* 120 BPM: an eighth is 250 ms */

/* As expression.c does it: pad p plays note 59 + p on channel p + 1. */
static void press(uint8_t pad) {
    if (tiles_arp_note_on(pad, (uint8_t)(pad + 1u), (uint8_t)(59u + pad), 100u)) {
        tiles_midi_note_on((uint8_t)(pad + 1u), (uint8_t)(59u + pad), 100u);
    }
}
static void let_go(uint8_t pad) {
    if (tiles_arp_note_off(pad)) {
        tiles_midi_note_off((uint8_t)(pad + 1u), (uint8_t)(59u + pad), 0u);
    }
}
static int sounding(void) {
    int n = 0;
    for (int i = 0; i < 128; i++) {
        n += s_sounding[i];
    }
    return n;
}
static void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
        g_now_ms++;
        if (s_clock.running) {
            s_clock.song_pulse = g_now_ms * 24u / 500u;
        }
        tiles_arp_play(s_clock);
        s_clock.start_edge = false;
        assert(sounding() <= 1);
    }
}

int main(void) {
    /* Off: the pads' own notes, both ends. */
    press(1u);
    assert(s_ons == 1 && sounding() == 1);
    let_go(1u);
    assert(sounding() == 0);

    /* Stopped: the first press at once, then an eighth apart, lowest up. */
    tiles_arp_set_on(true);
    run(1000u);
    s_ons = 0;
    uint32_t t0 = g_now_ms;
    press(8u);
    press(3u);
    press(5u);
    assert(s_ons == 1 && s_last_on == 67);
    run(1100u);
    assert(s_ons == 5 && s_last_on == 62 && s_lit == 3); /* 67, 62, 64, 67, 62 */
    for (int i = 0; i < 5; i++) {
        uint32_t at = t0 + (uint32_t)i * 250u;
        assert(s_on_ms[i] + 2u >= at && s_on_ms[i] <= at + 22u); /* within a pulse */
    }
    let_go(8u);
    let_go(3u);
    let_go(5u);
    assert(sounding() == 0);
    run(1000u);
    assert(s_ons == 5);

    /* The song starts under held notes: on its eighths from there. */
    press(1u);
    press(2u);
    run(130u);
    g_now_ms = 100000u; /* on the song's grid */
    s_clock = (tiles_midi_clock_state_t){.running = true, .start_edge = true, .song_pulse = 100000u * 24u / 500u};
    s_ons = 0;
    run(1010u);
    assert(s_ons >= 4 && s_ons <= 5);
    for (int i = 1; i < s_ons; i++) {
        assert(s_on_ms[i] % 250u <= 22u);
    }

    /* Another layout under held fingers: silent, and their lifts end nothing twice. */
    tiles_arp_set_on(false);
    assert(sounding() == 0 && tiles_arp_sounding_pad() == 0u);
    let_go(1u);
    let_go(2u);
    assert(sounding() == 0);
    printf("test_arp: ok\n");
    return 0;
}
