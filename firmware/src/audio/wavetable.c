#include "wavetable.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265358979f
/* Every frame at this RMS before the bank is scaled (a sine peaks at 0.5). */
#define FRAME_RMS 0.3536f

uint8_t g_wt_level_bits[TILES_WT_LEVELS];
uint16_t g_wt_level_offset[TILES_WT_LEVELS];
float g_wt_level_max_f[TILES_WT_LEVELS];

/* A copy's length. A single copy is read with a cubic B-spline, unison's
 * with a quadratic (synth_voice.c), whose images of each harmonic h at
 * L - h fall as sinc^4 and sinc^3 of (1 - h/L): the long copies 4x the
 * harmonics, so the lowest notes keep 256 harmonics in about the RAM 128
 * took; the shorter 8x (the top harmonic's image -68 and -51 dB), 16x for
 * those whose top harmonics are loud, 64 points at least.
 * The top harmonic of a note at f may pass Nyquist up to 28 kHz
 * (f * H <= 0.58): what folds back lands above 20 kHz, unheard, and an
 * octave mip-map keeps more of its top. */
void tiles_wt_init_levels(void) {
    uint32_t offset = 0;
    for (uint32_t level = 0; level < TILES_WT_LEVELS; level++) {
        uint32_t h = TILES_WT_TOP_HARMONICS >> level;
        uint32_t len = 8u * h;
        uint32_t dense = 16u * h < 256u ? 16u * h : 256u;
        len = dense > len ? dense : len;
        len = level < TILES_WT_CUBIC_LEVELS ? 4u * h : len;
        len = len < 64u ? 64u : len;
        uint32_t bits = 0;
        while ((1u << bits) < len) {
            bits++;
        }
        g_wt_level_bits[level] = (uint8_t)bits;
        g_wt_level_offset[level] = (uint16_t)(offset + 1u); /* after its leading guard point */
        g_wt_level_max_f[level] = 0.58f / (float)h;
        offset += len + 3u; /* + the guard points: one before, two after */
    }
}

/* In-place radix-2 complex FFT, interleaved re/im; inverse = +i. */
static void fft(float *x, uint32_t n, bool inverse) {
    for (uint32_t i = 1, j = 0; i < n; i++) {
        uint32_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float tr = x[2 * i], ti = x[2 * i + 1];
            x[2 * i] = x[2 * j];
            x[2 * i + 1] = x[2 * j + 1];
            x[2 * j] = tr;
            x[2 * j + 1] = ti;
        }
    }
    for (uint32_t len = 2; len <= n; len <<= 1) {
        float ang = (inverse ? 2.0f : -2.0f) * PI_F / (float)len;
        float cs = cosf(ang), sn = sinf(ang), wr = 1.0f, wi = 0.0f;
        for (uint32_t k = 0; k < len / 2; k++) {
            /* The twiddle turned a step at a time, exact again every 32. */
            if ((k & 31u) == 0u) {
                wr = cosf(ang * (float)k);
                wi = sinf(ang * (float)k);
            } else {
                float t = wr * cs - wi * sn;
                wi = wr * sn + wi * cs;
                wr = t;
            }
            for (uint32_t i = k; i < n; i += len) {
                uint32_t a = i, b = i + len / 2;
                float br = x[2 * b] * wr - x[2 * b + 1] * wi;
                float bi = x[2 * b] * wi + x[2 * b + 1] * wr;
                x[2 * b] = x[2 * a] - br;
                x[2 * b + 1] = x[2 * a + 1] - bi;
                x[2 * a] += br;
                x[2 * a + 1] += bi;
            }
        }
    }
}

/* A real cycle of n samples is an FFT of n / 2: even samples as the real
 * parts, odd as the imaginary, so the work space is the cycle itself. */
void tiles_wt_analyze(float *scratch, tiles_wt_spectrum_t *spectrum) {
    const uint32_t n = TILES_WT_FFT_MAX, half = n / 2u;
    fft(scratch, half, false);
    /* x = sum a sin(2 pi h t + p): bin h = (n a / 2) e^{i (p - pi/2)}. */
    for (uint32_t h = 1; h <= TILES_WT_TOP_HARMONICS; h++) {
        const float *z = &scratch[2u * h], *y = &scratch[2u * (half - h)];
        float w = 2.0f * PI_F * (float)h / (float)n, c = cosf(w), s = sinf(w);
        float er = 0.5f * (z[0] + y[0]), ei = 0.5f * (z[1] - y[1]); /* the even samples' bin */
        float or = 0.5f * (z[1] + y[1]), oi = 0.5f * (y[0] - z[0]); /* the odd ones' */
        float re = er + or * c + oi * s, im = ei + oi * c - or * s;
        spectrum->amp[h - 1] = 2.0f * sqrtf(re * re + im * im) / (float)n;
        spectrum->phase[h - 1] = atan2f(im, re) + 0.5f * PI_F;
    }
}

