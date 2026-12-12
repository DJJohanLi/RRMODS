/* harness_pmwatch.c -- XDJ-RR Mods bench: harness modes `pmwatch` and `pmwatch_refused` (d42:
 * read-only standby diagnostic, src/mods/pmwatch). Included by harness.c just before main().
 *
 * Stand-ins: getScreenSaverManager (its two guard words + the holder chain, as the bench's
 * getPowerManager); a screen-saver manager and a power manager with the stock vptrs and
 * permitter arrays; two Players, a Mixer, a PcController, Wifi and UsbStorage as permitters. Each
 * permitter call address holds the thunk and the function's two guard words; the rest of the
 * function is a jump to a bench function that answers from the fake object (Mixer: its own two
 * words answer from +0x138). One permitter of an unknown kind (its slot points at a bench
 * function that must never run). Checks: who says no is named, the timer restarts and the keys
 * are counted, nothing in the managers changes, an unknown permitter is never called, refusal.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static uint8_t pw_pl[2][0x300] __attribute__((aligned(8))), pw_mx[0x200] __attribute__((aligned(8)));
static uint8_t pw_pcc[0x100] __attribute__((aligned(8))), pw_wifi[0x100] __attribute__((aligned(8))), pw_usb[0x100] __attribute__((aligned(8)));
static uint32_t pw_ssm[64], pw_pm[64], pw_ssarr[8], pw_asarr[8], pw_statvt[4], pw_unk_vt[4], pw_unk[4];
static uint32_t pw_vt_ss[6][4], pw_vt_as[7][4];
static volatile int pw_pcc_ss = 1, pw_wifi_as = 1, pw_usb_as = 1, pw_unk_calls;
static volatile int pw_calls;

static int pw_mode(const uint8_t *pl) { return pl[0x1cc + 0x265] & 8 ? 1 : (int)*(const uint32_t *)(pl + 0x1cc + 4); }
static int pw_player_ss(uint8_t *pl, uint8_t *b)          /* the documented rule (rr108.h, CODE) */
{
    pw_calls++;
    int m = pw_mode(pl), ok = m == 1 || m == 5 || m == 6 ? 0 : m == 2 ? (pl[0x1fa] >> 5) & 1 : 1;
    *b = m > 1;
    return ok;
}
static int pw_player_as(uint8_t *pl) { pw_calls++; int m = pw_mode(pl); return m == 1 || m == 5 ? 0 : m == 2 ? (pl[0x1fa] >> 5) & 1 : 1; }
static int pw_pcc_ss_fn(void *o, uint8_t *b) { (void)o; (void)b; pw_calls++; return pw_pcc_ss; }
static int pw_mx_as(uint8_t *m) { pw_calls++; return m[0xc0] & 2 ? 0 : m[0x138]; }
static int pw_wifi_fn(void) { pw_calls++; return pw_wifi_as; }
static int pw_usb_fn(void) { pw_calls++; return pw_usb_as; }
static int pw_unk_fn(void) { pw_unk_calls++; return 1; }

/* thunk (sub r0, r0, #adj; b next) + function guard words + tail */
static void pw_fn(uint32_t thk, uint32_t thk_w0, uint32_t fn, uint32_t w0, uint32_t w1, uint32_t tail0, void *to)
{
    if (thk) { W32(thk) = thk_w0; W32(thk + 4) = 0xeaffffffu; }
    W32(fn) = w0; W32(fn + 4) = w1;
    if (to) {
        int i = 8;
        if (tail0) { W32(fn + 8) = tail0; i = 12; }
        W32(fn + i) = 0xe51ff004u; W32(fn + i + 4) = (uint32_t)(uintptr_t)to;          /* ldr pc, [pc, #-4] */
    } else if (tail0) W32(fn + 8) = tail0;
    __builtin___clear_cache((char *)(uintptr_t)(thk ? thk : fn), (char *)(uintptr_t)fn + 24);
}

