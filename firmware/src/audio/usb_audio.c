#include "usb_audio.h"

#include <math.h>
#include <string.h>

#include "audio_engine.h"
#include "audio_hot.h"
#include "audio_ring.h"
#include "diagnostics/fault.h"
#include "fx.h"
#include "fx_memory.h"
#include "host_audio.h"
#include "i2s_out.h"
#include "midi_out.h"
#include "note_map.h"
#include "drum_synth.h"
#include "sampler.h"
#include "usb_device.h"
#include "board_pins.h"

#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/structs/timer.h"
#include "hardware/structs/usb.h"
#include "pico/multicore.h"
#include "pico/time.h"
#include "tusb.h"

#define FRAMES_PER_MS (TILES_AUDIO_RATE_HZ / 1000u)
/* Core 1 keeps this much rendered ahead: a catch-up packet plus margin.
 * Sets the latency it adds (3 ms). */
#define TARGET_FRAMES (3u * FRAMES_PER_MS)
#define RENDER_FRAMES 16u
/* Packets right after a stream starts, before core 1 has caught up; their
 * padding isn't an underrun. */
#define WARMUP_PACKETS 8u
#define AUDIO_RING_WORDS 512u /* 256 stereo frames: core 1 fills it to 144 + a block */
#define MIDI_RING_WORDS 256u
#define DRUM_RING_WORDS 64u
/* In the MIDI ring, words with these statuses aren't MIDI: a sound change,
 * an effect setting (target 3 bits, param 5, value x 1000 in 16), a beat. */
#define SOUND_WORD 0xF6u /* the track's next sound, filled by core 0 */
#define FX_WORD 0xF4u
#define BEAT_WORD 0xF9u  /* the song's beat, modulo 256 */
#define CLICK_WORD 0xFDu /* the metronome; bit 8: beat 1, 9-10: tiles_click_t */
#define LEVEL_WORD 0xFEu /* a track's level: track 3 bits, level x 1000 in 16 */
#define MACRO_WORD 0xF5u /* a track's Macro 2: track 3 bits, (value + 1) x 1000 in 16 */
#define WAKE_WORD 0xF3u  /* a pad touched: the First Edition's amp comes on before its note */
/* Wavetable building on core 0, per main-loop pass (~0.3 s a bank). */
#define BUILD_BUDGET_US 400u
/* Drum slot 1 is the kick: it keys the pump. */
#define KICK_SLOT 0u
/* The computer's sound holds up a save this long at most. */
#define HOST_SAVE_WAIT_MS 30000u

TU_VERIFY_STATIC(2u * TARGET_FRAMES < AUDIO_RING_WORDS, "ring holds the target");
#if TILES_AUDIO_OUT
TU_VERIFY_STATIC(CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ == TILES_HOST_AUDIO_BUFFER_FRAMES * TILES_HOST_AUDIO_FRAME_BYTES &&
                     CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ % TILES_HOST_AUDIO_BLOCK_BYTES == 0u,
                 "tusb_config.h vs host_audio.h");
#endif
TU_VERIFY_STATIC(TILES_AUDIO_EP_SIZE <= 1023u, "full-speed isochronous packet limit");
TU_VERIFY_STATIC(TILES_AUDIO_TRACKS == 4u, "tiles_usb_audio_info_t.cost has 4 tracks");

static uint32_t s_audio_words[AUDIO_RING_WORDS];
static uint32_t s_midi_words[MIDI_RING_WORDS];
static tiles_spsc_t s_audio_ring; /* core 1 -> core 0 */
static tiles_spsc_t s_midi_ring;  /* core 0 -> core 1 */
static uint32_t s_drum_words[DRUM_RING_WORDS];
/* What you hear's level from the volume knob (core 0 sets it): the jack on
 * the First Edition, USB on Rev A0 (its only output; the First Edition's
 * USB stays at full level for recording). */
static volatile float s_out_gain = 1.0f;
/* Core 0 sets it, core 1 reads it. The sampler has a kit built in
 * (sample_store.h), so a new unit starts there. */
static volatile uint8_t s_drum_instrument = TILES_DRUMS_SAMPLER;
static volatile uint8_t s_drum_source[TILES_DRUM_MODELS]; /* the kit each drum plays: the sampler until set */
#if !TILES_BOARD_FIRST_EDITION
static float s_usb_gain_now = 1.0f; /* core 1: where the USB copy's ramp is */
#endif
#if TILES_BOARD_FIRST_EDITION
static bool s_i2s_ok;
static uint32_t s_usb_dropped; /* blocks the USB copy had no room for */
#define OUT_BLOCK_US (TILES_I2S_OUT_BLOCK_FRAMES * 1000u / FRAMES_PER_MS)
/* Blocks that took longer than they last (heard only if all those ready run
 * out), and the longest. */
static volatile uint32_t s_out_slow, s_out_slowest_us;
static volatile uint32_t s_out_between_us; /* the longest from one block to the next: USB, notes starting */
#endif
static tiles_spsc_t s_drum_ring; /* core 0 -> core 1: slot | velocity << 8 */
static bool s_started; /* with the synth: standalone mode */
static bool s_usb_on_core1;
static volatile bool s_usb_up;

