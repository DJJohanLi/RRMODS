/* param.h -- XDJ-RR Mods: public interface of the PARAMETER module (src/mods/param).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The AUX knob as the Color FX PARAMETER knob (d23): while the AUX gain switch is
 * OFF, the knob gives one PARAMETER value for all channels, as on Pioneer mixers.
 */
#ifndef RRM_PARAM_H
#define RRM_PARAM_H

/* PARAMETER as a signed amount: -1 (full left) .. 0 (neutral) .. +1 (full right).
 * 0 when the module is off, the switch is not OFF, or the knob is in its centre zone.
 * Safe from any thread, the audio thread included (one aligned load). */
float rrm_param_amount(void);

/* Knob value 0..1 and switch value as the stock handler last saw them (-1 unknown). */
int   rrm_param_info(float *knob, int *sw, int *att, int *active);

/* midiso (src/mods/midiso): rrm_param_set_midiso(1) once that module has installed makes the
 * knob the mid isolator and PARAMETER neutral. rrm_param_midiso: 1 in that mode.
 * rrm_param_listen: fn runs after every knob or switch change, on the thread of the stock
 * handler (it must only store values). */
int   rrm_param_midiso(void);
void  rrm_param_set_midiso(int on);
void  rrm_param_listen(void (*fn)(void));

/* The knob's raw value (0..1) -> signed amount, with a centre dead zone. */
static inline float rrm_param_map(float v)
{
    const float DZ = 0.02f;                       /* +-2 % of travel around the centre */
    if (!(v >= 0.0f)) v = 0.0f;                   /* also NaN */
    if (v > 1.0f) v = 1.0f;
    float d = v - 0.5f;
    if (d > -DZ && d < DZ) return 0.0f;
    float a = (d > 0.0f ? d - DZ : d + DZ) / (0.5f - DZ);
    return a > 1.0f ? 1.0f : a < -1.0f ? -1.0f : a;
}

#endif
