/* A number gone bad (NaN, infinity) in a voice, an insert or a shared
 * effect: silenced within a block, and the next notes sound as ever. The
 * engine's source is included, to reach its state. */
#include "../src/audio/audio_engine.c"

#include <stdio.h>
#include <stdlib.h>

static int s_failures;
#define CHECK(cond, ...)                                \
    do {                                                \
        if (!(cond)) {                                  \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            s_failures++;                               \
        }                                               \
    } while (0)

#define SECOND 48000u
static uint8_t s_memory[TILES_FX_MEMORY_BYTES] __attribute__((aligned(4)));
static int32_t s_buf[2u * SECOND];

/* Renders, giving the loudest sample and the mean (a stuck level) of the last half. */
static double render(uint32_t frames, double *mean) {
    tiles_audio_engine_render(s_buf, frames);
    double pk = 0, sum = 0;
    for (uint32_t i = frames; i < 2u * frames; i++) {
        double v = (double)s_buf[i] / 2147483648.0;
        pk = fabs(v) > pk ? fabs(v) : pk;
        sum += v;
    }
    *mean = sum / frames;
    return pk;
}

/* A chord on every track, its loudness; then let go, to silence. */
static double play(double *left) {
    double mean;
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        tiles_audio_engine_midi((uint8_t)(0x90u | (15u - t)), (uint8_t)(48u + 7u * t), 100u);
    }
    double pk = render(SECOND / 2u, &mean);
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        tiles_audio_engine_midi((uint8_t)(0x80u | (15u - t)), (uint8_t)(48u + 7u * t), 64u);
    }
    for (uint32_t i = 0; i < 12u; i++) {
        *left = render(SECOND, &mean);
    }
    return pk;
}

static void start(void) {
    tiles_fx_init(s_memory);
    tiles_audio_engine_init(48, 307u, NULL);
}

static void check(const char *what, double normal) {
    double mean, left;
    double pk = render(SECOND / 10u, &mean);
    CHECK(fabs(mean) < 0.05, "%s: a level of %.2f stuck on the output (peak %.2f)", what, mean, pk);
    pk = play(&left);
    CHECK(pk > 0.5 * normal && pk < 2.0 * normal, "%s: the next chord peaks %.3f, want about %.3f", what, pk, normal);
    CHECK(left < 0.001, "%s: %.4f left after the notes", what, left);
}

int main(void) {
    double left;
    start();
    double normal = play(&left);
    CHECK(tiles_audio_engine_master().rescues == 0u, "clean notes counted as bad");
    printf("  a chord on every track peaks %.3f, leaves %.5f\n", normal, left);
    const float bad[] = {NAN, INFINITY, -INFINITY, 1e30f};
    uint32_t caught = 0;
    for (uint32_t b = 0; b < sizeof(bad) / sizeof(bad[0]); b++) {
        for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            start();
            double mean;
            tiles_audio_engine_midi((uint8_t)(0x90u | (15u - t)), 60u, 100u);
            (void)render(SECOND / 10u, &mean);
            for (uint32_t v = 0; v < TILES_AUDIO_VOICES; v++) {
                if (s_voice[v].state != VOICE_OFF) {
                    s_voice[v].gain = bad[b];
                    if (engine_of(&s_voice[v]) == SYNTH_ENGINE_WAVETABLE) {
                        s_voice[v].u.sv.right[0] = s_voice[v].u.sv.gain_l[0] = bad[b];
                    }
                }
            }
            (void)render(SECOND / 100u, &mean);
            tiles_audio_engine_midi((uint8_t)(0x80u | (15u - t)), 60u, 64u);
            caught += tiles_audio_engine_master().rescues; /* some clamp it away themselves */
            check("a voice", normal);
        }
        start();
        for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            s_insert[t].dc_y[0] = s_insert[t].tone[1] = bad[b];
        }
        (void)play(&left); /* these notes are the ones lost */
        CHECK(tiles_audio_engine_master().rescues > 0u, "an insert wasn't caught");
        check("an insert", normal);
        start();
        float in[BLOCK_FRAMES], l[BLOCK_FRAMES] = {0}, r[BLOCK_FRAMES] = {0};
        for (uint32_t i = 0; i < BLOCK_FRAMES; i++) {
            in[i] = bad[b];
        }
        for (uint32_t i = 0; i < 400u; i++) {
            tiles_fx_busses(in, in, in, in, l, r, BLOCK_FRAMES, 2.0f);
            tiles_fx_resonator(in, l, r, BLOCK_FRAMES);
        }
        check("the shared effects", normal);
        CHECK(tiles_audio_engine_master().rescues > 0u, "the shared effects weren't caught");
    }
    CHECK(caught > 0u, "no voice was caught");
    if (s_failures) {
        printf("test_rescue: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_rescue: ok\n");
    return 0;
}
