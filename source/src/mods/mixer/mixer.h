/* mixer.h -- XDJ-RR Mods: public interface of the mixer module (src/mods/mixer, d40).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * DJM-600 style channel EQ (boost to +12 dB), Beat FX on MIC / AUX, mic peak log.
 */
#ifndef RRM_MIXER_H
#define RRM_MIXER_H

enum { MIX_FX_SWITCH = 0, MIX_FX_MIC = 1, MIX_FX_AUX = 2 };

/* -1: module not running. *eq: 1 DJM600, 0 stock, -1 the EQ part refused (stock).
 * *fx: MIX_FX_* as the engine stands (SWITCH = whatever the panel switch chose). */
int rrm_mixer_info(int *eq, int *fx);
/* 0 = done. Any thread except the audio thread (the Beat FX choice runs on the message thread). */
int rrm_mixer_set_eq(int djm600);
int rrm_mixer_set_fx(int which);
const char *rrm_mixer_fx_name(int which);

#endif
