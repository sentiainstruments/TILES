#include "sampler.h"

#include "audio_hot.h"

#include <math.h>
#include <string.h>

_Static_assert(TILES_SAMPLER_RING_BYTES % TILES_SAMPLER_CHUNK_BYTES == 0u, "chunks never straddle the ring's end");
_Static_assert(TILES_SAMPLER_HEAD_BYTES % TILES_SAMPLER_CHUNK_BYTES == 0u, "streaming starts on a chunk");
_Static_assert(TILES_SAMPLER_HEAD_BYTES < TILES_SAMPLER_RING_BYTES, "the head fits the ring with room to stream");
_Static_assert((TILES_SAMPLER_RING_BYTES & (TILES_SAMPLER_RING_BYTES - 1u)) == 0u, "ring is a power of two");

/* Written by core 0 only while `ready` is false; core 1 reads it after
 * seeing ready (acquire). gen changes with every change of contents. */
typedef struct {
    bool ready;
    bool factory; /* the built-in kit's */
    uint8_t channels;
    uint32_t gen;
    uint32_t bytes;
    uint32_t flash_offset;
} slot_t;

typedef struct {
    bool active;
    bool fading; /* its drum was hit again, on another voice */
    uint8_t slot;
    uint8_t channels;
    uint32_t gen;
    uint32_t serial; /* a restart's number: a chunk started before it is dropped */
    uint32_t bytes;
    uint32_t flash_offset;
    uint32_t fetched;  /* audio bytes in the ring, counted from the start */
    uint32_t consumed; /* audio bytes played */
    float gl, gr;
    float rate, frac; /* frames a frame played (the tune), and between two */
    float env, env_k; /* the decay's fade */
    float last_l, last_r; /* its last frame out */
    float rest_l, rest_r; /* what a new hit or its own end cut off, dying away in ~1 ms */
    uint32_t age;
    uint32_t ring[TILES_SAMPLER_RING_BYTES / 4u];
} voice_t;

#define SILENT 0.0005f /* -66 dB: a faded voice ends */
#define REST_K 0.98f   /* 50 samples */
/* A drum hit again rings out under the new hit with this time constant: cut
 * shorter, a low one clicks. */
#define FADE_MS 3.0f

static slot_t s_slot[TILES_SAMPLE_SLOT_COUNT];
static uint32_t s_head[TILES_SAMPLE_SLOT_COUNT][TILES_SAMPLER_HEAD_BYTES / 4u];
static voice_t s_voice[TILES_SAMPLER_VOICES];
static const tiles_sampler_fetch_t *s_fetch;
static uint32_t s_age;
static uint32_t s_underruns;
/* Core 0 writes them, a hit on core 1 reads them: one float each, whole. */
static volatile float s_pitch[TILES_SAMPLE_SLOT_COUNT], s_decay[TILES_SAMPLE_SLOT_COUNT];

static struct {
    bool active;
    bool copy; /* the tape's chunk, not a voice's */
    uint8_t voice;
    uint32_t serial;
    uint32_t bytes;
} s_inflight;

/* The granular tape's copy: `fetched` source bytes have landed and been
 * mixed down into `frames` mono samples at dst. */
static struct {
    bool active;
    uint8_t slot;
    uint8_t channels;
    uint32_t gen;
    uint32_t serial;
    uint32_t flash_offset;
    uint32_t bytes; /* source bytes to copy */
    uint32_t fetched;
    uint32_t frames;
    uint64_t energy; /* sum of the mono samples' squares, for its loudness */
    int16_t *dst;
} s_copy;

/* A stereo chunk lands at dst + frames as it is in flash, then folds down
 * in place: each mono sample is written at or before the pair it reads. */
static void copy_mix(uint32_t src_bytes) {
    int16_t *d = s_copy.dst + s_copy.frames;
    uint32_t n = src_bytes / (2u * s_copy.channels);
    if (s_copy.channels == 2u) {
        for (uint32_t i = 0; i < n; i++) {
            d[i] = (int16_t)(((int32_t)d[2u * i] + (int32_t)d[2u * i + 1u]) / 2);
        }
    }
    uint64_t e = 0;
    for (uint32_t i = 0; i < n; i++) {
        e += (uint64_t)((int32_t)d[i] * (int32_t)d[i]);
    }
    s_copy.energy += e;
    s_copy.frames += n;
    s_copy.fetched += src_bytes;
}

