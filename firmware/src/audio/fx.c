#include "fx.h"

#include "audio_hot.h"
#include "fx_memory.h"
#include "synth_dsp.h"

#include <string.h>

/* Our own code after published designs (docs/architecture/synth-engines.md,
 * "Effects"): J. Dattorro's plate (1997), the BBD ensembles' three
 * 120-degree taps, first-order antiderivative anti-aliasing (Parker,
 * Zavalishin, Le Bivic 2016) on the overdrive. */

#define INLINE static inline __attribute__((always_inline))
#define FS SYNTH_RATE
/* The plate and the delay run at half the rate: half their memory and
 * cycles; the delay's loop filter tops out at 12 kHz anyway and the
 * plate's damping rolls its highs off. Sends go down and returns come up
 * through a 27-tap half-band (Kaiser, beta 5): flat to 9 kHz, -54 dB
 * from 15 kHz, so a bright sound's top octave neither folds into the
 * tails nor comes back as images (the 7-tap one let both through at
 * -13 dB); skipped while a send and its history are silent. */
#define FS2 (SYNTH_RATE * 0.5f)

/* Delay memory holds IEEE half floats of the signal x 1024: their rounding
 * is a fixed share of the sound (-66 dB), so it fades with a tail and
 * leaves no floor. 16-bit integers hissed at full volume (-87 dB at
 * x 16384, their most without clipping). x 1024: subnormal below -144 dB,
 * overflow past 64; inputs are held to +-2 (the loops gain at most ~20x
 * a steady input; four loud sounds' chords at full pressure reach 1.8). */
#define Q 1024.0f
#define INV_Q (1.0f / 1024.0f)
#define IN_MAX 2048.0f

/* ---- Rings: every line of one effect in one circular buffer, one write
 * pointer moving down it; a line is a region at a fixed offset from it. */

typedef struct {
    uint16_t *buf;
    uint32_t size, wp;
} ring_t;

INLINE uint32_t wrapi(uint32_t i, uint32_t size) {
    return i >= size ? i - size : i;
}

/* Half-float bits to and from float: one VCVTB on the board (round to
 * nearest); the same rounding in C on the computer. */
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
INLINE uint16_t h16(float x) {
    float r;
    __asm__("vcvtb.f16.f32 %0, %1" : "=t"(r) : "t"(x));
    uint32_t u;
    __builtin_memcpy(&u, &r, 4u);
    return (uint16_t)u;
}

INLINE float f32h(uint16_t h) {
    uint32_t u = h;
    float in, r;
    __builtin_memcpy(&in, &u, 4u);
    __asm__("vcvtb.f32.f16 %0, %1" : "=t"(r) : "t"(in));
    return r;
}
#else
INLINE uint16_t h16(float x) {
    uint32_t f;
    memcpy(&f, &x, 4u);
    uint32_t sign = (f >> 16) & 0x8000u, m = f & 0x7FFFFFu;
    int32_t e = (int32_t)((f >> 23) & 0xFFu) - 112;
    uint32_t h, rem, mid;
    if (e <= 0) { /* subnormal (or zero) */
        if (e < -10) {
            return (uint16_t)sign;
        }
        uint32_t shift = (uint32_t)(14 - e);
        m |= 0x800000u;
        h = m >> shift;
        rem = m & ((1u << shift) - 1u);
        mid = 1u << (shift - 1u);
    } else {
        h = ((uint32_t)e << 10) | (m >> 13);
        rem = m & 0x1FFFu;
        mid = 0x1000u;
    }
    h += rem > mid || (rem == mid && (h & 1u));
    return (uint16_t)(sign | h);
}

INLINE float f32h(uint16_t h) {
    uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu, f;
    float x;
    if (e == 0u) {
        x = (float)m * (1.0f / 16777216.0f);
        return (h & 0x8000u) != 0u ? -x : x;
    }
    f = ((uint32_t)(h & 0x8000u) << 16) | ((e + 112u) << 23) | (m << 13);
    memcpy(&x, &f, 4u);
    return x;
}
#endif

/* The plate and the delay work in their rings' own units (x Q). */
INLINE uint16_t q16(float x) {
    return h16(x);
}

INLINE float in_q(float x) {
    return __builtin_fminf(__builtin_fmaxf(x * Q, -IN_MAX), IN_MAX);
}

/* The plate's power-of-two rings. */
INLINE float rm(const uint16_t *buf, uint32_t mask, uint32_t wp, uint32_t off) {
    return f32h(buf[(wp + off) & mask]);
}

INLINE void wm(uint16_t *buf, uint32_t mask, uint32_t wp, uint32_t off, float x) {
    buf[(wp + off) & mask] = q16(x);
}

INLINE float rm_frac(const uint16_t *buf, uint32_t mask, uint32_t wp, float off) {
    uint32_t i = (uint32_t)off;
    float f = off - (float)i;
    float a = rm(buf, mask, wp, i), b = rm(buf, mask, wp, i + 1u);
    return a + f * (b - a);
}

/* Schroeder allpass, (z^-d - g) / (1 - g z^-d): writes at w, reads at r = w + d. */
INLINE float apm(uint16_t *buf, uint32_t mask, uint32_t wp, uint32_t w, uint32_t r, float g, float x) {
    float z = rm(buf, mask, wp, r);
    float v = x + g * z;
    wm(buf, mask, wp, w, v);
    return z - g * v;
}

/* ---- Plate reverb ---------------------------------------------------------
 * Dattorro's figure-eight tank at 24 kHz: four input diffusers,
 * then two halves (a modulated allpass, a delay, damping, an allpass, a
 * delay) feeding each other; seven taps a side for the stereo outputs.
 * Two power-of-two rings, so an access wraps with one AND (Mutable
 * Instruments' FxEngine does the same): the front (predelay, diffusers,
 * modulated allpasses) and the tank. */

#define REVERB_FRONT 4096u
#define REVERB_TANK 16384u
#define REVERB_PRE_MAX 1200u /* 50 ms */
#define REVERB_EXC_MAX 13u   /* his 16 samples of modulation, at 24 kHz */
#define REVERB_GAIN 0.6f

/* His lengths at 29,761 Hz, at 24 kHz: constants, so every access is an
 * add of an immediate and a mask. */
