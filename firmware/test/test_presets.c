/* The presets (audio/presets.c): every factory sound through the record and
 * back, bad records refused, and the store over a simulated flash: a record
 * written, read after a restart, cleared back to the factory sound. */

#include "audio_engine.h"
#include "feel.h"
#include "presets.h"
#include "wavetable.h"

#include "factory_slots.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Version 2: the layer's byte; the engine's block at 188. */
#define LAYER_AT 353u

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

/* 18 groups x 2 sectors of simulated NOR flash. */
static uint8_t s_flash[TILES_PRESET_GROUPS][2][TILES_KV_SECTOR_SIZE];
static uint8_t s_group;
#define OPS(g)                                                                                          \
    static bool r##g(uint8_t sl, uint32_t o, uint8_t *b, uint32_t n) {                                 \
        memcpy(b, &s_flash[g][sl][o], n);                                                               \
        return true;                                                                                    \
    }                                                                                                   \
    static bool e##g(uint8_t sl) {                                                                      \
        memset(s_flash[g][sl], 0xFF, TILES_KV_SECTOR_SIZE);                                             \
        return true;                                                                                    \
    }                                                                                                   \
    static bool p##g(uint8_t sl, uint32_t o, const uint8_t *b, uint32_t n) {                           \
        for (uint32_t i = 0; i < n; i++) s_flash[g][sl][o + i] &= b[i];                                \
        return true;                                                                                    \
    }                                                                                                   \
    static const tiles_kv_ops_t o##g = {r##g, e##g, p##g};
OPS(0) OPS(1) OPS(2) OPS(3) OPS(4) OPS(5) OPS(6) OPS(7) OPS(8) OPS(9) OPS(10) OPS(11)
OPS(12) OPS(13) OPS(14) OPS(15) OPS(16) OPS(17)
static const tiles_kv_ops_t *const k_ops[TILES_PRESET_GROUPS] = {&o0, &o1, &o2, &o3, &o4, &o5,
                                                                 &o6, &o7, &o8, &o9, &o10, &o11,
                                                                 &o12, &o13, &o14, &o15, &o16, &o17};

static uint8_t s_staging[4096];
static uint8_t s_rec[TILES_PRESET_RECORD_BYTES], s_rec2[TILES_PRESET_RECORD_BYTES];