/* One level of one frame: harmonics 1..H by inverse FFT, left in
 * scratch[0..L). */
static uint32_t synth_level(const tiles_wt_spectrum_t *s, uint32_t level, float *scratch) {
    uint32_t len = 1u << tiles_wt_level_bits(level), half = len / 2u;
    uint32_t harmonics = TILES_WT_TOP_HARMONICS >> level;
    memset(scratch, 0, len * sizeof(float));
    for (uint32_t h = 1; h <= harmonics; h++) {
        /* a sin(w + p) = Im(a e^{ip} e^{iw}), held over the B-spline's
         * sinc^4 droop (synth_voice.c read_copy3(): a single copy's read;
         * unison's quadratic comes out at most 0.9 dB bright up top) */
        float x = PI_F * (float)h / (float)len, sn = sinf(x), sinc = sn / x;
        float a = 0.5f * s->amp[h - 1] / (sinc * sinc * sinc * sinc);
        float re = a * sinf(s->phase[h - 1]), im = -a * cosf(s->phase[h - 1]);
        /* Bins h and half - h (h <= half / 2: added, they meet in the middle). */
        float c2 = 1.0f - 2.0f * sn * sn, s2 = 2.0f * sn * cosf(x); /* e^{2 pi i h / len} */
        scratch[2u * h] += re * (1.0f - s2) - im * c2;
        scratch[2u * h + 1u] += re * c2 + im * (1.0f - s2);
        scratch[2u * (half - h)] += re * (1.0f + s2) + im * c2;
        scratch[2u * (half - h) + 1u] += re * c2 - im * (1.0f + s2);
    }
    fft(scratch, half, true);
    return len;
}

void tiles_wt_build_begin(tiles_wt_builder_t *b, tiles_wt_bank_t *bank, tiles_wt_design_fn design, void *ctx,
                          tiles_wt_spectrum_t *spectrum, float *scratch) {
    tiles_wt_init_levels();
    memset(b, 0, sizeof(*b));
    b->bank = bank;
    b->design = design;
    b->ctx = ctx;
    b->spectrum = spectrum;
    b->scratch = scratch;
    b->peak = 1e-9f;
}

bool tiles_wt_build_step(tiles_wt_builder_t *b) {
    if (b->pass >= 2u) {
        return true;
    }
    const uint32_t f = b->frame;
    tiles_wt_spectrum_t *spectrum = b->spectrum;
    if (b->level == 0u) { /* the frame's design: a step of its own (a drawn one costs as much as a level) */
        b->design(b->ctx, f, spectrum);
        if (b->pass == 0u) {
            float energy = 0.0f;
            for (uint32_t h = 0; h < TILES_WT_TOP_HARMONICS; h++) {
                energy += spectrum->amp[h] * spectrum->amp[h];
            }
            b->frame_gain[f] = energy > 0.0f ? FRAME_RMS / sqrtf(0.5f * energy) : 0.0f;
        }
        for (uint32_t h = 0; h < TILES_WT_TOP_HARMONICS; h++) {
            spectrum->amp[h] *= b->frame_gain[f];
        }
        b->level = 1u;
        return false;
    }
    const uint32_t level = b->level - 1u;
    uint32_t len = synth_level(spectrum, level, b->scratch);
    const float *v = b->scratch;
    if (b->pass == 0u) {
        float peak = b->peak;
        for (uint32_t i = 0; i < len; i++) {
            float a = fabsf(v[i]);
            peak = a > peak ? a : peak;
        }
        b->peak = peak;
    } else {
        const float to_int = 32767.0f / b->peak;
        int16_t *dst = &b->bank->data[tiles_wt_level_offset(level) * TILES_WT_FRAMES + f];
        for (uint32_t i = 0; i < len; i++) {
            dst[i * TILES_WT_FRAMES] = (int16_t)lrintf(v[i] * to_int);
        }
        /* guard points: interpolation wraps */
        dst[-(int32_t)TILES_WT_FRAMES] = dst[(len - 1u) * TILES_WT_FRAMES];
        dst[len * TILES_WT_FRAMES] = dst[0];
        dst[(len + 1u) * TILES_WT_FRAMES] = dst[TILES_WT_FRAMES];
    }
    if (++b->level == TILES_WT_LEVELS + 1u) {
        b->level = 0u;
        if (++b->frame == TILES_WT_FRAMES) {
            b->frame = 0u;
            if (++b->pass == 2u) {
                b->bank->gain = b->peak / 32767.0f;
            }
        }
    }
    return b->pass >= 2u;
}

void tiles_wt_build(tiles_wt_bank_t *bank, tiles_wt_design_fn design, void *ctx, tiles_wt_spectrum_t *spectrum,
                    float *scratch) {
    tiles_wt_builder_t b;
    tiles_wt_build_begin(&b, bank, design, ctx, spectrum, scratch);
    while (!tiles_wt_build_step(&b)) {
    }
}
