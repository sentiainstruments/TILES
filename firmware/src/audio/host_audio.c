#include "host_audio.h"

#include "audio_hot.h"

#define FULL_SCALE 2147483648.0f
#define TOP 2147483520.0f /* the largest float an int32 holds */
#define RELEASE 0.001f    /* a block: back up in ~1 s, so it holds between a low note's peaks */
#define WORDS (2u * TILES_HOST_AUDIO_BLOCK_FRAMES)

void tiles_host_audio_start(tiles_host_audio_t *h) {
    h->going = false;
    h->sounding = h->dry = false;
    h->gain = 1.0f;
}

bool TILES_AUDIO_HOT(tiles_host_audio_take)(tiles_host_audio_t *h, uint32_t ready) {
    if (!h->going) {
        h->going = ready >= TILES_HOST_AUDIO_BUFFER_FRAMES / 2u;
        if (h->going && h->dry) {
            h->gaps++;
            h->dry = false;
        }
    } else if (ready < TILES_HOST_AUDIO_BLOCK_FRAMES) {
        h->going = false;
        h->dry = h->sounding;
        h->sounding = false;
    }
    return h->going;
}

/* `pcm` in the block, added or (undo) taken out again; the bits that say
 * whether a sum passed full scale. Three words hold four samples. */
static inline __attribute__((always_inline)) uint32_t sum(uint32_t *block, const uint32_t *pcm, bool undo) {
    uint32_t over = 0u;
    for (uint32_t i = 0; i < WORDS; i += 4u, pcm += 3) {
        uint32_t a = pcm[0], b = pcm[1], c = pcm[2];
        uint32_t in[4] = {a << 8, (a >> 24) << 8 | b << 16, (b >> 16) << 8 | c << 24, c & 0xFFFFFF00u};
        for (uint32_t k = 0; k < 4u; k++) {
            uint32_t was = block[i + k], now = undo ? was - in[k] : was + in[k];
            over |= (now ^ was) & (now ^ in[k]);
            block[i + k] = now;
        }
    }
    return over;
}

/* The two past full scale, or on the way back from it. */
static void TILES_AUDIO_HOT(add_turned_down)(tiles_host_audio_t *h, int32_t *block, const uint32_t *pcm) {
    float both[WORDS], peak = 0.0f;
    int32_t in[WORDS] = {0};
    (void)sum((uint32_t *)in, pcm, false);
    for (uint32_t i = 0; i < WORDS; i++) {
        both[i] = (float)block[i] + (float)in[i];
        float a = __builtin_fabsf(both[i]);
        peak = a > peak ? a : peak;
    }
    float fits = peak > FULL_SCALE ? FULL_SCALE / peak : 1.0f;
    float to = h->gain > 0.9999f ? 1.0f : h->gain + (1.0f - h->gain) * RELEASE;
    to = fits < to ? fits : to;
    float g = h->gain, step = (to - g) * (1.0f / (float)TILES_HOST_AUDIO_BLOCK_FRAMES);
    h->gain = to;
    for (uint32_t i = 0; i < WORDS; i++) {
        g += (i & 1u) == 0u ? step : 0.0f;
        float v = both[i] * g;
        block[i] = (int32_t)(v > TOP ? TOP : v < -FULL_SCALE ? -FULL_SCALE : v);
    }
}

void TILES_AUDIO_HOT(tiles_host_audio_add)(tiles_host_audio_t *h, int32_t *block, const uint32_t *pcm) {
    uint32_t any = 0u;
    for (uint32_t i = 0; i < TILES_HOST_AUDIO_BLOCK_BYTES / 4u; i++) {
        any |= pcm[i];
    }
    h->sounding = any != 0u;
    if (h->gain == 1.0f) {
        if (any == 0u || (sum((uint32_t *)block, pcm, false) >> 31) == 0u) {
            return;
        }
        (void)sum((uint32_t *)block, pcm, true);
    }
    add_turned_down(h, block, pcm);
}
