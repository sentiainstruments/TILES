#pragma once

/* The shift light (owner, 2026-11-29; standalone-recorder.md, "The shift
 * light"), dim, the first that applies: shift held white, count-in orange
 * and recording red flashing on the beat, playing green on the beat (in
 * controller mode, a tempo just set too), asleep Sentia magenta pulsing
 * slowly, else off. The First Edition's RGB pixel after the underglow; on
 * Rev A0 circle's LED, by brightness. */

#include <stdint.h>

/* Every main-loop pass. */
void tiles_shift_light_update(uint32_t now_ms);

/* What it shows now, 0xRRGGBB at full scale (the virtual control page and
 * the companion app draw it). */
uint32_t tiles_shift_light_rgb(void);