TILES_AUDIO_COLD void tiles_sampler_init(const tiles_sampler_fetch_t *fetch) {
    memset(s_slot, 0, sizeof(s_slot));
    memset(s_voice, 0, sizeof(s_voice));
    memset(&s_inflight, 0, sizeof(s_inflight));
    memset(&s_copy, 0, sizeof(s_copy));
    s_fetch = fetch;
    s_age = 0;
    s_underruns = 0;
    for (uint32_t i = 0; i < TILES_SAMPLE_SLOT_COUNT; i++) {
        s_pitch[i] = 1.0f;
        s_decay[i] = 1.0f;
    }
}

TILES_AUDIO_COLD void tiles_sampler_shape(uint8_t slot, float pitch, float decay) {
    if (slot < TILES_SAMPLE_SLOT_COUNT) {
        s_pitch[slot] = pitch < 0.5f ? 0.5f : pitch > 2.0f ? 2.0f : pitch;
        s_decay[slot] = decay < 0.25f ? 0.25f : decay > 1.0f ? 1.0f : decay;
    }
}

void tiles_sampler_slot_clear(uint8_t slot) {
    if (slot >= TILES_SAMPLE_SLOT_COUNT) {
        return;
    }
    __atomic_store_n(&s_slot[slot].ready, false, __ATOMIC_RELEASE);
    __atomic_add_fetch(&s_slot[slot].gen, 1u, __ATOMIC_RELEASE);
}

TILES_AUDIO_COLD void tiles_sampler_slot_set(uint8_t slot, uint8_t channels, uint32_t frames, uint32_t flash_offset,
                            const uint8_t *head, bool factory) {
    if (slot >= TILES_SAMPLE_SLOT_COUNT || (channels != 1u && channels != 2u)) {
        return;
    }
    tiles_sampler_slot_clear(slot);
    slot_t *s = &s_slot[slot];
    s->factory = factory;
    s->channels = channels;
    s->bytes = frames * channels * 2u;
    s->flash_offset = flash_offset;
    uint32_t n = s->bytes < TILES_SAMPLER_HEAD_BYTES ? s->bytes : TILES_SAMPLER_HEAD_BYTES;
    memset(s_head[slot], 0, sizeof(s_head[slot]));
    memcpy(s_head[slot], head, n);
    __atomic_store_n(&s->ready, true, __ATOMIC_RELEASE);
}

/* Lands the chunk in flight, then starts one for the voice with the least
 * audio waiting that has room for a chunk; with none, one of the tape's. */
static void TILES_AUDIO_HOT(service_fetch)(void) {
    if (s_fetch == NULL) {
        return;
    }
    if (s_inflight.active) {
        if (s_fetch->busy()) {
            return;
        }
        if (s_inflight.copy) {
            if (s_copy.active && s_copy.serial == s_inflight.serial) {
                copy_mix(s_inflight.bytes);
            }
        } else {
            voice_t *v = &s_voice[s_inflight.voice];
            if (v->active && v->serial == s_inflight.serial) {
                v->fetched += s_inflight.bytes;
            }
        }
        s_inflight.active = false;
    }
    voice_t *best = NULL;
    uint32_t best_waiting = UINT32_MAX;
    for (uint32_t i = 0; i < TILES_SAMPLER_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (!v->active || v->fetched >= v->bytes) {
            continue;
        }
        uint32_t waiting = v->fetched - v->consumed;
        if (TILES_SAMPLER_RING_BYTES - waiting >= TILES_SAMPLER_CHUNK_BYTES && waiting < best_waiting) {
            best = v;
            best_waiting = waiting;
        }
    }
    if (best == NULL) {
        if (s_copy.active && s_copy.fetched < s_copy.bytes) {
            uint32_t bytes = s_copy.bytes - s_copy.fetched;
            bytes = bytes < TILES_SAMPLER_CHUNK_BYTES ? bytes : TILES_SAMPLER_CHUNK_BYTES;
            if (s_fetch->start(s_copy.flash_offset + s_copy.fetched, (uint32_t *)(void *)(s_copy.dst + s_copy.frames),
                               bytes / 4u)) {
                s_inflight.active = true;
                s_inflight.copy = true;
                s_inflight.serial = s_copy.serial;
                s_inflight.bytes = bytes;
            }
        }
        return;
    }
    uint32_t bytes = best->bytes - best->fetched;
    bytes = bytes < TILES_SAMPLER_CHUNK_BYTES ? (bytes + 3u) & ~3u : TILES_SAMPLER_CHUNK_BYTES;
    uint32_t *dst = &best->ring[(best->fetched % TILES_SAMPLER_RING_BYTES) / 4u];
    if (s_fetch->start(best->flash_offset + best->fetched, dst, bytes / 4u)) {
        s_inflight.active = true;
        s_inflight.copy = false;
        s_inflight.voice = (uint8_t)(best - s_voice);
        s_inflight.serial = best->serial;
        s_inflight.bytes = bytes;
    }
}

