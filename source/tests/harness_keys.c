/* harness_keys.c -- XDJ-RR Mods bench: harness modes `keys_deck` and `keys_live_off` (d36: the
 * loaded decks and the KEY category follow the Keys notation, src/mods/keys). Included by harness.c
 * just before main().
 *
 * Stand-ins: DsqlKey_GetName (as the keys_ modes), the GUI frame loop's `bl On_NS_MessageQueue` at
 * 0x145b4c inside a tiny caller, pol_sem / sig_sem with their stock first words, ui_Deck_Update with
 * its stock first words, the key table 0x4b7018 with its stock words, and the two per-deck records
 * (ui_PlayKeyData 0x1e2ab18, key line 0x1e2f220: +8 kind, +32 length, +34 UTF-16).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static volatile int kd_mq_n, kd_pol_n, kd_sig_n, kd_busy, kd_upd[2], kd_held;
static uint32_t kd_mq(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { kd_mq_n++; return 0x55; }
static int kd_twai(int id, int tmo) { kd_pol_n++; if (kd_busy || id != 7 || tmo != 0) return -50; kd_held = 1; return 0; }
static int kd_sig(int id_minus_1) { kd_sig_n++; kd_held = 0; return id_minus_1 == 6 ? 0 : -18; }
static void kd_deck(int d) { if (d == 0 || d == 1) kd_upd[d]++; }
static uint32_t kd_bl(uint32_t site, uint32_t to) { return 0xeb000000u | (((to - (site + 8)) >> 2) & 0xffffffu); }

static void kd_rec(uint32_t rec, unsigned kind, const char *t)
{
    memset((void *)(uintptr_t)rec, 0, 548);
    *(uint16_t *)(uintptr_t)(rec + 8) = (uint16_t)kind;
    unsigned n = (unsigned)strlen(t);
    *(uint16_t *)(uintptr_t)(rec + 32) = (uint16_t)n;
    for (unsigned i = 0; i < n; i++) *(uint16_t *)(uintptr_t)(rec + 34 + 2 * i) = (uint8_t)t[i];
}
static int kd_is(uint32_t rec, const char *t)
{
    unsigned n = (unsigned)strlen(t);
    if (*(uint16_t *)(uintptr_t)(rec + 32) != n) return 0;
    for (unsigned i = 0; i <= n; i++) if (*(uint16_t *)(uintptr_t)(rec + 34 + 2 * i) != (i < n ? (uint8_t)t[i] : 0)) return 0;
    return 1;
}
static void kd_frames(int n) { for (int i = 0; i < n; i++) ((void (*)(void))(uintptr_t)0x145b48)(); }
#define KD_GUI(d)  (0x1e2ab18u + 548u * (d))
#define KD_LINE(d) (0x1e2f220u + 548u * (d))

static int keys_deck_mode(const char *mode)
{
    #define KLOG(pat) (system("grep -q -E -- \"" pat "\" /dev/shm/rrmods/rrmods.log") == 0)
    int live = strcmp(mode, "keys_live_off") != 0;
    map_page(0x145000); map_page(0x188000); map_page(0x13e000); map_page(0x229000); map_page(0x4b7000);
    for (uintptr_t p = 0x1e2a000; p <= 0x1e31000; p += 0x1000) map_page(p);   /* d39: + the browse lines 0x1e2f86c..0x1e31f14 */
    uint32_t *k = (uint32_t *)0x11c6cc; k[0] = 0xe92d4070; k[1] = 0xe2505000; k[2] = 0xe8bd4070; k[3] = 0xe51ff004; k[4] = (uint32_t)(uintptr_t)s_dkn_c;
    __builtin___clear_cache((char *)k, (char *)(k + 5));
    /* frame loop caller: push {lr}; bl On_NS_MessageQueue; pop {pc} */
    W32(0x145b48) = 0xe52de004u; W32(0x145b4c) = kd_bl(0x145b4c, 0x188144); W32(0x145b50) = 0xe49df004u;
    __builtin___clear_cache((char *)0x145000, (char *)0x146000);
    stub(0x188144, (void *)kd_mq);
    /* pol_sem: mov r1, #0; b twai_sem -- twai_sem is ours */
    W32(0x13ef74) = 0xe3a01000u; W32(0x13ef78) = 0xeaffffc7u; stub(0x13ee9c, (void *)kd_twai);
    /* sig_sem: its first two words, then ours (r0 already id - 1) */
    W32(0x13ee2c) = 0xe2400001u; W32(0x13ee30) = 0xe350001fu; W32(0x13ee34) = 0xe51ff004u; W32(0x13ee38) = (uint32_t)(uintptr_t)kd_sig;
    /* ui_Deck_Update: push {r4-fp, lr}; mov r5, r0; pop {r4-fp, lr}; then ours */
    W32(0x229860) = 0xe92d4ff0u; W32(0x229864) = 0xe1a05000u; W32(0x229868) = 0xe8bd4ff0u; W32(0x22986c) = 0xe51ff004u; W32(0x229870) = (uint32_t)(uintptr_t)kd_deck;
    __builtin___clear_cache((char *)0x13e000, (char *)0x13f000); __builtin___clear_cache((char *)0x229000, (char *)0x22a000);
    for (int i = 0; i < 24; i++) { W32(0x4b7018 + 8 * i) = 0x3e5d08u - 8u * i; W32(0x4b701c + 8 * i) = 0x3e5dc8u - 8u * i; }
    W32(0x1e2ab14) = 7;                                          /* the semaphore id */
    kd_rec(KD_GUI(0), 15, "F#m"); kd_rec(KD_LINE(0), 15, "F#m");
    kd_rec(KD_GUI(1), 4, "Some Title");                          /* not a key record */

    SETCFG(live ? "rrfx = on\nkeys = camelot\nmenu_dump = /dev/shm/rrmods/menu.raw\n"
                : "rrfx = on\nkeys = camelot\nkeys_live = off\nmenu_dump = /dev/shm/rrmods/menu.raw\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(400000);
    MCHECK(u16eq(W32(0x4b7018), "1A") && u16eq(W32(0x4b7018 + 8 * 20), "11A") && u16eq(W32(0x4b7018 + 8 * 23), "12B") &&
           W32(0x4b701c) == 0x3e5dc8u && W32(0x4b701c + 8 * 23) == 0x3e5dc8u - 8u * 23,
           "D1 KEY category: the 24 classic words of the key table point at the Camelot names, the Camelot words stay stock");
    if (!live) {
        kd_frames(16);
        MCHECK(W32(0x145b4c) == kd_bl(0x145b4c, 0x188144) && kd_is(KD_GUI(0), "F#m") && kd_upd[0] == 0 && KLOG("KEYS live decks off"),
               "D9 keys_live = off: the frame call site stays stock, a loaded deck keeps its text (logged)");
        MCHECK(KLOG("CORE_READY"), "M4 core ready");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    MCHECK(W32(0x145b4c) != kd_bl(0x145b4c, 0x188144) && KLOG("KEYS d36: KEY category follows, loaded decks follow"), "D2 frame call site hooked (logged)");
    kd_frames(8);
    MCHECK(kd_mq_n == 8, "D3 On_NS_MessageQueue still runs every frame");
    MCHECK(kd_is(KD_GUI(0), "11A") && kd_is(KD_LINE(0), "11A") && kd_upd[0] == 1 && kd_upd[1] == 0 && kd_pol_n == kd_sig_n && !kd_held &&
           *(uint16_t *)(uintptr_t)(KD_GUI(1) + 8) == 4 && KLOG("KEYS_DECK deck 1 'F#m' -> '11A' \\(load, export 'F#m'\\)"),
           "D4 a loaded deck with F#m shows 11A: both records rewritten under the semaphore, the deck panel redrawn once; a non-key record untouched");
    kd_frames(8);
    MCHECK(kd_upd[0] == 1, "D5 nothing changes: no second rewrite");
    mk_choose(6, 1);                                             /* CAMELOT -> CLASSIC */
    kd_frames(8);
    MCHECK(kd_is(KD_GUI(0), "F#m") && kd_upd[0] == 2 && u16eq(W32(0x4b7018), "Abm") && W32(0x4b7018) != 0x3e5d08u &&
           KLOG("KEYS_DECK deck 1 '11A' -> 'F#m' \\(notation"), "D6 menu CLASSIC: the loaded deck goes back to F#m at once; the KEY table follows");
    mk_choose(6, 1);                                             /* CLASSIC -> OPEN KEY */
    kd_busy = 1; kd_frames(8);
    MCHECK(kd_is(KD_GUI(0), "F#m") && kd_upd[0] == 2, "D7 semaphore busy: nothing written, nothing redrawn (no wait)");
    kd_busy = 0; kd_frames(4);
    MCHECK(kd_is(KD_GUI(0), "4m") && kd_upd[0] == 3, "D8 semaphore free again: the deck shows 4m (Open Key)");
    /* a load while Camelot is on, the text already translated by our DsqlKey_GetName hook: AS EXPORTED shows the export's own */
    mk_choose(6, 2);                                             /* OPEN KEY -> CAMELOT (the list wraps) */
    { typedef int (*df)(int, uint32_t *); uint32_t o = 0; k_set("Ebmin"); ((df)(uintptr_t)0x11c6cc)(3, &o);
      MCHECK(u16eq(o, "2A"), "D10 parser: Ebmin is 2A"); }
    kd_rec(KD_GUI(1), 15, "2A"); kd_rec(KD_LINE(1), 15, "2A");
    kd_frames(8);
    MCHECK(kd_is(KD_GUI(1), "2A") && kd_upd[1] == 0, "D11 deck 2 loaded already in Camelot (2A): left as it is");
    mk_choose(6, -1);                                            /* CAMELOT -> AS EXPORTED */
    kd_frames(8);
    MCHECK(kd_is(KD_GUI(1), "Ebmin") && kd_is(KD_LINE(1), "Ebmin") && kd_upd[1] == 1 && kd_is(KD_GUI(0), "F#m") &&
           W32(0x4b7018) == 0x3e5d08u && W32(0x4b7018 + 8 * 23) == 0x3e5d08u - 8u * 23,
           "D12 AS EXPORTED: each deck shows the export's own text (Ebmin, F#m); the 24 key table words are stock again");
    { typedef int (*df)(int, uint32_t *);
      static const char *const P[][2] = { {"Ebmin","2A"}, {"Ebmaj","5B"}, {"C major","8B"}, {"a minor","8A"}, {"F#maj","2B"}, {"Bbmaj","6B"},
                                          {"G#min","1A"}, {"Dbminor","12A"}, {"e","12B"}, {"10a","10A"}, {"Fmaj7","-"}, {"H","-"} };
      mk_choose(6, 1);                                           /* -> CAMELOT */
      int good = 1;
      for (unsigned i = 0; i < sizeof P / sizeof *P; i++) {
          k_set(P[i][0]); uint32_t o = 0; ((df)(uintptr_t)0x11c6cc)(40 + (int)i, &o);
          int g = P[i][1][0] == '-' ? o == (uint32_t)(uintptr_t)k_dbobj : u16eq(o, P[i][1]);
          printf("     %-8s -> %s%s\n", P[i][0], P[i][1], g ? "" : "   WRONG");
          good &= g;
      }
      MCHECK(good, "D13 parser: min / maj / minor / major, spaces, lower case, Camelot in lower case; Fmaj7 and H are not keys"); }
    kd_rec(KD_GUI(0), 15, "Fmaj7"); kd_frames(8);
    MCHECK(kd_is(KD_GUI(0), "Fmaj7") && kd_upd[0] == 5, "D14 a deck text that is not a key: left as it is");
    /* d39: an open browser list (lines 0x1e2f86c + side * 4948 + row * 548) follows a notation change */
    #define KB_LINE(sd, r) (0x1e2f86cu + 4948u * (sd) + 548u * (r))
    kd_rec(KB_LINE(0, 0), 15, "11A"); kd_rec(KB_LINE(0, 1), 4, "8A"); kd_rec(KB_LINE(1, 2), 15, "8A"); kd_rec(KB_LINE(1, 3), 15, "Fmaj7");
    kd_rec(KB_LINE(1, 8), 15, "5B");
    W32(0x1e2e980) = 0; kd_frames(8);
    MCHECK(kd_is(KB_LINE(0, 0), "11A") && W32(0x1e2e980) == 0, "B1 no notation change: the browser lines are left alone, no redraw asked");
    int p0 = kd_pol_n, s0 = kd_sig_n;
    mk_choose(6, 1);                                             /* CAMELOT -> CLASSIC */
    kd_frames(8);
    MCHECK(kd_is(KB_LINE(0, 0), "F#m") && kd_is(KB_LINE(1, 2), "Am") && kd_is(KB_LINE(1, 8), "Eb") && kd_is(KB_LINE(0, 1), "8A") && kd_is(KB_LINE(1, 3), "Fmaj7") &&
           W32(0x1e2e980) == 1 && kd_pol_n > p0 && kd_pol_n - p0 == kd_sig_n - s0 && !kd_held && KLOG("KEYS_BRW notation CLASSIC: 3 list line\\(s\\) rewritten, browse flag set") &&
           KLOG("KEYS_BRW side 0 row 1 kind 4 second 0 '8A'$"),
           "B2 menu CLASSIC with a list open: its key lines (kind 15, both sides, rows 0-8) rewritten under the semaphore, the browse flag set; a title '8A' (kind 4) and a non-key left alone; logged");
    W32(0x1e2e980) = 0;
    mk_choose(6, 1);                                             /* CLASSIC -> OPEN KEY */
    kd_busy = 1; kd_frames(8);
    MCHECK(kd_is(KB_LINE(0, 0), "F#m") && W32(0x1e2e980) == 0, "B3 semaphore busy: the lines wait (no write, no flag)");
    kd_busy = 0; kd_frames(4);
    MCHECK(kd_is(KB_LINE(0, 0), "4m") && kd_is(KB_LINE(1, 2), "1m") && W32(0x1e2e980) == 1, "B4 semaphore free: Open Key 4m / 1m, redraw asked");
    W32(0x1e2e980) = 0; kd_frames(8);
    MCHECK(W32(0x1e2e980) == 0 && kd_is(KB_LINE(0, 0), "4m"), "B5 once per change: no second rewrite or redraw");
    /* d39b: a track list's KEY column ("9A - 128.0 bpm"), AS EXPORTED in the KEY category, every frame */
    kd_rec(KB_LINE(0, 4), 7, "9A - 128.0 bpm"); kd_rec(KB_LINE(0, 5), 4, "Am - Intro Mix"); kd_rec(KB_LINE(0, 6), 7, "Xm - 128.0 bpm");
    kd_rec(KB_LINE(1, 0), 15, "2A");
    kd_rec(KB_LINE(1, 1), 13, "140.0 bpm - 8A"); kd_rec(KB_LINE(1, 2), 52, "128 bpm - 2A"); kd_rec(KB_LINE(1, 3), 13, "140.0 bpm - Intro");
    mk_choose(6, -1);                                            /* OPEN KEY -> CLASSIC */
    kd_frames(2);
    MCHECK(kd_is(KB_LINE(1, 1), "140.0 bpm - Am") && kd_is(KB_LINE(1, 2), "128 bpm - Ebm") && kd_is(KB_LINE(1, 3), "140.0 bpm - Intro")
           && KLOG("KEYS_BRW side 1 row 1 kind 13 second 0 '140.0 bpm - 8A' -> '140.0 bpm - Am'"),
           "B6b sorted by BPM: the KEY column line '140.0 bpm - 8A' (kinds 13 / 52, HW d39b) gets its trailing key: 'Am'; '... - Intro' left alone");
    MCHECK(kd_is(KB_LINE(0, 4), "Em - 128.0 bpm") && kd_is(KB_LINE(0, 5), "Am - Intro Mix") && kd_is(KB_LINE(0, 6), "Xm - 128.0 bpm") && kd_is(KB_LINE(1, 0), "Ebm") &&
           W32(0x1e2e980) == 1 && KLOG("KEYS_BRW side 0 row 4 kind 7 second 0 '9A - 128.0 bpm' -> 'Em - 128.0 bpm'"),
           "B6 menu CLASSIC: a KEY column line '9A - 128.0 bpm' (any kind) becomes 'Em - 128.0 bpm', logged with its kind; a title 'Am - Intro Mix' and a non-key left alone");
    W32(0x1e2e980) = 0;
    { typedef int (*df)(int, uint32_t *); uint32_t o = 0; k_set("9A"); ((df)(uintptr_t)0x11c6cc)(77, &o); }   /* the export spells 9A as '9A' */
    mk_choose(6, -2);                                            /* CLASSIC -> AS EXPORTED */
    kd_frames(2);
    MCHECK(kd_is(KB_LINE(1, 0), "Ebm") && kd_is(KB_LINE(0, 0), "F#m") && kd_is(KB_LINE(0, 4), "9A - 128.0 bpm"),
           "B7 AS EXPORTED: the KEY category keeps stock's classic names (Ebm, not the export's 'Ebmin'); the KEY column shows the export's own '9A'");
    mk_choose(6, 1);                                             /* AS EXPORTED -> CAMELOT */
    kd_frames(4);
    { int u0 = kd_upd[0]; kd_rec(KD_GUI(0), 15, "Abm"); kd_rec(KD_LINE(0), 15, "Abm");
      int f1 = 0; while (f1 < 4 && !kd_is(KD_GUI(0), "1A")) { kd_frames(1); f1++; }
      MCHECK(kd_is(KD_GUI(0), "1A") && kd_is(KD_LINE(0), "1A") && kd_upd[0] == u0 + 1 && f1 >= 1 && f1 <= 4,
             "D15 a new load (Abm) shows 1A within 4 frames, one rewrite (d39c: every 4th frame again, as d36-d39; d39b every frame flickered more)"); }
    /* issue #1: the notation is on first, the rows are filled later (CAMELOT from here on); Unicode sharp / flat */
    for (int sd = 0; sd < 2; sd++) for (int r = 0; r < 9; r++) kd_rec(KB_LINE(sd, r), 15, "");
    kd_frames(32); W32(0x1e2e980) = 0; p0 = kd_pol_n; s0 = kd_sig_n;
    kd_rec(KB_LINE(0, 0), 15, "F#m"); kd_rec(KB_LINE(0, 1), 4, "Am - Intro Mix"); kd_rec(KB_LINE(0, 2), 7, "Em - 128.0 bpm"); kd_rec(KB_LINE(1, 8), 13, "140.0 bpm - Ebm");
    *(uint16_t *)(uintptr_t)(KB_LINE(1, 8) + 34 + 2 * 13) = 0x266d;                             /* the flat as U+266D */
    kd_frames(32);
    MCHECK(kd_is(KB_LINE(0, 0), "11A") && kd_is(KB_LINE(0, 2), "9A - 128.0 bpm") && kd_is(KB_LINE(1, 8), "140.0 bpm - 2A") && kd_is(KB_LINE(0, 1), "Am - Intro Mix") &&
           W32(0x1e2e980) == 1 && kd_pol_n == p0 + 1 && kd_sig_n == s0 + 1 && !kd_held, "B8 rows filled after CAMELOT was chosen (issue #1) follow within 32 frames, redraw asked once, a title left alone");
    W32(0x1e2e980) = 0; kd_frames(200);
    MCHECK(W32(0x1e2e980) == 0 && kd_pol_n == p0 + 1, "B9 a list at rest: no more writes, redraws or semaphore calls");
    { static const struct { char t[4]; int at; uint16_t w; const char *want; } U[] = { {"F#m",1,0x266f,"11A"}, {"Ebm",1,0x266d,"2A"}, {"Bb",1,0x266d,"6B"}, {"C#",1,0x266f,"3B"}, {"Am",1,0x266d,NULL} };
      typedef int (*df)(int, uint32_t *); int good = 1;
      for (unsigned i = 0; i < 5; i++) { k_set(U[i].t); k_dbobj[U[i].at] = U[i].w; uint32_t o = 0; ((df)(uintptr_t)0x11c6cc)(90 + (int)i, &o);
          if (i < 4) good &= u16eq(o, U[i].want); else good &= u16eq(o, "4B"); }
      MCHECK(good, "D16 the Unicode sharp / flat (U+266F, U+266D) from the export: F, E, B, C with a sign are 11A, 2A, 6B, 3B; A flat is 4B"); }
    { kd_rec(KD_GUI(0), 15, "F#m"); kd_rec(KD_LINE(0), 15, "F#m"); *(uint16_t *)(uintptr_t)(KD_GUI(0) + 36) = 0x266f; *(uint16_t *)(uintptr_t)(KD_LINE(0) + 36) = 0x266f;
      kd_frames(8); int a = kd_is(KD_GUI(0), "11A"); mk_choose(6, -1); kd_frames(8);
      MCHECK(a && *(uint16_t *)(uintptr_t)(KD_GUI(0) + 34) == 'F' && *(uint16_t *)(uintptr_t)(KD_GUI(0) + 36) == 0x266f && *(uint16_t *)(uintptr_t)(KD_LINE(0) + 36) == 0x266f,
             "D17 a deck with the Unicode sharp: 11A in CAMELOT, its own text again in AS EXPORTED"); }
    MCHECK(KLOG("CORE_READY"), "M4 core ready");
    system("grep KEYS /dev/shm/rrmods/rrmods.log | cut -c1-200");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