static void test_round_trip(void) {
    static tiles_sound_t a, b;
    uint32_t n = 0;
    for (uint8_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
        if (!tiles_preset_get(slot, &a)) {
            continue;
        }
        n++;
        tiles_preset_encode(&a, s_rec);
        CHECK(tiles_preset_decode(s_rec, &b), "%s doesn't decode", a.name);
        tiles_preset_encode(&b, s_rec2);
        CHECK(memcmp(s_rec, s_rec2, sizeof(s_rec)) == 0, "%s changed through the record", a.name);
        CHECK(strcmp(a.name, b.name) == 0 && b.patch.name == b.name, "%s's name", a.name);
        CHECK((b.patch.engine == SYNTH_ENGINE_FM) == (b.patch.fm == &b.fm), "%s's FM pointer", a.name);
    }
    CHECK(n == TILES_PRESET_FACTORY_SLOTS, "%u factory sounds, want every slot", n);
    /* Slots 1-96: a group after another, every group there; later ones came
     * after, in any order. The sets name real sounds. */
    for (uint8_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
        uint8_t tag = g_factory_presets[slot].tag;
        CHECK(tag > TILES_TAG_NONE && tag < TILES_TAG_FACTORY_COUNT, "%s has no group", g_factory_presets[slot].name);
        CHECK(slot == 0u || slot >= 96u || tag >= g_factory_presets[slot - 1u].tag, "%s out of its group's run",
              g_factory_presets[slot].name);
        CHECK(tiles_tag_name(tag)[0] != '\0', "group %u has no name", tag);
    }
    CHECK(g_factory_presets[95].tag == TILES_TAG_FACTORY_COUNT - 1u, "a group missing");
    for (uint32_t set = 0; set < TILES_FACTORY_SETS; set++) {
        for (uint32_t t = 0; t < 4u; t++) {
            CHECK(g_factory_sets[set][t] < TILES_PRESET_FACTORY_SLOTS, "set %u track %u", set + 1u, t + 1u);
        }
    }
    {
        char name[TILES_PRESET_NAME_MAX + 1u];
        CHECK(tiles_preset_name(TILES_PRESET_FACTORY_SLOTS, name) == TILES_TAG_NONE && name[0] == '\0' &&
                  !tiles_preset_get(TILES_PRESET_FACTORY_SLOTS, &a),
              "a slot past the last isn't empty");
        CHECK(tiles_preset_name(slot_of("droplet"), name) == TILES_TAG_BUBBLES && strcmp(name, "droplet") == 0,
              "a name's group");
    }
    tiles_preset_get(slot_of("acid"), &a);
    tiles_preset_encode(&a, s_rec);
    s_rec[2] = 9u;
    CHECK(!tiles_preset_decode(s_rec, NULL), "a future version decoded");
    tiles_preset_encode(&a, s_rec);
    float nan = NAN;
    memcpy(&s_rec[20], &nan, 4);
    CHECK(!tiles_preset_decode(s_rec, NULL), "a NaN decoded");
    tiles_preset_encode(&a, s_rec);
    float loud = 1000.0f;
    memcpy(&s_rec[20 + 4 * 31], &loud, 4); /* level */
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.level <= 4.0f, "level not clamped: %f", (double)b.patch.level);
    /* Macro 1's targets go through a record, clamped; a record from before
     * them (zeros at 492) has pressure move none of them. */
    tiles_preset_get(slot_of("acid"), &a);
    a.patch.pressure_res = 0.5f;
    a.patch.pressure_drive = 20.0f;
    a.patch.pressure_fold = -0.25f;
    tiles_preset_encode(&a, s_rec);
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.pressure_res == 0.5f && b.patch.pressure_drive == 8.0f &&
              b.patch.pressure_fold == -0.25f,
          "pressure's targets through a record: %.2f %.2f %.2f", (double)b.patch.pressure_res,
          (double)b.patch.pressure_drive, (double)b.patch.pressure_fold);
    memset(&s_rec[492], 0, 12u);
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.pressure_res == 0.0f && b.patch.pressure_drive == 0.0f &&
              b.patch.pressure_fold == 0.0f,
          "an older record's pressure moved something");
    /* The bytes at 504 and the layer at 191, both 0 before them. */
    tiles_preset_get(slot_of("acid"), &a);
    a.patch.pressure_rate = 2.0f;
    a.patch.pressure_gate = 1.0f;
    a.patch.pressure_hold = 0.5f;
    a.patch.pressure_space = -0.5f;
    a.patch.layer = 20u;
    tiles_preset_encode(&a, s_rec);
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.pressure_rate == 2.0f && b.patch.pressure_gate == 1.0f &&
              fabsf(b.patch.pressure_hold - 0.5f) < 0.005f && b.patch.pressure_space == -0.5f && b.patch.layer == 20u,
          "pressure's jobs through a record: %.2f %.2f %.2f %.2f layer %u", (double)b.patch.pressure_rate,
          (double)b.patch.pressure_gate, (double)b.patch.pressure_hold, (double)b.patch.pressure_space, b.patch.layer);
    /* A's form at 392: 0 before it, a negative width or distance none. */
    a.patch.pulse = SYNTH_SHARE(0.5f);
    a.patch.pulse_lfo = SYNTH_SHARE(-0.25f);
    a.patch.pulse_env = SYNTH_SHARE(0.1f);
    a.patch.sync = SYNTH_STEPS(7.0f);
    a.patch.sync_env = SYNTH_STEPS(12.0f);
    a.patch.sync_pressure = SYNTH_STEPS(-5.5f);
    a.patch.sync_slide = SYNTH_STEPS(3.25f);
    a.patch.loose = SYNTH_SHARE(0.6f);
    a.patch.pitch_env_a = true;
    a.patch.fx.clear = 1.0f;
    tiles_preset_encode(&a, s_rec);
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.pulse == a.patch.pulse && b.patch.pulse_lfo == a.patch.pulse_lfo &&
              b.patch.pulse_env == a.patch.pulse_env && b.patch.sync == 28 && b.patch.sync_env == 48 &&
              b.patch.sync_pressure == -22 && b.patch.sync_slide == 13 && b.patch.loose == a.patch.loose &&
              b.patch.pitch_env_a && b.patch.fx.clear == 1.0f,
          "A's form through a record: pulse %d sync %d loose %d", b.patch.pulse, b.patch.sync, b.patch.loose);
    s_rec[392] = s_rec[395] = 0x80u;
    CHECK(tiles_preset_decode(s_rec, &b) && synth_patch_form(&b.patch) == SYNTH_FORM_PLAIN, "a negative form played");
    memset(&s_rec[392], 0, 12u);
    CHECK(tiles_preset_decode(s_rec, &b) && synth_patch_form(&b.patch) == SYNTH_FORM_PLAIN && b.patch.loose == 0 &&
              !b.patch.pitch_env_a && b.patch.fx.clear == 0.0f,
          "an older record's A has a form");
    s_rec[LAYER_AT] = 250u;
    CHECK(!tiles_preset_decode(s_rec, NULL), "a layer that doesn't exist decoded");
    /* Every route: the first 8 to the thousandth, the rest to 2 of them. */
    tiles_preset_get(slot_of("acid"), &a);
    for (uint32_t i = 0; i < SYNTH_ROUTES; i++) {
        static const int16_t k_amount[] = {32767, -32768, 1, -1, 1234, -4321, 12000, -7};
        a.patch.routes[i] = (synth_route_t){(uint8_t)(1u + i % (SYNTH_SRC_COUNT - 1u)), (uint8_t)(SYNTH_DST_COUNT - 1u - i % (SYNTH_DST_COUNT - 1u)),
                                            k_amount[i % 8u]};
    }
    tiles_preset_encode(&a, s_rec);
    CHECK(tiles_preset_decode(s_rec, &b), "16 routes don't decode");
    for (uint32_t i = 0; i < SYNTH_ROUTES; i++) {
        const synth_route_t *x = &a.patch.routes[i], *y = &b.patch.routes[i];
        int32_t off = x->amount - y->amount;
        CHECK(x->src == y->src && x->dst == y->dst && (i < 8u ? off == 0 : off >= -3 && off <= 3),
              "route %u: %u %u %d -> %u %u %d", i + 1u, x->src, x->dst, x->amount, y->src, y->dst, y->amount);
    }
    CHECK(s_rec[401] == (a.patch.pitch_env_a ? 1u : 0u) && s_rec[424] == a.patch.sub_shape, "the routes ran over their neighbours");
    tiles_preset_encode(&b, s_rec2);
    CHECK(memcmp(s_rec, s_rec2, sizeof(s_rec)) == 0, "16 routes changed through the record");
    /* The feel: kept to the 200th, out of range clamped, and left to the
     * sound's kind in a record from before it. */
    {
        static const float k_want[3] = {0.0f, 0.35f, 1.0f};
        for (uint32_t i = 0; i < 3u; i++) {
            a.patch.feel[i] = TILES_FEEL_BYTE(k_want[i]);
        }
        static uint8_t rec[TILES_PRESET_RECORD_BYTES];
        static tiles_sound_t c;
        tiles_preset_encode(&a, rec);
        CHECK(tiles_preset_decode(rec, &c), "a sound with a feel doesn't decode");
        tiles_feel_t f = tiles_feel_of(&c.patch);
        CHECK(fabsf(f.strike) < 0.003f && fabsf(f.follow - 0.35f) < 0.003f && fabsf(f.edge - 1.0f) < 0.003f,
              "feel %.3f %.3f %.3f", (double)f.strike, (double)f.follow, (double)f.edge);
        rec[355] = rec[359] = rec[427] = 255u;
        CHECK(tiles_preset_decode(rec, &c) && tiles_feel_of(&c.patch).strike == 1.0f, "a feel past its range");
        rec[355] = rec[359] = rec[427] = 0u;
        CHECK(tiles_preset_decode(rec, &c), "an older record");
        tiles_feel_t bass = tiles_feel_of(&c.patch), pad = tiles_feel_of(&g_factory_presets[slot_of("silk")]);
        CHECK(bass.strike > pad.strike + 0.5f && pad.follow > 0.5f, "a bass and a pad are felt alike");
        for (uint32_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
            f = tiles_feel_of(&g_factory_presets[slot]);
            CHECK(f.strike >= 0.0f && f.strike <= 1.0f && f.follow > 0.0f && f.follow <= 1.0f && f.edge >= 0.0f && f.edge <= 1.0f,
                  "factory sound %u's feel", (unsigned)slot + 1u);
        }
    }
    /* A gap closes; a record from before the last 8 has none of them. */
    s_rec[360] = SYNTH_SRC_NONE;
    s_rec[360 + 4 * 3 + 1] = SYNTH_DST_NONE;
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.routes[0].src == a.patch.routes[1].src &&
              b.patch.routes[2].src == a.patch.routes[4].src && b.patch.routes[13].src == a.patch.routes[15].src &&
              !synth_route_set(b.patch.routes, 14u),
          "gaps in the routes stayed");
    memset(&s_rec2[402], 0, 22u);
    CHECK(tiles_preset_decode(s_rec2, &b) && synth_route_set(b.patch.routes, 7u) && !synth_route_set(b.patch.routes, 8u),
          "an older record's routes");
    for (uint8_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS + TILES_PRESET_FACTORY_LAYERS; slot++) {
        const synth_patch_t *p = slot < TILES_PRESET_FACTORY_SLOTS ? &g_factory_presets[slot] : &g_factory_layers[slot - TILES_PRESET_FACTORY_SLOTS];
        uint32_t used = 0, last = 0;
        for (uint32_t i = 0; i < SYNTH_ROUTES; i++) {
            used += p->routes[i].src != SYNTH_SRC_NONE;
            last = p->routes[i].src != SYNTH_SRC_NONE ? i + 1u : last;
        }
        CHECK(used == last, "factory sound %u has a gap in its routes", slot + 1u);
    }
    /* Oscillator B at 260, where an FM sound's DX7 voice sits: clamped,
     * refused past its copies; zeros (a record from before it) play A alone. */
    tiles_preset_get(slot_of("wobble"), &a); /* one oscillator */
    tiles_preset_encode(&a, s_rec);
    CHECK(tiles_preset_decode(s_rec, &b) && !synth_patch_has_b(&b.patch), "a record without B plays it");
    a.patch.b_bank = TILES_WT_BANK_GLASS;
    a.patch.b_unison = 2u;
    a.patch.mix = 0.4f;
    a.patch.mix_pressure = 0.5f;
    a.patch.b_wave = 0.25f;
    a.patch.b_follow = -1.0f;
    a.patch.b_semis = 99.0f;
    a.patch.b_cents = 7.0f;
    a.patch.b_detune_cents = 12.0f;
    tiles_preset_encode(&a, s_rec);
    CHECK(tiles_preset_decode(s_rec, &b) && b.patch.b_bank == TILES_WT_BANK_GLASS && b.patch.b_unison == 2u &&
              b.patch.mix == 0.4f && b.patch.mix_pressure == 0.5f && b.patch.b_wave == 0.25f &&
              b.patch.b_follow == -1.0f && b.patch.b_semis == 48.0f && b.patch.b_cents == 7.0f &&
              b.patch.b_detune_cents == 12.0f,
          "B through a record: bank %u copies %u mix %.2f semis %.1f", b.patch.b_bank, b.patch.b_unison,
          (double)b.patch.mix, (double)b.patch.b_semis);
    s_rec[189] = 4u; /* B's copies */
    CHECK(!tiles_preset_decode(s_rec, NULL), "B with 4 copies decoded");
    /* A version 1 record (the engine's block at 260, the layer at 191)
     * reads as the same sound, its tilt moving its layer. */
    uint32_t v1 = 0;
    for (uint8_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
        if (!tiles_preset_get(slot, &a) || a.patch.engine > SYNTH_ENGINE_BOWED) {
            continue;
        }
        a.patch.tag = 0u;
        a.patch.layer_tilt = 1.0f;
        a.patch.layer_balance = a.patch.layer_pressure = 0.0f;
        a.patch.fx.resonator = a.patch.fx.clear = 0.0f;
        a.patch.pulse = a.patch.pulse_lfo = a.patch.pulse_env = a.patch.loose = 0;
        a.patch.sync = a.patch.sync_env = a.patch.sync_pressure = a.patch.sync_slide = 0;
        a.patch.pitch_env_a = false;
        memset(a.patch.routes, 0, sizeof(a.patch.routes));
        tiles_preset_encode(&a, s_rec);
        memcpy(s_rec2, s_rec, sizeof(s_rec));
        memset(&s_rec2[188], 0, 236u);
        memcpy(&s_rec2[260], &s_rec[188], 164u);
        if (a.patch.engine == SYNTH_ENGINE_GRAIN) {
            memset(&s_rec2[260], 0, 164u);
            memcpy(&s_rec2[188], &s_rec[188], 72u);
        }
        s_rec2[191] = s_rec[LAYER_AT];
        s_rec2[2] = 1u;
        CHECK(tiles_preset_decode(s_rec2, &b), "%s as version 1 doesn't decode", a.name);
        tiles_preset_encode(&b, s_rec2);
        CHECK(memcmp(s_rec, s_rec2, sizeof(s_rec)) == 0, "%s changed through version 1", a.name);
        v1++;
    }
    CHECK(v1 > 40u, "%u version 1 records", v1);
    printf("  record: %u factory sounds round-trip, version 1 read too, bad records refused, values clamped\n", n);
}

