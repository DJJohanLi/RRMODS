/* riser.h -- XDJ-RR Mods: public interface of the RISER module (src/mods/riser).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The MIC LEVEL knob (MIC OFF) as a noise wash with its own hall, into the master.
 */
#ifndef RRM_RISER_H
#define RRM_RISER_H

/* The amount the knob asks for (0..1), whether the riser is live (MIC OFF, Beat FX on the
 * master) and picked up. -1 if the module is not running. */
int rrm_riser_info(float *amount, int *live, int *armed);

#endif
