#include "master.h"

#include "audio_hot.h"
#include "synth_dsp.h"

#include <math.h>
#include <string.h>

#define FS 48000.0f
#define STEP 8u /* the compressor's gain and the limiter's block */

/* Compressor: on the mix before the makeup. On the soak's four-track
 * arrangement (2026-11-29) busy mixes leave at -11 to -12.5 LUFS, peaks
 * 10-11 dB over that, glued by up to 1.3 dB, the limiter idle. Lower
 * squeezes a loud sound's pressure under +2.5 dB (pound, test_mpe.c); at
 * -12 the compressor never worked and the limiter did. */
#define THRESH_DB (-15.0f)
#define RATIO 2.0f
#define KNEE_DB 6.0f
#define ATTACK_MS 10.0f
#define RELEASE_MS 200.0f
#define DETECT_MS 5.0f   /* the detector's power, smoothed */
#define SIDECHAIN_HZ 90.0f /* the detector's high-pass: the kick doesn't pump the mix */
#define MAKEUP 1.2589f    /* +2 dB */
/* Saturation y = x - c x^3, the colour: 3rd harmonic c A^2 / 4 of a sine
 * of peak A (~0.3 % on a loud single sound, 1-3 % on a full mix's peaks). */
#define SAT_C 0.08f
#define SAT_LIMIT 2.0f /* the curve turns back at 2.04: clamped before */
/* Limiter: blocks of STEP; the gain a block needs is held over the
 * look-ahead, then let go over LIMIT_RELEASE_MS. */
#define LIMIT_BLOCKS (TILES_MASTER_LOOKAHEAD / STEP)
_Static_assert(TILES_MASTER_LOOKAHEAD % STEP == 0u, "the look-ahead is whole blocks");
#define LIMIT_RELEASE_MS 80.0f

typedef struct {
    float sc_x, sc_y, sc_a; /* detector high-pass (one pole) */
    float pow, pow_a;
    float gr_db, att_a, rel_a;
    float gain; /* the compressor's and makeup's gain now */
    float delay[2][TILES_MASTER_LOOKAHEAD];
    uint32_t wp;
    float need[LIMIT_BLOCKS + 1u]; /* the gain each of the last blocks needs */
    uint32_t need_at;
    float hold, lim_rel_a; /* the limiter's gain at the last block's end */
    uint32_t limited;
} master_t;
static master_t s;

TILES_AUDIO_COLD static float coef(float ms, float per_s) {
    return 1.0f - expf(-1.0f / (ms * 0.001f * per_s));
}

TILES_AUDIO_COLD void tiles_master_init(void) {
    memset(&s, 0, sizeof(s));
    s.sc_a = 1.0f / (1.0f + 2.0f * 3.14159265f * SIDECHAIN_HZ / FS);
    s.pow = 0.0f;
    s.pow_a = coef(DETECT_MS, FS);
    s.gr_db = 0.0f;
    s.att_a = coef(ATTACK_MS, FS / (float)STEP);
    s.rel_a = coef(RELEASE_MS, FS / (float)STEP);
    s.gain = MAKEUP;
    s.wp = 0;
    for (uint32_t i = 0; i <= LIMIT_BLOCKS; i++) {
        s.need[i] = 1.0f;
    }
    s.need_at = 0;
    s.hold = 1.0f;
    s.lim_rel_a = coef(LIMIT_RELEASE_MS, FS / (float)STEP);
    s.limited = 0;
}

/* dB of a power, from its exponent and a polynomial in its mantissa
 * (within ~0.03 dB): a control step's worth, without the library's log. */
static inline float power_db(float p) {
    union {
        float f;
        uint32_t i;
    } u = {p + 1e-12f};
    float e = (float)((int32_t)((u.i >> 23) & 0xFFu) - 128); /* the polynomial adds the 1 back */
    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u; /* the mantissa, 1..2 */
    float m = u.f;
    return 3.0103f * (e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f);
}

/* The state in locals across a call: the output writes could alias it,
 * which would reload every field after each sample. */
