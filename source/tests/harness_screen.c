/* harness_screen.c -- XDJ-RR Mods bench: harness modes `screen` and `screen_refused` (d31: playhead
 * LEFT, src/mods/screen; d32: the refresh rate taken out, the frame loop stays stock). Included by
 * harness.c just before main().
 *
 * A fake gui_task frame (bl ui_com_draw at 0xb9d4c) runs on its own thread every ~15 ms. The fake
 * ui_com_draw reads the 21 playhead words as the PLAY screen would at that moment and checks, from
 * their immediates alone, what the stock code would draw: every word for one and the same column
 * (no half-patched frame), first / end columns inside the 536-column window for many positions,
 * the column that shows the play position = the playhead column, and the playhead line's loops
 * (deck 1 runs to equality: 132 rows exactly; deck 2 starts on row 136).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static const uint32_t SC_ADDR[21] = { 0x1f7900, 0x1f7904, 0x1f7908, 0x1f7920, 0x1f7924, 0x1f7984, 0x1f7988, 0x1f798c,
                                      0x1f799c, 0x1f79a0, 0x1f7ae0, 0x1f7af4, 0x1f73d0, 0x1f73d4, 0x1f77ac, 0x1f77b0,
                                      0x1f77f4, 0x1f77f8, 0x1f7400, 0x1f7714, 0x1f7718 };
static const uint32_t SC_STOCK[21] = { 0xe3530f43, 0x82436f43, 0x92636f43, 0xe3530f43, 0x3283bf42, 0xe3530f43, 0x92637f43, 0x82438f43,
                                       0xe3530f43, 0x32839f42, 0xe2866f43, 0xe2877f43, 0xe2803f86, 0xe2811fb6, 0xe2803f86, 0xe2811fb6,
                                       0xe2803f86, 0xe2811fb6, 0xe2833fe6, 0x12833fe6, 0x02833fe6 };
static uint32_t sc_imm(uint32_t a)
{
    uint32_t w = W32(a), r = ((w >> 8) & 15) * 2, x = w & 255;
    return r ? (x >> r) | (x << (32 - r)) : x;
}

static volatile int sc_run, sc_frames, sc_bad_mix, sc_bad_geo, sc_bad_line, sc_draw_ms;
static volatile uint32_t sc_r0, sc_col_seen;
static volatile long sc_draw_tid, sc_gui_tid;

/* one deck's block as stock computes it: A cmp, B subhi, C rsbls, D range cmp, E end add (+ 3) */
static int sc_deck_ok(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t p)
{
    uint32_t A = sc_imm(a), B = sc_imm(b), C = sc_imm(c), D = sc_imm(d), E = sc_imm(e) + 3;
    if (A != p || B != p || C != p || D != 536 - p || E != p - 1) return 0;
    static const uint32_t LEN[] = { 1, 50, 300, 600, 3000, 40000 };
    for (unsigned li = 0; li < sizeof LEN / sizeof *LEN; li++)
        for (uint32_t pos = 0; pos <= LEN[li]; pos += pos < 600 ? 1 : 97) {
            uint32_t first, off, end, rem = LEN[li] - pos;
            if (pos > A) { first = 0; off = pos - B; } else { first = C - pos; off = 0; }
            end = rem < D ? rem + E : 536;
            if (end > 536 || first > 536) return 0;
            if (first <= p && p < end && p - first + off != pos) return 0;              /* the playhead column shows pos */
            if (first < end && end - 1 - first + off > LEN[li] + 1) return 0;           /* never past the track */
        }
    return 1;
}

static void s_screen_draw(uint32_t r0)
{
    sc_r0 = r0; sc_draw_tid = (long)syscall(SYS_gettid);
    uint32_t p = sc_imm(0x1f7900);                       /* the column this frame uses */
    for (int i = 0; i < 21; i++) {                       /* every word belongs to that column */
        uint32_t w = W32(SC_ADDR[i]);
        int same = p == 268 ? w == SC_STOCK[i] : (w & ~0xfffu) == (SC_STOCK[i] & ~0xfffu);
        if (!same) { sc_bad_mix++; break; }
    }
    if (!sc_deck_ok(0x1f7900, 0x1f7904, 0x1f7908, 0x1f7920, 0x1f7924, p) ||
        !sc_deck_ok(0x1f7984, 0x1f798c, 0x1f7988, 0x1f799c, 0x1f79a0, p) ||
        sc_imm(0x1f7ae0) != p || sc_imm(0x1f7af4) != p) sc_bad_geo++;
    for (int k = 0; k < 3; k++) {                        /* deck 1 line: start, end; loop runs to equality */
        static const uint32_t S[3] = { 0x1f73d0, 0x1f77ac, 0x1f77f4 };
        uint32_t st = sc_imm(S[k]), en = 0x22800 + sc_imm(S[k] + 4);
        if (st != 2 * p || en <= st || (en - st) % 1072 || (en - st) / 1072 != 132) sc_bad_line++;
    }
    static const uint32_t L2[3] = { 0x1f7400, 0x1f7714, 0x1f7718 };
    for (int k = 0; k < 3; k++) if (0x23800 + sc_imm(L2[k]) != 136 * 1072 + 2 * p) sc_bad_line++;
    if (sc_draw_ms) usleep(sc_draw_ms * 1000);
    sc_frames++;
}

