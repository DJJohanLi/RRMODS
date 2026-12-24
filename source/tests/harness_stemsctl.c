/* harness_stemsctl.c -- XDJ-RR Mods bench: harness mode `stemsctl` (d30 step 6, the stems
 * controls). Included by harness.c just before main(); kept apart so harness.c stays under the
 * 256 KB source-file limit of tools/check_no_secrets.sh.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

/* d30 step 6 (stemsctl): two ui::Player objects (vtable 0x470ea8, channel at +0x26, innards at
 * +0x138) and their PlayerInnards (vtable 0x471248, pad mode +0x74, beat loop page +0x79, held-pad
 * list +0x7c); a LedStat as UiObjectManager::init makes it (59 rows x 2 channels, 100 records) */
static uint32_t sc_pl[2][0x480 / 4], sc_inn[2][160 / 4];
static uint16_t sc_tbl[59 * 2];
static uint8_t  sc_recs[100 * 44], sc_ls[24];
#define SC_MODE(d) (*(volatile int32_t *)((char *)sc_inn[d] + 0x74))
#define SC_PAGE(d) (*(volatile uint8_t *)((char *)sc_inn[d] + 0x79))
#define SC_LIST(d) (*(volatile uint32_t *)((char *)sc_inn[d] + 0x7c))
static void sc_objects(void)
{
    for (int d = 0; d < 2; d++) {
        sc_pl[d][0] = 0x470ea8; ((uint8_t *)sc_pl[d])[0x26] = (uint8_t)(d + 1); sc_pl[d][0x138 / 4] = (uint32_t)(uintptr_t)sc_inn[d];
        sc_inn[d][0] = 0x471248; ((uint8_t *)sc_inn[d])[0x26] = (uint8_t)(d + 1);
        SC_LIST(d) = (uint32_t)(uintptr_t)sc_inn[d] + 0x7c; *(uint32_t *)((char *)sc_inn[d] + 0x80) = SC_LIST(d);
    }
}
/* like uif::LedStat::setLedState / setLedState_Color: make the record if there is none */
static void sc_set(unsigned id, unsigned ch, int state, int rgb)
{
    uint16_t *ix = &sc_tbl[2 * id + ch - 1], *cnt = (uint16_t *)(sc_ls + 4);
    if (!*ix) { uint8_t *r = sc_recs + *cnt * 44; memset(r, 0, 44); *(uint32_t *)r = id; *(uint32_t *)(r + 4) = ch; *ix = ++*cnt; }
    uint8_t *r = sc_recs + (*ix - 1) * 44;
    *(int *)(r + 16) = state; memset(r + 40, rgb ? 0xff : 0, 3);
}
static volatile int g_sc_stock_calls;
static void s_uiled(void *pl, void *ls)
{   /* fake stock ui::Player::checkLedStat: the lit pad-mode LED, pad 1 lit in hot cue mode, pad 3 in beat loop mode */
    (void)ls; g_sc_stock_calls++;
    int d = ((uint8_t *)pl)[0x26] - 1; unsigned ch = (unsigned)d + 1;
    int m = SC_MODE(d);
    sc_set(m <= 1 ? 13 : m == 2 ? 14 : m == 3 ? 15 : 16, ch, 1, 0);
    if (m <= 1) sc_set(17, ch, 1, 1);
    if (m == 2) sc_set(19, ch, 2, 1);
}
static void sc_refresh(int d)
{   /* like uif::LedManager::refStates: clear, time, then PlayerSkeleton::onLedStatAsked -> vtable +0x58 */
    memset(sc_tbl, 0, sizeof sc_tbl); memset(sc_recs, 0, sizeof sc_recs);
    *(uint16_t *)(sc_ls + 4) = 0; *(uint32_t *)sc_ls = (uint32_t)hms();
    *(uint32_t *)(sc_ls + 8) = (uint32_t)(uintptr_t)sc_recs; *(uint16_t *)(sc_ls + 12) = 59; *(uint16_t *)(sc_ls + 14) = 2;
    *(uint32_t *)(sc_ls + 16) = (uint32_t)(uintptr_t)sc_tbl;
    ((void (*)(void *, void *))(uintptr_t)W32(0x470f00))(sc_pl[d], sc_ls);
}
static int sc_led(unsigned id, unsigned ch) { uint16_t ix = sc_tbl[2 * id + ch - 1]; return ix ? *(int *)(sc_recs + (ix - 1) * 44 + 16) : 99; }
static int sc_rgb(unsigned id, unsigned ch) { uint16_t ix = sc_tbl[2 * id + ch - 1]; return ix ? sc_recs[(ix - 1) * 44 + 40] : -1; }
static char sc_buf[2][64];
static const char *sc_pads(int d)
{   /* after a refresh: "p1 p2 p3 p4 | hc bl sl bj" (99 = no record) */
    static int w; w ^= 1; unsigned ch = (unsigned)d + 1;
    snprintf(sc_buf[w], sizeof sc_buf[w], "%d %d %d %d | %d %d %d %d", sc_led(17, ch), sc_led(18, ch), sc_led(19, ch), sc_led(20, ch),
             sc_led(13, ch), sc_led(14, ch), sc_led(15, ch), sc_led(16, ch));
    return sc_buf[w];
}
/* d30 step 7: BEAT LOOP over 1 s, refreshed every 10 ms: 1 = the heartbeat (lit about a quarter
 * of the time, two pulses), 0 = never lit, -1 = anything else (e.g. steady) */