#define DAT(n) ((uint32_t)((double)(n) * (24000.0 / 29761.0) + 0.5))
/* The front ring: predelay, the four diffusers, the modulated allpasses. */
static const uint32_t PRE = 0u;
static const uint32_t IN0 = REVERB_PRE_MAX + 2u;
static const uint32_t IN1 = IN0 + DAT(142) + 2u;
static const uint32_t IN2 = IN1 + DAT(107) + 2u;
static const uint32_t IN3 = IN2 + DAT(379) + 2u;
static const uint32_t AP1L = IN3 + DAT(277) + 2u;
static const uint32_t AP1R = AP1L + DAT(672) + 2u * REVERB_EXC_MAX + 2u;
static const uint32_t FRONT_END = AP1R + DAT(908) + 2u * REVERB_EXC_MAX + 2u;
/* The tank ring: each half's delay, allpass, delay. */
static const uint32_t DEL1L = 0u;
static const uint32_t AP2L = DEL1L + DAT(4453) + 2u;
static const uint32_t DEL2L = AP2L + DAT(1800) + 2u;
static const uint32_t DEL1R = DEL2L + DAT(3720) + 2u;
static const uint32_t AP2R = DEL1R + DAT(4217) + 2u;
static const uint32_t DEL2R = AP2R + DAT(2656) + 2u;
static const uint32_t TANK_END = DEL2R + DAT(3163) + 2u;

typedef struct {
    uint16_t *front, *tank;
    uint32_t wp;    /* both rings' write point, running down */
    uint32_t pre_d; /* predelay, samples (0: none) */
    float bw, damp[2], end[2];
    float decay, diff2, damp_a, exc, lfo_phase;
    uint32_t quiet; /* blocks with no input and no output */
} reverb_t;

/* ---- Ping-pong delay ------------------------------------------------------
 * The left line hears the input and the right line's echo, the right line
 * the left's: echoes alternate sides, each `feedback` down, through a band
 * filter and a soft clip in the loop; a slow wobble of a sample or two
 * keeps repeats from ringing metallic. 16-bit at 48 kHz, 0.5 s a side. */

#define DELAY_MAX 12000u /* 0.5 s at 24 kHz */
#define DELAY_RING (2u * (DELAY_MAX + 4u))
#define DELAY_WOW 0.75f /* samples */

typedef struct {
    ring_t ring;
    float time; /* samples, gliding to the tempo's */
    float lp[2], lo[2]; /* loop filter: low-pass, and the lows a high-pass takes out */
    float wow_phase;
    uint32_t quiet;
} delay_t;

/* ---- Ensemble -------------------------------------------------------------
 * Three taps on one line, each moved by a slow and a fast LFO 120 degrees
 * apart, as the string ensembles' bucket-brigade lines were. */

#define CHORUS_LEN 512u /* 10.7 ms */
#define CHORUS_BASE 360.0f /* 7.5 ms */

typedef struct {
    float *buf;
    uint32_t wp;
    float slow, fast;   /* LFO phases, turns */
    float d[3];         /* each tap's delay at the end of the last block */
    uint32_t quiet;
} chorus_t;

/* ---- Clear chorus ---------------------------------------------------------
 * One triangle LFO moves two taps opposite ways, one a side, under the dry
 * sound: each side a steady few cents off, wide and bright where the
 * ensemble is thick. The lows stay out of it, so the middle keeps its
 * weight. */

#define CLEAR_LEN 512u
#define CLEAR_MID 168.0f  /* 3.5 ms */
#define CLEAR_MOVE 88.0f  /* +-1.8 ms */
#define CLEAR_LEVEL 0.85f
#define CLEAR_LOWS 0.0233f /* one pole at ~180 Hz */

typedef struct {
    float *buf;
    uint32_t wp;
    float phase; /* turns */
    float d[2];  /* each side's delay at the end of the last block */
    float low;
    uint32_t quiet;
} clear_t;

/* A bus asleep after this many blocks of silence in and out (~0.5 s). */
#define QUIET_BLOCKS 1500u
#define QUIET_LEVEL 1e-5f

static tiles_fx_bus_t s_bus;
static reverb_t s_rv;
static delay_t s_dl;
static chorus_t s_ch;
static clear_t s_cl;
static bool s_bypass = true;
static bool s_ready;
static bool s_delay_lent; /* the granular tape has the delay's line */
static uint32_t s_generation;
/* The half-band's history: the two sends going down, the two returns up. */
#define HB_PAIRS 7u                 /* the half-band's taps at odd offsets 1..13, a side (written out in down() and up()) */
#define HB_DOWN_HIST (4u * HB_PAIRS - 2u) /* inputs kept, at 48 kHz */
#define HB_UP_HIST (2u * HB_PAIRS - 1u) /* inputs kept, at 24 kHz */
static const float k_hb[HB_PAIRS] = {0.314115768f, -0.094069034f, 0.045230323f, -0.022699933f, 0.010493597f, -0.003969573f, 0.000898852f};
static float s_down_delay[HB_DOWN_HIST], s_down_reverb[HB_DOWN_HIST], s_up_l[HB_UP_HIST], s_up_r[HB_UP_HIST];
/* Samples of silence each has taken in (down: delay, reverb; up: the returns): past its history, its output is silence too. */
static uint32_t s_hb_quiet[3];

/* The pump: seconds since the last duck. */
static float s_pump_t = 100.0f;
static float s_pump_from; /* the dip that duck started on */
static float s_dip_from, s_dip_to;
static float s_beat_s = 0.5f;

const tiles_fx_bus_t g_tiles_fx_bus_default = {
    .reverb_decay = 0.62f,
    .reverb_damping = 0.35f,
    .reverb_predelay_ms = 12.0f,
    .reverb_mod = 0.6f,
    .delay_sixteenths = 3.0f,
    .delay_feedback = 0.38f,
    .delay_tone = 0.55f,
    .delay_to_reverb = 0.25f,
    .chorus_rate = 0.5f,
    .chorus_depth = 0.6f,
    .pump_release = 0.7f,
    .resonator_decay = 0.45f,
};

