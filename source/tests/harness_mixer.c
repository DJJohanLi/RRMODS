/* harness_mixer.c -- XDJ-RR Mods bench: harness modes `mixer` and `mixer_refused` (d40,
 * src/mods/mixer: DJM-600 style channel EQ, Beat FX on MIC / AUX, mic peak log). Included by
 * harness.c just before main().
 *
 * The stock EQ tables are not Pioneer's here: the bench writes synthetic tables of the same
 * layout (256 x 5 floats, RBJ rows of the stock shapes, -26 dB at step 0, flat at 128, +6 dB at
 * 255), so the module's own checks and its redraw run on known data. The stock Equalizer::execute
 * is not run (its instruction words are present only as guards); what is checked is what it
 * would read: the two literal words and the tables behind them.
 *
 * Refusal modes: `mixer_refused` (EQ code and switch slot not stock), `mixer_badtab` (a stock row
 * not the expected shape: eq600_build refuses), `mixer_badword` (a table word not stock),
 * `mixer_badiso` (d41: the isolator's stock gain table not as expected); the `mixer` mode ends
 * with a table word and an isolator table pointer changed by someone else while running.
 *
 * d41 ISOLATOR: the gain table is synthetic too (0 at step 0, exactly 1.0 at 124-131, the stock
 * top word 1.9952623 at 254-255, smooth in between). Each deck channel (and AUX, which must stay
 * untouched) gets an Isolator object; volumeConvert is a stub that does what the stock one does
 * with the table pointer (+96): target[band] = table[round(v * 255)].
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif
#include "../src/mods/mixer/eq600.c"          /* the bench's own copy, to make and measure tables */

static volatile int mx_sel, mx_setsel_calls, mx_sw_calls, mx_tbeq_calls;
static volatile float mx_gain = 1.0f;
static uint32_t *mx_mi;
/* d41: like the engine (CODE, BeatEffectManager 0x6abdc / 0x6abd4), a select is a request (+4)
 * that the engine takes later; the getter reads the current value (+0). The delay on the unit is
 * *unconfirmed*: the stub takes mx_delay ms (50 by default, 1200 in one check). mx_drop = the next
 * request is lost (a real NOT TAKEN). */
static volatile int mx_req = -1, mx_drop, mx_delay = 50;
static volatile long mx_req_at;
static long mx_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
static int mx_cur(void)
{
    if (mx_req >= 0 && mx_ms() - mx_req_at >= mx_delay) { mx_sel = mx_req; mx_req = -1; }
    return mx_sel;
}
static void s_mx_setsel(void *dj, int sel) { (void)dj; mx_setsel_calls++; if (mx_drop) { mx_drop = 0; return; } mx_req = sel; mx_req_at = mx_ms(); }
static int  s_mx_getsel(void *dj) { (void)dj; return mx_cur(); }
static int  s_mx_bfxch(void *mi, int sw)            /* stock: accepts 0, 1, 5 only */
{
    mx_sw_calls++;
    if (sw != 0 && sw != 1 && sw != 5) return 0;
    ((uint32_t *)mi)[64 / 4] = (uint32_t)sw; s_mx_setsel(0, sw); return 1;
}
static void s_mx_tbeq(void *self, const float *in, float *out, int n)
{
    (void)self; mx_tbeq_calls++;
    for (int i = 0; i < 2 * n; i++) out[i] = in[i] * mx_gain;
}
static uint32_t s_mx_geteq(void *dj, int ch, int band) { (void)dj; (void)ch; float v = 0.25f * (float)band + 0.25f; uint32_t u; memcpy(&u, &v, 4); return u; }
static int s_mx_getvalid(void *dj, int ch) { (void)dj; return ch == 2 ? 1 : -1; }