static int sc_hb(int d)
{
    int on = 0, pulses = 0, prev = 0;
    for (int i = 0; i < 100; i++) {
        sc_refresh(d);
        int l = sc_led(14, (unsigned)d + 1) == 1;
        if (l && !prev) pulses++;
        prev = l; on += l;
        usleep(10000);
    }
    if (!on) return 0;
    return on >= 12 && on <= 40 && pulses >= 2 && pulses <= 3 ? 1 : -1;
}
/* sc_pads with the BEAT LOOP field as x (it beats while a stem is muted) */
static const char *sc_pads_x(int d)
{
    const char *p = sc_pads(d);
    static char o[64]; snprintf(o, sizeof o, "%s", p);
    char *bar = strchr(o, '|');
    if (bar) { char *f = strchr(bar + 2, ' '); if (f) { f++; char *e = strchr(f, ' '); if (e) { memmove(f + 1, e, strlen(e) + 1); *f = 'x'; } } }
    return o;
}
/* the player's own BEAT LOOP / HOT CUE press (PlayerInnards::onPhysicalKey 0x27ab30) */
static void sc_stock_key(const uint8_t *k)
{
    unsigned id = k[8] | k[9] << 8, ch = k[10], op = k[11] & 15;
    if ((ch != 1 && ch != 2) || op != 0) return;
    int d = (int)ch - 1, empty = SC_LIST(d) == (uint32_t)(uintptr_t)sc_inn[d] + 0x7c;
    if (id == 0x4113) { if (SC_MODE(d) == 2) SC_PAGE(d) ^= 1; else if (empty) SC_MODE(d) = 2; }
    if (id == 0x4112 && empty) SC_MODE(d) = 0;
}

/* d30 step 12: the heartbeat needs the timing check confirmed, so a JuceALSA-named thread plays
 * deck 1 (named before its first call: learned at the next 1 s scan) until STEMS_SYNC confirms */
static volatile int g_sc_stop;
static void *sc_juce(void *a)
{
    (void)a; prctl(PR_SET_NAME, "JuceALSA", 0, 0, 0);
    usleep(1300000);
    uint32_t p = 44100;
    for (int i = 0; i < 400 && !g_sc_stop; i++) p = stm_play(0, p > 300000 ? 44100 : p, 512 * 20, 1, 4000);
    return NULL;
}
static int sc_confirm(void)
{
    FILE *l = popen("grep -c 'STEMS_SYNC deck 1 confirmed' /dev/shm/rrmods/rrmods.log", "r"); int n0 = 0, n = 0;
    if (l) { if (fscanf(l, "%d", &n0) != 1) n0 = 0; pclose(l); }
    g_sc_stop = 0; pthread_t t; pthread_create(&t, NULL, sc_juce, NULL);
    for (int i = 0; i < 80 && n <= n0; i++) {
        usleep(100000);
        l = popen("grep -c 'STEMS_SYNC deck 1 confirmed' /dev/shm/rrmods/rrmods.log", "r");
        if (l) { if (fscanf(l, "%d", &n) != 1) n = 0; pclose(l); }
    }
    g_sc_stop = 1; pthread_join(t, NULL);
    return n > n0;
}