TILES_AUDIO_COLD static void apply_bus(void) {
    s_rv.pre_d = (uint32_t)(synth_clamp(s_bus.reverb_predelay_ms, 0.0f, 50.0f) * (FS2 / 1000.0f));
    s_rv.pre_d = s_rv.pre_d > REVERB_PRE_MAX ? REVERB_PRE_MAX : s_rv.pre_d;
    s_rv.decay = 0.25f + 0.7f * synth_clamp(s_bus.reverb_decay, 0.0f, 1.0f);
    s_rv.diff2 = synth_clamp(s_rv.decay + 0.15f, 0.25f, 0.5f);
    /* The one-pole at 48 kHz (1 - 0.7 x damping), as one step at 24 kHz. */
    float d = 0.7f * synth_clamp(s_bus.reverb_damping, 0.0f, 1.0f);
    s_rv.damp_a = 1.0f - d * d;
    s_rv.exc = (float)REVERB_EXC_MAX * synth_clamp(s_bus.reverb_mod, 0.0f, 1.0f);
}

TILES_AUDIO_COLD void tiles_fx_init(void *memory) {
    if (!s_ready) {
        s_bus = g_tiles_fx_bus_default;
        s_ready = true;
    }
    memset(memory, 0, TILES_FX_MEMORY_BYTES);
    uint16_t *m16 = (uint16_t *)memory;
    memset(&s_rv, 0, sizeof(s_rv));
    s_rv.tank = m16;
    s_rv.front = m16 + REVERB_TANK;
    memset(&s_dl, 0, sizeof(s_dl));
    s_dl.ring = (ring_t){m16 + REVERB_TANK + REVERB_FRONT, DELAY_RING, 0u};
    memset(&s_ch, 0, sizeof(s_ch));
    s_ch.buf = (float *)(m16 + REVERB_TANK + REVERB_FRONT + DELAY_RING);
    for (uint32_t i = 0; i < 3u; i++) {
        s_ch.d[i] = CHORUS_BASE;
    }
    memset(&s_cl, 0, sizeof(s_cl));
    s_cl.buf = s_ch.buf + CHORUS_LEN;
    s_cl.d[0] = s_cl.d[1] = CLEAR_MID;
    apply_bus();
    s_dl.time = -1.0f; /* takes the tempo's at once */
    memset(s_down_delay, 0, sizeof(s_down_delay));
    memset(s_down_reverb, 0, sizeof(s_down_reverb));
    memset(s_up_l, 0, sizeof(s_up_l));
    memset(s_up_r, 0, sizeof(s_up_r));
    s_bypass = false;
    s_delay_lent = false;
    s_generation++;
}

_Static_assert((REVERB_TANK + REVERB_FRONT + DELAY_RING) * 2u + (CHORUS_LEN + CLEAR_LEN) * 4u <= TILES_FX_MEMORY_BYTES, "fx memory");
_Static_assert(DAT(908) == 732u && DAT(3163) == 2551u, "the plate's lengths");
/* FRONT_END and TANK_END fit their rings: test_fx.c. */
TILES_AUDIO_COLD uint32_t tiles_fx_reverb_extent(bool tank) {
    return tank ? TANK_END : FRONT_END;
}

TILES_AUDIO_COLD void tiles_fx_set_bus(const tiles_fx_bus_t *bus) {
    s_bus = *bus;
    s_ready = true;
    apply_bus();
}

TILES_AUDIO_COLD const tiles_fx_bus_t *tiles_fx_bus(void) {
    if (!s_ready) {
        s_bus = g_tiles_fx_bus_default;
        s_ready = true;
    }
    return &s_bus;
}

void tiles_fx_set_bypass(bool bypass) {
    s_bypass = bypass;
}

uint32_t tiles_fx_generation(void) {
    return s_generation;
}

TILES_AUDIO_COLD int16_t *tiles_fx_delay_lend(uint32_t *samples) {
    if (s_bypass || s_dl.ring.buf == NULL) {
        return NULL;
    }
    s_delay_lent = true;
    *samples = s_dl.ring.size;
    return (int16_t *)s_dl.ring.buf; /* the tape's 16-bit samples, while lent */
}

TILES_AUDIO_COLD void tiles_fx_delay_return(void) {
    if (!s_delay_lent || s_bypass) {
        return;
    }
    uint16_t *buf = s_dl.ring.buf;
    uint32_t size = s_dl.ring.size;
    memset(buf, 0, size * sizeof(uint16_t));
    memset(&s_dl, 0, sizeof(s_dl));
    s_dl.ring = (ring_t){buf, size, 0u};
    s_dl.time = -1.0f;
    s_delay_lent = false;
}

bool tiles_fx_delay_lent(void) {
    return s_delay_lent;
}

/* ---- The pump ---------------------------------------------------------- */

#define PUMP_ATTACK_S 0.006f

void tiles_fx_pump_kick(void) {
    s_pump_t = 0.0f;
    s_pump_from = s_dip_to;
}

void tiles_fx_pump_beat(void) {
    if (s_pump_t > 0.5f * s_beat_s) {
        tiles_fx_pump_kick();
    }
}

/* Down along a smooth S from wherever it is (a corner or a jump clicks on a
 * held bass), back up along another over the release. */
static float pump_dip(float t, float release) {
    if (t < PUMP_ATTACK_S) {
        float a = t * (1.0f / PUMP_ATTACK_S);
        return s_pump_from + (1.0f - s_pump_from) * a * a * (3.0f - 2.0f * a);
    }
    float x = (t - PUMP_ATTACK_S) / release;
    if (x >= 1.0f) {
        return 0.0f;
    }
    float u = 1.0f - x;
    return u * u * (1.0f + 2.0f * x);
}

void tiles_fx_block_begin(uint32_t n, float beats_per_second) {
    s_beat_s = beats_per_second > 0.1f ? 1.0f / beats_per_second : 0.5f;
    float release = synth_clamp(s_bus.pump_release * s_beat_s, 0.08f, 0.6f);
    s_dip_from = s_dip_to;
    s_pump_t = s_pump_t < 100.0f ? s_pump_t + (float)n * (1.0f / FS) : s_pump_t;
    s_dip_to = pump_dip(s_pump_t, release);
}

/* ---- Inserts ------------------------------------------------------------- */

/* The overdrive anti-aliased (synth_dsp.h, synth_sat_adaa()). */
INLINE float drive_sample(tiles_fx_insert_t *s, uint32_t ch, float x) {
    return synth_sat_adaa(x, &s->x_prev[ch]);
}

void tiles_fx_insert_reset(tiles_fx_insert_t *s) {
    memset(s, 0, sizeof(*s));
}