/* Core 0 (USB) side. */
static volatile bool s_streaming;
static bool s_have_sof;
static uint16_t s_last_sof;
static uint32_t s_warmup;
static uint32_t s_packets;
static uint32_t s_late_frames;
static uint32_t s_underruns;
static uint32_t s_cuts;      /* flash writes over a sound */
static uint32_t s_late_seen; /* core 1: the late blocks a second ago */
static tiles_audio_pop_t s_pop;
static uint32_t s_midi_drops;

static volatile float s_tempo_bpm = 120.0f;

#if TILES_AUDIO_OUT
/* The computer's sound to the jack, all on core 1 (host_audio.h). */
static tiles_host_audio_t s_host;
static volatile bool s_host_on;       /* its stream is open */
static volatile uint32_t s_host_ms;   /* its last packet, and the last that wasn't silence */
static volatile uint32_t s_host_sound_ms;
static volatile uint32_t s_host_low = UINT32_MAX, s_host_high;
#endif

/* Core 1 side. */
static volatile uint8_t s_voices;
static volatile uint8_t s_drum_voices;
static volatile uint8_t s_load_pct;
static volatile uint8_t s_load_peak_pct;

/* Core 1's stack, painted at its start: the paint left is what it never
 * reached. */
#define STACK_PAINT 0x5AFEC0DEu
extern uint32_t __StackOneBottom;

static void __not_in_flash_func(paint_stack)(void) {
    uint32_t here;
    uint32_t *p = &__StackOneBottom;
    while (p < &here - 32) {
        *p++ = STACK_PAINT;
    }
}

static uint32_t stack_free(void) {
    const uint32_t *p = &__StackOneBottom;
    uint32_t n = 0;
    while (n < PICO_CORE1_STACK_SIZE / 4u && p[n] == STACK_PAINT) {
        n++;
    }
    return n * 4u;
}

#if TILES_DSP_BENCH
static volatile bool s_bench_request;
static volatile bool s_bench_done;
static tiles_dsp_bench_t s_bench;
static volatile uint32_t s_soak_ms;
static volatile bool s_soak_cached;

static uint32_t bench_now_us(void) {
    return time_us_32();
}

void tiles_usb_audio_bench_start(void) {
    s_bench_done = false;
    s_bench_request = true;
}

const tiles_dsp_bench_t *tiles_usb_audio_bench_result(void) {
    return s_bench_done ? &s_bench : NULL;
}

void tiles_usb_audio_bench_soak(uint32_t ms, bool cached) {
    s_soak_cached = cached;
    s_soak_ms = ms;
}
#endif

/* The longest time from one tud_task() start to the next while streaming
 * (audio.usb_gap_us): near 1 ms a packet misses its frame. */
static volatile uint32_t s_usb_gap_us;
static uint32_t s_task_start_us;

static inline bool tiles_usb_streaming(void) {
#if TILES_AUDIO_OUT
    return s_streaming || s_host_on;
#else
    return s_streaming;
#endif
}

static void run_usb_task(void) {
    uint32_t now = time_us_32();
    if (tiles_usb_streaming() && now - s_task_start_us > s_usb_gap_us) {
        s_usb_gap_us = now - s_task_start_us;
    }
    s_task_start_us = now;
    tud_task();
}

static uint32_t __not_in_flash_func(engine_now_us)(void) {
    return time_us_32();
}

/* Core 0 helps with the notes in its lowest interrupt: TIMER1's, which
 * nothing else uses, raised from this core by hand. */
static void __not_in_flash_func(ask_core0)(void) {
    timer1_hw->intf = 1u;
}

void __used __not_in_flash_func(tiles_help_run)(void) {
    timer1_hw->intf = 0u;
    __dsb(); /* off before the look: a later ask rings again */
    tiles_audio_engine_help();
}

/* A voice takes over 1 KB of stack, more than core 0's 2 KB have left: the
 * help has its own, and the stack limit stands at its end (past it a fault,
 * recorded, not another's data). */
#define HELP_STACK_BYTES 2048
#define STR_(x) #x
#define STR(x) STR_(x)
uint32_t __used tiles_help_stack[HELP_STACK_BYTES / 4] __aligned(8);

static void __attribute__((naked)) __not_in_flash_func(help_isr)(void) {
    __asm__("push {r4, r5, r6, lr}\n"
            "mov r4, sp\n"
            "mrs r5, msplim\n"
            "movw r0, #:lower16:tiles_help_stack\n"
            "movt r0, #:upper16:tiles_help_stack\n"
            "msr msplim, r0\n"
            "add r0, r0, #" STR(HELP_STACK_BYTES) "\n"
            "mov sp, r0\n"
            "bl tiles_help_run\n"
            "mov sp, r4\n"
            "msr msplim, r5\n"
            "pop {r4, r5, r6, pc}\n");
}

static uint32_t help_stack_free(void) {
    uint32_t n = 0;
    while (n < HELP_STACK_BYTES / 4u && tiles_help_stack[n] == STACK_PAINT) {
        n++;
    }
    return n * 4u;
}

#if TILES_AUDIO_OUT
static uint32_t __not_in_flash_func(now_ms)(void) {
    return time_us_32() / 1000u;
}

/* The computer is sending: an unplugged one just stops. */
static inline bool host_live(void) {
    return s_host_on && now_ms() - s_host_ms < 100u;
}

/* Straight from USB's buffer: blocks divide it, so none wraps. While the
 * amp wakes (`hold`) its sound passes unheard. */
