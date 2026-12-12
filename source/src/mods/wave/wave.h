/* wave.h -- XDJ-RR Mods: public interface of the scrolling waveform module (src/mods/wave).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_WAVE_H
#define RRM_WAVE_H
#include <stddef.h>
#include <stdint.h>

/* <0 = not available (wave not on / observe). *on = 3-band. */
int   rrm_wave_info(int *on);
int   rrm_wave_set(int on);

/* d34 (prof module): sampled column timing (1 column in 64): sums since the last call, then reset.
 * -1 = timing off. */
void  rrm_wave_prof_enable(int on);
int   rrm_wave_prof(uint32_t *sampled, uint32_t *seen, uint64_t *stock_us, uint64_t *band_us);
#endif