static void test_store(void) {
    memset(s_flash, 0xFF, sizeof(s_flash));
    (void)s_group;
    tiles_presets_init(k_ops);
    static tiles_sound_t s;
    CHECK(!tiles_preset_stored(60u) && tiles_preset_get(60u, &s), "slot 61 isn't its factory sound");
    tiles_preset_get(slot_of("pluck"), &s); /* into slot 61 as "mine" */
    strcpy(s.name, "mine");
    s.patch.cutoff_hz = 777.0f;
    tiles_preset_encode(&s, s_rec);
    CHECK(tiles_preset_put(60u, s_rec, s_staging) == TILES_PRESET_OK, "put failed");
    tiles_preset_encode(&s, s_rec);
    strcpy(s.name, "acid2");
    tiles_preset_encode(&s, s_rec2);
    CHECK(tiles_preset_put(slot_of("acid"), s_rec2, s_staging) == TILES_PRESET_OK, "put over a factory slot failed");
    tiles_presets_init(k_ops); /* a restart */
    char name[TILES_PRESET_NAME_MAX + 1u];
    tiles_preset_name(60u, name);
    CHECK(strcmp(name, "mine") == 0 && tiles_preset_get(60u, &s) && s.patch.cutoff_hz == 777.0f,
          "slot 61 after a restart: '%s'", name);
    tiles_preset_name(slot_of("acid"), name);
    CHECK(strcmp(name, "acid2") == 0, "slot 1 after a restart: '%s'", name);
    tiles_preset_name(slot_of("rumble"), name);
    CHECK(strcmp(name, "rumble") == 0, "a neighbour changed: '%s'", name);
    CHECK(tiles_preset_clear(slot_of("acid"), s_staging) == TILES_PRESET_OK, "clear failed");
    tiles_presets_init(k_ops);
    tiles_preset_name(slot_of("acid"), name);
    CHECK(strcmp(name, "acid") == 0 && tiles_preset_stored(60u), "after clear: '%s'", name);
    memset(s_rec, 0, sizeof(s_rec));
    CHECK(tiles_preset_put(40u, s_rec, s_staging) == TILES_PRESET_ERR_RECORD, "a blank record stored");
    /* Pages 5 and 6: the first and last slot, each in its own group, and one
     * of them under another sound (its layer number past TILES's own). */
    tiles_preset_get(slot_of("pluck"), &s);
    strcpy(s.name, "page six");
    float cutoff = s.patch.cutoff_hz;
    uint8_t bank = s.patch.bank;
    tiles_preset_encode(&s, s_rec);
    CHECK(tiles_preset_put(143u, s_rec, s_staging) == TILES_PRESET_OK && tiles_preset_put(130u, s_rec, s_staging) == TILES_PRESET_OK &&
              tiles_preset_put(144u, s_rec, s_staging) == TILES_PRESET_ERR_SLOT, "slots 144, 131, 145");
    tiles_preset_get(slot_of("silk"), &s);
    s.patch.layer = TILES_PRESET_LAYER_MORE + (143u - 96u);
    tiles_preset_encode(&s, s_rec);
    CHECK(tiles_preset_put(142u, s_rec, s_staging) == TILES_PRESET_OK, "slot 143");
    tiles_presets_init(k_ops);
    tiles_preset_name(143u, name);
    CHECK(strcmp(name, "page six") == 0 && tiles_preset_get(142u, &s) && s.patch.under == &s.under &&
              s.under.cutoff_hz == cutoff && s.under.bank == bank,
          "slot 144 after a restart: '%s'", name);
    s.patch.layer = TILES_PRESET_LAYER_END;
    tiles_preset_encode(&s, s_rec);
    CHECK(!tiles_preset_decode(s_rec, NULL), "a layer past the last slot decoded");
    s.patch.layer = TILES_PRESET_LAYER_FIRST + TILES_PRESET_FACTORY_LAYERS;
    tiles_preset_encode(&s, s_rec);
    CHECK(!tiles_preset_decode(s_rec, NULL), "a layer TILES doesn't have decoded");
    /* Through the engine: track 2 plays slot 61. */
    tiles_audio_engine_init(48u, 230u, NULL);
    tiles_audio_engine_set_patch(1u, 60u);
    CHECK(tiles_audio_engine_patch(1u) == 60u && strcmp(tiles_audio_engine_track_name(1u), "mine") == 0,
          "track 2 is '%s'", tiles_audio_engine_track_name(1u));
    printf("  store: put, restart, a factory slot overridden and cleared, the engine plays a stored one\n");
}

