/* The recordings granular sounds play (grain_tape.c), packed by the tool's
 * own packer (tools/grain/pack.c): what a read gives never depends on where
 * reading began, and the packing's noise stays low. */
#include "grain_tape.h"

#include "../../tools/grain/pack.c"

#include <stdbool.h>
#include <stdio.h>

static int s_failures;
#define CHECK(c, ...)                                \
    do {                                             \
        if (!(c)) {                                  \
            printf("FAIL %s:%d ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                     \
            printf("\n");                            \
            s_failures++;                            \
        }                                            \
    } while (0)

#define N 300007 /* 6.25 s, its last block part full */
static int16_t s_in[N], s_all[N], s_stereo[2 * N];
static uint32_t s_packed[(HEAD + (N / BLOCK + 1) * BLOCK_BYTES) / 4];
static uint32_t s_seed = 1u;

static double noise(void) {
    s_seed = s_seed * 1664525u + 1013904223u;
    return (double)(int32_t)s_seed / 2147483648.0;
}

/* Struck chords ringing out, breath noise under them, one full-scale burst. */
static void compose(void) {
    double low = 0;
    for (int i = 0; i < N; i++) {
        int note = i / 40000;
        double t = (i % 40000) / 48000.0, y = 0;
        for (int h = 1; h <= 8; h++) {
            y += sin(2 * M_PI * 110.0 * pow(2, note * 7 % 12 / 12.0) * h * t) * exp(-t * (1.5 + h)) / h;
        }
        low += 0.2 * (noise() - low);
        y = 0.45 * y + 0.1 * low;
        if (i > 200000 && i < 202000) {
            y = noise();
        }
        s_in[i] = (int16_t)(y > 1 ? 32767 : y < -1 ? -32767 : y * 32767);
    }
}

static void test_packed(void) {
    CHECK(tiles_tape_packed_bytes(N) == (uint32_t)packed_bytes(N) && packed_bytes(N) == (int)sizeof(s_packed),
          "sizes: %u and %d", (unsigned)tiles_tape_packed_bytes(N), packed_bytes(N));
    double db = pack(s_in, N, (uint8_t *)s_packed);
    CHECK(tiles_tape_find(0u) == NULL, "a recording before any was set");
    tiles_tape_set(2u, (const uint8_t *)s_packed, N, 0u);
    const tiles_tape_t *t = tiles_tape_find(2u);
    CHECK(t != NULL && tiles_tape_find(7u) == t && tiles_tape_find(99u) == t, "an empty slot has the last one's");
    if (t == NULL) {
        return;
    }
    tiles_tape_reader_t r = {.next = TILES_TAPE_NOWHERE};
    static int16_t room[N + TILES_TAPE_SPARE] __attribute__((aligned(4)));
    memcpy(s_all, tiles_tape_read(t, &r, 0u, N, room), sizeof(int16_t) * N);
    double e = 0, own = 0, sum = 0;
    for (int i = 0; i < N; i++) {
        double d = s_all[i] - s_in[i];
        e += d * d;
        own += (double)s_in[i] * s_in[i];
        if (i < 200000) {
            sum += d;
        }
    }
    double heard = 10 * log10(own / e);
    CHECK(fabs(heard - db) < 0.01, "the player hears %.2f dB, the packer weighed %.2f", heard, db);
    CHECK(heard > 24.0, "only %.1f dB over the packing's noise", heard);
    CHECK(fabs(sum / 200000) < 1.0, "the packing leans by %.2f", sum / 200000);
    CHECK(fabs(t->gain * sqrt(own / N) / 32768.0 - 0.3) < 0.001, "brought to %.3f", t->gain * sqrt(own / N) / 32768.0);

    /* Any walk: on, back a little, over a gap, or anywhere. */
    uint32_t from = 0u;
    int wrong = 0;
    for (int i = 0; i < 200000; i++) {
        uint32_t kind = (uint32_t)(fabs(noise()) * 8), len = (uint32_t)(fabs(noise()) * 199.9);
        int32_t to = kind < 5u ? (int32_t)r.next + (int32_t)(noise() * 6) : kind < 7u ? (int32_t)(r.next + len)
                                                                                    : (int32_t)(fabs(noise()) * N);
        from = to < 0 || r.next == TILES_TAPE_NOWHERE ? 0u : (uint32_t)to;
        from = from + len > N ? N - len : from;
        wrong += memcmp(tiles_tape_read(t, &r, from, len, room), &s_all[from], len * 2u) != 0;
    }
    CHECK(wrong == 0, "%d reads of 200000 differ by where reading began", wrong);
    printf("  packed: %.1f dB over its noise, %.2f bits a sample, any walk to the bit\n", heard,
           8.0 * packed_bytes(N) / N);
}

static void test_plain(void) {
    int16_t room[64u + TILES_TAPE_SPARE] __attribute__((aligned(4)));
    const int16_t *got;
    tiles_tape_reader_t r = {.next = TILES_TAPE_NOWHERE};
    tiles_tape_set(1u, (const uint8_t *)s_in, N, 1u);
    got = tiles_tape_read(tiles_tape_find(1u), &r, 777u, 64u, room);
    CHECK(memcmp(got, &s_in[777], 128u) == 0, "a plain slot as it is");
    float whole = tiles_tape_find(2u)->gain; /* the packer's, from every sample */
    double off = 20 * log10(tiles_tape_find(1u)->gain / whole);
    CHECK(fabs(off) < 1.5, "its level, from a few samples, is %.1f dB off", off);
    for (int i = 0; i < N; i++) {
        s_stereo[2 * i] = s_in[i];
        s_stereo[2 * i + 1] = (int16_t)(i & 1 ? 32767 : -32768);
    }
    tiles_tape_set(1u, (const uint8_t *)s_stereo, N, 2u);
    got = tiles_tape_read(tiles_tape_find(1u), &r, 5001u, 64u, room);
    bool ok = true;
    for (int i = 0; i < 64; i++) {
        int j = 5001 + i;
        ok = ok && got[i] == (s_in[j] + (j & 1 ? 32767 : -32768)) >> 1;
    }
    CHECK(ok, "a stereo slot mixed to mono");
    memset(s_stereo, 0, sizeof(s_stereo));
    s_stereo[0] = 9;
    tiles_tape_set(1u, (const uint8_t *)s_stereo, N, 2u);
    CHECK(tiles_tape_find(1u)->gain == 8.0f, "a near silent slot's gain is held");
    tiles_tape_clear(1u);
    CHECK(tiles_tape_find(1u) == tiles_tape_find(2u), "a cleared slot has the last one's");
    tiles_tape_clear(2u);
    CHECK(tiles_tape_find(1u) == NULL, "all cleared: none");
}

int main(void) {
    compose();
    test_packed();
    test_plain();
    if (s_failures == 0) {
        printf("grain tape: all checks passed\n");
    }
    return s_failures != 0;
}
