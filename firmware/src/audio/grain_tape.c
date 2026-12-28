#include "grain_tape.h"

#include "audio_hot.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define TAPE_RMS 0.3f /* the loudness every recording is brought to: a note is about as loud as a pad's */
#define GAIN_MIN 0.25f
#define GAIN_MAX 8.0f
#define SUB 16u /* samples a scale holds for */

static tiles_tape_t s_tape[TILES_TAPE_SLOTS];

/* 1/2 x 2^(s/2) in Q11: 3 dB a step, times a code's odd number in Q12. */
static uint32_t s_scale[32];

TILES_AUDIO_COLD static void ready_scales(void) {
    uint32_t even = 1024u, odd = 1448u;
    for (uint32_t s = 0; s < 32u; s += 2u, even *= 2u, odd *= 2u) {
        s_scale[s] = even;
        s_scale[s + 1u] = odd;
    }
}

/* A plain slot's level (1.0 full scale), from 64 runs of 64 samples spread
 * along it: all of it would take 5 ms at boot. */
TILES_AUDIO_COLD static float level_of(const int16_t *x, uint32_t samples) {
    const uint32_t runs = samples > 4096u ? 64u : 1u, len = runs > 1u ? 64u : samples;
    float e = 0.0f;
    for (uint32_t k = 0; k < runs; k++) {
        const int16_t *q = &x[runs > 1u ? (samples - len) / (runs - 1u) * k : 0u];
        for (uint32_t i = 0; i < len; i++) {
            e += (float)q[i] * (float)q[i];
        }
    }
    return sqrtf(e / (float)(runs * len)) * (1.0f / 32768.0f);
}

TILES_AUDIO_COLD void tiles_tape_clear(uint8_t slot) {
    if (slot < TILES_TAPE_SLOTS) {
        __atomic_store_n(&s_tape[slot].frames, 0u, __ATOMIC_RELEASE);
    }
}

TILES_AUDIO_COLD void tiles_tape_set(uint8_t slot, const uint8_t *data, uint32_t frames, uint8_t channels) {
    if (slot >= TILES_TAPE_SLOTS || data == NULL || channels > 2u || frames == 0u) {
        return;
    }
    tiles_tape_clear(slot);
    ready_scales();
    tiles_tape_t *t = &s_tape[slot];
    float rms;
    if (channels == 0u) {
        uint16_t level;
        memcpy(&level, data + 8u * TILES_TAPE_PREDICTORS, sizeof(level));
        rms = (float)level * (1.0f / 32768.0f);
    } else {
        rms = level_of((const int16_t *)(const void *)data, frames * channels);
    }
    float gain = rms > 0.0f ? TAPE_RMS / rms : 1.0f;
    t->data = data;
    t->channels = channels;
    t->gain = gain < GAIN_MIN ? GAIN_MIN : gain > GAIN_MAX ? GAIN_MAX : gain;
    __atomic_store_n(&t->frames, frames, __ATOMIC_RELEASE);
}

const tiles_tape_t *TILES_AUDIO_HOT(tiles_tape_find)(uint8_t slot) {
    if (slot < TILES_TAPE_SLOTS && __atomic_load_n(&s_tape[slot].frames, __ATOMIC_ACQUIRE) != 0u) {
        return &s_tape[slot];
    }
    for (uint32_t i = TILES_TAPE_SLOTS; i-- > 0u;) {
        if (__atomic_load_n(&s_tape[i].frames, __ATOMIC_ACQUIRE) != 0u) {
            return &s_tape[i];
        }
    }
    return NULL;
}

TILES_AUDIO_COLD uint32_t tiles_tape_packed_bytes(uint32_t frames) {
    return TILES_TAPE_HEAD_BYTES + (frames + TILES_TAPE_BLOCK - 1u) / TILES_TAPE_BLOCK * TILES_TAPE_BLOCK_BYTES;
}

#define INLINE static inline __attribute__((always_inline))
#define ROLLED _Pragma("GCC unroll 1")

/* Sums that wrap: one may pass 32 bits on the way, the sample it ends at
 * doesn't. bt: a's bottom half by b's top half; tb the other way. */