/* d41: Isolator objects (ch 0, ch 1, AUX) and the stub volumeConvert */
static uint32_t mx_iso[3][28];
static float mx_iso_tgt[3][3];
static volatile int mx_vc_calls[3];
static void s_mx_volconv(void *self, int band, float v)
{
    uint32_t *o = self;
    int k = o == mx_iso[0] ? 0 : o == mx_iso[1] ? 1 : 2;
    const float *t = (const float *)(uintptr_t)o[96 / 4];
    if (band < 0 || band > 2) return;
    mx_vc_calls[k]++;
    mx_iso_tgt[k][band] = t[(int)(0.5f + v * 255.0f)];
}
static void mx_iso_vol(int k, float hi, float mid, float low)   /* a knob move, as stock does it */
{
    float v[3] = { hi, mid, low };
    for (int b = 0; b < 3; b++) { memcpy(&mx_iso[k][(16 + 4 * b) / 4], &v[b], 4); s_mx_volconv(mx_iso[k], b, v[b]); }
}
static void mx_iso_setup(uint32_t (*ic)[64], int bad)
{
    map_page(0x3cf000);
    float *g = (float *)(uintptr_t)0x3cf7a0;
    for (int i = 0; i < 256; i++) {
        double db = i == 0 ? -200 : i < 124 ? -60.0 * (124 - i) / 123.0 : i <= 131 ? 0 : 6.0 * (i - 131) / 123.0;
        g[i] = i == 0 ? 0.0f : (float)pow(10.0, db / 20.0);
    }
    for (int i = 124; i <= 131; i++) g[i] = 1.0f;
    W32(0x3cf7a0 + 4 * 254) = 0x3fff64c1u; W32(0x3cf7a0 + 4 * 255) = 0x3fff64c1u;
    if (bad) g[127] = 0.999f;                          /* a unity step not exactly 1.0 */
    W32(0x3cf79c) = 0x9b3b0u;                          /* vtable +0x2c = volumeConvert */
    stub(0x9b3b0, s_mx_volconv); W32(0x9b3bc) = 0xe590c060u; W32(0x9baa8) = 0xe5903060u;
    int ch[3] = { 0, 1, 3 };                           /* ch 0, ch 1, AUX (engine entry 3) */
    for (int k = 0; k < 3; k++) {
        memset(mx_iso[k], 0, sizeof mx_iso[k]);
        mx_iso[k][0] = 0x3cf770u; mx_iso[k][96 / 4] = 0x3cf7a0u;
        ic[ch[k]][172 / 4] = (uint32_t)(uintptr_t)mx_iso[k];
        ic[ch[k]][168 / 4] = (uint32_t)(uintptr_t)mx_iso[k];   /* boot default: the isolator is active */
    }
    static uint32_t eqobj[4] = { 0x3ceec8u + 8 };
    ic[1][168 / 4] = (uint32_t)(uintptr_t)eqobj;       /* ch 1 on EQ CURVE = EQ */
    mx_iso_vol(0, 1.0f, 0.5f, 0.0f);                   /* ch 0: HI full right, MID centre, LOW kill */
    mx_iso_vol(1, 1.0f, 1.0f, 1.0f);
}

static const uint32_t MX_TAB[3] = { 0x3caac0, 0x3cbec0, 0x3cd2c0 };
static void mx_stock_tables(void)
{
    for (uint32_t pg = 0x3cb000; pg <= 0x3ce000; pg += 0x1000) map_page(pg);   /* 0x3ca000: mapped by main (other vtables) */
    for (int b = 0; b < 3; b++) {
        float *t = (float *)(uintptr_t)MX_TAB[b];
        for (int r = 0; r < 256; r++) {
            double db = r < 128 ? -26.0 * (128 - r) / 128.0 : 6.0 * (r - 128) / 127.0;
            eq600_row(b, db, t + 5 * r);
        }
    }
    map_page(0x9a000);
    W32(0x9a480) = 0xe59fc514u; W32(0x9a494) = 0xe28ccb05u; W32(0x9a49c) = 0xe59fc4fcu;
    W32(0x9a964) = 0xe59fc030u; W32(0x9a978) = 0xe28ccb05u; W32(0x9a984) = 0xe59fc014u;
    W32(0x9a99c) = 0x3cbec0u; W32(0x9a9a0) = 0x3caac0u;
    W32(0x3ceed0) = 0x9a458u;
}
static void mx_engine(void)
{
    map_page(0x9b000); map_page(0x4d000);
    stub(0x4a5e8, s_mx_setsel); W32(0x4a5e8 + 8) = 0xe59f4090u; W32(0x4a5e8 + 12) = 0xe5940000u;
    stub(0x4a698, s_mx_getsel); W32(0x4a698 + 8) = 0xe5940000u; W32(0x4a698 + 12) = 0xe3500000u;
    stub(0x2bf57c, s_mx_bfxch); W32(0x4777f8 + 48) = 0x2bf57cu;
    stub(0x9be20, s_mx_tbeq);   W32(0x3d24b8) = 0x9be20u;
    stub(0x4a1b8, s_mx_geteq);  stub(0x4d144, s_mx_getvalid);
}