static int run_stemsctl(void)
{
    int fails = 0;
    /* d30 step 6: the stems controls (BEAT LOOP long press, pads, LEDs) */
    #define CTLQ(pat) (system("grep -q -E -- '" pat "' /dev/shm/rrmods/rrmods.log") == 0)
    #define LASTM(pat) (system("grep 'STEMS_MUTE deck 1' /dev/shm/rrmods/rrmods.log | tail -1 | grep -q -E -- '" pat "'") == 0)
    #define CTLN(pat) ({ int n_ = 0; FILE *l_ = popen("grep -c -E -- '" pat "' /dev/shm/rrmods/rrmods.log", "r"); if (l_) { if (fscanf(l_, "%d", &n_) != 1) n_ = 0; pclose(l_); } n_; })
    stm_engine(1); g_stm_noise = 1;                            /* step 12: noise per pos, so the timing check can lock (sc_confirm) */
    sc_objects(); sc_inn[1][0] = 0x471240;                     /* deck 2: innards not as expected */
    g_onkey_extra = sc_stock_key;
    typedef int (*okf5)(void *, void *);
    static uint8_t kb5[40];
    #define SKEY(id, ch, op) do { okf5 ok_ = (okf5)(uintptr_t)W32(0x4771d4); memset(kb5, 0, sizeof kb5); kb5[8] = (id) & 0xff; kb5[9] = (id) >> 8; \
        kb5[10] = (ch); kb5[11] = (op); ok_((void *)0x1234, kb5); } while (0)
    #define SCREC(d) (*(volatile uint32_t *)(uintptr_t)(0x1e291a4 + 0x1610 + (d) * 0x5c))
    #define SCLOAD(d, id, rel) do { SCREC(d) = 7; usleep(300000); snprintf(g_stm_path[d], sizeof g_stm_path[d], SB_ROOT "%s", rel); \
        *(volatile uint8_t *)(uintptr_t)(0x1e291a4 + 0x1610 + (d) * 0x5c + 9) = 2; \
        *(volatile uint32_t *)(uintptr_t)(0x1e291a4 + 0x1610 + (d) * 0x5c + 12) = (id); SCREC(d) = 18; usleep(700000); } while (0)
    SCREC(0) = 1; SCREC(1) = 1;
    sb_build();
    map_page(0x47000);                                         /* d36: playBeatJump's two stock words for the jump module */
    { uint32_t w[2] = { 0xe92d41f0, 0xe1a05001 }; memcpy((void *)0x476fc, w, sizeof w); }
    SETCFG("rrfx = on\nstems = on\nstems_media = " SB_ROOT "\nbrowse = off\njump = on\njump_remember = off\n");   /* d36: jump on too (its page LEDs chain on the stems hook) */
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(500000);
    MCHECK(CTLQ("STEMS on \\(d30 step [0-9]+\\).*controls: hold BEAT LOOP 500 ms") && W32(0x470f00) != 0x26e618 && W32(0x4771d4) != 0x2ef118,
           "C1 stems on: ui::Player::checkLedStat and KeyManager::onKey hooked");
    sc_refresh(0); sc_refresh(1); usleep(400000);
    MCHECK(CTLQ("STEMS_CTL deck 1 player found \\(pad mode 0\\)") && CTLQ("STEMS_CTL deck 2 refused: ui::Player / PlayerInnards not as expected") &&
           g_sc_stock_calls == 2, "C2 deck 1's player found (identity checks); deck 2's innards not as expected: refused (stock calls still made)");
    sc_refresh(0);
    MCHECK(!strcmp(sc_pads(0), "1 99 99 99 | 1 99 99 99"), "C3 nothing changed: the LEDs are exactly stock (hot cue mode: pad 1 and HOT CUE lit)");
    usleep(600000);
    MCHECK(CTLQ("JUMP page LEDs: through the stems module.s LED hook") && !CTLQ("JUMP page LEDs refused"), "C3b d36: the beat jump page LEDs chain on the stems LED hook (one slot patch)");
    int c = g_onkey_calls;
    SKEY(0x4113, 1, 0); usleep(700000); SKEY(0x4113, 1, 2);
    MCHECK(CTLQ("STEMS_CTL deck 1 BEAT LOOP held: no stems for this track \\(stock\\)") && SC_MODE(0) == 2 && g_onkey_calls == c + 2,
           "C4 no bank on deck 1 yet: a long press is stock (the player's press made beat loop mode)");
    SKEY(0x4113, 2, 0); usleep(700000); SKEY(0x4113, 2, 2);
    MCHECK(SC_MODE(1) == 2 && CTLN("STEMS_CTL deck 2") == 1, "C5 deck 2 refused: long press = stock, no line");
    SCLOAD(0, 982, "/usb1/sda1/Contents/x/T4_wav48.wav");
    MCHECK(CTLQ("STEMS_MIX deck 1 ready: WAV 48 kHz"), "C6 deck 1 loaded with the WAV bank");
    MCHECK(sc_confirm(), "C6b deck 1 played (a JuceALSA thread): the timing check confirms");
    SC_MODE(0) = 0; c = g_onkey_calls;
    SKEY(0x4113, 1, 0); usleep(200000); SKEY(0x4113, 1, 2); usleep(500000);
    MCHECK(SC_MODE(0) == 2 && !CTLQ("stems mode on") && g_onkey_calls == c + 2, "C7 a short press of BEAT LOOP: exactly stock (beat loop mode)");
    SC_MODE(0) = 0; SC_PAGE(0) = 0; c = g_onkey_calls;
    SKEY(0x4113, 1, 0); usleep(250000);
    MCHECK(SC_MODE(0) == 2, "C8 the press reaches the player at once (way A): beat loop mode while held");
    SKEY(0x4113, 1, 1); usleep(300000); long t_in = hms(); SKEY(0x4113, 1, 2);
    MCHECK(CTLQ("STEMS_CTL deck 1 stems mode on \\(BEAT LOOP held 500 ms\\): pad mode 0 page 0 put back \\(the press made it 2 / 0\\)") &&
           SC_MODE(0) == 0 && SC_PAGE(0) == 0 && g_onkey_calls == c + 3, "C9 held 500 ms: stems mode; pad mode put back to hot cue (guarded); press, hold and release reached the player");
    {   /* the entry animation as a sequence of lit patterns (state 1), sampled every 5 ms for 1 s */
        char seq[256] = "", last[8] = "";
        while (hms() - t_in < 1000) {
            sc_refresh(0);
            char cur[8]; for (int p = 0; p < 4; p++) cur[p] = sc_led(17 + p, 1) == 1 ? '1' : '0'; cur[4] = 0;
            if (strcmp(cur, last) && strlen(seq) < 240) { strcat(seq, cur); strcat(seq, " "); strcpy(last, cur); }
            usleep(5000);
        }
        printf("    entry patterns: %s\n", seq);
        MCHECK(strstr(seq, "0100 0010 0001 1111 0000 1111 0000 1110") != NULL && sc_led(14, 1) == 1 && sc_led(13, 1) == 0 && sc_led(16, 1) == 1,
               "C10 entry: the pads chase 2-3-4 (1 before the first sample), blink twice, then show the state; BEAT LOOP and BEAT JUMP lit (step 8: stems mode), HOT CUE off");
    }
    sc_refresh(0);
    MCHECK(!strcmp(sc_pads(0), "1 1 1 99 | 0 1 99 1") && sc_rgb(17, 1) == 0xff && sc_rgb(14, 1) == 0, "C11 after the animation: pads 1-3 lit (all stems play), pad 4 off (no bypass); pad RGB ff, mode LED RGB 0");
    c = g_onkey_calls;
    SKEY(0x4117, 1, 0); SKEY(0x4117, 1, 2);
    sc_refresh(0);
    MCHECK(g_onkey_calls == c && LASTM("vocal MUTED, drums on, harmonics on \\(pad 1: vocal muted\\)$") &&
           !strcmp(sc_pads_x(0), "0 1 1 99 | 0 x 99 1") && sc_hb(0) == 1, "C12 pad 1: vocal muted, press and release kept from the player; pad 1 off, BEAT LOOP beats (heartbeat)");
    SKEY(0x4119, 1, 0); SKEY(0x4119, 1, 2); SKEY(0x4118, 1, 0); SKEY(0x4118, 1, 2); SKEY(0x4118, 1, 0); SKEY(0x4118, 1, 2);
    sc_refresh(0);
    MCHECK(LASTM("vocal MUTED, drums MUTED, harmonics on \\(pad 2: harmonics on\\)$") && !strcmp(sc_pads_x(0), "0 1 99 99 | 0 x 99 1") && CTLQ("pad 3: drums muted"),
           "C13 pad 3 mutes drums (pad 3 off: no record, as stock leaves an unlit pad), pad 2 twice = harmonics muted and back on: only harmonics heard");
    SKEY(0x411a, 1, 0); SKEY(0x411a, 1, 2);
    int lit = 0, dark = 0;                                /* step 11: pad 4 blinks (250 ms) while bypass is on */
    for (int i = 0; i < 4; i++) { sc_refresh(0); const char *q = sc_pads(0);
        if (!strcmp(q, "0 1 99 1 | 0 1 99 1")) lit++; else if (!strcmp(q, "0 1 99 99 | 0 1 99 1")) dark++; usleep(130000); }
    MCHECK(lit && dark && LASTM("vocal MUTED, drums MUTED, harmonics on; BYPASS on \\(full mix heard\\) \\(pad 4: bypass on\\)$"),
           "C14 pad 4: bypass (full mix, stock untouched), the mutes kept and shown; pad 4 blinks (step 11); BEAT LOOP steady");
    SKEY(0x411a, 1, 0); SKEY(0x411a, 1, 2);
    MCHECK(LASTM("vocal MUTED, drums MUTED, harmonics on \\(pad 4: bypass off\\)$"), "C15 pad 4 again: bypass off, the kept mutes apply again");
    SKEY(0x4119, 1, 0);                                   /* pad 3 held across the exit: a stems press (drums back on) */
    c = g_onkey_calls;
    SKEY(0x4112, 1, 0); SKEY(0x4112, 1, 2);
    sc_refresh(0);
    MCHECK(CTLQ("STEMS_CTL deck 1 stems mode off \\(HOT CUE pressed; kept: the deck is in that mode already, page unchanged\\)") && g_onkey_calls == c && SC_MODE(0) == 0 &&
           LASTM("vocal MUTED, drums on, harmonics on \\(pad 3: drums on\\)$") && !strcmp(sc_pads_x(0), "1 99 99 99 | 1 x 99 99") && sc_hb(0) == 1,
           "C16 HOT CUE leaves stems mode; the deck is in hot cue mode already, so press and release are kept (d30 run 3: no flip to page 2); mutes stay; pads stock again, BEAT LOOP beats");
    c = g_onkey_calls; SKEY(0x4119, 1, 2);
    MCHECK(g_onkey_calls == c && LASTM("\\(pad 3: drums on\\)$"), "C17 the release of a pad pressed in stems mode stays ours after the exit (press ownership)");
    c = g_onkey_calls; SKEY(0x4118, 1, 0); SKEY(0x4118, 1, 2);
    MCHECK(g_onkey_calls == c + 2 && LASTM("\\(pad 3: drums on\\)$"), "C18 out of stems mode the pads are the player's");
    SC_MODE(0) = 2; SC_PAGE(0) = 1;
    SKEY(0x4118, 1, 0);                                   /* a stock pad press, held across the entry */
    SKEY(0x4113, 1, 0); usleep(700000); SKEY(0x4113, 1, 2);
    MCHECK(CTLQ("pad mode 2 page 1 put back \\(the press made it 2 / 0\\)") && SC_MODE(0) == 2 && SC_PAGE(0) == 1,
           "C19 long press in beat loop mode: the page flip is undone (page 1 again)");
    c = g_onkey_calls; SKEY(0x4118, 1, 2);
    MCHECK(g_onkey_calls == c + 1 && LASTM("\\(pad 3: drums on\\)$"), "C20 the release of a stock pad press goes to the player after the entry");
    SKEY(0x411a, 1, 0); SKEY(0x411a, 1, 2);               /* step 11: bypass on, then leave stems mode: it stays on */
    MCHECK(LASTM("BYPASS on \\(full mix heard\\) \\(pad 4: bypass on\\)$"), "C20b pad 4 in stems mode again: bypass on");
    SKEY(0x4113, 1, 0); SKEY(0x4113, 1, 2); usleep(700000);
    MCHECK(LASTM("BYPASS on \\(full mix heard\\) \\(pad 4: bypass on\\)$") && !CTLQ("stems mode left"),
           "C21b step 11: leaving stems mode keeps bypass on (the sound does not change, no new mute line)");
    MCHECK(CTLQ("stems mode off \\(BEAT LOOP pressed; kept: the deck is in that mode already, page unchanged\\)") && CTLN("stems mode on") == 2 && SC_PAGE(0) == 1,
           "C21 BEAT LOOP in stems mode (the deck in beat loop mode) leaves it and keeps the page (step 8); no re-entry from that press");
    uint32_t lst = SC_LIST(0); SC_LIST(0) = 0x1234; SC_MODE(0) = 0;      /* a pad held: the player ignores the mode key */
    SKEY(0x4113, 1, 0); usleep(700000); SKEY(0x4113, 1, 2);
    MCHECK(CTLQ("pad mode 0 page [01] unchanged by the press") && SC_MODE(0) == 0, "C22 a pad held: the player changes nothing, so nothing is put back");
    SC_LIST(0) = lst;
    SKEY(0x4112, 1, 0); SKEY(0x4112, 1, 2);              /* leave stems mode first */
    SC_MODE(0) = 0; SKEY(0x4113, 1, 0); usleep(100000); SC_MODE(0) = 3; usleep(600000); SKEY(0x4113, 1, 2);
    MCHECK(CTLQ("pad mode 3 page 0 NOT put back \\(before 2 / 0, expected 2 / 1\\)|pad mode 3 page [01] NOT put back") && SC_MODE(0) == 3,
           "C23 the mode moved some other way during the hold: not touched (guard), stems mode still on");
    c = g_onkey_calls; SKEY(0x4112, 1, 0); SKEY(0x4112, 1, 2);
    MCHECK(CTLQ("\\(HOT CUE pressed; passed to the player\\)") && g_onkey_calls == c + 2,
           "C23b HOT CUE in stems mode while the deck is in slip loop mode: another mode, so the player gets it as before");
    {   int on0 = CTLN("stems mode on"); g_msg_sleep_ms = 900; SC_MODE(0) = 0;      /* the message thread is busy when the 500 ms are over */
        SKEY(0x4113, 1, 0); usleep(800000); SKEY(0x4113, 1, 2); SKEY(0x4113, 1, 0); SKEY(0x4113, 1, 2); usleep(1200000); g_msg_sleep_ms = 0;
        MCHECK(CTLQ("STEMS_CTL deck 1 long press came too late \\(a newer press") && CTLN("stems mode on") == on0,
               "C23c BEAT LOOP pressed again before a busy message thread runs the long press: that one is void, the new press is the player's"); }
    SC_MODE(0) = 0; SKEY(0x4113, 1, 0); usleep(700000); SKEY(0x4113, 1, 2);       /* stems mode on again for C24 */
    SCLOAD(0, 981, "/usb1/sda1/Contents/x/T1_wav44.wav");
    usleep(300000);
    SCLOAD(0, 982, "/usb1/sda1/Contents/x/T4_wav48.wav");     /* step 12: the WAV bank last (its timing locks on the noise; C26b) */
    SC_MODE(0) = 0; sc_refresh(0);
    MCHECK(CTLQ("STEMS_CTL deck 1 stems mode off \\(track load\\)") && LASTM("vocal on, drums on, harmonics on \\(track load: mutes reset\\)$") && !strcmp(sc_pads(0), "1 99 99 99 | 1 99 99 99"),
           "C24 a track load: stems mode off, mutes reset (all heard), LEDs stock");
    sc_refresh(0);
    MCHECK(sc_hb(0) == 0, "C25 no stem muted: BEAT LOOP dark (hot cue mode), no heartbeat");
    SETCFG("rrfx = on\nstems = on\nstems_media = " SB_ROOT "\nbrowse = off\nstems_mute = vocal\n"); usleep(600000);
    MCHECK(LASTM("vocal MUTED, drums on, harmonics on \\(test setting stems_mute\\)$") && CTLQ("STEMS_MUTE deck 1: vocal MUTED, drums on, harmonics on \\(test setting stems_mute\\)"),
           "C26 the test setting stems_mute sets the same mutes");
    MCHECK(sc_hb(0) == 0, "C26a step 12: muted, but the new load's timing is not confirmed yet (stock heard): no heartbeat");
    MCHECK(sc_confirm() && sc_hb(0) == 1, "C26b muted again, timing confirmed: the heartbeat outside stems mode");
    SCREC(0) = 6; usleep(600000);
    MCHECK(LASTM("vocal on, drums on, harmonics on \\(track unloaded: mutes reset\\)$") && sc_hb(0) == 0,
           "C26c the track leaves the deck (unloaded, e.g. the stick pulled): mutes cleared, BEAT LOOP stops beating at once (d30 run 2)");
    MCHECK(CTLQ("CORE_READY") && !CTLQ("STEMS refused"), "C27 core ready, module on");
    system("grep -E 'STEMS_(CTL|MUTE)' /dev/shm/rrmods/rrmods.log | cut -c1-200");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