TILES_AUDIO_COLD void tiles_sampler_hit(uint8_t slot, uint8_t velocity) {
    if (slot >= TILES_SAMPLE_SLOT_COUNT || velocity == 0u) {
        return;
    }
    slot_t *s = &s_slot[slot];
    if (!__atomic_load_n(&s->ready, __ATOMIC_ACQUIRE)) {
        return;
    }
    voice_t *v = NULL, *free_voice = NULL, *oldest = NULL, *faded = NULL;
    for (uint32_t i = 0; i < TILES_SAMPLER_VOICES; i++) {
        voice_t *c = &s_voice[i];
        if (!c->active) {
            if (free_voice == NULL) {
                free_voice = c;
            }
        } else if (c->fading) {
            faded = faded == NULL || c->age < faded->age ? c : faded;
        } else if (c->slot == slot) {
            v = c;
        } else if (oldest == NULL || c->age < oldest->age) {
            oldest = c;
        }
    }
    voice_t *spare = free_voice != NULL ? free_voice : faded;
    if (v != NULL && spare != NULL) {
        v->fading = true;
        v->env_k *= expf(-1000.0f / (FADE_MS * (float)TILES_AUDIO_RATE_HZ));
        v = spare;
    } else if (v == NULL) {
        v = spare != NULL ? spare : oldest;
    }
    /* A chunk still landing in this voice's ring would overwrite the head. */
    if (s_inflight.active && !s_inflight.copy && &s_voice[s_inflight.voice] == v) {
        while (s_fetch->busy()) {
        }
        s_inflight.active = false;
    }
    if (v->active) { /* still sounding: no step where the new hit takes over */
        v->rest_l += v->last_l;
        v->rest_r += v->last_r;
    }
    v->slot = slot;
    v->channels = s->channels;
    v->gen = __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE);
    v->serial++;
    v->bytes = s->bytes;
    v->flash_offset = s->flash_offset;
    v->fetched = v->bytes < TILES_SAMPLER_HEAD_BYTES ? v->bytes : TILES_SAMPLER_HEAD_BYTES;
    v->consumed = 0;
    v->last_l = v->last_r = 0.0f;
    memcpy(v->ring, s_head[slot], TILES_SAMPLER_HEAD_BYTES);
    float g = (float)velocity / 127.0f;
    g *= g;                                      /* a soft hit is clearly quieter */
    /* Mono: centred, equal power (the built-in kit is mixed for full level). */
    float pan = v->channels == 1u && !s->factory ? 0.70710678f : 1.0f;
    v->gl = g * pan * (1.0f / 32768.0f);
    v->gr = v->gl;
    v->rate = s_pitch[slot];
    v->frac = 0.0f;
    v->env = 1.0f;
    float d = s_decay[slot];
    if (d < 1.0f) {
        /* The fade's time constant: 1.4x the sample as played one step
         * down, 1/32 of it at the shortest (2 x d^3; first guess). */
        float tau = 2.0f * d * d * d * (float)(v->bytes / (2u * v->channels)) / v->rate;
        v->env_k = expf(-1.0f / (tau > 1.0f ? tau : 1.0f));
    } else {
        v->env_k = 1.0f;
    }
    v->age = ++s_age;
    v->fading = false;
    v->active = true;
    service_fetch();
}

