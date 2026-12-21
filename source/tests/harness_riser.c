/* harness_riser.c -- XDJ-RR Mods bench: harness modes `riser` and `riser_refused`
 * (src/mods/riser: the MIC LEVEL knob as a noise wash with its own hall, into the master).
 * Included by harness.c just before main().
 *
 * The stock pieces are stubs: the mic status (getInputChValidStatus, rs_mic: 0 = OFF), the Beat
 * FX select (getBeatEffectSelectChannel, rs_sel) with its stock guard words, the Beat FX
 * execute slots (as in the beatx mode) and operateBeatEffect (s_operate: music * G + the
 * effect's buffer; here the effect writes nothing and G = 1, Beat FX OFF). The MIC LEVEL
 * handler is the main bench's s_mic in slot 0x477960.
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
 * out minus what went in, and whether the block came out bit-exact */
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

static int riser_mode(const char *mode)
{
    typedef int (*micf)(void *, uint32_t);
    #define RLOG(t) (system("grep -q '" t "' /dev/shm/rrmods/rrmods.log") == 0)
    #define RKNOB(v) do { float f_ = (v); uint32_t u_; memcpy(&u_, &f_, 4); ((micf)(uintptr_t)W32(0x477960))(0, u_); } while (0)
    /* the MIC LEVEL via the MicChannel TRIM field (+192), the way the pot's ADC drives it -- with
     * no onEv_Trim event, as on the unit. vec[2] is the MicChannel (CV[2] = MICCH_VPTR). */
    #define RCHAN(v) do { float f_ = (v); void *me_ = *(void **)(uintptr_t)0x10d6500; void **vec_ = *(void ***)me_; *(volatile float *)((char *)vec_[2] + 192) = f_; } while (0)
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
    { float g = 1.f; memcpy(&rs_mgr[136/4], &g, 4); memcpy(&rs_mgr[128/4], &g, 4); ((uint8_t *)rs_mgr)[156] = 1; }   /* Beat FX OFF: G = 1 */
    g_fx_nowrite = 1; memset(g_mbuf, 0, sizeof g_mbuf);              /* the effect adds nothing */
    int ex; double pk, r;

    if (!strcmp(mode, "riser_refused")) {
        W32(0x477960) = 0x2c5050u;                                   /* MIC LEVEL slot not stock */
        SETCFG("rrfx = on\nfxeq = on\nriser = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(400000);
        MCHECK(W32(0x477960) == 0x2c5050u && RLOG("RISER_REFUSED MIC LEVEL slot not stock") && RLOG("MODULE riser REFUSED"),
               "Q1 MIC LEVEL slot not stock: left alone, riser refused");
        rs_run(20, &ex, NULL);
        MCHECK(ex, "Q2 the master blocks stay bit-exact");
        MCHECK(W32(0x477964) != 0x2c4e6c && RLOG("MODULE fxeq ON"), "Q3 FX EQ still installed on the mic EQ knobs");
        MCHECK(RLOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }

    rs_mic = 0; rs_sel = 5;                                          /* MIC OFF, Beat FX on the master */
    SETCFG("rrfx = on\nfxeq = on\nriser = on\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(500000);
    MCHECK(W32(0x477960) != 0x2c504c && RLOG("RISER_READY") && RLOG("MODULE riser ON") && RLOG("MODULE fxeq ON"),
           "S1 MIC LEVEL slot hooked, riser on, FX EQ on beside it");
    rs_run(20, &ex, NULL);
    MCHECK(ex, "S2 loaded, knob never moved: master blocks bit-exact");
    int mc = g_mic_calls; RKNOB(0.7f);
    rs_run(20, &ex, NULL);
    MCHECK(ex && g_mic_calls == mc + 1, "S3 knob moved to 0.7 before ever being at zero: nothing (pickup), stock handler ran");
    RKNOB(0.0f);
    rs_run(20, &ex, NULL);
    MCHECK(ex, "S4 knob at zero: picked up, still bit-exact (riser idle)");
    RKNOB(1.0f);
    r = rs_run(400, &ex, &pk);
    printf("INFO riser full on the master: RMS %.1f dBFS, peak %.1f dBFS\n", r, 20 * log10(pk));
    MCHECK(!ex && r > -24 && r < -9, "S5 knob full: a wash in the master (RMS -24..-9 dBFS)");
    MCHECK(20 * log10(pk) <= -5.99, "S6 its peak within the -6 dBFS ceiling");
    RKNOB(0.0f);
    r = rs_run(8, NULL, NULL);
    MCHECK(r > -60, "S7 knob back to zero: the hall still rings 93 ms later");
    double r2 = rs_run(900, &ex, NULL);                  /* the full hall: idle after about 8 s */
    rs_run(30, &ex, NULL);
    MCHECK(r2 < -120 && ex, "S8 ... and fades out completely; then bit-exact again");
    RKNOB(1.0f); rs_run(100, NULL, NULL);
    rs_sel = 0; usleep(400000);                                      /* Beat FX switch to a deck */
    rs_run(40, &ex, NULL);
    MCHECK(ex && RLOG("not the master"), "S9 Beat FX switched to a deck channel: the riser stops at once, nothing lands on the deck");
    rs_sel = 5; usleep(400000);
    r = rs_run(200, &ex, NULL);
    MCHECK(!ex && r > -24, "S10 back on the master with the knob still up: the wash again (from a clean hall)");
    MCHECK(RLOG("RISER_RESET hall cleared (1 so far)"), "S10b the hall was cleared once on the way");
    rs_mic = 1; usleep(400000);                                      /* MIC ON */
    rs_run(40, &ex, NULL);
    MCHECK(ex && RLOG("mic 1 (on)"), "S11 MIC on: riser off, blocks bit-exact");
    rs_mic = 0; usleep(400000);                                      /* MIC OFF again, knob still at full */
    rs_run(40, &ex, NULL);
    MCHECK(ex && RLOG("waiting for MIC LEVEL at zero"), "S12 MIC OFF again with the knob up: pickup, no surprise noise");
    RKNOB(0.0f); RKNOB(0.4f);
    r = rs_run(200, &ex, NULL);
    MCHECK(!ex && r < -15, "S13 picked up again, knob 0.4: a quieter wash");
    { int c = g_mic_calls; uint32_t bad = 0x7fc00000u;                /* NaN */
      ((micf)(uintptr_t)W32(0x477960))(0, bad); usleep(400000);
      MCHECK(g_mic_calls == c + 1 && RLOG("RISER_ODD 1 MIC LEVEL values outside 0..1 ignored"), "S14 an odd knob value: stock ran, ignored, logged"); }
    for (int i = 0; i < 200; i++) { RKNOB(0.003f * i); usleep(3000); }
    usleep(1300000);
    MCHECK(system("test $(grep -c RISER_KNOB /dev/shm/rrmods/rrmods.log) -le 8") == 0, "S15 200 knob events: rate-limited knob lines");
    /* S16 the device path: the MIC LEVEL read from the MicChannel TRIM field alone, with NO
     * onEv_Trim event (on the unit the pot updates +192 but onEv_Trim never fires for it). */
    rs_mic = 1; usleep(400000);                                     /* MIC ON: disarm */
    rs_mic = 0; usleep(400000);                                     /* MIC OFF: must re-arm from zero */
    RCHAN(0.7f); usleep(400000);                                    /* pot up (a move, not zero): not armed yet */
    RCHAN(0.0f); usleep(400000);                                    /* pot to zero: the pickup arms, no onEv_Trim */
    RCHAN(0.85f); usleep(400000);                                   /* pot up: let the poll pick it up */
    r = rs_run(200, &ex, &pk);
    MCHECK(!ex && r > -24, "S16 MIC LEVEL via the MicChannel field alone (no onEv_Trim) drives the wash");
    RCHAN(0.0f); rs_run(10, NULL, NULL);
    MCHECK(RLOG("CORE_READY"), "M4 core ready");
    system("grep -E 'RISER' /dev/shm/rrmods/rrmods.log | head -30");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