static int mixer_mode(const char *mode, uint32_t *mi, uint32_t (*ic)[64])
{
    mx_mi = mi;
    mx_stock_tables();
    mx_engine();
    mx_iso_setup(ic, !strcmp(mode, "mixer_badiso"));
    #define MLOG(t) (system("grep -q '" t "' /dev/shm/rrmods/rrmods.log") == 0)
    if (!strcmp(mode, "mixer_refused")) {
        W32(0x9a494) = 0xe28ccb06u;                   /* LOW is no longer MID + 0x1400 */
        W32(0x4777f8 + 48) = 0x2bf580u;               /* switch slot not stock */
        SETCFG("rrfx = on\nmixer = on\neqcurve = djm600\nmic_peaks = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(500000);
        MCHECK(W32(0x9a99c) == 0x3cbec0u && W32(0x9a9a0) == 0x3caac0u && MLOG("MIX_EQ_REFUSED Equalizer::execute not as expected"),
               "R1 EQ code not as expected: both table words stock, refused and logged");
        MCHECK(W32(0x4777f8 + 48) == 0x2bf580u && MLOG("MIX_FX_REFUSED switch handler not stock"),
               "R2 switch slot not stock: left alone, Beat FX channel refused");
        MCHECK(W32(0x3d24b8) != 0x9be20u && MLOG("MIX_PEAK_READY") && MLOG("MIX_READY EQ refused, ISOLATOR DJM600, Beat FX channel refused, mic peak log on"),
               "R3 the mic peak log and the isolator still install on their own (parts independent)");
        MCHECK(MLOG("MODULE rrfx ON") && MLOG("CORE_READY"), "R4 other modules carry on");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    if (!strcmp(mode, "mixer_badiso")) {                /* d41 */
        SETCFG("rrfx = on\nmixer = on\neqcurve = djm600\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(600000);
        MCHECK(mx_iso[0][96 / 4] == 0x3cf7a0u && mx_iso[1][96 / 4] == 0x3cf7a0u && mx_iso[2][96 / 4] == 0x3cf7a0u &&
               MLOG("MIX_ISO_REFUSED gain table: stock step 127 is 0.999, not 1.0"),
               "I-B1 a stock gain step not as expected: ISOLATOR refused, every table pointer stock");
        MCHECK(W32(0x9a9a0) != 0x3caac0u && MLOG("MIX_READY EQ DJM600, ISOLATOR refused, Beat FX channel ready, mic peak log off"),
               "I-B2 the EQ curve still goes to DJM600 on its own");
        MCHECK(MLOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    if (!strcmp(mode, "mixer_badtab") || !strcmp(mode, "mixer_badword")) {
        int tab = !strcmp(mode, "mixer_badtab");
        if (tab) eq600_row(EQ600_HI, 6.0, (float *)(uintptr_t)(0x3cbec0 + 255 * 20));   /* MID row 255: a shelf, not the bell */
        else W32(0x9a9a0) = 0x3caac4u;                                                    /* HI table word not stock */
        SETCFG("rrfx = on\nmixer = on\neqcurve = djm600\nmic_peaks = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(500000);
        if (tab) MCHECK(W32(0x9a99c) == 0x3cbec0u && W32(0x9a9a0) == 0x3caac0u && MLOG("MIX_EQ_REFUSED MID table: stock row 255"),
                        "B1 a stock row not the expected shape: EQ refused, both words stock");
        else MCHECK(W32(0x9a99c) == 0x3cbec0u && W32(0x9a9a0) == 0x3caac4u && MLOG("MIX_EQ_REFUSED table words 0x3caac4 / 0x3cbec0 not stock"),
                    "B1 a table word not stock: EQ refused, both words left as they were");
        MCHECK(MLOG("MIX_FX_READY") && MLOG("MIX_PEAK_READY") && MLOG("MIX_READY EQ refused, ISOLATOR DJM600, Beat FX channel ready, mic peak log on"),
               "B2 the isolator, the Beat FX channel and the peak log still install");
        MCHECK(MLOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    /* keep the synthetic stock tables to compare against */
    static float st[3][1280];
    for (int b = 0; b < 3; b++) memcpy(st[b], (void *)(uintptr_t)MX_TAB[b], sizeof st[b]);
    mi[64 / 4] = 1; mx_sel = 1;                       /* the switch on position 1 */
    SETCFG("rrfx = on\nmixer = on\neqcurve = djm600\nmic_peaks = on\nmenu_dump = /dev/shm/rrmods/menu.raw\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(500000);
    uint32_t hi = W32(0x9a9a0), ml = W32(0x9a99c);
    MCHECK(MLOG("MIX_EQ_READY") && MLOG("MIX_FX_READY") && MLOG("MIX_PEAK_READY") && MLOG("MIX_READY EQ DJM600, ISOLATOR DJM600, Beat FX channel ready, mic peak log on"),
           "X1 all three parts ready; eqcurve = djm600 applied at load");
    MCHECK(hi != 0x3caac0u && ml != 0x3cbec0u && W32(0x9a480) == 0xe59fc514u && W32(0x9a494) == 0xe28ccb05u,
           "X2 both table words point at our tables; every instruction word unchanged");
    const float *nt[3] = { (const float *)(uintptr_t)hi, (const float *)(uintptr_t)ml, (const float *)(uintptr_t)(ml + 0x1400) };
    int exact = 1, flat = 1, mono = 1, stable = 1, fin = 1;
    double top[3], spec[3];
    static const double FREF[3] = { 20000, 1000, 20 }, FSPEC[3] = { 13000, 1000, 70 };
    for (int b = 0; b < 3; b++) {
        if (memcmp(nt[b], st[b], 131 * 5 * sizeof(float))) exact = 0;
        for (int k = 0; k < 5; k++) if (fabs(eq600_gain_db(nt[b] + 128 * 5, CHECK_F[k])) > 1e-4) flat = 0;
        double last = -1;
        for (int r = 131; r < 256; r++) {
            double g = eq600_gain_db(nt[b] + 5 * r, FREF[b]);
            if (g < last - 0.01) mono = 0;
            last = g;
            if (!(eq600_pole(nt[b] + 5 * r) < 0.9999)) stable = 0;
            for (int k = 0; k < 5; k++) if (!(nt[b][5 * r + k] == nt[b][5 * r + k])) fin = 0;
        }
        top[b] = eq600_gain_db(nt[b] + 255 * 5, FREF[b]);
        spec[b] = eq600_gain_db(nt[b] + 255 * 5, FSPEC[b]);
    }
    MCHECK(exact, "X3 rows 0-130 (cut side and centre) bit-exact the stock tables, all three bands");
    MCHECK(flat, "X4 row 128 (knob centre) flat within 0.0001 dB");
    MCHECK(fabs(top[0] - 12.0) < 0.05 && fabs(top[1] - 12.0) < 0.05 && fabs(top[2] - 12.0) < 0.05,
           "X5 full right: +12.0 dB at the reference (HI 20 kHz, MID 1 kHz, LOW 20 Hz)");
    printf("     spec points full right: HI 13 kHz %+.2f, MID 1 kHz %+.2f, LOW 70 Hz %+.2f dB\n", spec[0], spec[1], spec[2]);
    MCHECK(spec[0] > 11.0 && spec[1] > 11.9 && spec[2] > 11.0, "X6 DJM-600 spec points: HI 13 kHz, MID 1 kHz, LOW 70 Hz above +11 dB");
    MCHECK(mono && stable && fin, "X7 boost rows: gain non-decreasing, every pole inside the unit circle, all finite");
    /* d41 ISOLATOR */
    usleep(300000);                                    /* the poll thread re-reads the knobs */
    {
        const float *ot = (const float *)(uintptr_t)mx_iso[0][96 / 4], *stk = (const float *)(uintptr_t)0x3cf7a0;
        MCHECK(MLOG("MIX_ISO_READY 2 deck isolators") && mx_iso[0][96 / 4] != 0x3cf7a0u && mx_iso[1][96 / 4] == mx_iso[0][96 / 4] &&
               mx_iso[2][96 / 4] == 0x3cf7a0u, "I1 both deck isolators point at our gain table; AUX's isolator untouched");
        int ex = !memcmp(ot, stk, 132 * sizeof(float)), mo = 1, sq = 1;
        for (int i = 1; i < 256; i++) if (ot[i] < ot[i - 1]) mo = 0;
        for (int i = 132; i < 256; i++) if (ot[i] != stk[i] * stk[i]) sq = 0;
        double top = 20 * log10(ot[255]);
        printf("     isolator full right %+.2f dB (stock %+.2f)\n", top, 20 * log10(stk[255]));
        MCHECK(ex && mo && sq && fabs(top - 12.0) < 0.1,
               "I2 gain table: steps 0-131 bit-exact (kill, centre), above = stock gain squared, rising, top +12.0 dB");
        MCHECK(MLOG("MIX_ISO_KNOBS 1 of 2 deck isolators re-read the knobs") && mx_vc_calls[0] == 6 && mx_vc_calls[1] == 3 && mx_vc_calls[2] == 0 &&
               fabs(mx_iso_tgt[0][0] - ot[255]) < 1e-6 && mx_iso_tgt[0][1] == 1.0f && mx_iso_tgt[0][2] == 0.0f &&
               fabs(mx_iso_tgt[1][0] - stk[255]) < 1e-6,
               "I3 after load: ch 0 (ISOLATOR) re-read its knobs at once: HI full right +12 dB, centre 1.0, kill 0; ch 1 (EQ) not called");
        mx_iso[1][0] = 0x3cf770u; ic[1][168 / 4] = (uint32_t)(uintptr_t)mx_iso[1];   /* ch 1: UTILITY EQ CURVE -> ISOLATOR */
        mx_iso_vol(1, 1.0f, 1.0f, 1.0f);              /* changeEqualizerMode re-runs volumeConvert */
        MCHECK(fabs(mx_iso_tgt[1][0] - ot[255]) < 1e-6, "I4 restates I1 for ch 1 (the re-read on a UTILITY switch itself is CODE 0x785d8-0x78618; hardware check [2])");
    }
    /* MODS menu > Mixer: shown items here: Beat FX mod, Beat FX, Beat FX extra, Color FX, Color FX bank,
     * Waveform, Keys, Mixer (7 down) */
    mk_key(0x4103, 1, 0, 0); mk_key(0x4207, 0, 0, 0); mk_key(0x4207, 0, 1, 0); mk_key(0x4207, 0, 3, 0); mk_key(0x4103, 1, 2, 0);
    usleep(200000);
    mk_turn(-20); for (int i = 0; i < 7; i++) mk_turn(1);
    mk_push(); usleep(100000);                         /* Mixer page */
    mk_push(); usleep(150000);                         /* Channel EQ: DJM600 -> STOCK */
    MCHECK(W32(0x9a9a0) == 0x3caac0u && W32(0x9a99c) == 0x3cbec0u && MLOG("MENU_SET Channel EQ -> STOCK rc=0") && MLOG("MIX_EQ STOCK"),
           "X8 menu > Mixer > Channel EQ: STOCK puts both stock words back");
    usleep(300000);
    MCHECK(mx_iso[0][96 / 4] == 0x3cf7a0u && mx_iso[1][96 / 4] == 0x3cf7a0u && MLOG("MIX_ISO STOCK (2 deck isolators") &&
           MLOG("MIX_ISO_KNOBS 2 of 2 deck isolators re-read the knobs") &&
           fabs(mx_iso_tgt[0][0] - 1.9952623f) < 1e-6 && fabs(mx_iso_tgt[1][2] - 1.9952623f) < 1e-6,
           "I5 STOCK: both isolators back on the stock table, full right back to +6 dB at once");
    mk_push(); usleep(150000);                         /* STOCK -> DJM600 */
    MCHECK(W32(0x9a9a0) == hi && W32(0x9a99c) == ml && MLOG("MENU_SET Channel EQ -> DJM600 rc=0"),
           "X9 and DJM600 again: the same tables");
    usleep(300000);
    MCHECK(mx_iso[0][96 / 4] != 0x3cf7a0u && mx_iso_tgt[1][1] > 3.9f, "I6 and the isolators on +12 dB again");
    mk_turn(1); int c0 = mx_setsel_calls;
    mk_push(); usleep(150000);                         /* Beat FX channel: SWITCH -> MIC */
    MCHECK(mx_cur() == 2 && mx_setsel_calls == c0 + 1 && MLOG("MIX_FX menu: Beat FX select asked 2 (was 1)") &&
           MLOG("MENU_SET Beat FX channel -> MIC rc=0"),
           "X10 menu > Beat FX channel: MIC = engine select 2, on the message thread, rc 0");
    mk_push(); usleep(150000);                         /* MIC -> AUX */
    MCHECK(mx_cur() == 6 && MLOG("MENU_SET Beat FX channel -> AUX rc=0"), "X11 then AUX = select 6");
    mk_push(); usleep(150000);                         /* AUX -> SWITCH */
    MCHECK(mx_cur() == 1 && MLOG("MENU_SET Beat FX channel -> SWITCH rc=0"), "X12 then SWITCH = the switch's own value back (1)");
    usleep(400000);
    MCHECK(MLOG("MIX_FX_CHECK Beat FX select 1 taken within") && system("grep -q 'NOT TAKEN' /dev/shm/rrmods/rrmods.log") != 0 &&
           system("grep -q 'rc=-1' /dev/shm/rrmods/rrmods.log") != 0,
           "X12b d41: the engine takes the select later (stub 50 ms): no false NOT TAKEN, no rc -1; one check line");
    /* d41: three pushes 20 ms apart (inside the stub's lag and before the first 250 ms look): the menu
     * steps from the asked value, so SWITCH -> MIC -> AUX -> SWITCH, not MIC -> MIC -> MIC */
    mk_push(); usleep(20000); mk_push(); usleep(20000); mk_push(); usleep(150000);
    MCHECK(system("test $(grep -c 'MENU_SET Beat FX channel -> MIC rc=0' /dev/shm/rrmods/rrmods.log) -eq 2") == 0 &&
           system("test $(grep -c 'MENU_SET Beat FX channel -> AUX rc=0' /dev/shm/rrmods/rrmods.log) -eq 2") == 0 &&
           system("test $(grep -c 'MENU_SET Beat FX channel -> SWITCH rc=0' /dev/shm/rrmods/rrmods.log) -eq 2") == 0 && mx_cur() == 1,
           "X12c quick pushes step from the asked value (MIC, AUX, SWITCH), engine ends on the switch (1)");
    usleep(400000);
    usleep(400000);
    mx_delay = 1200; mk_push(); usleep(1900000); mx_delay = 50;   /* SWITCH -> MIC, the engine takes it after 1.2 s */
    MCHECK(mx_cur() == 2 && MLOG("MIX_FX_CHECK Beat FX select 2 taken within 1") &&
           system("grep -q 'NOT TAKEN' /dev/shm/rrmods/rrmods.log") != 0,
           "X12c2 an engine slower than the first look (1.2 s): no NOT TAKEN, one line once taken");
    mk_push(); usleep(30000); mk_push(); usleep(700000);  /* MIC -> AUX -> SWITCH */
    mx_drop = 1; mk_push(); usleep(3700000);           /* SWITCH -> MIC, but the engine loses the request;
                                                          NOT TAKEN after 3 s, the menu re-reads every 250 ms */
    MCHECK(mx_cur() == 1 && MLOG("MIX_FX_CHECK Beat FX select now 1 (asked 2) NOT TAKEN after"),
           "X12d a request the engine really loses: NOT TAKEN after 3 s");
    mk_push(); usleep(30000); mk_push(); usleep(30000); mk_push(); usleep(500000);   /* SWITCH -> MIC -> AUX -> SWITCH */
    MCHECK(mx_cur() == 1, "X12e after a lost request the menu steps from the engine again: MIC, AUX, SWITCH (1)");
    mk_key(0x4207, 0, 0, 0); mk_key(0x4207, 0, 2, 0); usleep(100000);   /* BACK: main menu */
    mk_key(0x4207, 0, 0, 0); mk_key(0x4207, 0, 2, 0); usleep(150000);   /* BACK: closed */
    /* the panel switch */
    typedef int (*swf)(void *, int);
    swf sw = (swf)(uintptr_t)W32(0x4777f8 + 48);
    int s0 = mx_sw_calls;
    sw(mi, 0); usleep(60000);
    MCHECK(mx_sw_calls == s0 + 1 && mx_cur() == 0 && mi[64 / 4] == 0, "X13 switch to 0 without SHIFT: stock only (select 0)");
    mk_key(0x4103, 2, 0, 0);                           /* SHIFT (deck 2) down */
    sw(mi, 0); usleep(60000);
    MCHECK(mx_sw_calls == s0 + 2 && mx_cur() == 2 && mi[64 / 4] == 0 && MLOG("MIX_FX SHIFT + switch 0: Beat FX select asked 2 (was 0)"),
           "X14 SHIFT + switch to 0: stock ran first, then MIC (select 2)");
    sw(mi, 1); usleep(60000);
    MCHECK(mx_cur() == 6 && mi[64 / 4] == 1, "X15 SHIFT + switch to 1: AUX (select 6)");
    sw(mi, 5); usleep(60000);
    MCHECK(mx_cur() == 5, "X16 SHIFT + switch to 5 (MASTER): stock only");
    mk_key(0x4103, 2, 2, 0);                           /* SHIFT up */
    sw(mi, 1); usleep(60000);
    MCHECK(mx_cur() == 1 && MLOG("MIX_FX switch 1: stock (Beat FX select was 5)"), "X17 SHIFT released: the switch is stock again");
    usleep(600000);
    { FILE *f = popen("grep -c MIX_FX /dev/shm/rrmods/rrmods.log", "r"); int a = 0, b = 0; if (f) { if (fscanf(f, "%d", &a) != 1) a = -1; pclose(f); }
      for (int k = 0; k < 5; k++) sw(mi, 1);           /* the stock handler called again with the same value */
      usleep(700000);
      f = popen("grep -c MIX_FX /dev/shm/rrmods/rrmods.log", "r"); if (f) { if (fscanf(f, "%d", &b) != 1) b = -2; pclose(f); }
      MCHECK(a > 0 && b == a && mx_cur() == 1, "X17b the same switch value 5 times: no new MIX_FX line, no new check"); }
    { static uint32_t other[32]; other[0] = 0x123458; int s1 = mx_sw_calls; sw(other, 0); usleep(400000);
      MCHECK(mx_sw_calls == s1 + 1 && mx_cur() == 0 && MLOG("MIX_FX_ODD 1 switch events"), "X18 odd object: stock ran, nothing of ours, logged"); }
    /* mic peaks: the wrapped mic EQ */
    typedef void (*xf)(void *, const float *, float *, int);
    xf ex = (xf)(uintptr_t)W32(0x3d24b8);
    static uint32_t tb[16]; tb[0] = 0x3d24b0;
    static float in[2 * 512], out[2 * 512];
    for (int i = 0; i < 512; i++) { in[2 * i] = in[2 * i + 1] = 0.5f * (float)sin(i * 0.05); }
    mx_gain = 2.5f;                                    /* +8 dB: overs on the output only */
    int tc = mx_tbeq_calls;
    for (int k = 0; k < 20; k++) ex(tb, in, out, 512);
    MCHECK(mx_tbeq_calls == tc + 20 && fabsf(out[100] - 2.5f * in[100]) < 1e-6f, "X19 mic EQ wrapper: stock runs, output untouched");
    usleep(2600000);
    MCHECK(MLOG("MIC_PEAK in -6.0 dBFS out 1.9 dBFS, over in 0 out 8240 (20 blocks)") && MLOG("mic EQ bands 0/1/2 0.250 0.500 0.750; mic 1"),
           "X20 peak line: input -6.0 dBFS, output +1.9 dBFS (x 2.5), overs counted on the output, knobs and mic status");
    usleep(2300000);
    MCHECK(MLOG("MIC_PEAK_RUN 2 s: max in -6.0 dBFS out 1.9 dBFS, over in 0 out 8240") &&
           system("test $(grep -c 'MIC_PEAK in' /dev/shm/rrmods/rrmods.log) -eq 1") == 0,
           "X21 no blocks since: quiet, one run summary, no repeated peak line");
    { int t2 = mx_tbeq_calls; ex((void *)0, in, out, 512); usleep(2300000);
      MCHECK(mx_tbeq_calls == t2 + 1 && MLOG("MIC_PEAK_ODD 1 calls"), "X22 odd object: passed to stock, logged"); }
    /* a table word changed by someone else while running: the menu toggle leaves both alone */
    mprotect((void *)0x9a000, 4096, PROT_READ | PROT_WRITE | PROT_EXEC);   /* the swap left the page read-only, as on the unit */
    W32(0x9a9a0) = 0x500000u;
    mk_key(0x4103, 1, 0, 0); mk_key(0x4207, 0, 0, 0); mk_key(0x4207, 0, 1, 0); mk_key(0x4207, 0, 3, 0); mk_key(0x4103, 1, 2, 0);
    usleep(200000);
    mk_turn(-20); for (int i = 0; i < 7; i++) mk_turn(1);
    mk_push(); usleep(100000); mk_push(); usleep(150000);
    MCHECK(W32(0x9a9a0) == 0x500000u && W32(0x9a99c) == ml && MLOG("MIX_EQ_REFUSED table words changed by someone else (0x500000 /") &&
           MLOG("MENU_SET Channel EQ -> STOCK rc=-1"), "X23 a word changed by someone else: refused, both words left alone, menu rc -1");
    MCHECK(mx_iso[0][96 / 4] == 0x3cf7a0u, "X23b the isolators still switch (their own check)");
    mk_push(); usleep(400000);                         /* STOCK -> DJM600 (the isolators only: the EQ part refused in X23) */
    MCHECK(mx_iso[0][96 / 4] != 0x3cf7a0u && mx_iso[1][96 / 4] == mx_iso[0][96 / 4], "X23c the isolators on +12 dB again");
    mx_iso[1][96 / 4] = 0x600000u;                     /* an isolator table pointer changed by someone else */
    /* below: "-eq 2" = I3's load-time line plus this one; any other "1 of 2" line above breaks it */
    int kc = mx_vc_calls[1];
    mk_push(); usleep(400000);                         /* DJM600 -> STOCK */
    MCHECK(mx_iso[0][96 / 4] == 0x3cf7a0u && mx_iso[1][96 / 4] == 0x600000u &&
           MLOG("MIX_ISO_REFUSED deck isolator 1 changed by someone else (vptr 0x3cf770, table 0x600000)") &&
           MLOG("MIX_ISO deck isolator 0 back on the stock table") &&
           system("test $(grep -c 'MIX_ISO_KNOBS 1 of 2' /dev/shm/rrmods/rrmods.log) -eq 2") == 0 &&
           fabs(mx_iso_tgt[0][0] - 1.9952623f) < 1e-6 && mx_vc_calls[1] == kc,
           "I7 a pointer changed by someone else: refused, ours back to stock (knobs re-read), the other left alone and not called");
    mk_key(0x4207, 0, 0, 0); mk_key(0x4207, 0, 2, 0); usleep(100000); mk_key(0x4207, 0, 0, 0); mk_key(0x4207, 0, 2, 0); usleep(150000);
    MCHECK(MLOG("CORE_READY") && MLOG("MODULE mixer ON"), "M4 core ready, module on");
    system("grep -E 'MIX|MIC_PEAK|MENU_SET' /dev/shm/rrmods/rrmods.log | grep -v MIC_PEAK_ODD");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