static void ended(voice_t *v) {
    v->active = false;
    v->rest_l += v->last_l;
    v->rest_r += v->last_r;
    v->last_l = v->last_r = 0.0f;
}

static __attribute__((noinline)) void rest_out(voice_t *v, float *l, float *r, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        l[i] += v->rest_l *= REST_K;
        r[i] += v->rest_r *= REST_K;
    }
    if (__builtin_fabsf(v->rest_l) + __builtin_fabsf(v->rest_r) < 1e-5f) {
        v->rest_l = v->rest_r = 0.0f;
    }
}

/* A tuned or faded voice: between two frames at its rate, under its fade.
 * The next frame must have landed too, unless it's past the end. */
static void TILES_AUDIO_HOT(render_shaped)(voice_t *v, float *l, float *r, uint32_t n) {
    uint32_t ch = v->channels, frame_bytes = ch * 2u;
    uint32_t left = (v->bytes - v->consumed) / frame_bytes;
    uint32_t ready = (v->fetched - v->consumed) / frame_bytes;
    bool whole = v->fetched >= v->bytes;
    const int16_t *ring = (const int16_t *)v->ring;
    const uint32_t mask = TILES_SAMPLER_RING_BYTES / 2u - 1u;
    uint32_t base = v->consumed / 2u, p = 0u;
    float frac = v->frac, env = v->env;
    for (uint32_t i = 0; i < n && p < left; i++) {
        if (!whole && p + 1u >= ready) {
            s_underruns++;
            break;
        }
        uint32_t a = base + p * ch;
        bool next = p + 1u < left;
        float l0 = (float)ring[a & mask], l1 = next ? (float)ring[(a + ch) & mask] : 0.0f;
        float yl = l0 + (l1 - l0) * frac, yr = yl;
        if (ch == 2u) {
            float r0 = (float)ring[(a + 1u) & mask], r1 = next ? (float)ring[(a + 3u) & mask] : 0.0f;
            yr = r0 + (r1 - r0) * frac;
        }
        l[i] += v->last_l = yl * v->gl * env;
        r[i] += v->last_r = yr * v->gr * env;
        env *= v->env_k;
        frac += v->rate;
        uint32_t step = (uint32_t)frac;
        frac -= (float)step;
        p += step;
    }
    v->frac = frac;
    v->env = env;
    v->consumed += (p < left ? p : left) * frame_bytes;
    if (v->consumed >= v->bytes || env < SILENT) {
        ended(v);
    }
}

void TILES_AUDIO_HOT(tiles_sampler_render)(uint8_t slots, float *l, float *r, uint32_t n) {
    service_fetch();
    for (uint32_t vi = 0; vi < TILES_SAMPLER_VOICES; vi++) {
        voice_t *v = &s_voice[vi];
        if (((slots >> v->slot) & 1u) == 0u) {
            continue;
        }
        if (v->rest_l != 0.0f || v->rest_r != 0.0f) {
            rest_out(v, l, r, n);
        }
        if (!v->active) {
            continue;
        }
        slot_t *s = &s_slot[v->slot];
        if (!__atomic_load_n(&s->ready, __ATOMIC_ACQUIRE) || __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE) != v->gen) {
            ended(v); /* reloaded or deleted under it */
            continue;
        }
        if (v->rate != 1.0f || v->env_k != 1.0f) {
            render_shaped(v, l, r, n);
            continue;
        }
        uint32_t frame_bytes = v->channels * 2u;
        uint32_t left = (v->bytes - v->consumed) / frame_bytes;
        uint32_t ready = (v->fetched - v->consumed) / frame_bytes;
        uint32_t want = n < left ? n : left;
        uint32_t k = want < ready ? want : ready;
        if (k < want) {
            s_underruns++;
        }
        const int16_t *ring = (const int16_t *)v->ring;
        const uint32_t mask = TILES_SAMPLER_RING_BYTES / 2u - 1u;
        uint32_t idx = v->consumed / 2u;
        if (v->channels == 2u) {
            for (uint32_t i = 0; i < k; i++) {
                l[i] += (float)ring[idx & mask] * v->gl;
                r[i] += (float)ring[(idx + 1u) & mask] * v->gr;
                idx += 2u;
            }
        } else {
            for (uint32_t i = 0; i < k; i++) {
                float x = (float)ring[idx & mask];
                l[i] += x * v->gl;
                r[i] += x * v->gr;
                idx++;
            }
        }
        v->consumed += k * frame_bytes;
        if (k > 0u) {
            v->last_l = (float)ring[(idx - v->channels) & mask] * v->gl;
            v->last_r = (float)ring[(idx - 1u) & mask] * v->gr;
        }
        if (v->consumed >= v->bytes) {
            ended(v);
        }
    }
    service_fetch();
}

