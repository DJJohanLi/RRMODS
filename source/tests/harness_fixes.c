/* harness_fixes.c -- XDJ-RR Mods bench: checks for the stability fixes after v1.1.0. Included by harness.c
 * just before main(). Extra checks inside the modes `flac` (a read under way while the track is
 * unloaded, a failed seek), `wave3` (track changes against a drawing thread, the overview after a
 * track change), `rrfx_refused` (the BEAT arrows after a refusal), and the mode `stems_led_refused`
 * (stems = on with a LED slot that is not stock: nothing of it stays). `beatx`: the extra Beat FX
 * changed while Beat FX is ON. `menu`: Color FX switched off while one of ours plays.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif
#define FXLOG(pat) (system("grep -q -E -- \"" pat "\" /dev/shm/rrmods/rrmods.log") == 0)

/* ---- flac ---- */
static volatile int fx_io_fail, fx_gate, fx_inside;
static fstream *volatile fx_blocked;
static int fx_read(fstream *s, void *b, int n)
{
    if (fx_gate && (!fx_blocked || fx_blocked == s)) { fx_inside = 1; while (fx_gate == 1) usleep(1000); }
    return fx_io_fail ? 0 : fs_read(s, b, n);
}
static void *fx_rd; static float fx_buf[2 * 1024];
static void *fx_reader(void *a) { ((void (*)(void *, unsigned long, float *, unsigned long))(uintptr_t)(*(uint32_t **)fx_rd)[3])(fx_rd, (unsigned long)(uintptr_t)a, fx_buf, 1024); return NULL; }
static void *fx_unload(void *a) { (void)a; ((void (*)(void *))(uintptr_t)(*(uint32_t **)fx_rd)[1])(fx_rd); return NULL; }
/* frames of t44.flac (440 Hz, 0.5, left) at p that are neither silent nor right; *loud = frames with sound */
static int fx_wrong(const float *b, uint32_t p, int n, int *loud)
{
    int bad = 0;
    for (int i = 0; i < n; i++) {
        if (b[2 * i] == 0.f && b[2 * i + 1] == 0.f) continue;
        (*loud)++;
        if (fabs(b[2 * i] - 0.5 * sin(2 * M_PI * 440 * (double)(p + i) / 44100)) > 1.0 / 16384) bad++;
    }
    return bad;
}
static void fx_flac(void)
{
    static uint8_t rd[0x6f0], track[0x694]; static float b[2 * 1024];
    typedef void (*frf)(void *, unsigned long, float *, unsigned long);
    strcpy((char *)track, "t44.flac"); *(uint32_t *)rd = 0x3a7640;
    fs_vt[4] = (uint32_t)(uintptr_t)fx_read;
    int rc = ((int (*)(void *, const void *))(uintptr_t)0x2ec34)(rd, track);
    frf f = (frf)(uintptr_t)(*(uint32_t **)rd)[3];
    int loud = 0, bad = 0, l2 = 0, back = -1;
    f(rd, 0, b, 1024); bad += fx_wrong(b, 0, 1024, &loud);
    /* An ordinary sequential read can fail too: it must recover at the requested position. */
    fx_io_fail = 1; f(rd, 1024, b, 1024); bad += fx_wrong(b, 1024, 1024, &l2); fx_io_fail = 0;
    back = -1;
    for (int i = 1; i < 20; i++) { int l = 0; f(rd, 1024 + 1024 * i, b, 1024); bad += fx_wrong(b, 1024 + 1024 * (uint32_t)i, 1024, &l); if (l && back < 0) back = i; l2 = l; }
    MCHECK(rc == 0 && !bad && back > 0 && back <= 5 && l2 > 1000, "X1 the stick fails during a sequential read: silence, never another part of the track; back in place");
    bad = 0;
    fx_io_fail = 1; f(rd, 88200, b, 1024); bad += fx_wrong(b, 88200, 1024, &l2); fx_io_fail = 0;
    back = -1;
    for (int i = 1; i < 20; i++) { int l = 0; f(rd, 88200 + 1024 * i, b, 1024); bad += fx_wrong(b, 88200 + 1024 * (uint32_t)i, 1024, &l); if (l && back < 0) back = i; l2 = l; }
    printf("     %d wrong frames, sound back after %d blocks of 1024\n", bad, back);
    MCHECK(rc == 0 && loud > 1000 && !bad && back > 0 && back <= 5 && l2 > 1000, "X1 the stick fails during a jump: silence, never another part of the track; back in place within about 0.1 s");
    /* unload while a read waits for the stick */
    fx_rd = rd; int d0 = g_wav_d0; pthread_t t1, t2;
    fx_inside = 0; fx_gate = 1; pthread_create(&t1, NULL, fx_reader, (void *)(uintptr_t)20000);
    for (int i = 0; i < 2000 && !fx_inside; i++) usleep(1000);
    pthread_create(&t2, NULL, fx_unload, NULL); usleep(300000);
    int early = g_wav_d0 != d0;
    fx_gate = 2; pthread_join(t1, NULL); pthread_join(t2, NULL); fx_gate = 0;
    int l = 0; bad = fx_wrong(fx_buf, 20000, 1024, &l);
    printf("     cancelled read: %d sound frames, %d wrong, destructor early %d\n", l, bad, early);
    MCHECK(fx_inside && !early && g_wav_d0 == d0 + 1 && !bad && (l == 0 || l > 1000), "X2 unload during a read: destruction waits; the block is correct or silent");
    /* No timeout can make the destruction safe: the stream belongs to the player, not our state. */
    rc = ((int (*)(void *, const void *))(uintptr_t)0x2ec34)(rd, track); f = (frf)(uintptr_t)(*(uint32_t **)rd)[3];
    d0 = g_wav_d0; fx_inside = 0; fx_gate = 1; pthread_create(&t1, NULL, fx_reader, (void *)(uintptr_t)20000);
    for (int i = 0; i < 2000 && !fx_inside; i++) usleep(1000);
    pthread_create(&t2, NULL, fx_unload, NULL); usleep(2100000);
    early = g_wav_d0 != d0; fx_gate = 2; pthread_join(t1, NULL); pthread_join(t2, NULL); fx_gate = 0;
    l = 0; bad = fx_wrong(fx_buf, 20000, 1024, &l);
    printf("     stalled read: %d sound frames, %d wrong, destructor early %d\n", l, bad, early);
    MCHECK(rc == 0 && fx_inside && !early && g_wav_d0 == d0 + 1 && !bad && (l == 0 || l > 1000), "X2 a read stuck past 2 s: the stream stays until the read ends, then the reader is destroyed; the block is correct or silent");
    /* The actual reader destructor deletes a non-null stream. With a stuck call over
     * the timeout, it must see NULL and the cleanup worker must delete the stream later. */
    rc = ((int (*)(void *, const void *))(uintptr_t)0x2ec34)(rd, track);
    d0 = g_wav_d0; int sd0 = g_fs_d0; fx_inside = 0; fx_blocked = (fstream *)(uintptr_t)W32((uintptr_t)rd + 4); fx_gate = 1;
    pthread_create(&t1, NULL, fx_reader, (void *)(uintptr_t)20000);
    for (int i = 0; i < 2000 && !fx_inside; i++) usleep(1000);
    long t0 = hms(); pthread_create(&t2, NULL, fx_unload, NULL); pthread_join(t2, NULL);
    long took = hms() - t0;
    MCHECK(rc == 0 && fx_inside && g_wav_d0 == d0 + 1 && g_fs_d0 == sd0 && !W32((uintptr_t)rd + 4) && took >= 4900 && took < 8000,
           "X2 timeout: reader destroyed, stream detached and retained while its read is blocked");
    /* The same object address is reusable before the old read returns. */
    rc = ((int (*)(void *, const void *))(uintptr_t)0x2ec34)(rd, track);
    fx_gate = 2; pthread_join(t1, NULL); fx_gate = 0; fx_blocked = NULL;
    for (int i = 0; i < 2000 && g_fs_d0 == sd0; i++) usleep(1000);
    MCHECK(rc == 0 && g_fs_d0 == sd0 + 1, "X2 deferred stream destroyed once, after its active read returns");
    f = (frf)(uintptr_t)(*(uint32_t **)rd)[3]; l = 0; f(rd, 10000, b, 1024);
    MCHECK(!fx_wrong(b, 10000, 1024, &l) && l > 1000, "X2 replacement reader still plays correctly");
    ((void (*)(void *))(uintptr_t)(*(uint32_t **)rd)[1])(rd);
    fs_vt[4] = (uint32_t)(uintptr_t)fs_read;
}