TILES_AUDIO_FAST void tiles_fx_insert(tiles_fx_insert_t *s, const tiles_fx_amounts_t *fx, float *l, float *r, uint32_t n) {
    if (fx->drive > 0.0f) {
        float drive = synth_clamp(fx->drive, 0.0f, 1.0f);
        float g = 1.0f + 24.0f * drive * drive;               /* up to +28 dB */
        float bias = 0.15f * drive;                           /* asymmetry: even harmonics */
        float makeup = 1.0f / __builtin_sqrtf(g);
        float fc = 18000.0f * synth_exp2(-3.6f * synth_clamp(fx->dark, 0.0f, 1.0f)); /* 18 kHz .. 1.5 kHz */
        float a = 1.0f - synth_exp2(-fc * (2.0f * SYNTH_PI / FS) * 1.442695f);
        /* Silence in, silence out: the bias's own level out before the DC
         * blocker, or the first note after a sound change starts with a pop. */
        float rest = bias, still = synth_sat_adaa(bias, &rest);
        s->x_prev[0] += bias - s->bias;
        s->x_prev[1] += bias - s->bias;
        s->bias = bias;
        float tl = s->tone[0], tr = s->tone[1];
        float dxl = s->dc_x[0], dyl = s->dc_y[0], dxr = s->dc_x[1], dyr = s->dc_y[1];
        for (uint32_t i = 0; i < n; i++) {
            float yl = drive_sample(s, 0u, l[i] * g + bias) - still;
            float yr = drive_sample(s, 1u, r[i] * g + bias) - still;
            float ol = yl - dxl + 0.9987f * dyl; /* DC block, ~10 Hz */
            float or_ = yr - dxr + 0.9987f * dyr;
            dxl = yl;
            dyl = ol;
            dxr = yr;
            dyr = or_;
            tl += a * (ol - tl);
            tr += a * (or_ - tr);
            l[i] = tl * makeup;
            r[i] = tr * makeup;
        }
        s->tone[0] = tl;
        s->tone[1] = tr;
        s->dc_x[0] = dxl;
        s->dc_y[0] = dyl;
        s->dc_x[1] = dxr;
        s->dc_y[1] = dyr;
    } else { /* off, it follows the sound: turned on, it goes on from there */
        s->x_prev[0] = s->dc_x[0] = s->dc_y[0] = s->tone[0] = l[n - 1u];
        s->x_prev[1] = s->dc_x[1] = s->dc_y[1] = s->tone[1] = r[n - 1u];
        s->bias = 0.0f;
    }
    if (fx->crush > 0.0f) {
        /* The first half only takes bits away (16 to 8: grit, nothing folded
         * back); the second also holds samples (48 kHz to 2.1 kHz, down to
         * 5 bits): the hold's aliasing is the lo-fi end, not a little grit. */
        float c = synth_clamp(fx->crush, 0.0f, 1.0f);
        float hi = c > 0.5f ? 2.0f * c - 1.0f : 0.0f;
        float rate = synth_exp2(-4.5f * hi);
        float q = synth_exp2(c <= 0.5f ? 15.0f - 16.0f * c : 7.0f - 3.0f * hi), inv_q = 1.0f / q;
        for (uint32_t i = 0; i < n; i++) {
            s->crush_phase += rate;
            if (s->crush_phase >= 1.0f) {
                s->crush_phase -= 1.0f;
                s->hold[0] = __builtin_rintf(l[i] * q) * inv_q;
                s->hold[1] = __builtin_rintf(r[i] * q) * inv_q;
            }
            l[i] = s->hold[0];
            r[i] = s->hold[1];
        }
    }
    if (fx->pump > 0.0f) {
        float depth = synth_clamp(fx->pump, 0.0f, 1.0f);
        float g = 1.0f - depth * s_dip_from;
        float step = depth * (s_dip_from - s_dip_to) / (float)n;
        for (uint32_t i = 0; i < n; i++) {
            l[i] *= g;
            r[i] *= g;
            g += step;
        }
    }
}

/* ---- The shared effects ---------------------------------------------------- */

static bool silent(const float *x, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        if (x[i] != 0.0f) {
            return false;
        }
    }
    return true;
}

/* Asleep after a long silence in and out; any input wakes it. */
static bool awake(uint32_t *quiet, const float *in, uint32_t n) {
    if (!silent(in, n)) {
        *quiet = 0u;
    }
    return *quiet < QUIET_BLOCKS;
}

static void note_output(uint32_t *quiet, float peak) {
    if (peak < QUIET_LEVEL) {
        *quiet = *quiet < QUIET_BLOCKS ? *quiet + 1u : *quiet;
    } else {
        *quiet = 0u;
    }
}

TILES_AUDIO_FAST static void chorus_run(const float *in, float *l, float *r, uint32_t n) {
    chorus_t *c = &s_ch;
    if (!awake(&c->quiet, in, n)) {
        return;
    }
    float depth = synth_clamp(s_bus.chorus_depth, 0.0f, 1.0f);
    float rate = synth_clamp(s_bus.chorus_rate, 0.0f, 1.0f);
    c->slow += (0.3f + 0.9f * rate) * (float)n * (1.0f / FS); /* 0.3 .. 1.2 Hz */
    c->fast += (4.5f + 3.0f * rate) * (float)n * (1.0f / FS); /* 4.5 .. 7.5 Hz */
    c->slow -= (float)(int32_t)c->slow;
    c->fast -= (float)(int32_t)c->fast;
    float from[3], step[3];
    for (uint32_t i = 0; i < 3u; i++) {
        float third = (float)i * (1.0f / 3.0f);
        float d = CHORUS_BASE + depth * (72.0f * synth_sin_turns(c->slow + third) + 6.0f * synth_sin_turns(c->fast + third));
        from[i] = c->d[i];
        step[i] = (d - from[i]) / (float)n;
        c->d[i] = d;
    }
    const uint32_t mask = CHORUS_LEN - 1u;
    float peak = 0.0f;
    for (uint32_t s = 0; s < n; s++) {
        c->buf[c->wp] = in[s];
        float t[3];
        for (uint32_t i = 0; i < 3u; i++) {
            float d = from[i];
            from[i] += step[i];
            uint32_t k = (uint32_t)d;
            float f = d - (float)k;
            float a = c->buf[(c->wp + k) & mask], b = c->buf[(c->wp + k + 1u) & mask];
            t[i] = a + f * (b - a);
        }
        float yl = 0.66f * (t[0] + 0.5f * t[1]);
        float yr = 0.66f * (t[2] + 0.5f * t[1]);
        l[s] += yl;
        r[s] += yr;
        peak = synth_clamp(__builtin_fabsf(yl) + __builtin_fabsf(yr), peak, 1e9f);
        c->wp = (c->wp - 1u) & mask;
    }
    note_output(&c->quiet, peak);
}