uint8_t tiles_sampler_voices(void) {
    uint8_t count = 0;
    for (uint32_t i = 0; i < TILES_SAMPLER_VOICES; i++) {
        count += s_voice[i].active && !s_voice[i].fading ? 1u : 0u;
    }
    return count;
}

uint32_t tiles_sampler_underruns(void) {
    return s_underruns;
}

void tiles_sampler_copy_stop(void) {
    /* A chunk still landing would write into memory given back. */
    if (s_inflight.active && s_inflight.copy) {
        while (s_fetch != NULL && s_fetch->busy()) {
        }
        s_inflight.active = false;
    }
    s_copy.active = false;
    s_copy.frames = 0u;
}

TILES_AUDIO_COLD void tiles_sampler_copy_start(uint8_t slot, int16_t *dst, uint32_t room) {
    tiles_sampler_copy_stop();
    if (slot >= TILES_SAMPLE_SLOT_COUNT || dst == NULL) {
        return;
    }
    slot_t *s = &s_slot[slot];
    if (!__atomic_load_n(&s->ready, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint32_t channels = s->channels;
    uint32_t frames = s->bytes / (2u * channels);
    /* Stereo lands whole before it folds down: a chunk's spare room. */
    uint32_t cap = channels == 2u ? room - TILES_SAMPLER_CHUNK_BYTES / 2u : room;
    frames = (frames < cap ? frames : cap) & ~1u; /* whole words a chunk */
    s_copy.slot = slot;
    s_copy.channels = (uint8_t)channels;
    s_copy.gen = __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE);
    s_copy.serial++;
    s_copy.flash_offset = s->flash_offset;
    s_copy.bytes = frames * 2u * channels;
    s_copy.dst = dst;
    s_copy.frames = 0u;
    s_copy.fetched = 0u;
    s_copy.energy = 0u;
    uint32_t head = s_copy.bytes < TILES_SAMPLER_HEAD_BYTES ? s_copy.bytes : TILES_SAMPLER_HEAD_BYTES;
    memcpy(dst, s_head[slot], head);
    copy_mix(head);
    s_copy.active = true;
}

uint32_t tiles_sampler_copy_frames(void) {
    if (!s_copy.active) {
        return 0u;
    }
    slot_t *s = &s_slot[s_copy.slot];
    if (!__atomic_load_n(&s->ready, __ATOMIC_ACQUIRE) || __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE) != s_copy.gen) {
        return 0u;
    }
    return s_copy.frames;
}

float tiles_sampler_copy_rms(void) {
    uint32_t frames = tiles_sampler_copy_frames();
    return frames > 0u ? sqrtf((float)s_copy.energy / (float)frames) * (1.0f / 32768.0f) : 0.0f;
}

static bool loaded(uint8_t slot) {
    return __atomic_load_n(&s_slot[slot].ready, __ATOMIC_ACQUIRE) && !s_slot[slot].factory;
}

int32_t tiles_sampler_loaded_slot(uint8_t slot) {
    if (slot < TILES_SAMPLE_SLOT_COUNT && loaded(slot)) {
        return slot;
    }
    for (int32_t i = (int32_t)TILES_SAMPLE_SLOT_COUNT - 1; i >= 0; i--) {
        if (loaded((uint8_t)i)) {
            return i;
        }
    }
    return -1;
}

uint32_t tiles_sampler_slot_gen(uint8_t slot) {
    return slot < TILES_SAMPLE_SLOT_COUNT ? __atomic_load_n(&s_slot[slot].gen, __ATOMIC_ACQUIRE) : 0u;
}