/* Track t is lane t's channel (16 down to 13). */
static void note(uint8_t track, bool on) {
    tiles_audio_engine_midi((uint8_t)((on ? 0x90u : 0x80u) | (15u - track)), 48u, on ? 100u : 0u);
}

static float loudness(uint32_t frames) {
    static int32_t buf[2u * 480u];
    double sum = 0.0;
    for (uint32_t done = 0; done < frames; done += 480u) {
        tiles_audio_engine_render(buf, 480u);
        for (uint32_t i = 0; i < 2u * 480u; i++) {
            double v = buf[i] / 2147483648.0;
            sum += v * v;
        }
    }
    return (float)sqrt(sum / (2.0 * frames));
}

static bool slots_hold(const char *name) {
    char slots[64];
    tiles_audio_engine_wt_slots(slots, sizeof(slots));
    return strstr(slots, name) != NULL;
}

static uint32_t s_cycle;
static uint32_t fake_cycles(void) {
    return s_cycle += 100u;
}

static void service_until_ready(uint8_t track) {
    for (uint32_t i = 0; i < 10000u; i++) {
        if (tiles_audio_engine_service(UINT32_MAX) & (1u << track)) {
            tiles_audio_engine_sound_use(track);
            return;
        }
    }
}

/* A layer: TILES's own, a factory slot's, a stored slot's, of any engine
 * (a hybrid), under a mono sound too. */
