/* screen.h -- XDJ-RR Mods: PLAY screen playhead position (d31; refresh rate removed in d32).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from any thread. A change is only
 * asked for here; the GUI thread applies it between two frames. Nothing is saved:
 * a power-off brings back RRMODS.txt.
 */
#ifndef RRM_SCREEN_H
#define RRM_SCREEN_H

/* Playhead: <0 not available; else *left = 1 when the playhead is (or will be) left. */
int   rrm_screen_playhead_info(int *left);
int   rrm_screen_set_playhead(int left);
/* For the 3-band column hook (wave.c): counts which thread draws the PLAY screen. */
void  rrm_screen_column_seen(void);

#endif