static void __not_in_flash_func(add_host)(int32_t *block, bool hold) {
    tu_fifo_t *buffer = tud_audio_get_ep_out_ff();
    if (!tiles_host_audio_take(&s_host, tu_fifo_count(buffer) / TILES_HOST_AUDIO_FRAME_BYTES)) {
        return;
    }
    tu_fifo_buffer_info_t at;
    tu_fifo_get_read_info(buffer, &at);
    if (at.len_lin < TILES_HOST_AUDIO_BLOCK_BYTES) {
        tu_fifo_clear(buffer); /* it ran over */
        return;
    }
    if (!hold) {
        tiles_host_audio_add(&s_host, block, at.ptr_lin);
        if (s_host.sounding) {
            s_host_sound_ms = now_ms();
        }
    }
    tu_fifo_advance_read_pointer(buffer, TILES_HOST_AUDIO_BLOCK_BYTES);
}
#endif

static void core1_main(void) {
    paint_stack();
    /* Flash writes on core 0 pause this core (storage_flash.h). */
    multicore_lockout_victim_init();
    if (s_usb_on_core1) {
        tiles_usb_device_init(s_started); /* its interrupt on this core too */
    }
#if !TILES_DSP_BENCH
    tiles_fault_core1_arm(); /* the stress test holds core 1 for seconds */
    if (s_started) {
        tiles_fx_memory_activate();
    }
#endif
#if TILES_BOARD_FIRST_EDITION
    s_i2s_ok = tiles_i2s_out_start();
#endif
    s_usb_up = true;
    int32_t block[2u * RENDER_FRAMES];
    bool wake = false; /* a note, hit or click since the last half: the amp's cue */
    uint32_t window_start = time_us_32();
    uint32_t busy_us = 0;
    for (;;) {
        g_tiles_core1_beat++;
        uint32_t pass_us = time_us_32();
#if TILES_DSP_BENCH
        if (s_bench_request) {
            s_bench_request = false;
            tiles_dsp_bench_run(&s_bench, bench_now_us, clock_get_hz(clk_sys) / 1000000u);
            s_bench_done = true;
        }
        if (s_soak_ms != 0u) {
            tiles_dsp_bench_soak(bench_now_us, s_soak_ms, s_soak_cached);
            s_soak_ms = 0u;
        }
#endif
        if (s_usb_on_core1) {
            run_usb_task();
        }
        if (s_started) {
            tiles_fx_memory_service();
        }
        /* One note a pass, and none while the engine is at the last: a
         * chord's starts at once would hold up the sound. */
        uint32_t word;
        bool struck = false;
        while (s_started && !struck && !tiles_audio_engine_busy() && tiles_spsc_pop(&s_midi_ring, &word, 1u) == 1u) {
            switch (word & 0xFFu) {
            case SOUND_WORD:
                tiles_audio_engine_sound_use((uint8_t)(word >> 8));
                break;
            case FX_WORD:
                tiles_audio_engine_set_fx((uint8_t)((word >> 8) & 7u), (uint8_t)((word >> 11) & 31u),
                                          (float)(word >> 16) * 0.001f);
                break;
            case BEAT_WORD:
                tiles_fx_pump_beat();
                tiles_audio_engine_beat(word >> 8);
                break;
            case CLICK_WORD:
                tiles_audio_engine_click((tiles_click_t)((word >> 9) & 3u), (word >> 8) & 1u);
                wake = true;
                break;
            case WAKE_WORD:
                wake = true;
                break;
            case LEVEL_WORD:
                tiles_audio_engine_set_level((uint8_t)((word >> 8) & 7u), (float)(word >> 16) * 0.001f);
                break;
            case MACRO_WORD:
                tiles_audio_engine_set_macro((uint8_t)((word >> 8) & 7u), (float)(word >> 16) * 0.001f - 1.0f);
                break;
            default:
                tiles_audio_engine_midi((uint8_t)word, (uint8_t)(word >> 8), (uint8_t)(word >> 16));
                struck = (word & 0xF0u) == 0x90u && (word & 0x7F0000u) != 0u;
                wake |= struck;
                break;
            }
        }
        if (s_started) {
            tiles_audio_engine_set_tempo(s_tempo_bpm);
        }
        while (s_started && tiles_spsc_pop(&s_drum_ring, &word, 1u) == 1u) {
            wake = true;
            if ((uint8_t)word == KICK_SLOT) {
                tiles_fx_pump_kick();
            }
            uint8_t plays = (uint8_t)word < TILES_DRUM_MODELS ? s_drum_source[(uint8_t)word] : (uint8_t)TILES_DRUMS_SAMPLER;
            if (plays != TILES_DRUMS_SAMPLER) {
                tiles_drum_synth_hit((uint8_t)(plays - TILES_DRUMS_MACHINE), (uint8_t)word, (uint8_t)(word >> 8));
            } else {
                tiles_sampler_hit((uint8_t)word, (uint8_t)(word >> 8));
            }
        }
        bool streaming = s_streaming;
#if TILES_BOARD_FIRST_EDITION
        /* The stereo out's clock paces the sound; USB gets a copy while a
         * host listens (its packets of 47-49 absorb the two clocks' drift). */
        int32_t *out = s_i2s_ok ? tiles_i2s_out_due() : NULL;
        if (out != NULL) {
            /* While the amp wakes, the sound waits (zeros, not rendered). */
            bool host = false;
#if TILES_AUDIO_OUT
            host = host_live();
#endif
            bool hold = tiles_i2s_out_hold(wake || host, s_voices != 0u || host);
            wake = false;
            uint32_t t0 = time_us_32();
            s_out_between_us = t0 - pass_us > s_out_between_us ? t0 - pass_us : s_out_between_us;
            for (uint32_t at = 0; at < TILES_I2S_OUT_BLOCK_FRAMES; at += RENDER_FRAMES) {
                int32_t *b = &out[2u * at];
                if (hold || !s_started) {
                    memset(b, 0, 2u * RENDER_FRAMES * sizeof(int32_t));
                } else {
                    tiles_audio_engine_render(b, RENDER_FRAMES);
                }
                if (streaming) {
                    if (tiles_spsc_space(&s_audio_ring) >= 2u * RENDER_FRAMES) {
                        (void)tiles_spsc_push(&s_audio_ring, (const uint32_t *)b, 2u * RENDER_FRAMES);
                    } else {
                        s_usb_dropped++;
                    }
                }
#if TILES_AUDIO_OUT
                if (host) {
                    add_host(b, hold); /* after USB's copy: what a computer records is TILES's own */
                }
#endif
                g_tiles_core1_beat++;
                if (s_usb_on_core1) {
                    run_usb_task();
                }
            }
            tiles_i2s_out_done(out, s_out_gain);
            uint32_t took = time_us_32() - t0;
            if (s_started && !hold) {
                tiles_audio_engine_pass(t0 + took - pass_us, TILES_I2S_OUT_BLOCK_FRAMES);
            }
            busy_us += took;
            s_out_slow += took > OUT_BLOCK_US ? 1u : 0u;
            s_out_slowest_us = took > s_out_slowest_us ? took : s_out_slowest_us;
        } else if (s_i2s_ok) {
            /* the stereo out paces the sound: wait for its next block */
        } else
#endif
        if (streaming) {
            uint32_t t0 = time_us_32(), blocks = 0u;
            while (AUDIO_RING_WORDS - tiles_spsc_space(&s_audio_ring) < 2u * TARGET_FRAMES) {
                tiles_audio_engine_render(block, RENDER_FRAMES);
#if !TILES_BOARD_FIRST_EDITION
                float to = s_out_gain, g = s_usb_gain_now, step = (to - g) * (1.0f / (float)RENDER_FRAMES);
                if (to != 1.0f || g != 1.0f) {
                    for (uint32_t i = 0; i < RENDER_FRAMES; i++) {
                        g += step;
                        block[2u * i] = (int32_t)((float)block[2u * i] * g);
                        block[2u * i + 1u] = (int32_t)((float)block[2u * i + 1u] * g);
                    }
                    s_usb_gain_now = to;
                }
#endif
                (void)tiles_spsc_push(&s_audio_ring, (const uint32_t *)block, 2u * RENDER_FRAMES);
                blocks++;
                g_tiles_core1_beat++;
                if (s_usb_on_core1) {
                    run_usb_task(); /* a block takes up to ~0.2 ms: never a frame without */
                }
            }
            busy_us += time_us_32() - t0;
            if (blocks != 0u) {
                tiles_audio_engine_pass(time_us_32() - pass_us, blocks * RENDER_FRAMES);
            }
        }
        if (s_started) {
            s_drum_voices = (uint8_t)(tiles_sampler_voices() + tiles_drum_synth_voices());
            s_voices = (uint8_t)(tiles_audio_engine_active_voices() + s_drum_voices);
        }
        uint32_t now = time_us_32();
        if (now - window_start >= 1000000u) {
            s_load_pct = (uint8_t)(busy_us / 10000u);
            s_load_peak_pct = s_load_pct > s_load_peak_pct ? s_load_pct : s_load_peak_pct;
            uint32_t late = tiles_i2s_out_underruns();
            if (late != s_late_seen) {
                s_late_seen = late;
                s_pop = (tiles_audio_pop_t){to_ms_since_boot(get_absolute_time()), s_load_pct, s_voices, false};
            }
            busy_us = 0;
            window_start = now;
        }
        /* Not sleep_us(): its alarm is core 0's interrupt, its code in flash. */
        uint32_t wait = tiles_usb_streaming() ? 50u : s_usb_on_core1 ? 200u : 1000u;
#if TILES_BOARD_FIRST_EDITION
        wait = !s_i2s_ok ? wait : tiles_i2s_out_due() != NULL ? 0u : 50u; /* behind: catches up at once */
#endif
        while (time_us_32() - now < wait) {
            tight_loop_contents();
        }
    }
}

