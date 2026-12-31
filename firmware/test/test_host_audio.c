/* audio/host_audio.c: the computer's sound into the jack's. Bit-exact on
 * its own, no clipping with TILES's under it, and the buffer's start, gap
 * and restart. Then USB's rate feedback, as TinyUSB works it out, against
 * a TILES clock off by more than any crystal. */
#include "host_audio.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define N TILES_HOST_AUDIO_BLOCK_FRAMES
static void put24(uint8_t *p, int32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); }

int main(void) {
    tiles_host_audio_t h = {0};
    int32_t block[2 * N];
    uint32_t words[TILES_HOST_AUDIO_BLOCK_BYTES / 4u];
    uint8_t *pcm = (uint8_t *)words;

    /* 1. alone: every 24-bit value comes out as it went in, full scale included */
    tiles_host_audio_start(&h);
    static const int32_t edge[] = {0, 1, -1, 8388607, -8388608, 4194304, -4194304, 12345, -6789};
    for (uint32_t round = 0; round < 1000; round++) {
        int32_t in[2 * N];
        for (uint32_t i = 0; i < 2 * N; i++) {
            in[i] = round < 9 ? edge[(round + i) % 9] : (int32_t)((round * 7919u + i * 104729u) % 16777216u) - 8388608;
            put24(pcm + 3 * i, in[i]);
            block[i] = 0;
        }
        tiles_host_audio_add(&h, block, words);
        for (uint32_t i = 0; i < 2 * N; i++) assert(block[i] == (int32_t)((uint32_t)in[i] << 8));
    }
    assert(h.gain == 1.0f && h.sounding);
    memset(pcm, 0, sizeof words); memset(block, 0, sizeof block);
    tiles_host_audio_add(&h, block, words);
    assert(!h.sounding);

    /* 2. TILES's own under silence, and with a sound that fits: exact */
    for (uint32_t i = 0; i < 2 * N; i++) block[i] = (int32_t)(i * 60000001u);
    int32_t was[2 * N]; memcpy(was, block, sizeof was);
    tiles_host_audio_add(&h, block, words);
    for (uint32_t i = 0; i < 2 * N; i++) assert(block[i] == was[i]);
    for (uint32_t i = 0; i < 2 * N; i++) { put24(pcm + 3 * i, (int32_t)i * 7001 - 90000); block[i] = was[i] / 2; }
    tiles_host_audio_add(&h, block, words);
    for (uint32_t i = 0; i < 2 * N; i++) assert(block[i] == was[i] / 2 + ((int32_t)i * 7001 - 90000) * 256);
    memset(pcm, 0, sizeof words);
    assert(h.gain == 1.0f);

    /* 3. both loud: turned down smoothly, the sum's shape kept, back to 1 after */
    double off = 0.0, all = 0.0, worst = 0.0;
    for (uint32_t b = 0; b < 3000; b++) {
        double sum[N];
        for (uint32_t i = 0; i < N; i++) {
            double t = b * N + i, a = 0.9 * sin(t * 0.0523), c = 0.95 * sin(t * 0.0523 + 0.4);
            sum[i] = a + c;
            for (uint32_t s = 0; s < 2; s++) { block[2 * i + s] = (int32_t)(a * 2147483000.0); put24(pcm + 6 * i + 3 * s, (int32_t)(c * 8388607.0)); }
        }
        float before = h.gain;
        tiles_host_audio_add(&h, block, words);
        if (fabsf(h.gain - before) > worst && b > 20) worst = fabsf(h.gain - before);
        for (uint32_t i = 0; i < N && b > 20; i++) { double e = block[2 * i] / 2147483648.0 - sum[i] * (double)h.gain; off += e * e; all += sum[i] * sum[i] * (double)(h.gain * h.gain); }
    }
    double db = 10.0 * log10(off / all);
    printf("both loud: gain %.3f, distortion %.0f dB, steps %.4f a block\n", (double)h.gain, db, worst);
    assert(h.gain < 0.7f && db < -50.0 && worst < 0.02);
    memset(pcm, 0, sizeof words);
    for (uint32_t b = 0; b < 15000; b++) { memset(block, 0, sizeof block); tiles_host_audio_add(&h, block, words); }
    assert(h.gain == 1.0f);

    /* 4. the buffer: waits for half, runs down to a block, a gap waits for half again */
    tiles_host_audio_start(&h); h.gaps = 0;
    assert(!tiles_host_audio_take(&h, 143) && tiles_host_audio_take(&h, 144) && tiles_host_audio_take(&h, 16));
    h.sounding = true;
    assert(!tiles_host_audio_take(&h, 15) && !tiles_host_audio_take(&h, 100) && h.gaps == 0 && tiles_host_audio_take(&h, 150) && h.gaps == 1);
    assert(!tiles_host_audio_take(&h, 0) && tiles_host_audio_take(&h, 150) && h.gaps == 1); /* dry after silence: no gap */

    /* 5. a minute of packets sized by the rate asked for (TinyUSB's FIFO count
     * method: a 64 ms mean, a frame a ms for half the buffer), TILES's clock
     * 300 ppm off either way, its USB up to 1 ms late now and then */
    for (int side = -1; side <= 1; side++) {
        tiles_host_audio_start(&h); h.gaps = 0;
        const uint32_t depth = TILES_HOST_AUDIO_BUFFER_FRAMES * TILES_HOST_AUDIO_FRAME_BYTES, thr = depth / 2;
        uint32_t avg = thr << 16, low = depth, high = 0;
        double fill = 0, out_due = 0, send = 0, ask = 48.0, asked = 48.0;
        for (uint32_t ms = 0; ms < 60000; ms++) {
            if (ms % 8 == 0) { ask = asked; asked = 0.0; } /* every 8 ms, what was worked out 8 ms ago */
            send += ask; uint32_t frames = (uint32_t)send; send -= frames;
            bool late = ms % 97 == 0; /* this packet is seen after this ms's blocks */
            if (!late) fill += frames;
            out_due += 48.0 * (1.0 + side * 300e-6);
            while (out_due >= N) {
                out_due -= N;
                if (tiles_host_audio_take(&h, (uint32_t)fill)) { fill -= N; h.sounding = true; }
            }
            if (late) fill += frames;
            assert(fill * 6 <= depth);
            avg = (uint32_t)(((uint64_t)avg * 63 + ((uint32_t)(fill * 6) << 16)) >> 6);
            int32_t lvl = (int32_t)(avg >> 16);
            if (asked == 0.0) asked = 48.0 + ((int32_t)thr - lvl) * (double)((1u << 16) / thr) / 65536.0;
            if (ms > 1000) { if (fill < low) low = (uint32_t)fill; if (fill > high) high = (uint32_t)fill; }
        }
        printf("clock %+d ppm: %u to %u frames in the buffer after a packet, %u gaps\n", side * 300, low, high, h.gaps);
        assert(h.gaps == 0 && low >= 48 && high < 260);
    }
    /* A save waits from the first ask on, whatever the clock reads, over its
     * wrap too, 30 s at most; not for silence, nor once it stopped. */
    static const uint32_t starts[] = {0u, 1u, 1000u, 2000u, 4294967295u, 4294967296u - 15000000u};
    for (uint32_t i = 0; i < sizeof starts / sizeof starts[0]; i++) {
        tiles_host_wait_t w = {0};
        uint32_t held = 0;
        for (uint32_t us = 0; us < 40000000u; us += 500u) {
            bool wait = tiles_host_audio_wait(&w, true, starts[i] + us - 300u, starts[i] + us);
            assert(wait == (us < TILES_HOST_AUDIO_WAIT_US));
            held += wait;
        }
        assert(held == TILES_HOST_AUDIO_WAIT_US / 500u);
        w.waiting = false; /* a save was made: the next waits again */
        assert(tiles_host_audio_wait(&w, true, starts[i], starts[i] + 5u));
        assert(!tiles_host_audio_wait(&w, true, starts[i], starts[i] + 200001u) && !w.waiting);
        assert(!tiles_host_audio_wait(&w, false, starts[i], starts[i] + 5u));
    }
    puts("host audio: all checks pass");
    return 0;
}