/* ---- wave3 ---- */
static void fx_anlz(const char *dir, const char *tp, int C, int low, int mid, int high)
{   /* as write_anlz, with its own three colours */
    write_anlz(dir, tp, C);
    char p[600]; snprintf(p, sizeof p, "%s/ANLZ0000.2EX", dir);
    FILE *o = fopen(p, "r+b"); fseek(o, 28 + 24, SEEK_SET);
    for (int i = 0; i < C; i++) { fputc(low, o); fputc(mid, o); fputc(high, o); }
    fclose(o);
}
static void fx_wave_files(void)                     /* before the library starts */
{
    fx_anlz("/dev/shm/rrmods/usb/PIONEER/USBANLZ/P008/00000021", "/Contents/Artist/blue.mp3", 2000, 100, 0, 0);
    fx_anlz("/dev/shm/rrmods/usb/PIONEER/USBANLZ/P008/00000022", "/Contents/Artist/white.mp3", 2000, 0, 0, 100);
}
static volatile int fx_run; static volatile unsigned fx_drawn;
static void *fx_draw(void *a)
{
    typedef __attribute__((pcs("aapcs-vfp"))) void (*wf)(int, int, int, int, float);
    (void)a;
    while (fx_run) { for (int x = 0; x < 64; x++) ((wf)(uintptr_t)0x1f4dfc)(0, x, 5 + x, 8 + x, 1.0f); fx_drawn++; usleep(500); }
    return NULL;
}
/* as harness.c's OVFILL(0): the overview fill for deck 1 into ov (pitch 320); the bottom pixel of column 10, 0 = none of ours */
static uint16_t fx_fill(uint16_t *ov, volatile uint32_t *ovwin, uint32_t *win)
{
    W32(0x18712f8) = 0; *ovwin = (uint32_t)(uintptr_t)win;
    for (int i = 0; i < 34 * 320; i++) ov[i] = 0x1234;
    ((void (*)(void))(uintptr_t)0x22514c)();
    uint16_t v = ((volatile uint16_t *)ov)[33 * 320 + 10];
    return v == 0x1234 ? 0 : v;
}
/* impl = deck 1's ReaderImpl word */
static void fx_wave(uint32_t *impl_, uint16_t *ov, volatile uint32_t *ovwin, uint32_t *win)
{
    volatile uint32_t *impl = impl_;
    static char p[2][256] = { "/dev/shm/rrmods/usb/Contents/Artist/blue.mp3", "/dev/shm/rrmods/usb/Contents/Artist/white.mp3" };
    uint32_t was = *impl; uint16_t px[2] = { 0, 0 }; int ok = 1;
    fx_run = 1; pthread_t t; pthread_create(&t, NULL, fx_draw, NULL);
    for (int i = 0; i < 12; i++) {                  /* 12 track changes, one per 0.6 s or more; frees 1.5 s later */
        *impl = (uint32_t)(uintptr_t)p[i & 1];
        uint16_t v = 0; for (int w = 0; w < 60 && !v; w++) { usleep(50000); v = fx_fill(ov, ovwin, win); }
        usleep(400000); v = fx_fill(ov, ovwin, win);
        if (i < 2) px[i] = v; else if (v != px[i & 1]) ok = 0;
    }
    fx_run = 0; pthread_join(t, NULL);
    printf("     overview: track A 0x%04x, track B 0x%04x; %u passes of the drawing thread\n", px[0], px[1], fx_drawn);
    MCHECK(px[0] && px[1] && px[0] != px[1] && ok && fx_drawn > 100,
           "X3 12 track changes while a thread draws: no crash, and the overview always shows the track that is loaded");
    *impl = was; usleep(800000);
}

