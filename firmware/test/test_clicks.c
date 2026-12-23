/* No cracks: every factory sound struck from silence, struck again and
 * again, and switched to the next sound with two notes held. A crack is a
 * jump far over the sound's own edges around it: the second difference's
 * peak in a millisecond, against the 3-25 ms on either side. */
#include "audio_engine.h"
#include "presets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define MS 48u
#define MAX_MS 1400u
/* Over both, it's a crack: a bright strike is under 3 times what follows. */
#define TIMES 3.5f
#define FLOOR 0.045f /* of the sound's peak, -27 dB */

static float s_edge[MAX_MS], s_peak;
static uint32_t s_ms;
static float s_x1[2], s_x2[2];

static void run(uint32_t ms) {
    int32_t b[2u * MS];
    for (uint32_t m = 0; m < ms && s_ms < MAX_MS; m++) {
        if ((tiles_audio_engine_service(400u) & 2u) != 0u) {
            tiles_audio_engine_sound_use(1u); /* its wavetable is ready */
        }
        tiles_audio_engine_render(b, MS);
        float edge = 0.0f;
        for (uint32_t i = 0; i < 2u * MS; i++) {
            float x = (float)b[i] / 2147483648.0f, d = fabsf(x - 2.0f * s_x1[i & 1u] + s_x2[i & 1u]);
            s_x2[i & 1u] = s_x1[i & 1u];
            s_x1[i & 1u] = x;
            edge = d > edge ? d : edge;
            s_peak = fabsf(x) > s_peak ? fabsf(x) : s_peak;
        }
        s_edge[s_ms++] = edge;
    }
}

static int cracks(const char *name, const char *when) {
    int found = 0;
    for (uint32_t m = 0; m < s_ms; m++) {
        float around = 1e-9f;
        for (uint32_t k = 3; k <= 25u; k++) {
            around = m >= k && s_edge[m - k] > around ? s_edge[m - k] : around;
            around = m + k < s_ms && s_edge[m + k] > around ? s_edge[m + k] : around;
        }
        if (s_edge[m] > TIMES * around && s_edge[m] > FLOOR * s_peak) {
            printf("FAIL: %s, %s: a crack at %u ms, %.1f times its surroundings, %.0f dB\n", name, when, m,
                   s_edge[m] / around, 20.0f * log10f(s_edge[m] / s_peak));
            found++;
        }
    }
    return found;
}

static void fresh(uint8_t slot) {
    tiles_audio_engine_init(MS, 307u, NULL);
    tiles_audio_engine_set_patch(1u, slot);
    static const uint8_t k_wet[] = {TILES_FX_TRACK_REVERB, TILES_FX_TRACK_DELAY, TILES_FX_TRACK_CHORUS,
                                    TILES_FX_TRACK_RESONATOR, TILES_FX_TRACK_PUMP};
    for (uint32_t i = 0; i < sizeof(k_wet); i++) {
        tiles_audio_engine_set_fx(1u, k_wet[i], 0.0f); /* nothing to hide behind */
    }
    memset(s_x1, 0, sizeof(s_x1));
    memset(s_x2, 0, sizeof(s_x2));
    s_ms = 0;
    s_peak = 0.0f;
    run(50u);
}

int main(void) {
    int bad = 0;
    tiles_presets_init(NULL);
    for (uint8_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
        char name[TILES_PRESET_NAME_MAX + 1u];
        uint8_t note = tiles_preset_name(slot, name) == TILES_TAG_BASS ? 36u : 60u;
        fresh(slot);
        for (uint32_t i = 0; i < 6u; i++) {
            tiles_audio_engine_midi(0x91, note, 100);
            run(90u);
            tiles_audio_engine_midi(0x81, note, 64);
            run(35u);
        }
        bad += cracks(name, "struck again and again");
        fresh(slot);
        tiles_audio_engine_midi(0x91, note, 100);
        tiles_audio_engine_midi(0x92, (uint8_t)(note + 7u), 100);
        run(300u);
        if (tiles_audio_engine_sound_load(1u, (uint8_t)((slot + 1u) % TILES_PRESET_FACTORY_SLOTS)) == TILES_SOUND_READY) {
            tiles_audio_engine_sound_use(1u);
        }
        run(200u);
        bad += cracks(name, "another sound picked under it");
    }
    printf(bad ? "test_clicks: %d crack(s)\n" : "test_clicks: ok\n", bad);
    return bad != 0;
}