static void pw_setup(void)
{
    map_page(0x23d000); map_page(0x262000); map_page(0x269000); map_page(0x271000); map_page(0x281000);
    map_page(0x293000); map_page(0x2ed000); map_page(0x478000);
    static const uint32_t get[5] = { 0xe3023d70, 0xe3403187, 0xe5933110, 0xe5930078, 0xe12fff1e };   /* holder+0x110 -> +0x78 */
    memcpy((void *)0x28d2fc, get, sizeof get); __builtin___clear_cache((char *)0x28d2fc, (char *)0x28d2fc + sizeof get);
    const uint32_t POP6 = 0xe8bd40f8u, POP2 = 0xe8bd4010u, BXLR = 0xe12fff1eu;
    pw_fn(0x2696bc, 0xe24000c8u, 0x2696c4, 0xe92d40f8u, 0xe2805f73u, POP6, (void *)pw_player_ss);
    pw_fn(0x247930, 0xe2400080u, 0x247938, 0xe5d00138u, 0xe12fff1eu, 0, NULL);          /* Mixer: its own two words answer */
    pw_fn(0x2627ec, 0xe240004cu, 0x2627f4, 0xe5d03070u, 0xe3530000u, 0, (void *)pw_pcc_ss_fn);
    pw_fn(0x2813a8, 0xe240006cu, 0x2813b0, 0xe3a00000u, 0xe5c10000u, BXLR, NULL);
    pw_fn(0x26973c, 0xe24000c0u, 0x269744, 0xe92d4010u, 0xe1a04000u, POP2, (void *)pw_player_as);
    pw_fn(0x247914, 0xe2400078u, 0x24791c, 0xe5d030c0u, 0xe3130002u, 0, (void *)pw_mx_as);
    pw_fn(0x23d404, 0xe2400040u, 0x23d40c, 0xe5903078u, 0xe3530000u, 0, (void *)pw_wifi_fn);
    pw_fn(0x293688, 0xe240004cu, 0x293690, 0xe5900088u, 0xe2700001u, 0, (void *)pw_usb_fn);
    pw_fn(0x2627d8, 0xe2400044u, 0x2627e0, 0xe5d00069u, 0xe2200001u, BXLR, NULL);
    pw_fn(0x281398, 0xe2400064u, 0x2813a0, 0xe3a00000u, 0xe12fff1eu, 0, NULL);
    pw_fn(0x2edf38, 0xe240008cu, 0x2edf40, 0xe3a00000u, 0xe12fff1eu, 0, NULL);
    W32(0x2717ec) = 0xe5d03265u; W32(0x2717f0) = 0xe3130008u;
    /* the managers: vptrs, the PM's onKey slot kept for the core's pm_pass */
    W32(0x478eb0 + 12) = 0x24318c;
    pw_ssm[0] = 0x478e80; pw_pm[0] = 0x478eb0;
    uint32_t *mgr = (uint32_t *)(uintptr_t)W32(0x1872d70 + 0x110);
    mgr[0x78 / 4] = (uint32_t)(uintptr_t)pw_ssm;
    mgr[0x74 / 4] = (uint32_t)(uintptr_t)pw_pm;
    /* objects: Players (stat vptr at +0x1cc, mode 2 with bit 5 = paused-like, allowed), Mixer (meters dark) */
    pw_statvt[2] = 0x2717ec;
    for (int d = 0; d < 2; d++) {
        *(uint32_t *)(pw_pl[d] + 0x1cc) = (uint32_t)(uintptr_t)pw_statvt;
        *(uint32_t *)(pw_pl[d] + 0x1cc + 4) = 2; pw_pl[d][0x1fa] = 0x20;
        pw_vt_ss[d][2] = 0x2696bc; *(uint32_t *)(pw_pl[d] + 0xc8) = (uint32_t)(uintptr_t)pw_vt_ss[d];
        pw_vt_as[d][2] = 0x26973c; *(uint32_t *)(pw_pl[d] + 0xc0) = (uint32_t)(uintptr_t)pw_vt_as[d];
    }
    pw_mx[0x138] = 1;
    pw_vt_ss[2][2] = 0x247930; *(uint32_t *)(pw_mx + 0x80) = (uint32_t)(uintptr_t)pw_vt_ss[2];
    pw_vt_as[2][2] = 0x247914; *(uint32_t *)(pw_mx + 0x78) = (uint32_t)(uintptr_t)pw_vt_as[2];
    pw_vt_ss[3][2] = 0x2627ec; *(uint32_t *)(pw_pcc + 0x4c) = (uint32_t)(uintptr_t)pw_vt_ss[3];
    pw_vt_as[3][2] = 0x23d404; *(uint32_t *)(pw_wifi + 0x40) = (uint32_t)(uintptr_t)pw_vt_as[3];
    pw_vt_as[4][2] = 0x293688; *(uint32_t *)(pw_usb + 0x4c) = (uint32_t)(uintptr_t)pw_vt_as[4];
    pw_unk_vt[2] = (uint32_t)(uintptr_t)pw_unk_fn; pw_unk[0] = (uint32_t)(uintptr_t)pw_unk_vt;
    pw_ssarr[0] = (uint32_t)(uintptr_t)(pw_pl[0] + 0xc8); pw_ssarr[1] = (uint32_t)(uintptr_t)(pw_pl[1] + 0xc8);
    pw_ssarr[2] = (uint32_t)(uintptr_t)(pw_mx + 0x80); pw_ssarr[3] = (uint32_t)(uintptr_t)(pw_pcc + 0x4c);
    pw_asarr[0] = (uint32_t)(uintptr_t)(pw_pl[0] + 0xc0); pw_asarr[1] = (uint32_t)(uintptr_t)(pw_pl[1] + 0xc0);
    pw_asarr[2] = (uint32_t)(uintptr_t)(pw_mx + 0x78); pw_asarr[3] = (uint32_t)(uintptr_t)(pw_wifi + 0x40);
    pw_asarr[4] = (uint32_t)(uintptr_t)(pw_usb + 0x4c); pw_asarr[5] = (uint32_t)(uintptr_t)pw_unk;
    pw_ssm[0x50 / 4] = (uint32_t)(uintptr_t)pw_ssarr; pw_ssm[0x58 / 4] = 4; pw_ssm[0x54 / 4] = 8; ((uint8_t *)pw_ssm)[0x5c] = 1;
    pw_ssm[0x38 / 4] = 1000; pw_ssm[0x40 / 4] = 300000;
    pw_pm[0x68 / 4] = (uint32_t)(uintptr_t)pw_asarr; pw_pm[0x70 / 4] = 6; pw_pm[0x6c / 4] = 8;
    pw_pm[0x50 / 4] = 2000; pw_pm[0x58 / 4] = 0;
}