/* ---- rrfx_refused: another module installs the key hook afterwards ---- */
static void fx_rrfx_refused(void *mx)
{
    SETCFG("rrfx = on\ncolorfx = crush pitch\ndebug = on\n"); usleep(700000);
    typedef int (*af)(void *, const void *, int *);
    af aec = (af)(uintptr_t)W32(0x46d3dc); uint8_t k[64]; int x = 0, r[4];
    #define FXK(id, op) (memset(k, 0, sizeof k), k[8] = (id) & 0xff, k[9] = (id) >> 8, k[11] = (op), aec(mx, k, &x))
    r[0] = FXK(0x4491, 0); r[1] = FXK(0x4492, 0); usleep(1400000); r[2] = FXK(0x4491, 2); r[3] = FXK(0x4492, 2);
    int again = FXK(0x4491, 0); FXK(0x4491, 2);
    MCHECK(W32(0x46d3dc) != 0x2475d0 && r[0] == 0x200e && r[1] == 0x200f && !r[2] && !r[3] && again == 0x200e && !FXLOG("GESTURE|SELECT_MODE"),
           "X4 rrfx refused, the key hook in for the key log: both BEAT arrows held stay the player's, no select mode");
}

/* ---- stems_led_refused ---- */
static int fix_mode(const char *mode)
{
    (void)mode;
    stm_engine(1); sc_objects();
    W32(0x470f00) = 0x26e61c;                       /* the pad LED slot is not stock */
    SETCFG("rrfx = on\nstems = on\nbrowse = off\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(1000000);
    MCHECK(FXLOG("PATCH_GROUP_REFUSED ui::Player::checkLedStat slot=0x470f00") && FXLOG("MODULE stems REFUSED"), "X5 stems refused: the LED slot is named");
    MCHECK(W32(0x470f00) == 0x26e61c && W32(0x3a7cd0) == 0x3c41cu, "X6 both stems slots are as they were");
    MCHECK(!thread_named("rrm-stems") && !thread_named("rrm-stemctl"), "X7 no stems thread is left running");
    static uint8_t kb[40]; kb[8] = 0x13; kb[9] = 0x41; kb[10] = 1; int c = g_onkey_calls;
    ((int (*)(void *, void *))(uintptr_t)W32(0x4771d4))((void *)0x1234, kb); usleep(700000); kb[11] = 2;
    ((int (*)(void *, void *))(uintptr_t)W32(0x4771d4))((void *)0x1234, kb);
    MCHECK(g_onkey_calls == c + 2 && !FXLOG("STEMS_CTL"), "X8 BEAT LOOP held: the player's alone");
    MCHECK(FXLOG("CORE_READY") && FXLOG("MODULE menu ON"), "X9 the other modules carry on");
    system("grep -E 'stem|STEM|PATCH_GROUP' /dev/shm/rrmods/rrmods.log | cut -c1-200");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
#undef MCHECK

/* ---- beatx (inside the mode's block in harness.c: obj, in, out, hist, fr, BLK) ---- */
/* X13: another extra while Beat FX stays ON: the old one fades out, the new one starts on
 * what was just heard. ROLLS: a 100 ms roll plays back from a frame lo..hi, sample for sample */
#define ROLLS(lo, hi) ({ int f_ = 0; for (uint32_t a_ = (lo); a_ <= (hi) && !f_; a_++) { int ok_ = 1; \
    for (uint32_t k_ = 600; k_ < 2600; k_ += 250) { float w_ = (float)((a_ - k_) % 100000) * 1e-5f; \
        if (fabsf(hist[(a_ + 1 + k_) % (48000 * 12)] - w_) > 1e-6f) ok_ = 0; } f_ = ok_; } f_; })
