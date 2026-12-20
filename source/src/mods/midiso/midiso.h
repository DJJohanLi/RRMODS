/* midiso.h -- XDJ-RR Mods: public interface of the MIDISO module (src/mods/midiso).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The AUX knob (AUX gain OFF) as a mid isolator on both decks, after the channel EQ.
 */
#ifndef RRM_MIDISO_H
#define RRM_MIDISO_H

/* The mid gain the knob asks for (0 = kill, 1 = off, 2 = +6 dB), whether the knob is live
 * (switch OFF) and picked up. -1 if the module is not running. */
int rrm_midiso_info(float *gain, int *live, int *armed);

#endif