static void *sc_gui(void *a)
{
    (void)a;
    sc_gui_tid = (long)syscall(SYS_gettid);
    while (sc_run) { ((void (*)(void))(uintptr_t)0xb9d44)(); usleep(15000); }
    return NULL;
}
static int sc_wait_frames(int n) { int f0 = sc_frames; for (int i = 0; i < 400 && sc_frames < f0 + n; i++) usleep(10000); return sc_frames >= f0 + n; }
static int sc_all(uint32_t p)
{
    for (int i = 0; i < 21; i++) {
        uint32_t w = W32(SC_ADDR[i]);
        if (p == 268 ? w != SC_STOCK[i] : (w & ~0xfffu) != (SC_STOCK[i] & ~0xfffu)) return 0;
    }
    return sc_imm(0x1f7900) == p;
}

static int screen_mode(const char *mode)
{
    #define SLOG(pat) (system("grep -q -E -- '" pat "' /dev/shm/rrmods/rrmods.log") == 0)
    map_page(0xb9000); map_page(0x144000); map_page(0x1f7000);
    /* the frame: push {r4, lr}; mov r0, #5; bl ui_com_draw; pop {r4, pc} -- the BL at 0xb9d4c */
    W32(0xb9d44) = 0xe92d4010u; W32(0xb9d48) = 0xe3a00005u; W32(0xb9d4c) = 0xeb022b3eu; W32(0xb9d50) = 0xe8bd8010u;
    W32(0xb9d60) = 0xe3540031u; W32(0xb9d64) = 0x9a000008u; W32(0xb9d8c) = 0xe2640032u; W32(0xb9d90) = 0xeb021b04u;
    __builtin___clear_cache((char *)0xb9d44, (char *)0xb9d94);
    stub(0x144a4c, s_screen_draw);
    for (int i = 0; i < 21; i++) W32(SC_ADDR[i]) = SC_STOCK[i];
    W32(0x1f7928) = 0x328bb003u; W32(0x1f792c) = 0x23a0bf86u; W32(0x1f79a4) = 0x32899003u; W32(0x1f79a8) = 0x23a09f86u;
    __builtin___clear_cache((char *)0x1f7000, (char *)0x1f8000);
    pthread_t th; sc_run = 1; pthread_create(&th, NULL, sc_gui, NULL);
    MCHECK(sc_wait_frames(3) && sc_r0 == 5 && sc_bad_mix == 0 && sc_bad_geo == 0 && sc_bad_line == 0 && sc_all(268),
           "SC0 bench: the fake PLAY screen checks the stock words (column 268: ranges, offsets, line loops) before loading");

    if (!strcmp(mode, "screen_refused")) {
        W32(0x1f77b0) = 0xe2811fb7u;                     /* one playhead word not stock */
        SETCFG("rrfx = on\nscreen = on\nplayhead = left\nscreen_stat_ms = 1500\n");
        if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
        usleep(700000);
        sc_wait_frames(5);
        MCHECK(SLOG("SCREEN_REFUSED playhead: 0x1f77b0 holds e2811fb7, expected e2811fb6 -- playhead stays stock") &&
               W32(0x1f7900) == 0xe3530f43u && W32(0x1f77ac) == 0xe2803f86u && W32(0x1f73d0) == 0xe2803f86u,
               "SR1 one playhead word not stock: no playhead word written (all or nothing), logged");
        MCHECK(W32(0xb9d4c) == 0xeb022b3eu && !SLOG("SCREEN_READY"),
               "SR2 nothing else to do: the module refuses as a whole, gui_task's call to ui_com_draw stays stock");
        int f0 = sc_frames;
        MCHECK(sc_wait_frames(3) && sc_frames > f0 && sc_imm(0x1f7900) == 268 && sc_imm(0x1f7ae0) == 268,
               "SR3 frames go on with the stock playhead (column 268)");
        sc_run = 0; pthread_join(th, NULL);
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }

    SETCFG("rrfx = on\nscreen = on\nplayhead = left\nscreen_rate = 30\nscreen_stat_ms = 1500\ncpu_log_ms = 1000\nmenu_dump = /dev/shm/rrmods/menu.raw\nbrowse = off\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(700000);
    MCHECK(SLOG("SCREEN_READY playhead ok \\(LEFT = column 144, now LEFT\\)") && W32(0xb9d4c) != 0xeb022b3eu &&
           SLOG("HOOKED call site 0xb9d4c: eb022b3e"), "SC1 ready: gui_task's call to ui_com_draw goes to our stub; playhead LEFT from the settings");
    MCHECK(sc_wait_frames(4) && sc_r0 == 5 && sc_draw_tid == sc_gui_tid, "SC2 frames still drawn by ui_com_draw, on the GUI thread, with its r0");
    MCHECK(sc_all(144) && SLOG("SCREEN_SET playhead LEFT \\(column 144\\)$"), "SC3 the 21 playhead words hold column 144 (applied between frames, logged)");
    MCHECK(sc_bad_mix == 0 && sc_bad_geo == 0 && sc_bad_line == 0,
           "SC4 every frame saw one column only; ranges inside 536, column 144 shows the play position, end = 143 + len - pos (len - pos < 392); line 2 px at 144: deck 1 loop 132 rows to equality, deck 2 from row 136");
    MCHECK(W32(0xb9d60) == 0xe3540031u && W32(0xb9d64) == 0x9a000008u && W32(0xb9d8c) == 0xe2640032u && W32(0xb9d90) == 0xeb021b04u,
           "SC5 d32: the frame loop stays stock (cmp #49, rsb #50) even with screen_rate = 30 in the settings");
    /* SCREEN_STAT: frames over 50 ms, no sleep added */
    sc_draw_ms = 55; sc_wait_frames(6); sc_draw_ms = 2;
    usleep(1700000);
    system("grep SCREEN_STAT /dev/shm/rrmods/rrmods.log | tail -2");
    /* SC6: 55 ms is drawn into a frame. The emulator adds a few ms of its own; 50 to 64.9 ms still
     * proves the frame was measured and that no 100 ms sleep was added. */
    MCHECK(SLOG("SCREEN_STAT [0-9]+ s: [0-9]+ frames = [0-9]+\\.[0-9]/s, draw avg [0-9]+\\.[0-9] ms max (5[0-9]|6[0-4])\\.[0-9] ms, [1-9][0-9]* over 50 ms; playhead LEFT") && !SLOG("gaps"),
           "SC6 SCREEN_STAT measures the GUI frame (draw time, frames over 50 ms); nothing is added to the frame");
    /* the MODS menu: Screen page */
    typedef int (*okf)(void *, void *);
    static uint8_t kb[40];
    #define SKEY(id, ch, op, d) do { okf ok_ = (okf)(uintptr_t)W32(0x4771d4); memset(kb, 0, sizeof kb); kb[8] = (id) & 0xff; kb[9] = (id) >> 8; \
        kb[10] = (ch); kb[11] = (op); int32_t d_ = (d); memcpy(kb + 12, &d_, 4); ok_((void *)0x1234, kb); } while (0)
    #define SWAIT() usleep(150000)
    #define SPUSH() do { SKEY(0x4206, 0, 0, 0); SKEY(0x4206, 0, 2, 0); SWAIT(); } while (0)
    #define STURN(n) do { for (int i_ = 0; i_ < ((n) < 0 ? -(n) : (n)); i_++) { SKEY(0x4206, 1, 4, (n) < 0 ? -1 : 1); usleep(30000); } SWAIT(); } while (0)
    SKEY(0x4103, 1, 0, 0); SKEY(0x4207, 0, 0, 0); SKEY(0x4207, 0, 1, 0); SKEY(0x4207, 0, 3, 0); SKEY(0x4103, 1, 2, 0); SWAIT();
    STURN(6); SPUSH();                                   /* Playhead: LEFT -> CENTRE */
    sc_wait_frames(3);
    MCHECK(SLOG("MENU_SET Playhead -> CENTRE rc=0") && SLOG("SCREEN_SET playhead CENTRE \\(column 268\\)") && sc_all(268),
           "SC7 MODS menu > Playhead: CENTRE puts back all 21 stock words exactly");
    SPUSH(); sc_wait_frames(3);                          /* Playhead: CENTRE -> LEFT again */
    MCHECK(sc_all(144) && sc_bad_mix == 0 && sc_bad_geo == 0 && sc_bad_line == 0, "SC8 LEFT again from the menu; no frame ever saw a mixed set of words");
    MCHECK(system("test -s /dev/shm/rrmods/menu.raw") == 0 && !SLOG("Refresh"), "SC9 the menu was drawn (menu_dump); no Refresh rate item any more");
    usleep(1300000);
    MCHECK(SLOG("CPU [0-9]+\\.[0-9] s: .*Playhead LEFT") && !SLOG("Screen [0-9]+/s"), "SC10 the CPU line names the playhead");
    sc_run = 0; pthread_join(th, NULL);
    system("grep -E 'SCREEN|MENU_(SET|APPLY)' /dev/shm/rrmods/rrmods.log | cut -c1-220");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