static void test_layers(void) {
    static tiles_sound_t s;
    CHECK(tiles_preset_get(slot_of("kalimba"), &s) && s.patch.under == &s.under && s.under.bank == TILES_WT_BANK_GLASS,
          "kalimba has no glass under it");
    tiles_preset_get(slot_of("pluck"), &s);
    const uint8_t glass = (uint8_t)(slot_of("glass") + 1u);
    s.patch.layer = glass;
    tiles_preset_encode(&s, s_rec);
    CHECK(tiles_preset_put(80u, s_rec, s_staging) == TILES_PRESET_OK, "put a layered sound");
    CHECK(tiles_preset_get(80u, &s) && s.patch.under == &s.under && s.under.cutoff_hz == 9000.0f &&
              strcmp(s.name, "pluck") == 0,
          "glass under slot 81");
    tiles_preset_encode(&s, s_rec2);
    CHECK(s_rec2[LAYER_AT] == glass, "the layer didn't survive the record");
    s_rec[LAYER_AT] = 81u; /* a stored slot: the one just written */
    tiles_preset_put(81u, s_rec, s_staging);
    CHECK(tiles_preset_get(81u, &s) && s.patch.under != NULL && s.under.cutoff_hz == 450.0f && s.under.under == NULL,
          "a stored slot as a layer");
    static tiles_sound_t fm;
    tiles_preset_get(slot_of("punch"), &fm);
    s_rec[LAYER_AT] = (uint8_t)(slot_of("punch") + 1u); /* FM under a wavetable sound */
    tiles_preset_put(82u, s_rec, s_staging);
    CHECK(tiles_preset_get(82u, &s) && s.patch.under == &s.under && s.under.engine == SYNTH_ENGINE_FM &&
              s.under.fm == &s.under_params.fm && memcmp(s.under_params.fm.dx7, fm.fm.dx7, sizeof(fm.fm.dx7)) == 0,
          "FM under pluck: not its DX7 voice");
    static tiles_sound_t copy;
    copy = s;
    tiles_sound_fix(&copy);
    CHECK(copy.under.fm == &copy.under_params.fm && copy.patch.under == &copy.under, "a copied hybrid points away");
    /* Strings under FM. */
    tiles_preset_encode(&fm, s_rec2);
    s_rec2[LAYER_AT] = (uint8_t)(slot_of("violin") + 1u);
    CHECK(tiles_preset_put(83u, s_rec2, s_staging) == TILES_PRESET_OK && tiles_preset_get(83u, &s) &&
              s.patch.fm == &s.fm && s.under.engine == SYNTH_ENGINE_BOWED && s.under.bowed == &s.under_params.bowed &&
              s.under_params.bowed.modes > 0u,
          "violin under punch");
    s_rec[LAYER_AT] = glass;
    s_rec[17] = SYNTH_LEGATO;
    tiles_preset_put(84u, s_rec, s_staging);
    CHECK(tiles_preset_get(84u, &s) && s.patch.under == &s.under, "a mono sound without its layer");
    /* Two voices a note, gone together. */
    tiles_audio_engine_init(48u, 230u, NULL);
    tiles_audio_engine_set_patch(1u, slot_of("flute"));
    static int32_t out[2u * 480u];
    tiles_audio_engine_midi(0x90u | 5u, 72u, 100u);
    tiles_audio_engine_midi(0x90u | 6u, 76u, 100u);
    tiles_audio_engine_render(out, 480u);
    CHECK(tiles_audio_engine_track_voices(1u) == 4u, "two layered notes play %u voices", tiles_audio_engine_track_voices(1u));
    tiles_audio_engine_midi(0x90u | 5u, 72u, 100u); /* again: no third pair */
    tiles_audio_engine_render(out, 480u);
    CHECK(tiles_audio_engine_track_voices(1u) == 4u, "a repeated note plays %u voices", tiles_audio_engine_track_voices(1u));
    tiles_audio_engine_midi(0x80u | 5u, 72u, 64u);
    tiles_audio_engine_midi(0x80u | 6u, 76u, 64u);
    for (uint32_t i = 0; i < 200u; i++) {
        tiles_audio_engine_render(out, 480u);
    }
    CHECK(tiles_audio_engine_active_voices() == 0u, "%u voices left ringing", tiles_audio_engine_active_voices());

    /* Hybrids: FM under a wavetable note, strings under an FM one; both
     * heard, both gone together. */
    static const uint8_t k_hybrid[2] = {82u, 83u};
    for (uint32_t h = 0; h < 2u; h++) {
        tiles_audio_engine_init(48u, 230u, NULL);
        tiles_audio_engine_set_patch(1u, k_hybrid[h]);
        tiles_audio_engine_midi(0x90u | 5u, 60u, 110u);
        double peak = 0.0;
        for (uint32_t i = 0; i < 20u; i++) {
            tiles_audio_engine_render(out, 480u);
            for (uint32_t k = 0; k < 960u; k++) {
                double a = fabs(out[k] / 2147483648.0);
                peak = a > peak ? a : peak;
            }
        }
        CHECK(tiles_audio_engine_track_voices(1u) == 2u && peak > 0.01 && peak < 1.0,
              "hybrid %u: %u voices, peak %.3f", h + 1u, tiles_audio_engine_track_voices(1u), peak);
        tiles_audio_engine_midi(0x80u | 5u, 60u, 64u);
        for (uint32_t i = 0; i < 400u; i++) {
            tiles_audio_engine_render(out, 480u);
        }
        CHECK(tiles_audio_engine_active_voices() == 0u, "hybrid %u: %u voices left", h + 1u,
              tiles_audio_engine_active_voices());
    }
    /* A legato sound's layer glides with it: still two voices. */
    tiles_audio_engine_init(48u, 230u, NULL);
    tiles_audio_engine_set_patch(1u, 84u);
    tiles_audio_engine_midi(0x90u | 5u, 48u, 100u);
    tiles_audio_engine_render(out, 480u);
    tiles_audio_engine_midi(0x90u | 6u, 51u, 100u);
    tiles_audio_engine_render(out, 480u);
    CHECK(tiles_audio_engine_track_voices(1u) == 2u, "a legato step plays %u voices", tiles_audio_engine_track_voices(1u));
    tiles_audio_engine_midi(0x80u | 6u, 51u, 64u);
    tiles_audio_engine_midi(0x80u | 5u, 48u, 64u);
    for (uint32_t i = 0; i < 400u; i++) {
        tiles_audio_engine_render(out, 480u);
    }
    CHECK(tiles_audio_engine_active_voices() == 0u, "legato: %u voices left", tiles_audio_engine_active_voices());
    for (uint8_t slot = 80u; slot <= 84u; slot++) {
        tiles_preset_clear(slot, s_staging);
    }
    printf("  layers: any engine under any sound (FM under wavetable, strings under FM), mono and legato too;\n"
           "          two voices that come and go together\n");
}

