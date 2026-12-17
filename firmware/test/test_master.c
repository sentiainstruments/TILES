/* The master (audio/master.c): clean below the threshold, the ceiling
 * never passed, the detector deaf to the lowest bass, 0.5 ms late. */
#include "master.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failures;
#define CHECK(cond, ...)                                     \
    do {                                                     \
        if (!(cond)) {                                       \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);      \
            printf(__VA_ARGS__);                             \
            printf("\n");                                    \
            s_failures++;                                    \
        }                                                    \
    } while (0)

#define FS 48000u
#define N (FS * 2u)
static float s_l[N], s_r[N];

static void run(void) {
    tiles_master_init();
    for (uint32_t i = 0; i < N; i += 16u) {
        tiles_master_process(&s_l[i], &s_r[i], 16u);
    }
}

static void sine(float hz, float amp) {
    for (uint32_t i = 0; i < N; i++) { /* in double, the phase wrapped: a clean test tone */
        double ph = fmod((double)hz * i / FS, 1.0);
        s_l[i] = s_r[i] = (float)(amp * sin(2.0 * 3.14159265358979 * ph));
    }
}

/* Over the last second: the fundamental's amplitude and everything else's
 * (by fitting the sine at hz), the peak. */
static void measure(float hz, double *fund, double *rest, double *peak) {
    double c = 0, s = 0, e = 0, pk = 0;
    for (uint32_t i = FS; i < N; i++) {
        double w = 2.0 * 3.14159265358979 * hz * i / FS;
        c += s_l[i] * cos(w);
        s += s_l[i] * sin(w);
        e += (double)s_l[i] * s_l[i];
        pk = fabs(s_l[i]) > pk ? fabs(s_l[i]) : pk;
    }
    double a = 2.0 * sqrt(c * c + s * s) / FS;
    *fund = a;
    *rest = sqrt(fabs(e / FS - a * a / 2.0)) * sqrt(2.0);
    *peak = pk;
}

static void test_clean(void) {
    double f, rest, pk;
    sine(1000.0f, 0.03f); /* -30 dBFS: a quiet note */
    run();
    measure(1000.0f, &f, &rest, &pk);
    double gain = 20.0 * log10(f / 0.03);
    printf("  -30 dBFS: gain %+.2f dB, THD+N %.4f %%, compressor %.2f dB\n", gain, 100.0 * rest / f,
           (double)tiles_master_comp_gr_db());
    CHECK(fabs(gain - 2.0) < 0.1, "quiet sine gained %.2f dB, want the makeup's +2", gain);
    CHECK(rest / f < 1e-4, "quiet sine THD+N %.4f %%", 100.0 * rest / f);

    sine(1000.0f, 0.5f); /* -6 dBFS: a loud mix */
    run();
    measure(1000.0f, &f, &rest, &pk);
    printf("  -6 dBFS: out %.1f dBFS, THD+N %.3f %%, compressor %.1f dB, limiter %.1f dB, peak %.4f\n",
           20.0 * log10(f), 100.0 * rest / f, (double)tiles_master_comp_gr_db(), (double)tiles_master_limit_gr_db(), pk);
    CHECK(pk <= TILES_MASTER_CEILING + 1e-6, "loud sine peaked %.4f", pk);
    CHECK(tiles_master_comp_gr_db() > 1.0f, "the compressor didn't work on a loud mix");
    CHECK(rest / f < 0.01, "loud sine THD+N %.3f %%", 100.0 * rest / f);
}

static void test_ceiling(void) {
    srand(7);
    for (uint32_t i = 0; i < N; i++) {
        float burst = (i / 2400u) % 3u == 0u ? 4.0f : 0.05f; /* +12 dBFS bursts */
        s_l[i] = burst * ((float)rand() / (float)RAND_MAX * 2.0f - 1.0f);
        s_r[i] = burst * ((float)rand() / (float)RAND_MAX * 2.0f - 1.0f);
    }
    run();
    double pk = 0;
    for (uint32_t i = 0; i < N; i++) {
        pk = fabs(s_l[i]) > pk ? fabs(s_l[i]) : pk;
        pk = fabs(s_r[i]) > pk ? fabs(s_r[i]) : pk;
        CHECK(isfinite(s_l[i]) && isfinite(s_r[i]), "not finite at %u", i);
    }
    printf("  +12 dBFS bursts: peak %.4f (ceiling %.4f)\n", pk, (double)TILES_MASTER_CEILING);
    CHECK(pk <= TILES_MASTER_CEILING + 1e-6, "bursts peaked %.4f", pk);
}

/* One hit over the ceiling, then a quiet tone: the limiter lets go fully
 * and stops counting samples as limited. */
static void test_limiter_lets_go(void) {
    sine(1000.0f, 0.01f);
    for (uint32_t i = 0; i < FS / 10u; i++) {
        s_l[i] *= 300.0f;
        s_r[i] *= 300.0f;
    }
    tiles_master_init();
    for (uint32_t i = 0; i < N / 2u; i += 16u) {
        tiles_master_process(&s_l[i], &s_r[i], 16u);
    }
    uint32_t at_1s = tiles_master_limited();
    for (uint32_t i = N / 2u; i < N; i += 16u) {
        tiles_master_process(&s_l[i], &s_r[i], 16u);
    }
    CHECK(at_1s > 0u, "the hit wasn't limited");
    CHECK(tiles_master_limited() == at_1s, "still limiting a quiet tone: %u more samples",
          tiles_master_limited() - at_1s);
    CHECK(tiles_master_limit_gr_db() == 0.0f, "the limiter held %.6f dB", (double)tiles_master_limit_gr_db());
}

static void test_bass_detector(void) {
    sine(50.0f, 0.5f);
    run();
    float bass = tiles_master_comp_gr_db();
    sine(1000.0f, 0.5f);
    run();
    float mid = tiles_master_comp_gr_db();
    printf("  at -6 dBFS the compressor takes %.1f dB from 50 Hz, %.1f dB from 1 kHz\n", (double)bass, (double)mid);
    CHECK(bass < 0.5f * mid, "the kick pumps the mix: %.1f dB at 50 Hz, %.1f at 1 kHz", (double)bass, (double)mid);
}

static void test_latency(void) {
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    s_l[100] = 0.01f;
    run();
    uint32_t at = 0;
    for (uint32_t i = 0; i < 1000u; i++) {
        at = fabsf(s_l[i]) > fabsf(s_l[at]) ? i : at;
    }
    CHECK(at == 100u + TILES_MASTER_LOOKAHEAD, "a click came out at %u, want %u", at, 100u + TILES_MASTER_LOOKAHEAD);
}

int main(void) {
    test_clean();
    test_ceiling();
    test_limiter_lets_go();
    test_bass_detector();
    test_latency();
    if (s_failures) {
        printf("test_master: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_master: ok\n");
    return 0;
}
