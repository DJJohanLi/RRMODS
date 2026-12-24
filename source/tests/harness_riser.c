/* harness_riser.c -- XDJ-RR Mods bench: harness modes `riser`, `riser_refused` and `riser_eqlow`
 * (src/mods/riser: the self-made "Revolo" -- a noise wash + hall + tremolo on the two mic EQ knobs,
 * gated by the Beat FX ON button, into the master). Included by harness.c just before main().
 *
 * Stubs: the mic status (getInputChValidStatus, rs_mic: 0 = OFF), the Beat FX select
 * (getBeatEffectSelectChannel, rs_sel) with its stock guard words, the Beat FX execute slots and
 * operateBeatEffect (s_operate: music * G + the effect's buffer; G = 1, Beat FX OFF). The mic EQ
 * handlers are the main bench's s_mic in slots 0x477964 (EQ HI) and 0x477968 (EQ LOW). The Beat FX
 * ON button is the main bench's MasterInnards byte +68 (what rrm_beatfx_on reads); BFX() sets it.
 *
 * MIC LEVEL is analog on the unit (PR #10), so the riser rides the two mic tone knobs: one is the
 * wash VOLUME, the other the tremolo SPEED. fxeq uses both, so riser refuses when fxeq holds them.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static volatile int rs_mic = 0, rs_sel = 5;
static int s_rs_getvalid(void *dj, int ch) { (void)dj; return ch == 2 ? rs_mic : 1; }
static int s_rs_getsel(void *dj) { (void)dj; return rs_sel; }

static uint32_t rs_mgr[64], rs_obj[32];
/* one block of music through operateBeatEffect (n = 512); returns the RMS (dBFS) of what came
 * out minus what went in (the wash), and whether the block came out bit-exact */
static double rs_block(float level, int *exact, double *peak)
{
    static float in[2 * 512], out[2 * 512];
    typedef void (*opf)(void *, float *, int, int);
    for (int i = 0; i < 2 * 512; i++) in[i] = level * (float)sin(i * 0.01);
    memcpy(out, in, sizeof in);
    ((opf)(uintptr_t)0x6b59c)(rs_mgr, out, 512, 0);
    double e = 0; int ex = 1; if (peak) *peak = 0;
    for (int i = 0; i < 2 * 512; i++) { double d = (double)out[i] - in[i]; e += d * d; if (out[i] != in[i]) ex = 0;
        if (peak && fabs(d) > *peak) *peak = fabs(d); }
    if (exact) *exact = ex;
    return 10 * log10(e / 1024.0 + 1e-30);
}
static double rs_run(int blocks, int *all_exact, double *peak)
{
    double last = -300, pk = 0, p; int ae = 1, ex;
    for (int b = 0; b < blocks; b++) { last = rs_block(0.0f, &ex, &p); if (!ex) ae = 0; if (p > pk) pk = p; }
    if (all_exact) *all_exact = ae;
    if (peak) *peak = pk;
    return last;
}
/* the spread (dB) of the per-block wash RMS over `blocks` blocks: small when steady, large when
 * the tremolo pumps it up and down */
static double rs_spread(int blocks)
{
    double mn = 1e9, mx = -1e9; int ex; double p;
    for (int b = 0; b < blocks; b++) { double r = rs_block(0.0f, &ex, &p); if (b >= 10 && r > -200) { if (r < mn) mn = r; if (r > mx) mx = r; } }
    return mx - mn;
}

