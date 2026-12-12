/* rrfx.h -- XDJ-RR Mods: public interface of the Beat FX (RRFX) module (src/mods/rrfx).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_RRFX_H
#define RRM_RRFX_H
#include <stddef.h>
#include <stdint.h>

/* <0 = module not running. *type = Beat FX in effect (1..8, see
 * rrm_rrfx_name), *on = 1 when the 8-type gesture is active. */
int   rrm_rrfx_info(int *type, int *on);
const char *rrm_rrfx_name(int type);
int   rrm_rrfx_set_type(int type);               /* applies on the message thread */
int   rrm_rrfx_set_on(int on);                   /* off: back to the switch's type, gesture off */
int   rrm_beatfx_on(void);                       /* Beat FX switch: 1 on, 0 off, -1 unknown */

#endif
