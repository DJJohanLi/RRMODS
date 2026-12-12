/* colorfx.h -- XDJ-RR Mods: public interface of the Color FX module (src/mods/colorfx).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_COLORFX_H
#define RRM_COLORFX_H
#include <stddef.h>
#include <stdint.h>

/* <0 = nothing installed (colorfx = off / stock / refused).
 * *bank 0..3, *banks = 1 if colorfx_bank2..4 are in use, *on = 0 while
 * switched off from the menu (stock effects in the slots). */
int   rrm_cfx_info(int *bank, int *banks, int *on);
int   rrm_cfx_set_on(int on);
int   rrm_cfx_set_bank(int bank);

#endif