static int riser_mode(const char *mode, uint32_t *mi)
{
    typedef int (*micf)(void *, uint32_t);
    #define RLOG(t) (system("grep -q '" t "' /dev/shm/rrmods/rrmods.log") == 0)
    #define BFX(on) (((uint8_t *)mi)[68] = (uint8_t)(on))                /* the Beat FX ON button */
    int eqlow = !strcmp(mode, "riser_eqlow");
    uint32_t vol_slot  = eqlow ? 0x477968u : 0x477964u;                  /* lo: volume on EQ LOW; else EQ HI */
    uint32_t vol_orig  = eqlow ? 0x2c4f5cu : 0x2c4e6cu;
    uint32_t trem_slot = eqlow ? 0x477964u : 0x477968u;                  /* the other knob = tremolo */
    uint32_t trem_orig = eqlow ? 0x2c4e6cu : 0x2c4f5cu;
    #define RVOL(v)  do { float f_ = (v); uint32_t u_; memcpy(&u_, &f_, 4); ((micf)(uintptr_t)W32(vol_slot))(0, u_); } while (0)
    #define RTREM(v) do { float f_ = (v); uint32_t u_; memcpy(&u_, &f_, 4); ((micf)(uintptr_t)W32(trem_slot))(0, u_); } while (0)
    map_page(0x4d000);
    stub(0x4d144, s_rs_getvalid);
    stub(0x4a698, s_rs_getsel); W32(0x4a698 + 8) = 0xe5940000u; W32(0x4a698 + 12) = 0xe3500000u;
    static const uint32_t SL[12][2] = { {0x3c3e98,0x6d2d0},{0x3c3fe8,0x6ec84},{0x3c5110,0x70360},{0x3c51f0,0x712c8},{0x3c53b8,0x7197c},
        {0x3ca830,0x98474},{0x3ca8f8,0x98f80},{0x3ca9a0,0x99c00},{0x3d29c0,0x9d05c},{0x3d2ad0,0x9ea10},{0x3d2b70,0x9f5b4},{0x3d3058,0xa0c04} };
    for (int i = 0; i < 12; i++) { stub(SL[i][1], s_fx_exec); W32(SL[i][0] + 16) = SL[i][1]; W32(SL[i][0] + 24) = 0x6bf18; }
    { uint32_t *o = (uint32_t *)0x6b59c; o[0] = 0xe92d45f8; o[1] = 0xe1a06001; o[2] = 0xe8bd45f8; o[3] = 0xe51ff004; o[4] = (uint32_t)(uintptr_t)s_operate;
      __builtin___clear_cache((char *)o, (char *)(o + 5)); }
    rs_obj[0] = 0x3ca8f8 + 8; rs_obj[1] = 44100;                     /* the current Beat FX: Echo */
    rs_mgr[2] = (uint32_t)(uintptr_t)rs_obj;
    { float g = 1.f; memcpy(&rs_mgr[136/4], &g, 4); memcpy(&rs_mgr[128/4], &g, 4); ((uint8_t *)rs_mgr)[156] = 1; }   /* Beat FX OFF on the master buffer: G = 1 */
    g_fx_nowrite = 1; memset(g_mbuf, 0, sizeof g_mbuf);              /* the stock effect adds nothing */
    int ex; double pk, r;

    if (!strcmp(mode, "riser_refused")) {
        /* fxeq takes both mic EQ knobs first (it loads before riser); the riser's knobs are not stock. */
        rs_mic = 0; rs_sel = 5; BFX(1);
        SETCFG("rrfx = on\nfxeq = on\nriser = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(400000);
        MCHECK(W32(0x477964) != 0x2c4e6c && RLOG("MODULE fxeq ON"), "Q1 FX EQ installed on the mic EQ knobs first");
        MCHECK(RLOG("RISER_REFUSED mic EQ knobs not stock") && RLOG("MODULE riser REFUSED"),
               "Q2 mic EQ knobs held by fxeq: riser refused cleanly");
        rs_run(20, &ex, NULL);
        MCHECK(ex, "Q3 the master blocks stay bit-exact");
        MCHECK(RLOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }

    rs_mic = 0; rs_sel = 5; BFX(1);                                 /* MIC OFF, Beat FX on master, Beat FX ON */
    if (eqlow) SETCFG("riser = on\nriser_knob = lo\nriser_trem_hz = 3\n");
    else       SETCFG("riser = on\nriser_trem_hz = 3\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(500000);
    MCHECK(W32(vol_slot) != vol_orig && W32(trem_slot) != trem_orig && RLOG("RISER_READY") && RLOG("MODULE riser ON"),
           "S1 both mic EQ knobs hooked (volume + tremolo), riser on");
    rs_run(20, &ex, NULL);
    MCHECK(ex, "S2 loaded, knobs never moved: master blocks bit-exact");
    int mc = g_mic_calls; RVOL(0.7f);
    rs_run(20, &ex, NULL);
    MCHECK(ex && g_mic_calls == mc + 1, "S3 volume up to 0.7 before ever being down: nothing (pickup), stock handler ran");
    RVOL(0.0f);
    rs_run(20, &ex, NULL);
    MCHECK(ex, "S4 volume fully down: picked up, still bit-exact (idle)");
    RVOL(1.0f);
    r = rs_run(400, &ex, &pk);
    printf("INFO wash full on the master: RMS %.1f dBFS, peak %.1f dBFS\n", r, 20 * log10(pk + 1e-30));
    MCHECK(!ex && r > -24 && r < -9, "S5 volume full, Beat FX ON: a wash in the master (RMS -24..-9 dBFS)");
    MCHECK(20 * log10(pk + 1e-30) <= -5.99, "S6 its peak within the -6 dBFS ceiling");

    /* ---- tremolo on the wash (the other knob) ---- */
    double flat = rs_spread(120);                                   /* tremolo off: fairly steady */
    RTREM(0.9f);                                                    /* tremolo fast/deep (riser_trem_hz=3 -> slow enough to see) */
    usleep(50000);
    double pulsed = rs_spread(160);
    printf("INFO per-block wash RMS spread: steady %.1f dB, tremolo %.1f dB\n", flat, pulsed);
    MCHECK(pulsed > flat + 5.0, "S7 tremolo knob up: the wash pumps (per-block level swings far more than steady)");
    RTREM(0.0f); rs_run(30, NULL, NULL);                            /* tremolo back off */

    /* ---- Beat FX ON button as the on/off, with a hall ring-out ---- */
    r = rs_run(80, &ex, NULL);
    MCHECK(!ex && r > -24, "S8 still a wash with Beat FX ON");
    BFX(0); usleep(400000);                                         /* press Beat FX OFF */
    double r_off = rs_block(0.0f, &ex, &pk);
    MCHECK(r_off > -45, "S9 Beat FX OFF: the wash does not cut -- the hall rings out");
    MCHECK(RLOG("Beat FX off -> revolo ringing out") || RLOG("ringing out"), "S9b logged as ringing out (hall not cleared)");
    double r_tail = rs_run(1500, &ex, NULL);                        /* let the hall fade */
    rs_run(30, &ex, NULL);
    MCHECK(r_tail < -120 && ex, "S10 ... then fades out completely; then bit-exact again");
    MCHECK(system("grep -q RISER_RESET /dev/shm/rrmods/rrmods.log") != 0, "S10b no hall-clear on a button-off (only ring-out)");
    BFX(1); usleep(400000);
    r = rs_run(200, &ex, NULL);
    MCHECK(!ex && r > -24, "S11 Beat FX ON again: the wash is back");

    /* ---- mic on, and leaving the master, both clear (safety) ---- */
    rs_mic = 1; usleep(400000);
    rs_run(40, &ex, NULL);
    MCHECK(ex && RLOG("mic 1 (on)"), "S12 MIC on: riser off, blocks bit-exact");
    rs_mic = 0; usleep(400000);
    rs_run(40, &ex, NULL);
    MCHECK(ex && RLOG("waiting for the volume knob fully down"), "S13 MIC OFF again with the knob up: pickup, no surprise noise");
    RVOL(0.0f); RVOL(1.0f); rs_run(100, NULL, NULL);               /* re-arm and play */
    rs_sel = 0; usleep(400000);                                     /* Beat FX switch to a deck: must clear */
    rs_run(40, &ex, NULL);
    MCHECK(ex && RLOG("RISER_RESET hall cleared"), "S14 Beat FX off the master: hall cleared at once, nothing on the deck");

    { int c = g_mic_calls; uint32_t bad = 0x7fc00000u;              /* NaN into a knob */
      ((micf)(uintptr_t)W32(vol_slot))(0, bad); usleep(400000);
      MCHECK(g_mic_calls == c + 1 && RLOG("RISER_ODD 1 knob values outside 0..1 ignored"), "S15 an odd knob value: stock ran, ignored, logged"); }
    MCHECK(RLOG("CORE_READY"), "M4 core ready");
    system("grep -E 'RISER' /dev/shm/rrmods/rrmods.log | head -30");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