/* A line's sample `d` back, by a cubic through four: straight lines
 * between samples would dull the highs, more or less as the tap moves. */
static inline __attribute__((always_inline)) float tap4(const float *buf, uint32_t wp, float d) {
    const uint32_t k = (uint32_t)d, mask = CLEAR_LEN - 1u;
    const float f = d - (float)k;
    const float xm = buf[(wp + k - 1u) & mask], x0 = buf[(wp + k) & mask], x1 = buf[(wp + k + 1u) & mask],
                x2 = buf[(wp + k + 2u) & mask];
    const float c1 = 0.5f * (x1 - xm), v = x0 - x1, w = c1 + v, a = w + v + 0.5f * (x2 - x0);
    return ((a * f - (w + a)) * f + c1) * f + x0;
}

static __attribute__((noinline)) void clear_run(const float *in, float *l, float *r, uint32_t n) {
    clear_t *c = &s_cl;
    if (!awake(&c->quiet, in, n)) {
        return;
    }
    c->phase += (0.16f + 0.7f * synth_clamp(s_bus.chorus_rate, 0.0f, 1.0f)) * (float)n * (1.0f / FS); /* 0.16 .. 0.86 Hz */
    c->phase -= (float)(int32_t)c->phase;
    const float swing = CLEAR_MOVE * synth_clamp(s_bus.chorus_depth * (1.0f / 0.6f), 0.0f, 1.0f) *
                        (4.0f * __builtin_fabsf(c->phase - 0.5f) - 1.0f);
    float low = c->low, peak = 0.0f;
    for (uint32_t s = 0; s < n; s++) {
        low += CLEAR_LOWS * (in[s] - low);
        c->buf[(c->wp - s) & (CLEAR_LEN - 1u)] = in[s] - low;
    }
    c->low = low;
    for (uint32_t side = 0; side < 2u; side++) {
        const float to = side == 0u ? CLEAR_MID + swing : CLEAR_MID - swing;
        float d = c->d[side], *out = side == 0u ? l : r;
        const float step = (to - d) / (float)n;
        for (uint32_t s = 0; s < n; s++) {
            float y = CLEAR_LEVEL * tap4(c->buf, c->wp - s, d);
            out[s] += y;
            peak = __builtin_fmaxf(peak, __builtin_fabsf(y));
            d += step;
        }
        c->d[side] = to;
    }
    c->wp = (c->wp - n) & (CLEAR_LEN - 1u);
    note_output(&c->quiet, peak);
}

/* The echo time for the tempo, halved until it fits the line. The loop
 * keeps it exactly, so echoes stay evenly spaced; each is the half-band's
 * way down and up late (29 samples at 48 kHz, 0.6 ms). */
static float delay_target(float beats_per_second) {
    float sixteenths = synth_clamp(s_bus.delay_sixteenths, 0.25f, 16.0f);
    float t = sixteenths * 0.25f / (beats_per_second > 0.1f ? beats_per_second : 2.0f) * FS2;
    while (t > (float)(DELAY_MAX - 4u) - DELAY_WOW) {
        t *= 0.5f;
    }
    return t;
}

static void delay_run(const float *in, float *l, float *r, float *to_reverb, uint32_t n, float beats_per_second) {
    delay_t *d = &s_dl;
    if (s_delay_lent || !awake(&d->quiet, in, n)) {
        return;
    }
    float target = delay_target(beats_per_second);
    if (d->time < 0.0f) {
        d->time = target;
    }
    /* Glides to a new tempo's time over ~70 ms, tape-like, never a jump. */
    float t_from = d->time, t_to = d->time + (target - d->time) * 0.2f;
    d->time = t_to;
    d->wow_phase += 0.35f * (float)n * (1.0f / FS2);
    d->wow_phase -= (float)(int32_t)d->wow_phase;
    float wow = DELAY_WOW * (1.0f + synth_sin_turns(d->wow_phase));
    float fb = synth_clamp(s_bus.delay_feedback, 0.0f, 0.95f);
    float lp_a = 1.0f - synth_exp2(-(2500.0f * synth_exp2(2.3f * synth_clamp(s_bus.delay_tone, 0.0f, 1.0f))) *
                                   (2.0f * SYNTH_PI / FS2) * 1.442695f); /* 2.5 .. 12 kHz */
    const float hp_a = 1.0f - 0.98442f * 0.98442f;                       /* ~120 Hz */
    const float send = synth_clamp(s_bus.delay_to_reverb, 0.0f, 1.0f);
    const uint32_t base_r = DELAY_MAX + 4u;
    uint16_t *const buf = d->ring.buf;
    const uint32_t size = d->ring.size;
    uint32_t wp = d->ring.wp;
    float lp0 = d->lp[0], lp1 = d->lp[1], lo0 = d->lo[0], lo1 = d->lo[1];
    const float half_send = 0.5f * send;
    float peak = 0.0f;
    const float t_step = (t_to - t_from) / (float)n;
    float t = t_from + wow;
    /* In the ring's units (x Q); feedback is at most 0.95 and the filters
     * never gain. */
    for (uint32_t s = 0; s < n; s++, t += t_step) {
        uint32_t i = (uint32_t)t;
        float f = t - (float)i;
        uint32_t a = wp + i, b = a + base_r;
        float la = f32h(buf[wrapi(a, size)]), lb = f32h(buf[wrapi(a + 1u, size)]);
        float ra = f32h(buf[wrapi(b, size)]), rb = f32h(buf[wrapi(b + 1u, size)]);
        float ol = la + f * (lb - la), or_ = ra + f * (rb - ra);
        lp0 += lp_a * (or_ - lp0); /* the left line hears the right's echo */
        lo0 += hp_a * (lp0 - lo0);
        lp1 += lp_a * (ol - lp1);
        lo1 += hp_a * (lp1 - lo1);
        buf[wp] = q16(in_q(in[s]) + fb * (lp0 - lo0));
        buf[wrapi(wp + base_r, size)] = q16(fb * (lp1 - lo1));
        ol *= INV_Q;
        or_ *= INV_Q;
        l[s] += ol;
        r[s] += or_;
        to_reverb[s] += half_send * (ol + or_);
        peak = synth_clamp(__builtin_fabsf(ol) + __builtin_fabsf(or_), peak, 1e9f);
        wp = wp == 0u ? size - 1u : wp - 1u;
    }
    d->ring.wp = wp;
    d->lp[0] = lp0;
    d->lp[1] = lp1;
    d->lo[0] = lo0;
    d->lo[1] = lo1;
    note_output(&d->quiet, peak);
}