static void start_synth(void) {
    tiles_spsc_init(&s_audio_ring, s_audio_words, AUDIO_RING_WORDS);
    tiles_spsc_init(&s_midi_ring, s_midi_words, MIDI_RING_WORDS);
    tiles_spsc_init(&s_drum_ring, s_drum_words, DRUM_RING_WORDS);
    tiles_audio_engine_init((uint8_t)TILES_MIDI_MPE_PITCH_BEND_RANGE_SEMITONES, clock_get_hz(clk_sys) / 1000000u,
                            engine_now_us);
    tiles_audio_engine_set_bend_range(TILES_MIDI_MPE_MASTER_CHANNEL, (uint8_t)TILES_MIDI_PITCH_BEND_RANGE_SEMITONES);
    for (uint32_t i = 0; i < HELP_STACK_BYTES / 4u; i++) {
        tiles_help_stack[i] = STACK_PAINT;
    }
    irq_set_exclusive_handler(TIMER1_IRQ_0, help_isr);
    irq_set_priority(TIMER1_IRQ_0, PICO_LOWEST_IRQ_PRIORITY);
    irq_set_enabled(TIMER1_IRQ_0, true);
    tiles_audio_engine_set_helper(ask_core0);
}

TILES_AUDIO_COLD void tiles_usb_audio_start(bool synth) {
    static bool s_core1;
    if (s_core1) {
        return;
    }
    s_core1 = true;
    if (synth) {
        start_synth();
    }
    s_started = synth;
    /* The stress test holds core 1 for seconds, so its builds keep USB on
     * core 0. */
#if TILES_DSP_BENCH
    s_usb_on_core1 = false;
#else
    s_usb_on_core1 = true;
#endif
    if (s_usb_on_core1) {
        tiles_usb_task_on_core1();
    } else {
        tiles_usb_device_init(synth);
    }
    multicore_launch_core1(core1_main);
    uint32_t t0 = time_us_32();
    while (!s_usb_up && time_us_32() - t0 < 100000u) {
        tight_loop_contents();
    }
}

