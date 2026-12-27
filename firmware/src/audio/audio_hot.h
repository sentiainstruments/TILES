#pragma once

/* Audio code runs from RAM on the board (docs/architecture/audio-engine.md,
 * "Rules the test settled": from flash it is ~2x slower); plain on the
 * computer. */
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include <sys/cdefs.h> /* __STRING */

#include "pico/platform/sections.h"
#define TILES_AUDIO_HOT(f) __no_inline_not_in_flash_func(f)
/* Rare code (setup, settings) in a file the link places in RAM
 * (src/link/default_text_excludes.incl): left in flash. */
#define TILES_AUDIO_COLD __attribute__((noinline, section(".coldtext")))
#else
#define TILES_AUDIO_HOT(f) f
#define TILES_AUDIO_COLD
#endif

/* GCC only: one copy of a function (a constant argument at one call
 * would clone it, a second copy in RAM), and no scheduling before
 * register allocation where it fills the stack. */
#if defined(__GNUC__) && !defined(__clang__)
#define TILES_AUDIO_ONE_COPY __attribute__((noipa))
#define TILES_AUDIO_NO_SCHED1 __attribute__((optimize("no-schedule-insns")))
/* The files are built at -O2 (RAM); a function -O3 makes faster, one copy. */
#define TILES_AUDIO_FAST __attribute__((noipa, optimize("O3")))
#else
#define TILES_AUDIO_FAST
#define TILES_AUDIO_ONE_COPY
#define TILES_AUDIO_NO_SCHED1
#endif