TILES_AUDIO_ONE_COPY void TILES_AUDIO_HOT(tiles_master_process)(float *l, float *r, uint32_t n) {
    float sc_x = s.sc_x, sc_y = s.sc_y, pw = s.pow, gr_db = s.gr_db, gain = s.gain, hold = s.hold;
    const float sc_a = s.sc_a, pow_a = s.pow_a, att_a = s.att_a, rel_a = s.rel_a, lim_rel_a = s.lim_rel_a;
    uint32_t wp = s.wp, need_at = s.need_at, limited = s.limited;
    for (uint32_t b = 0; b + STEP <= n; b += STEP) {
        float *bl = &l[b], *br = &r[b];
        /* The compressor's gain for this step, from the detector so far. */
        float over = power_db(pw) - THRESH_DB, gr = 0.0f;
        if (over >= 0.5f * KNEE_DB) {
            gr = (1.0f - 1.0f / RATIO) * over;
        } else if (over > -0.5f * KNEE_DB) {
            float k = over + 0.5f * KNEE_DB;
            gr = (1.0f - 1.0f / RATIO) * k * k / (2.0f * KNEE_DB);
        }
        gr_db += (gr - gr_db) * (gr > gr_db ? att_a : rel_a);
        float to = MAKEUP * synth_exp2(-gr_db * (1.0f / 6.0206f));
        float g = gain, dg = (to - gain) * (1.0f / (float)STEP);
        gain = to;
        float peak = 0.0f;
        for (uint32_t i = 0; i < STEP; i++) {
            /* detector: the mono sum without its lowest bass */
            float m = 0.5f * (bl[i] + br[i]);
            sc_y = sc_a * (sc_y + m - sc_x);
            sc_x = m;
            pw += (sc_y * sc_y - pw) * pow_a;
            float x = synth_clamp(bl[i] * g, -SAT_LIMIT, SAT_LIMIT);
            float y = synth_clamp(br[i] * g, -SAT_LIMIT, SAT_LIMIT);
            g += dg;
            x -= SAT_C * x * x * x;
            y -= SAT_C * y * y * y;
            bl[i] = x;
            br[i] = y;
            peak = __builtin_fmaxf(peak, __builtin_fmaxf(__builtin_fabsf(x), __builtin_fabsf(y)));
        }
        float need = peak > TILES_MASTER_CEILING ? TILES_MASTER_CEILING / peak : 1.0f;
        /* The limiter: this block's need joins the look-ahead window; the
         * gain is the window's least, let go slowly after, and moves in a
         * straight line across the block, so the delayed peak meets a gain
         * already down to it. */
        s.need[need_at] = need;
        need_at = need_at == LIMIT_BLOCKS ? 0u : need_at + 1u;
        float least = 1.0f;
        for (uint32_t i = 0; i <= LIMIT_BLOCKS; i++) {
            least = __builtin_fminf(least, s.need[i]);
        }
        /* toward just over 1, stopped at 1: from below, floats stall a hair
         * short and the limiter never reads as off */
        float released = __builtin_fminf(1.0f, hold + (1.001f - hold) * lim_rel_a);
        float h = __builtin_fminf(least, released);
        float hold_was = hold, lg = hold, dl = (h - hold) * (1.0f / (float)STEP);
        hold = h;
        /* the look-ahead is whole blocks: a block's stretch of the line never wraps */
        float *d0 = &s.delay[0][wp], *d1 = &s.delay[1][wp];
        for (uint32_t i = 0; i < STEP; i++) {
            float dx = d0[i], dy = d1[i];
            d0[i] = bl[i];
            d1[i] = br[i];
            lg += dl;
            bl[i] = synth_clamp(dx * lg, -TILES_MASTER_CEILING, TILES_MASTER_CEILING);
            br[i] = synth_clamp(dy * lg, -TILES_MASTER_CEILING, TILES_MASTER_CEILING);
        }
        wp = wp + STEP == TILES_MASTER_LOOKAHEAD ? 0u : wp + STEP;
        limited += h < 1.0f || hold_was < 1.0f ? STEP : 0u;
    }
    s.sc_x = sc_x;
    s.sc_y = sc_y;
    s.pow = pw;
    s.gr_db = gr_db;
    s.gain = gain;
    s.hold = hold;
    s.wp = wp;
    s.need_at = need_at;
    s.limited = limited;
}

float tiles_master_comp_gr_db(void) {
    return s.gr_db;
}

float tiles_master_limit_gr_db(void) {
    return -20.0f * log10f(s.hold > 1e-6f ? s.hold : 1e-6f);
}

uint32_t tiles_master_limited(void) {
    return s.limited;
}

/* SYNTH BENCH (only while no audio streams): cycles per sample on noise,
 * then a fresh start. */
TILES_AUDIO_COLD uint32_t tiles_master_bench(uint32_t frames, uint32_t (*cycles)(void)) {
    float l[16], r[16];
    uint32_t rng = 0x2468ACEu, done = 0;
    uint64_t total = 0;
    while (done < frames) {
        for (uint32_t i = 0; i < 16u; i++) {
            rng = rng * 1664525u + 1013904223u;
            l[i] = r[i] = 0.4f * ((float)(rng >> 8) * (2.0f / 16777216.0f) - 1.0f);
        }
        uint32_t t0 = cycles();
        tiles_master_process(l, r, 16u);
        total += cycles() - t0;
        done += 16u;
    }
    tiles_master_init();
    return (uint32_t)(total / frames);
}