TILES_AUDIO_COLD void tiles_usb_audio_set_drum_instrument(uint8_t instrument) {
    s_drum_instrument = instrument < TILES_DRUMS_COUNT ? instrument : (uint8_t)TILES_DRUMS_SAMPLER;
}

TILES_AUDIO_COLD void tiles_usb_audio_set_drum_source(uint8_t drum, uint8_t instrument) {
    if (drum < TILES_DRUM_MODELS && instrument < TILES_DRUMS_MIX) {
        s_drum_source[drum] = instrument;
    }
}

uint8_t tiles_usb_audio_drum_instrument(void) {
    return s_drum_instrument;
}

void tiles_usb_audio_drum_hit(uint8_t slot, uint8_t velocity) {
    if (!s_started) {
        return;
    }
    uint32_t word = (uint32_t)slot | ((uint32_t)velocity << 8);
    if (!tiles_spsc_push(&s_drum_ring, &word, 1u)) {
        s_midi_drops++;
    }
}

void tiles_usb_audio_midi(uint8_t status, uint8_t data1, uint8_t data2) {
    if (!s_started) {
        return;
    }
    uint32_t word = (uint32_t)status | ((uint32_t)data1 << 8) | ((uint32_t)data2 << 16);
    if (!tiles_spsc_push(&s_midi_ring, &word, 1u)) {
        s_midi_drops++;
    }
}

/* Tracks with a sound loaded to switch to whose word didn't fit the ring. */
static uint8_t s_switch_unsent;

static void switch_to_loaded(uint8_t track) {
    uint32_t word = SOUND_WORD | ((uint32_t)track << 8);
    if (!tiles_spsc_push(&s_midi_ring, &word, 1u)) {
        s_switch_unsent |= (uint8_t)(1u << track); /* service() sends it */
    }
}

TILES_AUDIO_COLD bool tiles_usb_audio_set_patch(uint8_t track, uint8_t slot, bool in_set) {
    if (!s_started) {
        return false;
    }
    switch (in_set ? tiles_audio_engine_sound_load_set(track, slot) : tiles_audio_engine_sound_load(track, slot)) {
    case TILES_SOUND_READY:
        switch_to_loaded(track);
        return true;
    case TILES_SOUND_BUILDING:
    case TILES_SOUND_CURRENT:
        return true;
    default:
        return false;
    }
}

TILES_AUDIO_COLD tiles_sound_load_t tiles_usb_audio_set_wavetable(uint8_t track, uint8_t bank) {
    if (!s_started) {
        return TILES_SOUND_REFUSED;
    }
    tiles_sound_load_t r = tiles_audio_engine_sound_wavetable(track, bank);
    if (r == TILES_SOUND_READY) {
        switch_to_loaded(track);
    }
    return r;
}

bool tiles_usb_audio_set_fm_voice(uint8_t track, const uint8_t voice[155], const char *name) {
    if (!s_started || !tiles_audio_engine_fm_load(track, voice, name)) {
        return false;
    }
    switch_to_loaded(track);
    return true;
}

void tiles_usb_audio_service(void) {
    tiles_fx_set_scale(tiles_note_map_pitch_classes()); /* the in-key resonators and the bubbles follow the scale and key */
    if (!s_started) {
        return;
    }
    uint8_t due = (uint8_t)(s_switch_unsent | tiles_audio_engine_service(BUILD_BUDGET_US));
    s_switch_unsent = 0u;
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if ((due >> t) & 1u) {
            switch_to_loaded(t);
        }
    }
}

TILES_AUDIO_COLD void tiles_usb_audio_click(tiles_click_t kind, bool accent) {
    if (!s_started) {
        return;
    }
    uint32_t word = CLICK_WORD | (accent ? 1u << 8 : 0u) | (uint32_t)kind << 9;
    if (!tiles_spsc_push(&s_midi_ring, &word, 1u)) {
        s_midi_drops++;
    }
}

