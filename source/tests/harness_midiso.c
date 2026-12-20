/* harness_midiso.c -- XDJ-RR Mods bench: harness modes `midiso`, `midiso_refused` and
 * `midiso_noparam` (src/mods/midiso: the AUX knob as a mid isolator after the channel EQ).
 * Included by harness.c just before main().
 *
 * The stock Equalizer::execute is a stub here (out = in x mx_eq_gain, the stock channel EQ at
 * one gain); its vtable slot 0x3ceed0 holds the stock function address 0x9a458, and two deck
 * objects carry the Equalizer vptr 0x3ceec8. The AUX knob and switch go through the PARAMETER
 * module's hooks (the stock handlers are the param mode's stubs).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static volatile int mi_eq_calls;
static void s_mi_eqexec(void *self, const float *in, float *out, int n)
{
    (void)self; mi_eq_calls++;
    for (int i = 0; i < 2 * n; i++) out[i] = in[i];
}
static uint32_t mi_obj[2][16], mi_odd[16];

/* one 512-frame block of a sine at f through the slot (what MixerChannel::updateFilter does) */
static double mi_tone(void *obj, double f, long *t, int blocks, double *peak)
{
    static float in[2 * 512], out[2 * 512];
    typedef void (*xf)(void *, const float *, float *, int);
    double e = 0; if (peak) *peak = 0;
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < 512; i++, (*t)++) { float s = 0.5f * (float)sin(2 * M_PI * f * *t / 44100.0); in[2*i] = s; in[2*i+1] = -s; }
        ((xf)(uintptr_t)W32(0x3ceed0))(obj, in, out, 512);
        if (b >= blocks / 2) for (int i = 0; i < 2 * 512; i++) { e += (double)out[i] * out[i]; if (peak && fabs(out[i]) > *peak) *peak = fabs(out[i]); }
    }
    return 10 * log10(e / (blocks - blocks / 2) / 1024.0 / 0.125 + 1e-30);    /* dB rel. the input */
}
/* bit-exact: a block through the slot equals the stock output */
static int mi_exact(void *obj)
{
    static float in[2 * 256], out[2 * 256];
    typedef void (*xf)(void *, const float *, float *, int);
    for (int i = 0; i < 2 * 256; i++) in[i] = (float)sin(i * 0.123) * 0.6f;
    ((xf)(uintptr_t)W32(0x3ceed0))(obj, in, out, 256);
    return !memcmp(in, out, sizeof in);
}