#define FM (REVERB_FRONT - 1u)
#define TM (REVERB_TANK - 1u)

/* Scheduled early, the ring addresses went to the stack (247 -> 217 cycles). */
TILES_AUDIO_ONE_COPY TILES_AUDIO_NO_SCHED1 static void reverb_run(const float *in, float *l, float *r, uint32_t n) {
    reverb_t *rv = &s_rv;
    if (!awake(&rv->quiet, in, n)) {
        return;
    }
    rv->lfo_phase += 0.8f * (float)n * (1.0f / FS2);
    rv->lfo_phase -= (float)(int32_t)rv->lfo_phase;
    uint16_t *const fr = rv->front, *const tk = rv->tank;
    uint32_t wp = rv->wp;
    /* The tank's two modulated allpasses, in quadrature, 0 .. 2 x excursion. */
    const float ap1l_r = (float)(AP1L + DAT(672)) + rv->exc * (1.0f + synth_sin_turns(rv->lfo_phase));
    const float ap1r_r = (float)(AP1R + DAT(908)) + rv->exc * (1.0f + synth_sin_turns(rv->lfo_phase + 0.25f));
    const float decay = rv->decay, diff2 = rv->diff2, damp_a = rv->damp_a;
    const float out_gain = REVERB_GAIN * INV_Q;
    const uint32_t pre_r = PRE + rv->pre_d;
    const bool pre = rv->pre_d > 0u;
    float bw = rv->bw, damp0 = rv->damp[0], damp1 = rv->damp[1], end0 = rv->end[0], end1 = rv->end[1];
    float peak = 0.0f;
    for (uint32_t s = 0; s < n; s++) {
        float x = in_q(in[s]);
        if (pre) {
            wm(fr, FM, wp, PRE, x);
            x = rm(fr, FM, wp, pre_r);
        }
        bw += 0.9775f * (x - bw); /* input bandwidth: Dattorro's, as one 24 kHz step of 0.85 */
        x = apm(fr, FM, wp, IN0, IN0 + DAT(142), 0.75f, bw);
        x = apm(fr, FM, wp, IN1, IN1 + DAT(107), 0.75f, x);
        x = apm(fr, FM, wp, IN2, IN2 + DAT(379), 0.625f, x);
        x = apm(fr, FM, wp, IN3, IN3 + DAT(277), 0.625f, x);
        float into0 = x + decay * end1, into1 = x + decay * end0;
        /* Each half: decay diffusion 1 (an allpass of -0.70, its length
         * moving), a delay, damping, decay diffusion 2, a delay. */
        float z = rm_frac(fr, FM, wp, ap1l_r);
        float v = into0 - 0.70f * z;
        wm(fr, FM, wp, AP1L, v);
        wm(tk, TM, wp, DEL1L, z + 0.70f * v);
        damp0 += damp_a * (rm(tk, TM, wp, DEL1L + DAT(4453)) - damp0);
        float y = apm(tk, TM, wp, AP2L, AP2L + DAT(1800), diff2, damp0 * decay);
        wm(tk, TM, wp, DEL2L, y);
        end0 = rm(tk, TM, wp, DEL2L + DAT(3720));

        z = rm_frac(fr, FM, wp, ap1r_r);
        v = into1 - 0.70f * z;
        wm(fr, FM, wp, AP1R, v);
        wm(tk, TM, wp, DEL1R, z + 0.70f * v);
        damp1 += damp_a * (rm(tk, TM, wp, DEL1R + DAT(4217)) - damp1);
        y = apm(tk, TM, wp, AP2R, AP2R + DAT(2656), diff2, damp1 * decay);
        wm(tk, TM, wp, DEL2R, y);
        end1 = rm(tk, TM, wp, DEL2R + DAT(3163));

        /* His table 2: seven taps a side, mirrored. */
        float sl = rm(tk, TM, wp, DEL1R + DAT(266)) + rm(tk, TM, wp, DEL1R + DAT(2974)) -
                   rm(tk, TM, wp, AP2R + DAT(1913)) + rm(tk, TM, wp, DEL2R + DAT(1996)) -
                   rm(tk, TM, wp, DEL1L + DAT(1990)) - rm(tk, TM, wp, AP2L + DAT(187)) -
                   rm(tk, TM, wp, DEL2L + DAT(1066));
        float sr = rm(tk, TM, wp, DEL1L + DAT(353)) + rm(tk, TM, wp, DEL1L + DAT(3627)) -
                   rm(tk, TM, wp, AP2L + DAT(1228)) + rm(tk, TM, wp, DEL2L + DAT(2673)) -
                   rm(tk, TM, wp, DEL1R + DAT(2111)) - rm(tk, TM, wp, AP2R + DAT(335)) -
                   rm(tk, TM, wp, DEL2R + DAT(121));
        float ol = out_gain * sl, or_ = out_gain * sr;
        l[s] += ol;
        r[s] += or_;
        peak = synth_clamp(__builtin_fabsf(ol) + __builtin_fabsf(or_), peak, 1e9f);
        wp--;
    }
    rv->wp = wp;
    rv->bw = bw;
    rv->damp[0] = damp0;
    rv->damp[1] = damp1;
    rv->end[0] = end0;
    rv->end[1] = end1;
    note_output(&rv->quiet, peak);
}

/* A block of silence counted in (anything else starts the count again):
 * true once `hist` samples of it have gone through the filter, whose
 * history is then all silence and so is its output: skipping it changes
 * nothing, and taking up again is exact. */
static bool hb_quiet(uint32_t *count, const float *in, uint32_t n, uint32_t hist) {
    for (uint32_t i = 0; i < n; i++) {
        if (in[i] != 0.0f) {
            *count = 0;
            return false;
        }
    }
    if (*count >= hist) {
        return true;
    }
    *count += n;
    return false;
}