TILES_AUDIO_COLD bool tiles_usb_audio_set_level(uint8_t track, float level) {
    if (!s_started || track > TILES_AUDIO_TRACKS) {
        return false;
    }
    float v = level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
    uint32_t word = LEVEL_WORD | ((uint32_t)track << 8) | ((uint32_t)(v * 1000.0f + 0.5f) << 16);
    return tiles_spsc_push(&s_midi_ring, &word, 1u);
}

TILES_AUDIO_COLD void tiles_usb_audio_set_bend_reach(uint8_t semitones) {
    tiles_audio_engine_set_bend_reach(semitones); /* a byte the next note reads */
}

/* Core 0's: in flash. */
TILES_AUDIO_COLD bool tiles_usb_audio_set_macro(uint8_t track, float value) {
    if (!s_started || track >= TILES_AUDIO_TRACKS) {
        return false;
    }
    float v = value < -1.0f ? -1.0f : value > 1.0f ? 1.0f : value;
    uint32_t word = MACRO_WORD | ((uint32_t)track << 8) | ((uint32_t)((v + 1.0f) * 1000.0f + 0.5f) << 16);
    return tiles_spsc_push(&s_midi_ring, &word, 1u);
}

void tiles_usb_audio_set_live_track(uint8_t track) {
    tiles_audio_engine_set_live_track(track);
}

void tiles_usb_audio_set_tempo(float beats_per_minute) {
    s_tempo_bpm = beats_per_minute;
}

TILES_AUDIO_COLD bool tiles_usb_audio_set_fx(uint8_t target, uint8_t param, float value) {
    if (!s_started || target > TILES_FX_TARGET_BUS || param > 31u) {
        return false;
    }
    float v = value < 0.0f ? 0.0f : value > 65.0f ? 65.0f : value;
    uint32_t word = FX_WORD | ((uint32_t)target << 8) | ((uint32_t)param << 11) | ((uint32_t)(v * 1000.0f + 0.5f) << 16);
    return tiles_spsc_push(&s_midi_ring, &word, 1u);
}

void tiles_usb_audio_follow_clock(bool running, uint32_t song_pulse) {
    static uint32_t s_beat = UINT32_MAX;
    uint32_t beat = song_pulse / 24u;
    if (!s_started || !running) {
        s_beat = UINT32_MAX;
        return;
    }
    if (beat != s_beat) {
        s_beat = beat;
        uint32_t word = BEAT_WORD | ((beat & 0xFFu) << 8);
        if (!tiles_spsc_push(&s_midi_ring, &word, 1u)) {
            s_midi_drops++;
        }
    }
}

TILES_AUDIO_COLD void tiles_usb_audio_wake(void) {
    uint32_t word = WAKE_WORD;
    if (s_started) {
        (void)tiles_spsc_push(&s_midi_ring, &word, 1u);
    }
}

TILES_AUDIO_COLD bool tiles_usb_audio_started(void) {
    return s_started;
}

#if TILES_AUDIO_OUT
/* The computer's sound in the way of a save: for 30 s at most, or an
 * evening of its music would leave TILES unsaved. */
static uint32_t s_host_waited_ms;

static bool host_in_the_way(void) {
    uint32_t now = now_ms();
    if (!s_host_on || now - s_host_sound_ms > 200u) {
        s_host_waited_ms = 0u;
        return false;
    }
    if (s_host_waited_ms == 0u) {
        s_host_waited_ms = now | 1u;
    }
    return now - s_host_waited_ms < HOST_SAVE_WAIT_MS;
}
#endif

TILES_AUDIO_COLD bool tiles_usb_audio_is_quiet(void) {
#if TILES_AUDIO_OUT
    if (host_in_the_way()) {
        return false;
    }
#endif
    if (!s_started) {
        return true;
    }
#if TILES_BOARD_FIRST_EDITION
    if (s_i2s_ok) {
        return s_voices == 0u && tiles_audio_engine_faint(); /* the jack is always listening */
    }
#endif
    return !s_streaming || (s_voices == 0u && tiles_audio_engine_faint());
}

TILES_AUDIO_COLD void tiles_usb_audio_flash_write(void) {
    if (!tiles_usb_audio_is_quiet()) {
        s_cuts++;
        s_pop = (tiles_audio_pop_t){to_ms_since_boot(get_absolute_time()), s_load_pct, s_voices, true};
    }
#if TILES_AUDIO_OUT
    s_host_waited_ms = 0u; /* the next save waits again */
#endif
}

TILES_AUDIO_COLD uint32_t tiles_usb_audio_out_cuts(void) {
    return s_cuts;
}

TILES_AUDIO_COLD tiles_audio_pop_t tiles_usb_audio_last_pop(void) {
    return s_pop;
}

TILES_AUDIO_COLD void tiles_usb_audio_set_output_level(float knob) {
    static float s_last = -1.0f;
    if (knob == s_last) {
        return;
    }
    s_last = knob;
    knob = knob < 0.0f ? 0.0f : knob > 1.0f ? 1.0f : knob;
    /* Evenly louder all the way round: loudness goes as the level to the
     * 0.6, so half way sounds half as loud (-10 dB). */
    float gain = powf(knob, 5.0f / 3.0f);
#if TILES_BOARD_FIRST_EDITION
    /* -3 dB at the top: the master's -1 dBFS peaks reach ~1.3 Vrms, near
     * the PAM8908's ~1.4 Vrms into 32 ohm (datasheet; unmeasured here). */
    gain *= 0.7079f;
#endif
    s_out_gain = gain;
}

