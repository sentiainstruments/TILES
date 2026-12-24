#ifndef TILES_SHOW_LINK_H
#define TILES_SHOW_LINK_H

/* Show takeover: a computer's light show (Show Control) streams the music
 * it hears as SysEx, and while it does, TILES' LEDs are the show's: the
 * underglow strobes on the beat and the pads play the chosen animation.
 * Message format: services/README.md, "Show link". */

#include <stdbool.h>

void tiles_show_link_init(void); /* after tiles_midi_in_init() */
void tiles_show_link_service(void);
/* The show has the LEDs (on, and a frame within the last 2 s). */
bool tiles_show_link_active(void);
/* A show is in progress: the app said "on" and has sent something within
 * 30 min. Keeps TILES out of standby through pauses. */
bool tiles_show_link_session(void);
/* The show desk has the pads (Show desk picked, the app's desk message within
 * 2 s): no notes play (services/README.md, "Show desk"). */
bool tiles_show_link_desk_active(void);

#endif