/* 48 kHz to 24: n (even) in, n / 2 out; `h` the last HB_DOWN_HIST inputs. */
TILES_AUDIO_ONE_COPY static void down(const float *in, uint32_t n, float *out, float *h) {
    float b[HB_DOWN_HIST + TILES_FX_BLOCK_MAX];
    memcpy(b, h, HB_DOWN_HIST * sizeof(float));
    memcpy(&b[HB_DOWN_HIST], in, n * sizeof(float));
    for (uint32_t m = 0; m < n / 2u; m++) {
        const float *x = &b[2u * m + 2u * HB_PAIRS - 1u]; /* the centre tap */
        /* two sums side by side: neither waits on the other's adds */
        float ya = 0.5f * x[0] + k_hb[0] * (x[-1] + x[1]) + k_hb[2] * (x[-5] + x[5]) + k_hb[4] * (x[-9] + x[9]) +
                   k_hb[6] * (x[-13] + x[13]);
        float yb = k_hb[1] * (x[-3] + x[3]) + k_hb[3] * (x[-7] + x[7]) + k_hb[5] * (x[-11] + x[11]);
        out[m] = ya + yb;
    }
    memcpy(h, &b[n], HB_DOWN_HIST * sizeof(float));
}

/* 24 kHz to 48: n in, 2n added into out; `h` the last HB_UP_HIST inputs.
 * One phase is an input as it was, the other the odd taps between them. */
TILES_AUDIO_ONE_COPY static void up(const float *in, uint32_t n, float *out, float *h) {
    float c[HB_UP_HIST + TILES_FX_BLOCK_MAX / 2u];
    memcpy(c, h, HB_UP_HIST * sizeof(float));
    memcpy(&c[HB_UP_HIST], in, n * sizeof(float));
    for (uint32_t m = 0; m < n; m++) {
        const float *x = &c[m + HB_PAIRS - 1u]; /* between x[0] and x[1] */
        float ya = k_hb[0] * (x[0] + x[1]) + k_hb[2] * (x[-2] + x[3]) + k_hb[4] * (x[-4] + x[5]) + k_hb[6] * (x[-6] + x[7]);
        float yb = k_hb[1] * (x[-1] + x[2]) + k_hb[3] * (x[-3] + x[4]) + k_hb[5] * (x[-5] + x[6]);
        out[2u * m] += 2.0f * (ya + yb);
        out[2u * m + 1u] += x[1];
    }
    memcpy(h, &c[n], HB_UP_HIST * sizeof(float));
}

/* ---- The in-key resonators ------------------------------------------------- */

/* A rotating phasor a note (z = z * p + g x, its real part out: stable at
 * any ring), run at 24 kHz (the notes are under 600 Hz), its output
 * interpolated back up; silent sends cost nothing once the ring has died. */
#define RES_MAX 14u
#define RES_LOW_NOTE 48 /* C3 */
#define RES_SPAN 26     /* notes from it */
#define RES_GAIN 0.5f
typedef struct {
    float pr, pi, g; /* the pole and the input's gain */
    float zr, zi;
} res_t;
static res_t s_res[RES_MAX];
static uint32_t s_res_count;
static volatile uint32_t s_scale_want = 0x5ADu; /* C minor until TILES says */
static uint32_t s_scale_tuned = UINT32_MAX;
static float s_res_decay_tuned = -1.0f;
static float s_res_last;   /* the last 24 kHz output, for the interpolation */
static float s_res_last_r;
static float s_res_ring;   /* how loud the bank still rings */

void tiles_fx_set_scale(uint16_t pitch_classes) {
    s_scale_want = pitch_classes & 0xFFFu;
}

uint16_t tiles_fx_scale(void) {
    return (uint16_t)s_scale_want;
}

/* The bank on the scale's notes, rings kept (a key change glides). */
TILES_AUDIO_COLD static void res_tune(uint32_t mask, float decay) {
    float t60 = 0.6f + 5.4f * synth_clamp(decay, 0.0f, 1.0f);
    float r = expf(-6.9078f / (t60 * (FS * 0.5f)));
    uint32_t n = 0;
    for (int32_t note = RES_LOW_NOTE; note < RES_LOW_NOTE + RES_SPAN && n < RES_MAX; note++) {
        if (((mask >> (uint32_t)(note % 12)) & 1u) == 0u) {
            continue;
        }
        float w = 2.0f * SYNTH_PI * 440.0f * synth_exp2(((float)note - 69.0f) * (1.0f / 12.0f)) / (FS * 0.5f);
        res_t *q = &s_res[n++];
        q->pr = r * cosf(w);
        q->pi = r * sinf(w);
        q->g = (1.0f - r) * RES_GAIN;
    }
    for (uint32_t i = n; i < RES_MAX; i++) {
        s_res[i].zr = s_res[i].zi = 0.0f;
    }
    s_res_count = n;
}

void tiles_fx_resonator(const float *in, float *l, float *r, uint32_t n) {
    if (s_bypass || (n & 1u) != 0u) {
        return;
    }
    uint32_t want = s_scale_want;
    float decay = s_ready ? s_bus.resonator_decay : g_tiles_fx_bus_default.resonator_decay;
    if (want != s_scale_tuned || decay != s_res_decay_tuned) {
        res_tune(want, decay);
        s_scale_tuned = want;
        s_res_decay_tuned = decay;
    }
    if (s_res_ring < 1e-6f && silent(in, n)) {
        return;
    }
    float half[TILES_FX_BLOCK_MAX / 2u];
    float out_l[TILES_FX_BLOCK_MAX / 2u] = {0}, out_r[TILES_FX_BLOCK_MAX / 2u] = {0};
    _Pragma("GCC unroll 1")
    for (uint32_t i = 0; i < n / 2u; i++) {
        half[i] = 0.5f * (in[2u * i] + in[2u * i + 1u]);
    }
    float ring = 0.0f;
    for (uint32_t k = 0; k < s_res_count; k++) {
        res_t *q = &s_res[k];
        float zr = q->zr, zi = q->zi;
        const float pr = q->pr, pi = q->pi, g = q->g;
        float *out = (k & 1u) != 0u ? out_r : out_l;
        _Pragma("GCC unroll 2")
        for (uint32_t i = 0; i < n / 2u; i++) {
            float nr = pr * zr - pi * zi + g * half[i];
            zi = pr * zi + pi * zr;
            zr = nr;
            out[i] += zr;
        }
        q->zr = zr;
        q->zi = zi;
        ring += __builtin_fabsf(zr) + __builtin_fabsf(zi);
    }
    s_res_ring = ring;
    /* Back to 48 kHz: each new output and the halfway point before it; the
     * two sides lean into each other a little. */
    float pl = s_res_last, pr_ = s_res_last_r;
    _Pragma("GCC unroll 1")
    for (uint32_t i = 0; i < n / 2u; i++) {
        float yl = 0.8f * out_l[i] + 0.2f * out_r[i], yr = 0.8f * out_r[i] + 0.2f * out_l[i];
        l[2u * i] += 0.5f * (pl + yl);
        r[2u * i] += 0.5f * (pr_ + yr);
        l[2u * i + 1u] += yl;
        r[2u * i + 1u] += yr;
        pl = yl;
        pr_ = yr;
    }
    s_res_last = pl;
    s_res_last_r = pr_;
}