TILES_AUDIO_COLD void tiles_usb_audio_out_slow(uint32_t *blocks, uint32_t *longest_us, uint32_t *between_us, uint32_t *low) {
#if TILES_BOARD_FIRST_EDITION
    *blocks = s_out_slow;
    *longest_us = s_out_slowest_us;
    *between_us = s_out_between_us;
    *low = tiles_i2s_out_low();
    s_out_slowest_us = s_out_between_us = 0u; /* since last asked */
#else
    *blocks = *longest_us = *between_us = *low = 0u;
#endif
}

TILES_AUDIO_COLD uint32_t tiles_usb_audio_out_underruns(void) {
    return tiles_i2s_out_underruns();
}

TILES_AUDIO_COLD bool tiles_usb_audio_out_running(void) {
#if TILES_BOARD_FIRST_EDITION
    return s_i2s_ok;
#else
    return false;
#endif
}

TILES_AUDIO_COLD tiles_usb_audio_info_t tiles_usb_audio_get_info(void) {
    tiles_usb_audio_info_t info = {
        .streaming = s_streaming,
        .packets = s_packets,
        .late_frames = s_late_frames,
        .underruns = s_underruns,
        .midi_drops = s_midi_drops,
        .voices = s_voices,
        .load_pct = s_load_pct,
        .resting = tiles_audio_engine_resting(),
        .shed = tiles_audio_engine_shed_count(),
        .drum_voices = s_drum_voices,
        .drum_underruns = tiles_sampler_underruns(),
#if TILES_AUDIO_OUT
        .host_on = s_host_on && now_ms() - s_host_ms < 100u,
        .host_gaps = s_host.gaps,
        .host_low = s_host_low == UINT32_MAX ? 0u : s_host_low,
        .host_high = s_host_high,
#endif
        .usb_gap_us = s_usb_gap_us,
        .fx_cost = tiles_audio_engine_fx_cost(),
        .fx_lent = tiles_fx_memory_lent(),
        .load_peak_pct = s_load_peak_pct,
        .stack_free = s_usb_up ? stack_free() : 0u,
        .help_stack_free = s_started ? help_stack_free() : 0u,
        .master = tiles_audio_engine_master(),
    };
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        info.cost[t] = (uint16_t)tiles_audio_engine_track_cost(t);
    }
#if TILES_AUDIO_OUT
    s_host_low = UINT32_MAX;
    s_host_high = 0u;
#endif
    return info;
}

/* ---- TinyUSB audio callbacks (from tud_task()) ---- */

/* Called when the last packet went out; what's written here goes in the
 * next: always 48 frames, what the 48 kHz clock gives per 1 ms frame
 * (macOS stopped streaming on packets of 96 to make up a missed frame).
 * A frame without a packet loses its audio; audio.late_frames counts
 * them. The first call of a stream comes before tud_audio_set_itf_cb(). */
bool tud_audio_tx_done_pre_load_cb(uint8_t rhport, uint8_t func_id, uint8_t ep_in, uint8_t cur_alt_setting) {
    (void)rhport;
    (void)func_id;
    (void)ep_in;
    (void)cur_alt_setting;
    if (!s_streaming) {
        uint32_t stale[64];
        while (tiles_spsc_pop(&s_audio_ring, stale, 64u) > 0u) {
        }
        s_have_sof = false;
        s_warmup = WARMUP_PACKETS;
        s_streaming = true;
    }
    uint16_t sof = (uint16_t)(usb_hw->sof_rd & USB_SOF_RD_BITS);
    if (s_have_sof && s_warmup == 0u) { /* the host starts polling a few frames in */
        uint32_t elapsed = (uint32_t)((uint16_t)(sof - s_last_sof) & USB_SOF_RD_BITS);
        if (elapsed > 1u) {
            s_late_frames += elapsed - 1u;
        }
    }
    s_have_sof = true;
    s_last_sof = sof;
    uint32_t want = FRAMES_PER_MS;
#if TILES_BOARD_FIRST_EDITION
    /* The stereo out's clock fills the ring, the host's empties it: a frame
     * more or less a packet keeps it near its target (an asynchronous endpoint). */
    if (s_i2s_ok && s_warmup == 0u) {
        uint32_t have = (AUDIO_RING_WORDS - tiles_spsc_space(&s_audio_ring)) / 2u;
        want = have > TARGET_FRAMES + FRAMES_PER_MS ? FRAMES_PER_MS + 1u
               : have + FRAMES_PER_MS < TARGET_FRAMES ? FRAMES_PER_MS - 1u
                                                      : FRAMES_PER_MS;
    }
#endif
    bool dry = false;
    for (uint32_t left = want; left > 0u;) {
        int32_t part[2u * RENDER_FRAMES];
        uint32_t n = left < RENDER_FRAMES ? left : RENDER_FRAMES;
        uint32_t got = tiles_spsc_pop(&s_audio_ring, (uint32_t *)part, 2u * n) / 2u;
        memset(&part[2u * got], 0, (n - got) * 2u * sizeof(int32_t));
        dry |= got < n;
        (void)tud_audio_write(part, (uint16_t)(n * 2u * sizeof(int32_t)));
        left -= n;
    }
    if (s_warmup > 0u) {
        s_warmup--;
    } else if (dry) {
        s_underruns++;
    }
    s_packets++;
    return true;
}

