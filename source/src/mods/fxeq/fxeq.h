/* fxeq.h -- XDJ-RR Mods: public interface of the FX EQ module (src/mods/fxeq).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_FXEQ_H
#define RRM_FXEQ_H
#include <stddef.h>
#include <stdint.h>

/* our own effects call this after writing out */
void  rrm_fxeq_apply(void *obj, const float *in, float *out, int n);
int   rrm_fxeq_info(int *low_mdb, int *high_mdb, int *mic_off);

#endif
