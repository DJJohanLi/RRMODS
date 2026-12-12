/* beatx.h -- XDJ-RR Mods: public interface of the extra Beat FX module (src/mods/beatx).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_BEATX_H
#define RRM_BEATX_H
#include <stddef.h>
#include <stdint.h>

/* 0 none, 1 Backspin, 2 Rev Roll. <0 = n/a. */
int   rrm_beatx_info(int *x);
int   rrm_beatx_set(int x);
const char *rrm_beatx_name(int x);

#endif