/* TinyUSB's RP2350 driver leaves a packet armed when the host stops the
 * stream, and the next start arms it again: panic ("ep 85 was already
 * available"), every time a recording app closes and reopens. Revoke it
 * in hardware (EP_ABORT) so the next start finds the endpoint free. */
static void abort_armed_packet(uint8_t address) {
    uint32_t ep = address & 0x0Fu;
    bool in = (address & 0x80u) != 0u;
    uint32_t bit = 1u << (2u * ep + (in ? 0u : 1u));
    hw_set_bits(&usb_hw->abort, bit);
    uint32_t t0 = time_us_32();
    while (!(usb_hw->abort_done & bit) && time_us_32() - t0 < 1000u) {
    }
    if (in) {
        usb_dpram->ep_buf_ctrl[ep].in = 0u;
    } else {
        usb_dpram->ep_buf_ctrl[ep].out = 0u;
    }
    hw_clear_bits(&usb_hw->abort_done, bit); /* as TinyUSB's own EP0 abort */
    hw_clear_bits(&usb_hw->abort, bit);
}

bool tud_audio_set_itf_close_EP_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    (void)rhport;
    (void)p_request;
#if TILES_AUDIO_OUT
    if (TU_U16_LOW(p_request->wIndex) == TILES_AUDIO_ITF_HOST) {
        s_host_on = false;
        abort_armed_packet(TILES_AUDIO_EP_OUT);
        abort_armed_packet(TILES_AUDIO_EP_FEEDBACK);
        return true;
    }
#endif
    s_streaming = false;
    abort_armed_packet(TILES_AUDIO_EP_IN);
    return true;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    (void)rhport;
    bool open = TU_U16_LOW(p_request->wValue) != 0u;
#if TILES_AUDIO_OUT
    if (TU_U16_LOW(p_request->wIndex) == TILES_AUDIO_ITF_HOST) {
        if (open) {
            tiles_host_audio_start(&s_host);
            s_host_ms = now_ms();
        }
        s_host_on = open;
        return true;
    }
#endif
    s_streaming = s_streaming && open;
    return true;
}

#if TILES_AUDIO_OUT
/* The rate TILES asks the computer for: its buffer's level, averaged, kept
 * at half. */
void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf, audio_feedback_params_t *feedback_param) {
    (void)func_id;
    (void)alt_itf;
    feedback_param->method = AUDIO_FEEDBACK_METHOD_FIFO_COUNT;
    feedback_param->sample_freq = TILES_AUDIO_RATE_HZ;
}

bool tud_audio_feedback_format_correction_cb(uint8_t func_id) {
    (void)func_id;
    return tiles_usb_host_is_mac();
}

bool tud_audio_rx_done_post_read_cb(uint8_t rhport, uint16_t n_bytes_received, uint8_t func_id, uint8_t ep_out,
                                    uint8_t cur_alt_setting) {
    (void)rhport;
    (void)n_bytes_received;
    (void)func_id;
    (void)ep_out;
    (void)cur_alt_setting;
    s_host_ms = now_ms();
    if (s_host.going) {
        uint32_t ready = tud_audio_available() / TILES_HOST_AUDIO_FRAME_BYTES;
        s_host_low = ready < s_host_low ? ready : s_host_low;
        s_host_high = ready > s_host_high ? ready : s_host_high;
    }
    return true;
}
#endif

/* The clock: 48 kHz, fixed and always valid. */
bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    uint8_t control = TU_U16_HIGH(p_request->wValue);
    uint8_t entity = TU_U16_HIGH(p_request->wIndex);
    if (entity != TILES_AUDIO_ENTITY_CLOCK) {
        return false;
    }
    if (control == AUDIO_CS_CTRL_SAM_FREQ) {
        if (p_request->bRequest == AUDIO_CS_REQ_CUR) {
            static uint32_t rate = TILES_AUDIO_RATE_HZ;
            return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &rate, sizeof(rate));
        }
        if (p_request->bRequest == AUDIO_CS_REQ_RANGE) {
            static audio_control_range_4_n_t(1) range = {
                .wNumSubRanges = 1,
                .subrange[0] = {.bMin = (int32_t)TILES_AUDIO_RATE_HZ, .bMax = (int32_t)TILES_AUDIO_RATE_HZ, .bRes = 0},
            };
            return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &range, sizeof(range));
        }
    } else if (control == AUDIO_CS_CTRL_CLK_VALID && p_request->bRequest == AUDIO_CS_REQ_CUR) {
        static uint8_t valid = 1;
        return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &valid, sizeof(valid));
    }
    return false;
}

/* A host may set the rate it just read; anything else is refused. */
bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *buf) {
    (void)rhport;
    uint8_t control = TU_U16_HIGH(p_request->wValue);
    uint8_t entity = TU_U16_HIGH(p_request->wIndex);
    if (entity == TILES_AUDIO_ENTITY_CLOCK && control == AUDIO_CS_CTRL_SAM_FREQ &&
        p_request->bRequest == AUDIO_CS_REQ_CUR && p_request->wLength == 4u) {
        uint32_t rate;
        memcpy(&rate, buf, sizeof(rate));
        return rate == TILES_AUDIO_RATE_HZ;
    }
    return false;
}
