/* harness_pickup.c -- XDJ-RR Mods bench: the borrowed knobs (AUX, mic EQ) as src/core/pickup.h treats them.
 * Used by the harness modes `slip` and `fxeq`. Included by harness.c before main().
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
static void knob_aux(void *mi, float v) { ((int (*)(void *, float))(uintptr_t)W32(0x4777f8 + 88))(mi, v); }
static void knob_mic(uint32_t slot, float v) { uint32_t b; memcpy(&b, &v, 4); ((int (*)(uint32_t, uint32_t))(uintptr_t)W32(slot))(0, b); }
static void knob_mic_low(float v) { knob_mic(0x477968, v); }
static void knob_mic_high(float v) { knob_mic(0x477964, v); }
static void knob_key(unsigned id, unsigned ch, unsigned op, int32_t v)
{
    static uint8_t k[40];
    memset(k, 0, sizeof k); k[8] = id & 0xff; k[9] = id >> 8; k[10] = ch; k[11] = op; memcpy(k + 12, &v, 4);
    ((int (*)(void *, void *))(uintptr_t)W32(0x4771d4))((void *)0x1234, k);
}
/* PARAMETER at 0.8, then the AUX knob is turned left with SHIFT held (brake time) and comes back */
static int pickup_shift_aux(void *mi)
{
    knob_aux(mi, 0.5f); knob_aux(mi, 0.8f);
    float at = g_sp_v[0];
    knob_key(0x4103, 1, 0, 0); knob_key(0x4408, 0, 5, 1023); knob_key(0x4408, 0, 5, 0); knob_key(0x4103, 1, 2, 0);
    knob_aux(mi, 0.02f); knob_aux(mi, 0.1f);
    float held = g_sp_v[0];
    knob_aux(mi, 0.9f);
    float back = g_sp_v[0];
    knob_key(0x4103, 1, 0, 0); knob_key(0x4408, 0, 5, 1023); knob_key(0x4103, 1, 2, 0);
    return at > 0.79f && held == at && back > 0.89f;
}