#define FX_BEATX_SWITCH() do { \
    memcpy(&obj[6], &one, 4); obj[7] = 100; \
    for (int b = 0; b < 200; b++) BLK(1); \
    mk_choose(2, -1);                                                              /* REV ROLL -> BACKSPIN */ \
    { float dmin = 9; for (int b = 0; b < 9; b++) { BLK(1); for (int i = 0; i < 64; i++) { float d = fabsf(out[2 * i] - in[2 * i]); if (d < dmin) dmin = d; } } \
      MCHECK(dmin < 1e-6f, "X13 REV ROLL -> BACKSPIN while ON: through the track, no jump to an old position"); } \
    for (int b = 0; b < 100; b++) BLK(1);                                          /* the 100 ms spin (120 ms at least) is over */ \
    { int ok = 1; for (int i = 0; i < 128; i++) if (out[i] != 0.f) ok = 0; \
      MCHECK(ok, "X13 the spin ran once and stopped"); } \
    mk_choose(2, 1);                                                               /* BACKSPIN -> REV ROLL */ \
    { uint32_t t0 = fr; for (int b = 0; b < 60; b++) BLK(1); \
      MCHECK(ROLLS(t0 - 1, t0 + 640), "X13 BACKSPIN -> REV ROLL while ON: rolls what was heard at the choice, not at the ON press"); } \
    } while (0)