#if defined(__ARM_FEATURE_DSP)
#define MAC(op)                                                               \
    INLINE uint32_t op(uint32_t a, uint32_t b, uint32_t acc) {                \
        uint32_t r;                                                           \
        __asm(#op " %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(acc)); \
        return r;                                                             \
    }
MAC(smlad)
MAC(smlabt)
MAC(smlatb)
INLINE int32_t sample_of(uint32_t sum) {
    int32_t r;
    __asm("ssat %0, #16, %1, asr #12" : "=r"(r) : "r"(sum));
    return r;
}
INLINE uint32_t pair(int32_t older, int32_t later) {
    uint32_t r;
    __asm("pkhbt %0, %1, %2, lsl #16" : "=r"(r) : "r"(older), "r"(later));
    return r;
}
#else
INLINE uint32_t mac(uint32_t a, uint32_t b, uint32_t acc) {
    return acc + (uint32_t)((int32_t)(int16_t)a * (int32_t)(int16_t)b);
}
INLINE uint32_t smlad(uint32_t a, uint32_t b, uint32_t acc) {
    return mac(a >> 16, b >> 16, mac(a, b, acc));
}
INLINE uint32_t smlabt(uint32_t a, uint32_t b, uint32_t acc) {
    return mac(a, b >> 16, acc);
}
INLINE uint32_t smlatb(uint32_t a, uint32_t b, uint32_t acc) {
    return mac(a >> 16, b, acc);
}
INLINE int32_t sample_of(uint32_t sum) {
    int32_t x = (int32_t)sum >> 12;
    return x > 32767 ? 32767 : x < -32768 ? -32768 : x;
}
INLINE uint32_t pair(int32_t older, int32_t later) {
    return (uint16_t)older | (uint32_t)later << 16;
}
#endif

/* On from r->next to `to` (even), into out if they are kept. A pair at a
 * time: the second sample's taps fall across the pairs held, so none is
 * packed again for it. */
INLINE void decode(const tiles_tape_t *t, tiles_tape_reader_t *r, uint32_t to, uint32_t *out, bool keep) {
    uint32_t past = r->past, before = r->before, next = r->next;
    ROLLED
    while (next < to) {
        const uint32_t *b = (const uint32_t *)(const void *)(t->data + TILES_TAPE_HEAD_BYTES +
                                                             next / TILES_TAPE_BLOCK * TILES_TAPE_BLOCK_BYTES);
        const uint32_t at = next % TILES_TAPE_BLOCK, sub = at / SUB;
        if (at == 0u) { /* what it holds already, unless the recording changed under it */
            past = b[0];
            before = b[1];
        }
        const uint32_t *k = (const uint32_t *)(const void *)t->data + 2u * (b[3] >> 28);
        const uint32_t k43 = k[0], k21 = k[1], k32 = k43 >> 16 | k21 << 16;
        const uint32_t scale = s_scale[(sub < 6u ? b[2] >> (5u * sub) : b[3] >> (5u * (sub - 6u))) & 31u];
        const uint32_t twice = 2u * scale, half = scale + 2048u; /* a code's odd number, and rounding */
        const int8_t *c = (const int8_t *)(b + 4u) + at / 2u; /* a pair a byte */
        uint32_t run = SUB - at % SUB;
        run = run < to - next ? run : to - next;
        next += run;
        const int8_t *end = c + run / 2u;
        ROLLED
        do {
            int32_t codes = *c++;
            int32_t y0 = sample_of(smlad(before, k43, smlad(past, k21, (uint32_t)((int32_t)((uint32_t)codes << 28) >> 28) * twice + half)));
            int32_t y1 = sample_of(
                smlabt(k43, before, smlad(past, k32, smlatb(k21, (uint32_t)y0, (uint32_t)(codes >> 4) * twice + half))));
            before = past;
            past = pair(y0, y1);
            if (keep) {
                *out++ = past;
            }
        } while (c < end);
    }
    r->past = past;
    r->before = before;
    r->next = next;
}

const int16_t *TILES_AUDIO_HOT(tiles_tape_read)(const tiles_tape_t *t, tiles_tape_reader_t *r, uint32_t from,
                                                uint32_t n, int16_t *room) {
    if (t->channels != 0u) {
        const int16_t *x = (const int16_t *)(const void *)t->data + from * t->channels;
        if (t->channels == 1u) {
            return x;
        }
        for (uint32_t i = 0; i < n; i++) {
            room[i] = (int16_t)(((int32_t)x[2u * i] + (int32_t)x[2u * i + 1u]) >> 1);
        }
        return room;
    }
    const uint32_t start = from - from % TILES_TAPE_BLOCK;
    if (r->next - from > 4u) { /* it doesn't hold `from`: on to it, or from its block's start */
        if (r->next < start || r->next > from) {
            r->next = start;
        }
        decode(t, r, from & ~1u, NULL, false);
    }
    /* What it holds, then on. */
    uint32_t *out = (uint32_t *)(void *)room;
    out[0] = r->before;
    out[1] = r->past;
    const int16_t *first = &room[4u - (r->next - from)];
    decode(t, r, (from + n + 1u) & ~1u, out + 2, true);
    return first;
}