/* Banks built while the engine runs: a sound waits for its bank, the old
 * one playing on; one with no room is refused; one whose only room is its
 * track's old bank switches at once, and that bank goes only once its
 * voices have faded. Slots 71-76 hold pluck on each new bank, 77 silk. */
static void test_swapping(void) {
    static const uint8_t banks[6] = {TILES_WT_BANK_TALK, TILES_WT_BANK_GROWL, TILES_WT_BANK_FOLD,
                                     TILES_WT_BANK_BITS, TILES_WT_BANK_SWEEP, TILES_WT_BANK_ORGAN};
    static tiles_sound_t s;
    for (uint32_t i = 0; i < 6u; i++) {
        tiles_preset_get(slot_of("pluck"), &s);
        s.patch.bank = banks[i];
        s.patch.sub = banks[i] == TILES_WT_BANK_GROWL ? 0.2f : 0.0f; /* classic too */
        strcpy(s.name, tiles_wt_bank_name(banks[i]));
        tiles_preset_encode(&s, s_rec);
        CHECK(tiles_preset_put((uint8_t)(70u + i), s_rec, s_staging) == TILES_PRESET_OK, "put %u", i);
    }
    /* Silk without its B: classic, and talk for its layer. */
    tiles_preset_get(slot_of("silk"), &s);
    s.patch.mix = s.patch.mix_pressure = s.patch.mix_slide = 0.0f;
    tiles_preset_encode(&s, s_rec);
    CHECK(tiles_preset_put(76u, s_rec, s_staging) == TILES_PRESET_OK, "put silk");
    enum { TALK = 70, GROWL, FOLD, BITS, SWEEP, ORGAN, SILK };
    tiles_audio_engine_init(48u, 230u, NULL);
    tiles_audio_engine_set_patch(0u, slot_of("acid"));
    tiles_audio_engine_set_patch(1u, slot_of("pluck"));
    tiles_audio_engine_set_patch(2u, SILK); /* classic, its layer talk */
    tiles_audio_engine_set_patch(3u, slot_of("glass"));
    CHECK(slots_hold("classic") && slots_hold("glass"), "the tracks' banks after init");

    tiles_audio_engine_set_patch(0u, GROWL);
    CHECK(slots_hold("talk"), "silk's layer has its bank");
    tiles_audio_engine_set_patch(1u, FOLD); /* silk's layer makes room */
    CHECK(slots_hold("growl") && slots_hold("fold") && slots_hold("glass"), "growl, fold and glass in RAM");
    CHECK(tiles_audio_engine_sound_load(2u, BITS) == TILES_SOUND_FULL, "a fifth bank with every slot held");

    tiles_audio_engine_set_patch(3u, slot_of("acid")); /* glass is free */
    CHECK(tiles_audio_engine_sound_load(2u, BITS) == TILES_SOUND_BUILDING, "bits doesn't wait for its bank");
    CHECK(strcmp(tiles_audio_engine_track_name(2u), "silk") == 0, "the old sound plays on while it builds");
    service_until_ready(2u);
    CHECK(strcmp(tiles_audio_engine_track_name(2u), "bits") == 0 && slots_hold("bits") && !slots_hold("glass"),
          "track 3 on bits, glass gone");

    /* Track 1 (growl) asks for sweep: only its own bank can go. */
    note(0u, true);
    CHECK(loudness(4800u) > 1e-3f, "growl is silent");
    CHECK(tiles_audio_engine_sound_load(0u, SWEEP) == TILES_SOUND_READY, "sweep didn't switch at once");
    tiles_audio_engine_sound_use(0u);
    for (uint32_t i = 0; i < 50u; i++) {
        (void)tiles_audio_engine_service(UINT32_MAX);
    }
    CHECK(slots_hold("growl"), "growl went while its voice still faded");
    note(0u, false);
    (void)loudness(960u); /* the fade */
    for (uint32_t i = 0; i < 10000u && !slots_hold("sweep"); i++) {
        (void)tiles_audio_engine_service(UINT32_MAX);
    }
    for (uint32_t i = 0; i < 10000u && slots_hold("+"); i++) {
        (void)tiles_audio_engine_service(UINT32_MAX);
    }
    CHECK(slots_hold("sweep") && !slots_hold("growl"), "sweep built in growl's place");
    note(0u, true);
    CHECK(loudness(4800u) > 1e-3f, "sweep is silent");
    note(0u, false);

    /* The bench builds its bank when there is room, and says 0 when not. */
    static _Alignas(8) uint8_t bench_area[8192];
    CHECK(tiles_audio_engine_bench_bytes() <= sizeof(bench_area), "the bench wants %u bytes",
          (unsigned)tiles_audio_engine_bench_bytes());
    CHECK(tiles_audio_engine_bench(ORGAN, 480u, fake_cycles, bench_area) == 0u, "the bench found room that isn't there");
    tiles_audio_engine_set_patch(1u, slot_of("pluck")); /* fold is free */
    CHECK(tiles_audio_engine_bench(ORGAN, 480u, fake_cycles, bench_area) > 0u && slots_hold("organ"), "the bench on organ");
    char slots[64];
    tiles_audio_engine_wt_slots(slots, sizeof(slots));
    printf("  swapping: built while playing, refused when full, old bank kept until its voices end (%s)\n", slots);
}

int main(void) {
    test_round_trip();
    test_store();
    test_layers();
    test_swapping();
    if (s_failures != 0) {
        printf("test_presets: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_presets: ok\n");
    return 0;
}