/* X14: chosen from OFF with Beat FX already ON: nothing from before the choice may be played */
#define FX_BEATX_FROM_OFF() do { \
    memcpy(&obj[6], &one, 4); obj[7] = 100; \
    for (int b = 0; b < 100; b++) BLK(1); \
    mk_choose(2, 2);                                                               /* -> REV ROLL */ \
    { int ok = 1; uint32_t t0 = fr; \
      for (int b = 0; b < 70; b++) { BLK(1); for (int i = 0; i < 128; i++) if (out[i] != in[i]) ok = 0; } \
      MCHECK(ok, "X14 REV ROLL chosen from OFF while ON: the track until there is 100 ms of history"); \
      for (int b = 0; b < 60; b++) BLK(1); \
      MCHECK(ROLLS(t0 + 4799, t0 + 5120), "X14 then it rolls what came after the choice"); } \
    } while (0)

/* ---- menu (inside the mode's block in harness.c) ---- */
/* Color FX off in the menu while Crush plays, then another setting: the old effect must not come back */
#define FX_CFX_OFF_PLAYING() do { \
    ic[0][10] = SLOT(0, 4); ic[0][16] = ic[0][17] = 4; \
    OPEN(); TURN(1); TURN(1); TURN(1); PUSH(); WAIT(); BACKP(); WAIT(); \
    MCHECK(SLOT(0, 4) == STOCK(0, 4) && ic[0][16] == 0 && ic[0][17] == 4, "N8b Color FX OFF while Crush plays: the engine is told to switch to stock"); \
    ic[0][10] = STOCK(0, 4); ic[0][16] = 4;       /* the engine has done it */ \
    SETCFG("rrfx = on\ncolorfx = stock\ncolorfx_bank2 = sweep pitch\n" \
           "menu_alpha = 200\nmenu_dump = /dev/shm/rrmods/menu.raw\nbrowse = off\nbrowser = mods\n"); usleep(700000); \
    MCHECK(LOGHAS("CFX_REVERTED 2 channels -> stock (setting changed)") && SLOT(0, 4) == STOCK(0, 4) && \
           ic[0][10] == STOCK(0, 4) && ic[0][16] == 4, "N8b setting changed while OFF: stock plays on, not switched again"); \
    ic[0][10] = STOCK(0, 0); ic[0][16] = ic[0][17] = 0; \
    } while (0)