static int midiso_mode(const char *mode, uint32_t *mi)
{
    typedef int (*swf)(void *, int); typedef int (*lvf)(void *, float);
    #define ISW(v)  ((swf)(uintptr_t)W32(0x4777f8 + 84))(mi, (v))
    #define ILV(v)  ((lvf)(uintptr_t)W32(0x4777f8 + 88))(mi, (v))
    #define ILOG(t) (system("grep -q '" t "' /dev/shm/rrmods/rrmods.log") == 0)
    map_page(0x3ce000); map_page(0x9a000);
    stub(0x9a458, s_mi_eqexec); W32(0x3ceed0) = 0x9a458u;
    for (int d = 0; d < 2; d++) mi_obj[d][0] = 0x3ceec8u;
    mi_odd[0] = 0x3cf770u;                                          /* an Isolator, not an Equalizer */

    if (!strcmp(mode, "midiso_noparam")) {
        SETCFG("rrfx = on\nmidiso = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(400000);
        MCHECK(W32(0x3ceed0) == 0x9a458u && ILOG("MIDISO_REFUSED needs parameter = on") && ILOG("MODULE midiso REFUSED"),
               "N1 midiso without parameter: refused, Equalizer slot stock");
        MCHECK(W32(0x4777f8 + 84) == 0x2be414 && W32(0x4777f8 + 88) == 0x2bdf7c, "N2 AUX slots stock (parameter off)");
        MCHECK(ILOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    if (!strcmp(mode, "midiso_refused")) {
        W32(0x3ceed0) = 0x9a45cu;                                   /* the slot not stock */
        g_aux_att = 0; g_aux_trim = 0.8f;
        SETCFG("rrfx = on\nparameter = on\nmidiso = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(700000);
        MCHECK(W32(0x3ceed0) == 0x9a45cu && ILOG("MIDISO_REFUSED Equalizer::execute slot not stock") && ILOG("MODULE midiso REFUSED"),
               "Q1 Equalizer slot not stock: left alone, midiso refused");
        float a08 = (0.3f - 0.02f) / 0.48f, s08 = 0.5f + 0.5f * a08;
        MCHECK(fabsf(g_sp_v[0] - s08) < 1e-6f && !ILOG("PARAM_MODE AUX knob = MID ISOLATOR"),
               "Q2 PARAMETER works as before (knob 0.8 sent to the stock Color FX)");
        MCHECK(ILOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }

    /* ---- midiso (and midiso_v10: the same with midiso_style = v10): loaded with the switch OFF
     *      and the knob left at 0.1 ---- */
    int v10 = !strcmp(mode, "midiso_v10");
    g_aux_att = 0; g_aux_trim = 0.1f;
    if (v10) SETCFG("rrfx = on\nparameter = on\nmidiso = on\nmidiso_style = v10\n");
    else SETCFG("rrfx = on\nparameter = on\nmidiso = on\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(700000);
    long t = 0; double pk;
    MCHECK(W32(0x3ceed0) != 0x9a458u && ILOG("MIDISO_READY") && ILOG("MODULE midiso ON") && ILOG("PARAM_MODE AUX knob = MID ISOLATOR"),
           "M1 Equalizer slot hooked, midiso on, PARAMETER handed over");
    MCHECK(g_sp_v[0] == 0.5f && g_sp_v[1] == 0.5f, "M2 stock Color FX PARAMETER neutral (0.5) although the knob is at 0.1");
    MCHECK(mi_exact(mi_obj[0]) && mi_eq_calls > 0 && ILOG("waiting for the knob to pass the centre"),
           "M3 pickup: knob left at 0.1 at load does nothing (bit-exact stock), logged");
    ILV(0.3f);
    MCHECK(mi_exact(mi_obj[0]), "M4 knob moved but not yet through the centre: still stock");
    ILV(0.5f);
    { double c1 = mi_tone(mi_obj[0], 1000, &t, 30, NULL), c2 = mi_tone(mi_obj[0], 60, &t, 30, NULL), c3 = mi_tone(mi_obj[0], 10000, &t, 30, NULL);
      MCHECK(fabs(c1) < 0.1 && fabs(c2) < 0.1 && fabs(c3) < 0.1, "M5 knob at the centre: picked up, engaged, flat (1 kHz / 60 Hz / 10 kHz within 0.1 dB)"); }
    ILV(0.0f);
    double k1 = mi_tone(mi_obj[0], 1000, &t, 40, &pk), k60 = mi_tone(mi_obj[0], 60, &t, 40, NULL), k10 = mi_tone(mi_obj[0], 10000, &t, 40, NULL);
    printf("INFO kill: 1 kHz %.1f dB, 60 Hz %.2f dB, 10 kHz %.2f dB\n", k1, k60, k10);
    MCHECK(k1 < -30 && fabs(k60) < 1 && fabs(k10) < 1, "M6 teil3, knob full left: 1 kHz killed (< -30 dB), lows and highs kept (< 1 dB)");
    double d1 = mi_tone(mi_obj[1], 1000, &t, 40, NULL);
    MCHECK(d1 < -30, "M7 the other deck killed too (its own filter state)");
    MCHECK(g_sp_v[0] == 0.5f && g_sp_v[1] == 0.5f, "M8 PARAMETER still neutral after the knob moves");
    ILV(1.0f);
    double b1 = mi_tone(mi_obj[0], 1000, &t, 40, NULL);
    MCHECK(fabs(b1 - (v10 ? 6.0 : 12.0)) < 0.9, v10 ? "M9 v10, knob full right: 1 kHz about +6 dB" : "M9 teil3, knob full right: 1 kHz about +12 dB");
    if (v10) MCHECK(k1 < -55, "M9b v10: the LR8 kill is deeper (1 kHz < -55 dB)");
    { double h60 = mi_tone(mi_obj[0], 60, &t, 30, NULL), h10 = mi_tone(mi_obj[0], 10000, &t, 30, NULL);
      MCHECK(fabs(h60) < 0.5 && fabs(h10) < 0.5, "M9c knob full right: 60 Hz and 10 kHz stay (within 0.5 dB): only the mids move"); }
    ILV(0.5f);
    { double c1 = mi_tone(mi_obj[0], 1000, &t, 30, NULL), c2 = mi_tone(mi_obj[1], 1000, &t, 30, NULL);
      MCHECK(fabs(c1) < 0.1 && fabs(c2) < 0.1, "M10 back to the centre: flat again on both decks"); }
    ILV(0.0f); ISW(1);                                              /* LINE */
    mi_tone(mi_obj[0], 1000, &t, 6, NULL); mi_tone(mi_obj[1], 1000, &t, 6, NULL);   /* the 20 ms cross-fade out */
    MCHECK(mi_exact(mi_obj[0]) && mi_exact(mi_obj[1]), "M11 switch LINE: off (aux as stock), faded out, bit-exact");
    ISW(0);                                                         /* OFF again, knob still full left */
    MCHECK(mi_exact(mi_obj[0]), "M12 back to OFF with the knob at full left: pickup again, no surprise kill");
    ILV(0.5f); ILV(0.25f);
    double q = mi_tone(mi_obj[0], 1000, &t, 40, NULL);
    MCHECK(q < -9 && q > -15, "M13 picked up, a quarter turn: 1 kHz about -12 dB");
    MCHECK(mi_exact(mi_odd), "M14 an object with another vptr: passed on untouched");
    usleep(400000);
    MCHECK(ILOG("MIDISO_ODD 1 Equalizer calls passed on untouched (first odd vptr 0x3cf770)"), "M14b ... and logged with its vptr");
    for (int i = 0; i < 200; i++) { ILV(0.2f + 0.003f * i); usleep(3000); }
    usleep(1300000);
    MCHECK(system("test $(grep -c MIDISO_KNOB /dev/shm/rrmods/rrmods.log) -le 6") == 0, "M15 200 knob events: rate-limited knob lines");
    MCHECK(ILOG("MIDISO_FIRST Equalizer block: 256 frames"), "M16 first block logged");
    if (v10) MCHECK(ILOG("style v10, split 250 / 2500 Hz, 48 dB/oct") && ILOG("right = +6 dB"), "M17 style v10 in the log");
    else MCHECK(ILOG("style teil3, split 250 / 3140 Hz, 24 dB/oct") && ILOG("right = +12 dB"), "M17 default style teil3 (TEIL3 B& spec) in the log");
    MCHECK(ILOG("CORE_READY"), "M4 core ready");
    system("grep -E 'MIDISO|PARAM_MODE' /dev/shm/rrmods/rrmods.log | head -20");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