TILES_AUDIO_COLD void tiles_fx_rescue(void) {
    s_res_last = s_res_last_r = s_res_ring = 0.0f;
    for (uint32_t i = 0; i < RES_MAX; i++) {
        s_res[i].zr = s_res[i].zi = 0.0f;
    }
    if (!s_bypass && s_rv.tank != NULL) { /* bypassed: the memory is the pad capture's */
        tiles_fx_init(s_rv.tank);         /* the tank's first in it */
    }
}

void tiles_fx_busses(const float *chorus_in, const float *clear_in, const float *delay_in, const float *reverb_in,
                     float *l, float *r, uint32_t n, float beats_per_second) {
    if (s_bypass || n > TILES_FX_BLOCK_MAX || (n & 1u) != 0u) {
        return;
    }
    const uint32_t half = n / 2u;
    float dl[TILES_FX_BLOCK_MAX / 2u], rv[TILES_FX_BLOCK_MAX / 2u];
    float ol[TILES_FX_BLOCK_MAX / 2u] = {0}, or_[TILES_FX_BLOCK_MAX / 2u] = {0};
    if (hb_quiet(&s_hb_quiet[0], delay_in, n, HB_DOWN_HIST)) {
        memset(dl, 0, half * sizeof(float));
    } else {
        down(delay_in, n, dl, s_down_delay);
    }
    if (hb_quiet(&s_hb_quiet[1], reverb_in, n, HB_DOWN_HIST)) {
        memset(rv, 0, half * sizeof(float));
    } else {
        down(reverb_in, n, rv, s_down_reverb);
    }
    delay_run(dl, ol, or_, rv, half, beats_per_second);
    reverb_run(rv, ol, or_, half);
    float back[TILES_FX_BLOCK_MAX];
    memcpy(back, ol, half * sizeof(float));
    memcpy(&back[half], or_, half * sizeof(float));
    if (!hb_quiet(&s_hb_quiet[2], back, n, HB_UP_HIST)) {
        up(ol, half, l, s_up_l);
        up(or_, half, r, s_up_r);
    }
    chorus_run(chorus_in, l, r, n);
    clear_run(clear_in, l, r, n);
}

TILES_AUDIO_COLD uint32_t tiles_fx_bench(uint32_t which, uint32_t frames, uint32_t (*cycles)(void)) {
    if (s_bypass) {
        return 0u; /* the memory is the pad capture's */
    }
    float in[TILES_FX_BLOCK_MAX], l[TILES_FX_BLOCK_MAX], r[TILES_FX_BLOCK_MAX], rev[TILES_FX_BLOCK_MAX];
    tiles_fx_amounts_t a;
    memset(&a, 0, sizeof(a));
    a.drive = which == TILES_FX_BENCH_DRIVE ? 0.5f : 0.0f;
    a.crush = which == TILES_FX_BENCH_CRUSH ? 0.5f : 0.0f;
    a.pump = which == TILES_FX_BENCH_PUMP ? 0.5f : 0.0f;
    tiles_fx_insert_t ins;
    tiles_fx_insert_reset(&ins);
    uint32_t rng = 0x1234567u;
    uint64_t total = 0;
    uint32_t done = 0;
    while (done < frames) {
        for (uint32_t i = 0; i < TILES_FX_BLOCK_MAX; i++) {
            in[i] = 0.1f * synth_rand_bipolar(&rng);
            l[i] = r[i] = in[i];
            rev[i] = 0.0f;
        }
        uint32_t t0 = cycles();
        switch (which) {
        case TILES_FX_BENCH_CHORUS:
            chorus_run(in, l, r, TILES_FX_BLOCK_MAX);
            break;
        case TILES_FX_BENCH_CLEAR:
            clear_run(in, l, r, TILES_FX_BLOCK_MAX);
            break;
        case TILES_FX_BENCH_DELAY: /* at its half rate: a block's half */
            delay_run(in, l, r, rev, TILES_FX_BLOCK_MAX / 2u, 2.0f);
            break;
        case TILES_FX_BENCH_REVERB:
            reverb_run(in, l, r, TILES_FX_BLOCK_MAX / 2u);
            break;
        case TILES_FX_BENCH_RESAMPLE: { /* the live histories: the bench runs only while no audio streams */
            float dl[TILES_FX_BLOCK_MAX / 2u], rv2[TILES_FX_BLOCK_MAX / 2u];
            down(in, TILES_FX_BLOCK_MAX, dl, s_down_delay);
            down(in, TILES_FX_BLOCK_MAX, rv2, s_down_reverb);
            up(dl, TILES_FX_BLOCK_MAX / 2u, l, s_up_l);
            up(rv2, TILES_FX_BLOCK_MAX / 2u, r, s_up_r);
            break;
        }
        default:
            tiles_fx_block_begin(TILES_FX_BLOCK_MAX, 2.0f);
            tiles_fx_insert(&ins, &a, l, r, TILES_FX_BLOCK_MAX);
            break;
        }
        total += cycles() - t0;
        done += TILES_FX_BLOCK_MAX;
    }
    tiles_fx_init(s_rv.tank); /* its noise out of the rings, or the next stream starts with it */
    return (uint32_t)(total / done);
}