static int pmwatch_mode(const char *mode)
{
    #define WLOG(pat) (system("grep -q -E -- '" pat "' /dev/shm/rrmods/rrmods.log") == 0)
    typedef int (*okf)(void *, void *);
    static uint8_t kb[40];
    #define WKEY(id, ch, op, d) do { okf ok_ = (okf)(uintptr_t)W32(0x4771d4); memset(kb, 0, sizeof kb); kb[8] = (id) & 0xff; kb[9] = (id) >> 8; \
        kb[10] = (ch); kb[11] = (op); int32_t d_ = (d); memcpy(kb + 12, &d_, 4); ok_((void *)0x1234, kb); } while (0)
    pw_setup();
    if (!strcmp(mode, "pmwatch_refused")) {
        W32(0x28d2fc) = 0xe1a00000u;                                  /* getScreenSaverManager not stock */
        SETCFG("rrfx = on\npmwatch = on\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(1500000);
        MCHECK(WLOG("PMWATCH_REFUSED getScreenSaverManager or the permitter calls not stock") && WLOG("MODULE pmwatch REFUSED") &&
               !WLOG("PMWATCH ") && pw_calls == 0, "W9 getScreenSaverManager not stock: pmwatch refused, no permitter asked");
        MCHECK(WLOG("CORE_READY") && WLOG("MODULE rrfx ON"), "M4 core ready, other modules on");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    uint32_t ssm0[64], pm0[64];
    SETCFG("rrfx = on\npmwatch = on\npmwatch_ms = 4000\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(2300000);
    memcpy(ssm0, pw_ssm, sizeof ssm0); memcpy(pm0, pw_pm, sizeof pm0);
    MCHECK(WLOG("PMWATCH_READY read only: 11 of 11 permitter calls stock, Player mode read stock; keys counted; on change \\(looked at every 1 s\\), summary every 4 s") &&
           WLOG("MODULE pmwatch ON"), "W1 ready: all 11 permitter calls stock, keys counted");
    MCHECK(WLOG("PMWATCH screen saver allowed \\[Player1 yes \\(long time\\), Player2 yes \\(long time\\), Mixer yes, PcController yes\\], cached 1, timer on 300000 ms") &&
           WLOG("auto standby \\? \\[Player1 yes, Player2 yes, Mixer yes, Wifi yes, UsbStorage yes, unknown\\(0x[0-9a-f]+\\) not asked\\], timer off 0 ms") &&
           WLOG("Player1 mode 2 bit5 1, Player2 mode 2 bit5 1 \\| Mixer meters dark 1, flags\\+0xc0 bit1 0$"),
           "W2 first line: each permitter named with its answer, the timers, the Players' mode and the Mixer's flags");
    MCHECK(pw_unk_calls == 0, "W3 a permitter of an unknown kind is named, never called");
    pw_mx[0x138] = 0;                                                 /* meters lit: the Mixer says no */
    usleep(1600000);
    MCHECK(WLOG("PMWATCH screen saver BLOCKED \\[Player1 yes \\(long time\\), Player2 yes \\(long time\\), Mixer NO, PcController yes\\]") &&
           WLOG("auto standby BLOCKED \\[Player1 yes, Player2 yes, Mixer NO,") && WLOG("Mixer meters dark 0"),
           "W4 the Mixer's meters lit: screen saver BLOCKED by Mixer, logged within 1.5 s");
    pw_mx[0x138] = 1; *(uint32_t *)(pw_pl[1] + 0x1cc + 4) = 5;       /* deck mode 5: Player2 says no */
    usleep(1600000);
    MCHECK(WLOG("screen saver BLOCKED \\[Player1 yes \\(long time\\), Player2 NO \\(long time\\), Mixer yes, PcController yes\\]") &&
           WLOG("Player2 mode 5 bit5 1"), "W5 Player2 in mode 5: BLOCKED by Player2, its mode logged");
    *(uint32_t *)(pw_pl[1] + 0x1cc + 4) = 2;
    int lines = system("test $(grep -c 'PMWATCH screen saver' /dev/shm/rrmods/rrmods.log) -le 5") == 0;
    usleep(2100000);
    MCHECK(lines && system("test $(grep -c 'PMWATCH screen saver' /dev/shm/rrmods/rrmods.log) -le 5") == 0,
           "W6 light: a line only on a change (no repeat while nothing changes)");
    /* timer restarts and keys */
    for (int i = 0; i < 3; i++) { pw_ssm[0x38 / 4] += 7000; ssm0[0x38 / 4] = pw_ssm[0x38 / 4]; usleep(1200000); }
    WKEY(0x4103, 1, 0, 0); WKEY(0x4103, 1, 2, 0); WKEY(0x4206, 1, 4, 1); WKEY(0x4408, 0, 5, 300); WKEY(0x4408, 0, 5, 301);
    #define RESTARTS "grep -o 'screen saver timer started [0-9]*' /dev/shm/rrmods/rrmods.log | awk '{s += $5} END {exit s == 3 ? 0 : 1}'"
    for (int i = 0; i < 90 && system(RESTARTS) != 0; i++) usleep(100000);
    for (int i = 0; i < 60 && !WLOG("keys press 1 rotate 1 analog 2"); i++) usleep(100000);
    system("grep PMWATCH /dev/shm/rrmods/rrmods.log | cut -c1-400");
    MCHECK(system(RESTARTS) == 0 && WLOG("PMWATCH_SUM [0-9]+ s: screen saver timer started [0-9] times \\(start unchanged [0-9]+ s\\), auto standby timer started 0 times"),
           "W7 timer starts seen: 3 in all over the SUM lines (1 s looks), none for auto standby");
    MCHECK(WLOG("keys press 1 rotate 1 analog 2 other 1, last key id 0x4408 ch 0 op 5, [0-9]+ s ago; kept keys passed to the power manager [0-9]+$"),
           "W8 keys counted by kind (press, rotate, analog), the last one named");
    /* a permitter being added (count stored before the element): the look is dropped, no crash, no line */
    int nl = system("grep -c 'PMWATCH screen saver' /dev/shm/rrmods/rrmods.log > /tmp/pw_n1");
    pw_ssm[0x58 / 4] = 5; pw_ssarr[4] = 0;
    usleep(4500000);
    MCHECK(WLOG("a permitter list changed during a look") && system("grep -c 'PMWATCH screen saver' /dev/shm/rrmods/rrmods.log | cmp -s - /tmp/pw_n1") == 0,
           "W11 a list being added to (count before the element): the look is dropped and said once in SUM; no line, no crash");
    (void)nl; pw_ssm[0x58 / 4] = 4;
    memcpy(pw_ssm + 0x38 / 4, ssm0 + 0x38 / 4, 4);
    MCHECK(!memcmp(ssm0, pw_ssm, sizeof ssm0) && !memcmp(pm0, pw_pm, sizeof pm0) && pw_pl[0][0x1fa] == 0x20 && pw_mx[0x138] == 1,
           "W10 read only: nothing in the managers or the objects changed (cached answer, timers, arrays)");
    MCHECK(pw_unk_calls == 0 && pw_calls > 50, "W3 the unknown permitter was never called; the known ones were asked every second");
    MCHECK(WLOG("CORE_READY"), "M4 core ready");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}

#include "../build/xz/ui/pixel_font.h"                          /* the font the readout uses (build/xz, made by xz_sync) */
/* 1 = the dumped readout holds exactly this label (1x, top row 3) over this value (2x, top row 12):
 * every pixel inside the frame is text where the font says text, background elsewhere */
static int bk_text_is(const char *raw, const char *lab, const char *val)
{
    static uint16_t px[104 * 28];
    static uint8_t want[104 * 28];
    FILE *fp = fopen(raw, "rb");
    int ok = fp && fread(px, 2, 104 * 28, fp) == 104 * 28;
    if (fp) fclose(fp);
    if (!ok) return 0;
    memset(want, 0, sizeof want);
    const char *t[2] = { lab, val };
    const int sc[2] = { 1, 2 }, y0[2] = { 3, 12 };
    for (int l = 0; l < 2; l++) {
        int s = sc[l], n = (int)strlen(t[l]), x = (104 - (n * 6 * s - s)) / 2;
        for (const char *c = t[l]; *c; c++, x += 6 * s)
            for (unsigned r = 0; r < 7; r++) {
                uint8_t bits = xz_pixel_font_row((unsigned char)*c, r);
                for (int k = 0; k < 5; k++) if (bits & (16 >> k))
                    for (int dy = 0; dy < s; dy++) for (int dx = 0; dx < s; dx++) want[(y0[l] + (int)r * s + dy) * 104 + x + k * s + dx] = 1;
            }
    }
    uint16_t bg = px[1 * 104 + 1];
    for (int y = 1; y < 27; y++) for (int x = 1; x < 103; x++)
        if ((px[y * 104 + x] != bg) != want[y * 104 + x]) return 0;
    return 1;
}

/* d42: SHIFT + AUX brake time on the MODS menu readout plane (called from harness mode `deck`,
 * menu closed, the plane dumped to /dev/shm/rrmods/menu.raw). 0 = all passed. */
static int brake_readout_checks(int f0)
{
    int fails = 0;
    (void)f0;
    #define BKEY(id, ch, op, d) do { typedef int (*okb)(void *, void *); static uint8_t b_[40]; okb ok_ = (okb)(uintptr_t)W32(0x4771d4); memset(b_, 0, sizeof b_); \
        b_[8] = (id) & 0xff; b_[9] = (id) >> 8; b_[10] = (ch); b_[11] = (op); int32_t d_ = (d); memcpy(b_ + 12, &d_, 4); ok_((void *)0x1234, b_); } while (0)
    #define MRAW "/dev/shm/rrmods/menu.raw"
    struct stat st;
    BKEY(0x4103, 1, 0, 0); BKEY(0x4408, 0, 5, 512); BKEY(0x4103, 1, 2, 0);
    usleep(300000);
    int sz = stat(MRAW, &st) == 0 && st.st_size == 104 * 28 * 2;
    int two = 0;
    if (sz) {                                                      /* label rows 3..9 and value rows 12..25 both drawn, row 10-11 empty */
        static uint16_t px[104 * 28];
        FILE *fp = fopen(MRAW, "rb");
        if (fp && fread(px, 2, 104 * 28, fp) == 104 * 28) {
            int lab = 0, val = 0, gap = 0;
            for (int y = 1; y < 27; y++) for (int x = 1; x < 103; x++) {
                if (px[y * 104 + x] == px[1 * 104 + 1]) continue;
                if (y >= 3 && y <= 9) lab++; else if (y >= 12 && y <= 25) val++; else gap++;
            }
            two = lab > 20 && val > 60 && gap == 0;
        }
        if (fp) fclose(fp);
        system("cp " MRAW " ./brake_readout.raw");
    }
    MCHECK(sz && two && g_fvsa[0] == 128 && bk_text_is("./brake_readout.raw", "BRAKE D1", "330 ms"),
           "B1 SHIFT + AUX on deck 1: brake 128 set; the readout plane (104 x 28) reads BRAKE D1 over 330 ms");
    usleep(1700000);
    MCHECK(system("grep -q 'FXTIME_READOUT shown [0-9]* ms, [0-9]* updates (1.5 s after the last change)' /dev/shm/rrmods/rrmods.log") == 0,
           "B2 the readout goes away 1.5 s after the last change");
    BKEY(0x4103, 1, 0, 0); BKEY(0x4103, 2, 0, 0); BKEY(0x4408, 0, 5, 1023); BKEY(0x4103, 2, 2, 0); BKEY(0x4103, 1, 2, 0);
    usleep(300000);
    system("cp " MRAW " ./brake_readout_both.raw");
    MCHECK(g_fvsa[0] == 255 && g_fvsa[1] == 255 && stat(MRAW, &st) == 0 && st.st_size == 104 * 28 * 2 &&
           bk_text_is("./brake_readout_both.raw", "BRAKE D1+D2", "5.54 s"), "B3 both SHIFTs: both decks 255, one readout: BRAKE D1+D2 over 5.54 s");
    usleep(1700000);
    BKEY(0x4103, 2, 0, 0); BKEY(0x4408, 0, 5, 2); BKEY(0x4103, 2, 2, 0);    /* full left: 0 */
    usleep(300000);
    system("cp " MRAW " ./brake_readout_d2.raw");
    MCHECK(g_fvsa[1] == 0 && bk_text_is("./brake_readout_d2.raw", "BRAKE D2", "instant"), "B4 deck 2 full left: BRAKE D2 over instant (value 0)");
    usleep(1700000);
    return fails;
}
