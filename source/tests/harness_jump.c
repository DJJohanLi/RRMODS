/* harness_jump.c -- XDJ-RR Mods bench: harness modes `jump`, `jump_refused`, `jump_far_refused` and `jump_far_direct` (d35: beat jump page 3,
 * src/mods/jump). Included by harness.c after harness_stemsctl.c (it reuses that file's two fake
 * ui::Players and PlayerInnards).
 *
 * The fake player key code does what PlayerInnards::onPhysicalKey / onKey_Pad do for the pad-mode keys
 * and pads in beat jump mode (mode 4: BEAT JUMP flips the page byte +0x7b; else it sets mode 4 when no
 * pad is held; a pad calls DjEngineIF::playBeatJump with -1 / +1 / -2 / +2, or -4 / +4 / -8 / +8 on
 * page 2). playBeatJump is a fake behind its two stock words at 0x476fc; it records who called it.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static volatile int jb_calls, jb_stock, jb_ch, jb_n, jb_ret = 1;
static volatile uint32_t jb_dj;
static volatile int jb_in_stock;
static int s_bj(void *dj, int ch, int n)
{
    jb_calls++; jb_ch = ch; jb_n = n; jb_dj = (uint32_t)(uintptr_t)dj;
    if (jb_in_stock) jb_stock++;
    return jb_ret;
}
#define JB_PAGE(d) (*(volatile uint8_t *)((char *)sc_inn[d] + 0x7b))
static void jb_stock_key(const uint8_t *k)
{
    unsigned id = k[8] | k[9] << 8, ch = k[10], op = k[11] & 15;
    if ((ch != 1 && ch != 2) || op != 0) return;
    int d = (int)ch - 1, empty = SC_LIST(d) == (uint32_t)(uintptr_t)sc_inn[d] + 0x7c;
    if (id == 0x4114) { if (SC_MODE(d) == 4) JB_PAGE(d) ^= 1; else if (empty) SC_MODE(d) = 4; }
    if (id == 0x4112 && empty) SC_MODE(d) = 0;
    if (id == 0x4113 && empty) SC_MODE(d) = 2;
    if (id >= 0x4117 && id <= 0x411a && SC_MODE(d) == 4) {
        static const int B[8] = { -1, 1, -2, 2, -4, 4, -8, 8 };
        uint32_t dj = *(uint32_t *)((char *)sc_inn[d] + 0x30);
        jb_in_stock = 1;
        ((int (*)(void *, int, int))(uintptr_t)0x476fc)((void *)(uintptr_t)dj, ((uint8_t *)sc_inn[d])[0x26] == 2, B[id - 0x4117 + 4 * (JB_PAGE(d) != 0)]);
        jb_in_stock = 0;
    }
}


/* d37: the page 4 direct jump. A fake PlayEngine (cell 0x10d68b0, Players at +12 / +16) with two fake
 * playengine::Players (vtable 0x3c9a70, +200 = itself so the stock first word `ldr r0, [r0, #200]` keeps
 * it), and fakes behind the stock words of the calls the module makes. Track: 400 beats at 140.00 BPM. */
static uint32_t jf_pe[8], jf_vec[2], jf_pl[2][1024], jf_bp[8], jf_beats[400][2], jf_qc[2][4], jf_e9c[2][4];
static volatile long jf_len = 180L * 44100, jf_set_pos = -1;
static volatile int jf_set_calls, jf_set_flag = -1, jf_set_ch = -1, jf_grid = 1;
/* d38: a clock-driven position: base + rate x (now - t0) while playing, held until hold_until */
static volatile long jf_base[2], jf_t0[2], jf_hold[2], jf_stall_ms, jf_pend_at[2], jf_pend_to[2];
static volatile double jf_rate = 44.1, jf_rate2 = 44.1;  /* d39b: deck 2 has its own rate and play flag (the phase reference) */
static volatile int jf_play2 = 1;
static volatile int jf_play = 1, jf_loop, jf_rsv, jf_bj_calls, jf_bj_n, jf_bj_ret = 1, jf_bj_reserve;
static volatile int jf_noland;
static volatile long jf_jsum, jf_pend_n[2];                /* replay: the sum of landed jumps; the waiting jump's size */
/* The timing harness advances simulated player time explicitly. Slow samples still take
 * 2 ms on that clock, but QEMU scheduling and log searches cannot change the result. */
static void (*jf_clock)(long);
static void (*jf_step)(int);
static long jf_time = 1000000, jf_sample = 1000020, jf_poll = 1000250;
static long jf_ms(void)
{
    if (jf_clock) return jf_time;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}
static void jf_advance(long ms) { jf_time = ms; jf_clock(ms); }
static void jf_wait(unsigned us)
{
    if (!jf_clock) { usleep(us); return; }
    long end = jf_time + (us + 999) / 1000;
    while (jf_sample <= end || jf_poll <= end) {
        int poll = jf_poll <= jf_sample;
        long at = poll ? jf_poll : jf_sample;
        if (at > jf_time) jf_advance(at);
        jf_step(poll);
        if (poll) jf_poll += 250;
        else jf_sample = jf_time + 20;
    }
    if (end > jf_time) jf_advance(end);
}
static double jf_block_time(void)
{
    if (jf_clock) return (double)(jf_time % 100000000);
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)(ts.tv_sec % 100000) * 1000.0 + (double)ts.tv_nsec / 1e6;
}
static long jf_now_pos(int c)
{
    long now = jf_ms();
    if (jf_pend_at[c] && now >= jf_pend_at[c]) { jf_base[c] = jf_pend_to[c]; jf_t0[c] = jf_pend_at[c]; jf_hold[c] = jf_pend_at[c] + jf_stall_ms; jf_pend_at[c] = 0; jf_jsum += jf_pend_n[c]; }
    if (!(c ? jf_play2 : jf_play)) return jf_base[c];
    long from = jf_hold[c] > jf_t0[c] ? jf_hold[c] : jf_t0[c];
    return now <= from ? jf_base[c] : jf_base[c] + (long)((c ? jf_rate2 : jf_rate) * (double)(now - from));
}
static void jf_put(int c, long pos, long stall) { long now = jf_ms(); jf_base[c] = pos; jf_t0[c] = now; jf_hold[c] = now + stall; }
#define jf_pos_set(c, v) jf_put((c), (v), 0)
static int jf_ch(void *pl) { return pl == jf_pl[1] ? 1 : 0; }
/* d39c: unit-like position noise (bench switch jf_noise, on for every follower check). The bench's own
 * positions are exact; the unit's are not (d39b run 1: rates over 300 ms spread +-0.5 % at one tempo,
 * the line and the other deck agreed within about +-6 ms, the 1 % rate check after the landing refused
 * 15 of 70 runs). Model (*unconfirmed*, fitted to those figures): GETPOS gives the position at the start
 * of the current audio block of jf_block samples (the engine moves it once a block); now and then
 * (jf_late per mille of reads) the block came late by 3-12 ms; and now and then (jf_slow per mille)
 * the read itself takes 2 ms (a busy core: the follower's own preemption check should drop that
 * sample, nothing else). Positions read by the bench to judge a result (jf_now_pos) stay exact. */
static volatile int jf_noise, jf_block = 128, jf_late = 30, jf_slow = 10;
static unsigned jf_nseed = 39;
static long jf_lh_until[2], jf_lh_pos[2], jf_lh_base[2], jf_nlast[2];   /* a late block: the position held until then */
static long f_getpos(void *pe, int ch)
{
    (void)pe;
    if (ch != 0 && ch != 1) return 0;
    long p = jf_now_pos(ch);
    if (!jf_noise) return p;
    double tms = jf_block_time(), T = (double)jf_block / 44.1;
    double age = tms - T * (double)(long)(tms / T);         /* ms since the block began */
    int play = ch ? jf_play2 : jf_play;
    long now = jf_ms(), from = jf_hold[ch] > jf_t0[ch] ? jf_hold[ch] : jf_t0[ch], since = now - from;
    double back = age < (double)since ? age : (double)since;
    long q = !play || since <= 0 ? p : p - (long)((ch ? jf_rate2 : jf_rate) * back + 0.5);
    if (jf_lh_base[ch] != jf_base[ch]) { jf_lh_until[ch] = 0; jf_nlast[ch] = q; jf_lh_base[ch] = jf_base[ch]; }   /* a jump or a stop: start over */
    jf_nseed = jf_nseed * 1103515245u + 12345u;
    unsigned r = (jf_nseed >> 8) % 1000;
    if (now >= jf_lh_until[ch] && r < (unsigned)jf_late) { jf_lh_until[ch] = now + 3 + (long)((jf_nseed >> 20) % 10); jf_lh_pos[ch] = q; }
    else if (r >= 1000u - (unsigned)jf_slow) { if (jf_clock) jf_advance(jf_time + 2); else usleep(2000); }
    if (now < jf_lh_until[ch] && q > jf_lh_pos[ch]) q = jf_lh_pos[ch];
    if (q < jf_nlast[ch]) q = jf_nlast[ch];                  /* the engine's position never goes back by itself */
    jf_nlast[ch] = q;
    return q;
}
static long f_isplay(void *pe, int ch) { (void)pe; return ch == 1 ? jf_play2 : jf_play; }
/* d39b: deck 1's offset to deck 2 within a beat (18900 samples at 140.00 BPM), both read at the same ms */
static long jf_rel(void) { long a = jf_now_pos(0), b = jf_now_pos(1), r = (a - b) % 18900; return r < 0 ? r + 18900 : r; }
static long jf_reldiff(long r0, long r1) { long x = (r1 - r0) % 18900; if (x > 9450) x -= 18900; if (x < -9450) x += 18900; return x; }
static long f_isloop(void *pe, int ch) { (void)pe; (void)ch; return jf_loop; }
static long f_flag0(void *pe, int ch) { (void)pe; (void)ch; return 0; }
/* d39c: in a replay, each correction's result against deck 1's exact path (start + 44.1 x time + the landed jumps) */
static volatile long jf_tr_t0, jf_tr_p0;
static volatile int jf_tr_n, jf_tr_bad;
static long jf_tr_err[400], jf_tr_at[400];
static void f_setpos(void *pl, long pos, int flag)
{
    int c = jf_ch(pl);
    jf_set_calls++; jf_set_pos = pos; jf_set_flag = flag & 0xff; jf_set_ch = c;
    if (jf_noise) {                                        /* the noisy deck: the move counts from the block GETPOS showed (its age added) */
        double tms = jf_block_time(), T = (double)jf_block / 44.1;
        pos += (long)((c ? jf_rate2 : jf_rate) * (tms - T * (double)(long)(tms / T)) + 0.5);
    }
    if (jf_tr_t0 && c == 0 && jf_tr_n < 400) {
        long now = jf_ms(), e = pos - (jf_tr_p0 + (long)(44.1 * (double)(now - jf_tr_t0)) + jf_jsum);
        jf_tr_err[jf_tr_n] = e; jf_tr_at[jf_tr_n++] = now - jf_tr_t0;
        if (e > 441 || e < -441) jf_tr_bad++;
    }
    jf_put(c, pos, 0);
}
static void *f_beatpos(void *pl) { (void)pl; return jf_grid ? jf_bp : NULL; }
static long f_qbpm(void *pl) { (void)pl; return 14000; }
static long f_totlen(void *pl) { (void)pl; return jf_len; }
static int f_isrsv(void *pl, unsigned m) { (void)pl; return m == ~8u ? jf_rsv : 0; }
static void f_selloop(void *pl, int b) { (void)pl; (void)b; }
/* the stock body after the jumpable check: a fake loop playBeatJump (140 BPM: 18900 samples a beat) */
static int f_bj_rest(void *pl, int n)
{
    int c = jf_ch(pl);
    jf_bj_calls++; jf_bj_n = n;
    if (!jf_bj_ret) return 0;
    long to = jf_now_pos(c) + 18900L * n;
    if (to < 0 || to >= jf_len) return 0;
    if (jf_noland) { jf_pend_at[c] = 0; return 1; }       /* d39c replay: taken, never done (d39b run 1: past the track's start) */
    if (jf_bj_reserve == 2) {                              /* replay: lands at the next beat (18900 samples), replaces a waiting one; */
        long cur = jf_now_pos(c), ph = cur % 18900;        /* within 150 ms after a beat it lands at once (d38 run 1: 305366 / 305520) */
        if (ph < (long)(jf_rate * 150)) { jf_pend_at[c] = 0; jf_put(c, to, jf_stall_ms); jf_jsum += 18900L * n; return 1; }
        long wait = (long)((double)(18900 - ph) / jf_rate + 0.5);
        jf_pend_to[c] = to + (long)(jf_rate * wait); jf_pend_at[c] = jf_ms() + wait; jf_pend_n[c] = 18900L * n;
    } else if (jf_bj_reserve == 3 && jf_pend_at[c]) {     /* F20: this press lands together with the waiting one (one sample) */
        jf_pend_to[c] += 18900L * n;
    } else if (jf_bj_reserve) { jf_pend_to[c] = to + (long)(jf_rate * 200); jf_pend_at[c] = jf_ms() + 200; }
    else jf_put(c, to, jf_stall_ms);
    return 1;
}
static void jf_tramp(uintptr_t a, uint32_t w0, uint32_t w1, uint32_t pop, void *fn)
{
    uint32_t *w = (uint32_t *)a, i = 0;
    w[i++] = w0; w[i++] = w1;
    if (pop) w[i++] = pop;
    w[i++] = 0xe51ff004u; w[i++] = (uint32_t)(uintptr_t)fn;
    __builtin___clear_cache((char *)a, (char *)a + 20);
}
static void jf_setup(int bad, int bad_stock)
{
    map_page(0x59000); map_page(0x5a000); map_page(0x7c000); map_page(0x7e000);   /* 0x5b000, 0x10d6000: mapped by main */
    jf_tramp(0x59a78, 0xe590300c, 0xe5902010, 0, (void *)f_getpos);
    jf_tramp(0x599d8, 0xe590300c, 0xe5902010, 0, (void *)f_isplay);
    jf_tramp(0x5a9f8, 0xe590300c, 0xe5902010, 0, (void *)f_isloop);
    jf_tramp(0x5b9f4, 0xe590300c, 0xe5902010, 0, (void *)f_flag0);
    jf_tramp(0x7c540, 0xe92d40f8, bad ? 0xe1a04001 : 0xe1a04000, 0xe8bd40f8, (void *)f_setpos);
    jf_tramp(0x7e928, 0xe59000c8, 0xe3500000, 0, (void *)f_beatpos);
    jf_tramp(0x7ea6c, 0xe5903e78, 0xe92d4070, 0xe8bd4070, (void *)f_qbpm);
    jf_tramp(0x7c4a0, 0xe59000c8, 0xe92d4008, 0xe8bd4008, (void *)f_totlen);
    for (int d = 0; d < 2; d++) {
        jf_pl[d][0] = 0x3c9a70; jf_pl[d][200 / 4] = (uint32_t)(uintptr_t)jf_pl[d]; jf_vec[d] = (uint32_t)(uintptr_t)jf_pl[d];
        jf_pl[d][0xec0 / 4] = (uint32_t)(uintptr_t)jf_qc[d]; jf_pl[d][0xe9c / 4] = (uint32_t)(uintptr_t)jf_e9c[d];
    }
    /* d38: getJumpableNumOfBeats's checked words (never run), isReserved, Player::playBeatJump's frame, body and epilogue */
    map_page(0x7f000); map_page(0x81000); map_page(0x7d000);
    { static const uint32_t C[][2] = { { 0x7f6e0, 0xe5903ec0 }, { 0x7f6ec, 0xe5d35008 }, { 0x7f6fc, 0xe5d03f35 }, { 0x7f730, 0xe5d43f36 },
          { 0x7f73c, 0xe5d43e67 }, { 0x7f748, 0xe5943f04 }, { 0x7f754, 0xe5d3300c }, { 0x7f764, 0xe3e01008 }, { 0x7f768, 0xebfffec6 },
          { 0x7f774, 0xe5943e9c }, { 0x7f778, 0xe5d33008 }, { 0x7f784, 0xe5d43f27 }, { 0x8158c, 0xe92d4030 }, { 0x81590, 0xe24dd014 },
          { 0x81680, 0xe28dd014 }, { 0x81684, 0xe8bd8030 } };
      for (unsigned i = 0; i < sizeof C / sizeof *C; i++) W32(C[i][0]) = C[i][1]; }
    if (bad_stock) W32(0x7f754) = 0xe5d3300d;
    jf_tramp(0x7f288, 0xe3110001, 0x0a000008, 0, (void *)f_isrsv);
    stub(0x7d3cc, (void *)f_selloop);
    { uint32_t b[] = { 0xe1a00004, 0xe3a01000, 0xebffef7b, 0xe5940edc,     /* 0x815d0: stock; bl -> the fake selectCurrentLoop */
                       0xe1a00004, 0xe1a01005, 0xe59fc004, 0xe12fff3c, 0xea000022, (uint32_t)(uintptr_t)f_bj_rest };
      memcpy((void *)0x815d0, b, sizeof b); __builtin___clear_cache((char *)0x815d0, (char *)0x815d0 + sizeof b); }
    __builtin___clear_cache((char *)0x81680, (char *)0x81690);
    jf_pe[3] = (uint32_t)(uintptr_t)&jf_vec[0]; jf_pe[4] = (uint32_t)(uintptr_t)&jf_vec[2];
    W32(0x10d68b0) = (uint32_t)(uintptr_t)jf_pe;
    for (int i = 0; i < 400; i++) { jf_beats[i][0] = 14000u << 16 | (i % 4 + 1); jf_beats[i][1] = (uint32_t)(i * 6000000.0 / 14000 + 0.5) + 37; }
    jf_bp[0] = 1; jf_bp[1] = 37;                       /* a grid; offset 37 ms (cancels out in the beat-to-beat time) */
    jf_bp[4] = (uint32_t)(uintptr_t)jf_beats; jf_bp[5] = (uint32_t)(uintptr_t)jf_beats[400];
}
/* what the module should aim at: the grid's ms from the beat at or before pos to the one n away, x 44.1, floored */
static long jf_want(long pos, int n)
{
    long cur = (long)(pos / 44.1) - 37, i = 0;
    for (int k = 0; k < 400; k++) if ((long)jf_beats[k][1] <= cur) i = k;
    double dm = (double)jf_beats[i + n][1] - (double)jf_beats[i][1];
    long dl = (long)(dm * 44.1); if ((double)dl > dm * 44.1) dl--;
    return pos + dl;
}

static int jump_mode(const char *mode)
{
    int fails = 0;
    #define JLOG(pat) (system("grep -q -E -- '" pat "' /dev/shm/rrmods/rrmods.log") == 0)
    static int jmark_;                                    /* JLOGS: only lines after the last JMARK() */
    #define JMARK() do { FILE *l_ = popen("wc -l < /dev/shm/rrmods/rrmods.log", "r"); jmark_ = 0; if (l_) { if (fscanf(l_, "%d", &jmark_) != 1) jmark_ = 0; pclose(l_); } } while (0)
    #undef MCHECK                                          /* d39c: a failed check shows its run lines (since the last mark) */
    #define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) { fails++; char d_[240]; \
        snprintf(d_, sizeof d_, "tail -n +%d /dev/shm/rrmods/rrmods.log | grep -E 'JUMP_FAR_T' | cut -c1-600 | sed 's/^/    | /'", jmark_ + 1); fflush(stdout); system(d_); } } while (0)
    #define JLOGS(pat) ({ char c_[600]; snprintf(c_, sizeof c_, "tail -n +%d /dev/shm/rrmods/rrmods.log | grep -q -E -- '%s'", jmark_ + 1, pat); system(c_) == 0; })
    #define JLOGSN(pat) ({ char c_[600]; int n_ = 0; snprintf(c_, sizeof c_, "tail -n +%d /dev/shm/rrmods/rrmods.log | grep -c -E -- '%s'", jmark_ + 1, pat); FILE *l_ = popen(c_, "r"); if (l_) { if (fscanf(l_, "%d", &n_) != 1) n_ = 0; pclose(l_); } n_; })
    #define JLOGN(pat) ({ int n_ = 0; FILE *l_ = popen("grep -c -E -- '" pat "' /dev/shm/rrmods/rrmods.log", "r"); if (l_) { if (fscanf(l_, "%d", &n_) != 1) n_ = 0; pclose(l_); } n_; })
    static uint8_t kbj[40];
    #define JKEY(id, ch, op) do { int (*ok_)(void *, void *) = (int (*)(void *, void *))(uintptr_t)W32(0x4771d4); memset(kbj, 0, sizeof kbj); \
        kbj[8] = (id) & 0xff; kbj[9] = (id) >> 8; kbj[10] = (ch); kbj[11] = (op); ok_((void *)0x1234, kbj); } while (0)
    #define JPRESS(id, ch) do { JKEY(id, ch, 0); JKEY(id, ch, 2); } while (0)

    /* playBeatJump: its two stock words, then on to the fake (r0-r2 kept) */
    map_page(0x47000);
    { uint32_t w[5] = { 0xe92d41f0, 0xe1a05001, 0xe8bd41f0, 0xe51ff004, (uint32_t)(uintptr_t)s_bj };
      if (!strcmp(mode, "jump_refused")) w[1] = 0xe1a05002;        /* one word not stock */
      memcpy((void *)0x476fc, w, sizeof w); __builtin___clear_cache((char *)0x476fc, (char *)0x476fc + sizeof w); }
    /* the Reception (UiObjectManager): players at +0x3c, count +0x44 */
    static uint32_t rcp[64], objs[8];
    sc_objects();
    rcp[0] = 0x46afc0; objs[0] = (uint32_t)(uintptr_t)sc_pl[0]; objs[1] = (uint32_t)(uintptr_t)sc_pl[1];
    rcp[0x3c / 4] = (uint32_t)(uintptr_t)objs; rcp[0x44 / 4] = 5;
    W32(0x187266c) = (uint32_t)(uintptr_t)rcp;
    for (int d = 0; d < 2; d++) *(uint32_t *)((char *)sc_inn[d] + 0x30) = (uint32_t)(uintptr_t)fake_dj;
    g_onkey_extra = jb_stock_key;
    /* d36: the ui::Player LED slot, stock, with the fake stock checkLedStat (no stems module here) */
    map_page(0x470000); map_page(0x26e000);
    stub(0x26e618, (void *)s_uiled); W32(0x470f00) = 0x26e618;

    int direct = !strcmp(mode, "jump_far_direct");
    jf_setup(!strcmp(mode, "jump_far_refused"), direct);
    /* jump: the device library, every check but the page 4 timing (F); jump_remember on for J19-J22.
     * jump_far_direct: the device library with jump_remember = off: J23 instead.
     * jump_timing, jump_replay*: the test-only library on one simulated clock (F checks, replays). */
    int remember = !direct;
    SETCFG(remember ? "rrfx = on\njump = on\njump_remember = on\n" : "rrfx = on\njump = on\njump_remember = off\n");
    int timing = !getenv("JF_REALTIME") && (!strcmp(mode, "jump_timing") || !strncmp(mode, "jump_replay", 11));
    void *lib = dlopen(timing ? "./rrmods_jump_bench.so" : "./" RRM_LIB, RTLD_NOW);
    if (!lib) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    if (timing) {
        jf_clock = dlsym(lib, "rrm_jump_bench_time");
        jf_step = dlsym(lib, "rrm_jump_bench_step");
        if (!jf_clock || !jf_step) { puts("Missing timing test hooks"); return 2; }
    }
    jf_wait(600000);

    if (!strcmp(mode, "jump_far_refused")) {
        MCHECK(JLOG("JUMP page 4 refused: Player::setPlayingPosition not stock \\(0xe92d40f8 0xe1a04001\\)") && JLOG("page 4 \\(-64 / \\+64 / -128 / \\+128, off\\)"),
               "JF1 setPlayingPosition not stock: page 4 left out, logged");
        SC_MODE(0) = 4; JB_PAGE(0) = 1;
        JPRESS(0x4114, 1);
        MCHECK(JLOG("JUMP deck 1 page 3 on"), "JF2 page 3 still on");
        int k0 = g_onkey_calls;
        JPRESS(0x4114, 1);
        MCHECK(g_onkey_calls == k0 + 2 && JB_PAGE(0) == 0 && JLOG("page 3 off \\(BEAT JUMP: the player goes to page 1 \\(no page 4\\)\\)") && !JLOG("page 4 on"),
               "JF3 BEAT JUMP on page 3: the player's press, page 1 (as d35)");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    /* d38b: d38 run 1's real press times through the follower (jump_replay); d39c: with unit-like noise, and d39b
     * run 1's 227 presses with their logged stalls, deck 2 at the same tempo (jump_replay2, Sync on) and at +0.3 %
     * (jump_replay3, Sync off). JF_NOISE=0 in the environment turns the noise off (JF_BLOCK, JF_LATE, JF_SLOW set it). */
    if (!strcmp(mode, "jump_replay") || !strcmp(mode, "jump_replay2") || !strcmp(mode, "jump_replay3")) {
        #include "data/d38_presses.h"
        #include "data/d39b_presses.h"
        int v = mode[11] ? mode[11] - '0' : 1;
        jf_noise = 1;
        if (getenv("JF_NOISE")) jf_noise = atoi(getenv("JF_NOISE"));
        if (getenv("JF_BLOCK")) jf_block = atoi(getenv("JF_BLOCK"));
        if (getenv("JF_LATE")) jf_late = atoi(getenv("JF_LATE"));
        if (getenv("JF_SLOW")) jf_slow = atoi(getenv("JF_SLOW"));
        printf("replay %s: noise %s (block %d samples, late %d / 1000, slow %d / 1000)\n", mode, jf_noise ? "on" : "off", jf_block, jf_late, jf_slow);
        SC_MODE(0) = 4; JB_PAGE(0) = 1;
        JPRESS(0x4114, 1); JPRESS(0x4114, 1);
        MCHECK(JLOG("JUMP deck 1 page 4 on"), "RP1 page 4 on");
        jf_grid = 0; jf_len = 3600L * 44100; jf_rate = 44.1; jf_play = 1; jf_bj_reserve = 2;
        jf_rate2 = v == 3 ? 44.1 * 1.003 : 44.1;
        jf_put(1, 600L * 44100, 0);                        /* d39b: deck 2 plays (the phase reference) */
        long t0 = jf_ms(); jf_pos_set(0, 1800L * 44100); jf_jsum = 0; jf_tr_p0 = 1800L * 44100; jf_tr_t0 = t0; jf_wait(800000);
        long rel0 = jf_rel(), tr0 = jf_ms(), u0 = jf_now_pos(0) - jf_jsum - jf_now_pos(1);   /* u: deck 1 less its jumps, less deck 2: unwrapped */
        unsigned seed = 38;
        int np = v == 1 ? (int)(sizeof D38_PRESSES / sizeof *D38_PRESSES) : (int)(sizeof D39B_PRESSES / sizeof *D39B_PRESSES), quick = 0, nol = 0;
        JMARK();
        for (int i = 0; i < np; i++) {
            int dt = v == 1 ? D38_PRESSES[i].dt : D39B_PRESSES[i].dt, n = v == 1 ? D38_PRESSES[i].n : D39B_PRESSES[i].n;
            if (dt) jf_wait((unsigned)dt * 1000u);
            if (dt < 500 && i) quick++;
            seed = seed * 1103515245u + 12345u;
            jf_stall_ms = v == 1 ? 40 + (long)((seed >> 16) % 41) : D39B_PRESSES[i].stall;   /* d38 run 1: 40-80 ms; d39b: as logged */
            jf_noland = v == 1 ? 0 : D39B_PRESSES[i].noland;
            if (jf_noland && (!i || !D39B_PRESSES[i - 1].noland || dt >= 1500)) nol++;   /* one "no landing seen" run each */
            int id = n == -64 ? 0x4117 : n == 64 ? 0x4118 : n == -128 ? 0x4119 : 0x411a;
            JPRESS(id, 1);
        }
        jf_noland = 0;
        jf_wait(2500000);
        long ideal = 1800L * 44100 + (long)(44.1 * (double)(jf_ms() - t0)) + jf_jsum, off = jf_now_pos(0) - ideal;
        long reld = jf_reldiff(rel0, jf_rel()), ud = jf_now_pos(0) - jf_jsum - jf_now_pos(1) - u0;
        double drift = (44.1 - jf_rate2) * (double)(jf_ms() - tr0);   /* deck 1's natural drift to deck 2 over the replay (samples) */
        printf("replay: deck 1 %+ld samples (%+.1f ms) off its phase to deck 2 at the start, unwrapped %+.1f ms (natural drift over the replay %+.1f ms)\n", reld, reld / 44.1, ud / 44.1, drift / 44.1);
        { long mx = 0; for (int k = 0; k < jf_tr_n; k++) { long a_ = jf_tr_err[k] < 0 ? -jf_tr_err[k] : jf_tr_err[k]; if (a_ > mx) mx = a_; }
          printf("replay: %d corrections, %d left deck 1 over 10 ms off its exact path (largest %.1f ms)", jf_tr_n, jf_tr_bad, mx / 44.1);
          for (int k = 0; k < jf_tr_n; k++) if (jf_tr_err[k] > 441 || jf_tr_err[k] < -441) printf("; at %.1f s %+.1f ms", jf_tr_at[k] / 1000.0, jf_tr_err[k] / 44.1);
          printf("\n"); jf_tr_t0 = 0; }
        int corr = JLOGSN("JUMP_FAR_T deck 1: .*; corrected;"), small = JLOGSN("not corrected \\(lag under 5 ms\\)");
        int noland = JLOGSN("not corrected \\(no landing seen");
        int bad = JLOGSN("lag over|a jump not made on page 4|play not steady|within 3 s|not followed|no reference|disagree|moved while") + (noland > nol ? noland - nol : 0);
        printf("replay: %d presses (%d less than 0.5 s after the last), %d runs corrected, %d under 5 ms, %d wrong; %d never landed (%d expected); %d landed at once; %d restored a kept phase; end %+ld samples (%+.1f ms) off the beat\n",
               np, quick, corr, small, bad, noland, nol, JLOGSN("\\(at once,"), JLOGSN("phase kept from"), off, off / 44.1);
        system("tail -n +1 /dev/shm/rrmods/rrmods.log | grep -E 'JUMP_FAR_T' | grep -vE '; corrected;|lag under 5 ms' | cut -c1-330 | head -40");
        { char c_[160]; snprintf(c_, sizeof c_, "grep -E 'JUMP_FAR' /dev/shm/rrmods/rrmods.log > replay_%s.log", mode); system(c_); }   /* every far line, for the figures */
        MCHECK(JLOGSN("JUMP_FAR deck 1 [-+][0-9]+ beats: [0-9]+ -> ") == np, "RP2 every press jumped and logged (none dropped)");
        MCHECK(bad == 0, "RP3 no run lost: none over the cap, none taken for a foreign jump, none 'not followed' or without a reference, none timed out (but the never landed ones)");
        MCHECK(corr + small > 0 && JLOGSN("JUMP_FAR_T deck 1: .*corrected; [-+][0-9]{1,3} samples \\([-+][0-9]\\.[0-9] ms\\) 300 ms later") == corr,
               "RP4 every correction ends within 10 ms of its reference 300 ms later");
        if (v == 3)
            MCHECK(ud > -441 + (long)(drift < 0 ? drift : 0) && ud < 441 + (long)(drift > 0 ? drift : 0),
                   "RP5 Sync off (deck 2 +0.3 %): deck 1's phase to deck 2 at the end between none and the natural drift (+- 10 ms): the runs keep the phase to deck 2");
        else
            MCHECK(off > -441 && off < 441 && reld > -441 && reld < 441, "RP5 after all presses deck 1 is on its old beat and its phase to deck 2 (within 10 ms)");
        { char c_[400]; int mx = 99; snprintf(c_, sizeof c_, "tail -n +%d /dev/shm/rrmods/rrmods.log | grep -E 'JUMP_FAR' | awk '{t[NR]=$1} END{m=0; j=1; for(i=1;i<=NR;i++){while(t[i]-t[j]>=1000)j++; if(i-j+1>m)m=i-j+1} print m}'", jmark_ + 1);
          FILE *l_ = popen(c_, "r"); if (l_) { if (fscanf(l_, "%d", &mx) != 1) mx = 99; pclose(l_); }
          MCHECK(mx <= 12 && JLOGSN("JUMP_FAR") < 1000, "RP6 no line dropped: at most 12 far lines in any second, under 1,000 (so RP3 saw every run)"); }
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }
    if (!strcmp(mode, "jump_refused")) {
        MCHECK(JLOG("JUMP refused: DjEngineIF::playBeatJump not stock \\(0xe92d41f0 0xe1a05002\\)") && !JLOG("JUMP ready"),
               "JR1 playBeatJump not stock: the module refuses, logged");
        MCHECK(JLOG("CORE_READY"), "JR2 the other modules carry on");
        SC_MODE(0) = 4; JB_PAGE(0) = 1; int k0 = g_onkey_calls;
        JPRESS(0x4114, 1);
        MCHECK(g_onkey_calls == k0 + 2 && JB_PAGE(0) == 0 && !JLOG("page 3 on"), "JR3 BEAT JUMP on page 2 goes to the player (page 1), no page 3");
        printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
        return fails ? 1 : 0;
    }

    MCHECK(JLOG("JUMP ready: beat jump page 3") && W32(0x4771d4) != 0x2ef118, "J1 module ready, KeyManager::onKey hooked");
    MCHECK(JLOG("JUMP page LEDs: ui::Player::checkLedStat hooked") && W32(0x470f00) != 0x26e618, "J1b no stems module: the LED slot is patched by the jump module (from the poll thread)");
    /* deck 1: stock pages 1 and 2 */
    SC_MODE(0) = 0; JB_PAGE(0) = 0;
    int k0 = g_onkey_calls;
    JPRESS(0x4114, 1);
    MCHECK(SC_MODE(0) == 4 && JB_PAGE(0) == 0 && g_onkey_calls == k0 + 2, "J2 BEAT JUMP from hot cue mode: the player's (mode 4, page 1)");
    JPRESS(0x4117, 1);
    MCHECK(jb_stock == 1 && jb_n == -1 && jb_ch == 0, "J3 page 1 pad 1: the player's own jump of -1");
    JPRESS(0x4114, 1);
    JPRESS(0x411a, 1);
    MCHECK(JB_PAGE(0) == 1 && jb_stock == 2 && jb_n == 8, "J4 BEAT JUMP again: the player's page 2, pad 4 = +8");
    /* page 3 */
    k0 = g_onkey_calls;
    JKEY(0x4114, 1, 0); JKEY(0x4114, 1, 1); JKEY(0x4114, 1, 2);
    MCHECK(g_onkey_calls == k0 && JB_PAGE(0) == 1 && JLOG("JUMP deck 1 page 3 on"), "J5 BEAT JUMP on page 2: kept with its hold and release (page byte unchanged), page 3 on");
    int c0 = jb_calls, s0 = jb_stock, ok = 1;
    static const int WANT[4] = { -16, 16, -32, 32 };
    for (int p = 0; p < 4; p++) {
        k0 = g_onkey_calls;
        JKEY(0x4117 + p, 1, 0); JKEY(0x4117 + p, 1, 1); JKEY(0x4117 + p, 1, 2);
        if (g_onkey_calls != k0 || jb_n != WANT[p] || jb_ch != 0 || jb_dj != (uint32_t)(uintptr_t)fake_dj) ok = 0;
    }
    MCHECK(ok && jb_calls == c0 + 4 && jb_stock == s0, "J6 page 3 pads 1-4: -16 / +16 / -32 / +32 on engine channel 0 with the player's DjEngineIF; press, hold, release kept");
    MCHECK(JLOG("JUMP deck 1 \\+32 beats: jumped"), "J7 each jump logged");
    sc_refresh(0);
    #define JB_PER(id, ch) ({ uint16_t ix_ = sc_tbl[2 * (id) + (ch) - 1]; ix_ ? *(int *)(sc_recs + (ix_ - 1) * 44 + 28) : -1; })
    MCHECK(sc_led(16, 1) == 2 && JB_PER(16, 1) == 500 && sc_led(17, 1) == 99, "J7b page 3: BEAT JUMP blinks slowly (500 ms), the pads as stock");
    jb_ret = 0;
    JPRESS(0x4118, 1);
    MCHECK(JLOG("JUMP deck 1 \\+16 beats: not jumped .* ms after the last jump"), "J8 the engine refuses (no room): logged with the time since the last jump, nothing else");
    jb_ret = 1;
    /* d36: page 4 */
    k0 = g_onkey_calls;
    JKEY(0x4114, 1, 0); JKEY(0x4114, 1, 1); JKEY(0x4114, 1, 2);
    MCHECK(g_onkey_calls == k0 && JB_PAGE(0) == 1 && JLOG("JUMP deck 1 page 4 on"), "J9 BEAT JUMP on page 3: kept, page 4 on (page byte unchanged)");
    if (direct) {                                             /* d37 fallback: one stock-path word not stock */
    MCHECK(JLOG("JUMP page 4 stock path refused: 0x7f754 holds 0xe5d3300d") && JLOG("page 4 \\(-64 / \\+64 / -128 / \\+128, direct jump\\)"),
           "J9a stock path not stock: page 4 jumps directly (d37), logged");
    jf_play = 0;                                              /* a still position for the d37 checks */
    { static const int W4[4] = { -64, 64, -128, 128 }; int ok4 = 1, c4 = jb_calls;
      for (int p = 0; p < 4; p++) {
          long from = 60L * 44100 + 1234; jf_pos_set(0, from); int sc = jf_set_calls; k0 = g_onkey_calls;
          JPRESS(0x4117 + p, 1);
          if (g_onkey_calls != k0 || jf_set_calls != sc + 1 || jf_set_pos != jf_want(from, W4[p]) || jf_set_flag != 0 || jf_set_ch != 0) ok4 = 0;
      }
      MCHECK(ok4 && jb_calls == c4 && jb_stock == s0 && jf_bj_calls == 0, "J9b page 4 pads 1-4: -64 / +64 / -128 / +128 on the grid (beat to beat), setPlayingPosition(pos, false), no playBeatJump");
      long d64 = jf_want(60L * 44100 + 1234, 64) - (60L * 44100 + 1234);
      MCHECK(d64 > 64 * 18899 && d64 < 64 * 18901 + 1, "J9b2 +64 at 140 BPM = 64 x 18900 samples (+- the grid's ms)"); }
    MCHECK(JLOG("JUMP_FAR deck 1 \\+128 beats: 2647234 -> [0-9]+ \\(\\+54\\.[0-9]+ s, grid\\), now [0-9]+; play 0 loop 0 slip 0"), "J9b3 each far jump logged: before, target, after, flags");
    jf_wait(900000);
    MCHECK(JLOG("JUMP_FAR deck 1 \\+128 after [0-9]+ ms: position [0-9]+ = target \\+0 samples"), "J9b4 the follow-up line about 0.5 s later (poll thread)");
    { int sc = jf_set_calls; jf_pos_set(0, 130L * 44100); JPRESS(0x411a, 1);
      MCHECK(jf_set_calls == sc && JLOG("JUMP_FAR deck 1 \\+128 beats: not jumped \\(past the track.s end \\(grid\\)\\)"), "J9b5 +128 past the grid's end: refused, nothing moved");
      jf_pos_set(0, 20L * 44100); JPRESS(0x4119, 1);
      MCHECK(jf_set_calls == sc && JLOG("not jumped \\(past the track.s start \\(grid\\)\\)"), "J9b6 -128 before the start: refused");
      jf_grid = 0; jf_pos_set(0, 10L * 44100); JPRESS(0x4118, 1);
      MCHECK(jf_set_calls == sc + 1 && jf_set_pos == 10L * 44100 + 1209600 && JLOG("\\(\\+27\\.429 s, BPM\\)"), "J9b7 no grid: 64 x the beat width from the BPM (1,209,600 samples at 140.00)");
      jf_pos_set(0, 160L * 44100); JPRESS(0x4118, 1);
      MCHECK(jf_set_calls == sc + 1 && JLOG("not jumped \\(past the track.s end\\)"), "J9b8 no grid, past the end: refused");
      jf_grid = 1; jf_vec[0] = 0; jf_pos_set(0, 30L * 44100); JPRESS(0x4118, 1);
      MCHECK(jf_set_calls == sc + 1 && JLOG("not jumped \\(engine player check failed\\)"), "J9b9 no engine Player: refused");
      jf_vec[0] = (uint32_t)(uintptr_t)jf_pl[0]; }
    jf_play = 1;
    } else if (!strcmp(mode, "jump_timing")) {               /* d38: the stock path (the page 4 timing checks) */
    MCHECK(JLOG("page 4 \\(-64 / \\+64 / -128 / \\+128, stock path\\).*jump_phase on"), "F1 page 4 through stock playBeatJump (all its words stock), jump_phase on by default");
    jf_play = 0; jf_stall_ms = 0;
    { static const int W4[4] = { -64, 64, -128, 128 }; int ok4 = 1, c4 = jb_calls;
      for (int p = 0; p < 4; p++) {
          jf_pos_set(0, 60L * 44100); int bc = jf_bj_calls, sc = jf_set_calls; k0 = g_onkey_calls;
          JPRESS(0x4117 + p, 1);
          if (g_onkey_calls != k0 || jf_bj_calls != bc + 1 || jf_bj_n != W4[p] || jf_set_calls != sc || jf_now_pos(0) != 60L * 44100 + 18900L * W4[p]) ok4 = 0;
      }
      MCHECK(ok4 && jb_calls == c4 && jb_stock == s0, "F2 paused, page 4 pads 1-4: -64 / +64 / -128 / +128 through Player::playBeatJump's body (both directions), no DjEngineIF call, no setPlayingPosition");
      MCHECK(JLOG("JUMP_FAR deck 1 -128 beats: 2646000 -> 226800 \\(at once, -54\\.857 s\\), play 0 loop 0 slip 0 \\(stock path\\)"), "F3 each far jump logged with the flags"); }
    { int bc = jf_bj_calls;
      jf_qc[0][2] = 1; jf_pl[0][0xf34 / 4] = 0x100;    /* +0xec0 -> +8 set, +0xf35 = 1: a stock refusal */
      JPRESS(0x4118, 1);
      MCHECK(jf_bj_calls == bc && JLOG("not jumped \\(stock refusal \\(\\+0xf35\\)\\); position [0-9]+ of 7938000; play 0 loop 0 slip 0$"), "F4 the stock +0xf35 refusal: refused as stock, the position logged");
      jf_pl[0][0xf34 / 4] = 0; jf_rsv = 1; JPRESS(0x4118, 1);
      MCHECK(jf_bj_calls == bc && JLOG("not jumped \\(another reservation pending \\(stock\\)\\)"), "F5 another reservation (isReserved(~8)): refused");
      jf_rsv = 0; jf_qc[0][2] = 0; jf_pl[0][0xf27 / 4] = 1u << 24; JPRESS(0x4118, 1);
      MCHECK(jf_bj_calls == bc && JLOG("not jumped \\(engine busy \\(\\+0xf27\\)\\)"), "F6 a busy flag (+0xf27): refused");
      jf_pl[0][0xf27 / 4] = 0; jf_pos_set(0, 170L * 44100); JPRESS(0x411a, 1);
      MCHECK(jf_bj_calls == bc + 1 && JLOG("not jumped \\(the engine refused \\(past the track.s start or end, or no BPM\\)\\); position 7497000 of 7938000"), "F7 past the end: the engine's no, logged with the position"); }
    /* d39b: a run now waits 200 ms of steady play after the landing: each check waits 0.5 s more for its log line */
    /* playing: the follower (d38b), the stall, the lag and its one correction per run */
    jf_noise = getenv("JF_NOISE") ? atoi(getenv("JF_NOISE")) : 1;   /* d39c: unit-like position noise for every follower check */
    printf("follower checks: position noise %s (block %d samples, late %d / 1000, slow %d / 1000)\n", jf_noise ? "on" : "off", jf_block, jf_late, jf_slow);
    jf_play = 1; jf_rate = 44.1; jf_stall_ms = 60;
    jf_put(1, 30L * 44100, 0);                             /* d39b: deck 2 plays steadily at 44.1 (the reference) */
    long t = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
    { int sc = jf_set_calls; JMARK(); JPRESS(0x4118, 1); jf_wait(2200000);
      long lag_after = (40L * 44100 + 18900L * 64 + (long)(44.1 * (jf_ms() - t))) - jf_now_pos(0);
      MCHECK(JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\), 1 landing\\(s\\) \\(s: \\+27\\.4\\), rate 4[34]\\.[0-9]+ \\(x(0\\.9[89]|1\\.0[01])[0-9]*\\), stall [2-7][0-9] ms, lag \\+2[0-9]{3} samples \\(\\+(5[0-9]|6[0-9])\\.[0-9] ms\\); corrected; [-+][0-9]{1,3} samples \\([-+][0-9]\\.[0-9] ms\\) 300 ms later"),
             "F8 +64 at once with a 60 ms stall: one landing (27.4 s), a 50-69 ms lag, corrected; under 10 ms 300 ms later");
      MCHECK(jf_set_calls == sc + 1 && jf_set_flag == 0 && lag_after > -400 && lag_after < 400, "F9 one setPlayingPosition(pos + lag, false): the deck is back on its old phase (+- 9 ms)"); }
    { int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 40.6; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4117, 1); jf_wait(2200000);
      MCHECK(jf_set_calls == sc && JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\), 1 landing\\(s\\) \\(s: -27\\.4\\), rate 40\\.[0-9]+ \\(x0\\.9[12][0-9]*\\), stall [0-9]+ ms, lag [-+][0-9]{1,3} samples .*not corrected \\(lag under 5 ms\\)"),
             "F10 tempo -8 % and no stall: no lag (the line uses the deck's own rate), nothing corrected"); }
    { int sc = jf_set_calls; jf_stall_ms = 60; jf_rate = 44.1; jf_loop = 1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(1500000);
      MCHECK(jf_set_calls == sc && jf_bj_n == 64 && JLOGS("JUMP_FAR_T deck 1 \\+64: not followed \\(no steady play before the press") && JLOGS("play 1 loop 1 slip 0 \\(stock path\\)"),
             "F11 in a loop: the stock path does the jump (its loop move); not followed, nothing corrected"); jf_loop = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 40; jf_bj_reserve = 1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(2400000);
      MCHECK(JLOGS("\\(waits for the engine, \\+0\\.00[0-9] s\\)") && JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\), 1 landing\\(s\\) \\(s: \\+27\\.4\\).*lag \\+1[0-9]{3} samples \\(\\+(3[0-9]|4[0-9])\\.[0-9] ms\\); corrected") && jf_set_calls == sc + 1,
             "F12 a jump the engine does later (as QUANTIZE): the landing about 200 ms after the press, its 40 ms stall corrected"); }
    { int sc = jf_set_calls; jf_stall_ms = 40; jf_bj_reserve = 1; long t0 = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(120000); JPRESS(0x4118, 1); jf_wait(120000); JPRESS(0x4118, 1); jf_wait(2400000);
      long lag3 = (40L * 44100 + 18900L * 64 + (long)(44.1 * (jf_ms() - t0))) - jf_now_pos(0);
      MCHECK(JLOGSN("JUMP_FAR deck 1 \\+64 beats:") == 3 && JLOGS("JUMP_FAR_T deck 1: 3 press\\(es\\), 1 landing\\(s\\) \\(s: \\+27\\.4\\).*; corrected") && jf_set_calls == sc + 1 && lag3 > -400 && lag3 < 400,
             "F13 three quick presses while the jump waits (each replaces it, as stock): one landing, one correction, back on the phase (+- 9 ms)");
      jf_bj_reserve = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 60; long t0 = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(70000); JPRESS(0x4118, 1); jf_wait(2400000);
      long lag2 = (40L * 44100 + 2 * 18900L * 64 + (long)(44.1 * (jf_ms() - t0))) - jf_now_pos(0);
      MCHECK(JLOGSN("JUMP_FAR deck 1 \\+64 beats:") == 2 && JLOGS("JUMP_FAR_T deck 1: 2 press\\(es\\), 2 landing\\(s\\) \\(s: \\+27\\.4 \\+27\\.4\\).*lag \\+[4-7][0-9]{3} samples.*; corrected") && jf_set_calls == sc + 1 && lag2 > -400 && lag2 < 400,
             "F14 two quick jumps, the second during the first one's stall: both lags add up (about 130 ms), corrected once at the end, back on the phase");
      jf_stall_ms = 0; }
    { jf_pos_set(0, 40L * 44100); jf_wait(700000); JMARK();
      for (int i = 0; i < 6; i++) { JPRESS(i & 1 ? 0x4117 : 0x4118, 1); jf_wait(60000); }
      jf_wait(1500000);
      MCHECK(JLOGSN("JUMP_FAR deck 1 [-+]64 beats:") == 6 && JLOGS("JUMP_FAR_T deck 1: 6 press\\(es\\)"), "F15 six presses in under half a second: all six logged (limit 12 a second), one run of 6 followed");
      MCHECK(!JLOG("not followed \\(play not steady"), "F15b steady play (F8-F15) is never taken for a nudge (the ms clock's wobble is allowed for)"); }
    { int sc = jf_set_calls; jf_stall_ms = 60; jf_pos_set(0, 40L * 44100); jf_wait(900000); JMARK();
      jf_put(0, 100L * 44100, 60); jf_wait(1500000);         /* a jump not from page 4 (needle search, hot cue), with a stall */
      MCHECK(jf_set_calls == sc && !JLOGS("JUMP_FAR_T"), "F16 a jump not made on page 4: left alone (no correction, no line)");
      jf_stall_ms = 0; }
    /* d38c review: two landings inside one sample, made on purpose (a fixed check for the d38c fix) */
    { int sc = jf_set_calls; jf_stall_ms = 60; jf_bj_reserve = 3; long t0 = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(50000); JPRESS(0x4118, 1); jf_wait(2400000);
      long off2 = (40L * 44100 + 2 * 18900L * 64 + (long)(44.1 * (jf_ms() - t0))) - jf_now_pos(0);
      MCHECK(JLOGS("JUMP_FAR_T deck 1: 2 press\\(es\\), 2 landing\\(s\\) \\(s: \\+54\\.9\\).*; corrected") && jf_set_calls == sc + 1 && off2 > -441 && off2 < 441,
             "F20 two jumps landing inside one 20 ms sample: matched as two presses (54.9 s), corrected, back on the phase");
      jf_bj_reserve = 0; jf_stall_ms = 0; }
    /* d38b review: a tempo move or a jog nudge before the press, a hot cue during an open run */
    { int sc = jf_set_calls; jf_rate = 44.1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      long pc = jf_now_pos(0), tc = jf_ms(); jf_put(0, pc, 0); jf_rate = 45.4; jf_wait(1000000);   /* tempo fader +3 %, 1 s before the press */
      JMARK(); JPRESS(0x4118, 1); jf_wait(2200000);
      long off = jf_now_pos(0) - (pc + (long)(45.4 * (double)(jf_ms() - tc)) + 18900L * 64);
      printf("F17: deck 1 %+ld samples (%+.1f ms) off its own path, %d correction(s)\n", off, off / 44.1, jf_set_calls - sc);
      MCHECK(jf_set_calls <= sc + 1 && JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\), 1 landing\\(s\\).*rate 45\\.[0-9]+ ") && off > -441 && off < 441,
             "F17 tempo +3 % a second before the press: the run's line uses the new rate; nothing corrected, or a pull under 10 ms (d39c: a deck within 3 % of deck 2 may be held to its phase to deck 2 for the run)");
      jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1; }
    { int sc = jf_set_calls; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      jf_put(0, jf_now_pos(0), 0); jf_rate = 52.0; jf_wait(100000); jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1;   /* a jog nudge */
      JMARK(); JPRESS(0x4118, 1); jf_wait(2200000);
      MCHECK(jf_set_calls == sc && JLOGS("JUMP_FAR_T deck 1 \\+64: followed against the other deck \\(its own play: uneven steps") && JLOGS("not corrected \\(lag under 5 ms\\); by the other deck"),
             "F18 a jog nudge just before the press, no stall: no line of its own, followed against deck 2 (d39b), nothing corrected"); }
    { int sc = jf_set_calls; jf_stall_ms = 40; jf_bj_reserve = 1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(60000);
      jf_pend_at[0] = 0; jf_put(0, 100L * 44100, 0);         /* a hot cue while the far jump still waits */
      jf_wait(2200000);
      MCHECK(jf_set_calls == sc && JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\), 0 landing\\(s\\).*not corrected \\(a jump not made on page 4\\)"),
             "F19 a hot cue during an open run: the run ends, nothing corrected (the cue is left alone)");
      jf_bj_reserve = 0; jf_stall_ms = 0; }
    /* d39: the 0.3 s gap (d38c run 1: 4 presses 67-148 ms after a run ended 'lag under 5 ms') */
    /* d39b: a run now ends later (200 ms of steady play after the landing), so a press 0.1 s after it already has a
     * clean 300 ms window; F21 checks the outcome with deck 2 paused (the line alone) */
    { int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 44.1; jf_put(1, jf_now_pos(1), 0); jf_play2 = 0;
      long ts = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1);
      for (int w = 0; w < 150 && !JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\).*not corrected \\(lag under 5 ms\\)"); w++) jf_wait(10000);
      jf_wait(90000); jf_stall_ms = 60;
      JPRESS(0x4118, 1); jf_wait(2200000);
      long off = jf_now_pos(0) - (40L * 44100 + (long)(44.1 * (double)(jf_ms() - ts)) + 2 * 18900L * 64);
      printf("F21: deck 1 %+ld samples (%+.1f ms) off its old phase\n", off, off / 44.1);
      MCHECK(JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\), 1 landing\\(s\\) \\(s: \\+27\\.4\\).*stall [2-7][0-9] ms.*; corrected") && jf_set_calls == sc + 1
             && !JLOGS("not followed") && off > -441 && off < 441,
             "F21 deck 2 paused, a press about 0.1 s after a run ended: followed and corrected, back on its beat (d39b: a run waits 200 ms of steady play, so this press has a clean window; the d39 kept rate is rarely needed now)");
      jf_put(1, jf_now_pos(1), 0); jf_play2 = 1; jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 44.1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1);
      for (int w = 0; w < 150 && !JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\).*not corrected \\(lag under 5 ms\\)"); w++) jf_wait(10000);
      jf_put(0, jf_now_pos(0), 0); jf_rate = 52.0; jf_wait(90000); jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1;   /* a jog nudge right after the run */
      jf_stall_ms = 60; long r0 = jf_rel(); JPRESS(0x4118, 1); jf_wait(2200000);
      long rd = jf_reldiff(r0, jf_rel());
      printf("F22: deck 1 %+ld samples (%+.1f ms) off its phase to deck 2 before the press\n", rd, rd / 44.1);
      MCHECK(jf_set_calls == sc + 1 && !JLOGS("its rate kept") && JLOGS("; corrected; .*; by the other deck") && rd > -441 && rd < 441,
             "F22 a jog nudge between the run's end and the press, 60 ms stall: old rate not kept, corrected against deck 2 back to its phase to deck 2 (the nudge kept, +- 10 ms; whether its own line was usable depends on the timing)");
      jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 44.1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1);
      for (int w = 0; w < 150 && !JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\).*not corrected \\(lag under 5 ms\\)"); w++) jf_wait(10000);
      long pc = jf_now_pos(0), tc = jf_ms(); jf_put(0, pc, 0); jf_rate = 46.3; jf_wait(100000);   /* tempo +5 % right after the run */
      jf_stall_ms = 60; JPRESS(0x4118, 1); jf_wait(2200000);
      long off = jf_now_pos(0) - (pc + (long)(46.3 * (double)(jf_ms() - tc)) + 18900L * 64);
      printf("F23: deck 1 %+ld samples (%+.1f ms) off its own path, %d correction(s)\n", off, off / 44.1, jf_set_calls - sc);
      MCHECK(!JLOGS("its rate kept") && !JLOGS("; corrected; .*; by the other deck;") && ((jf_set_calls == sc && JLOGS("not corrected \\(no reference: (the line.s rate is not the deck.s|no rate of its own)"))
             || (jf_set_calls == sc + 1 && off > -661 && off < 661)),
             "F23 tempo +5 % between the run's end and the press, 60 ms stall: the old rate not kept, deck 2 not used (over 3 % after the landing); the line: not used, or used and deck 1 within 15 ms of its own path (d39c)");
      jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1; jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 44.1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1);
      for (int w = 0; w < 150 && !JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\).*not corrected \\(lag under 5 ms\\)"); w++) jf_wait(10000);
      long pc = jf_now_pos(0), tc = jf_ms(); jf_put(0, pc, 0); jf_rate = 45.0; jf_wait(100000);   /* d39 review: tempo +2 % right after the run */
      jf_stall_ms = 60; JPRESS(0x4118, 1); jf_wait(2200000);
      long off = jf_now_pos(0) - (pc + (long)(45.0 * (double)(jf_ms() - tc)) + 18900L * 64);
      printf("F24: deck 1 %+ld samples (%+.1f ms) off its own path, %d correction(s)\n", off, off / 44.1, jf_set_calls - sc);
      MCHECK(!JLOGS("its rate kept") && ((jf_set_calls == sc + 1 && off > -1323 && off < 1323) || (jf_set_calls == sc && JLOGS("not corrected \\(no reference"))),
             "F24 tempo +2 % between the run's end and the press, 60 ms stall: the old rate not kept; the stall corrected (by the line, or by deck 2 within 3 % after the landing), deck 1 within 30 ms of its own path (2 % of the run's time: the allowance against deck 2); or, when the tempo step leaves no clean line and the noisy rate after the landing comes out over 3 %, not corrected (no reference): a known limit, the stall stays (d39c)");
      jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1; jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 44.1; jf_pos_set(0, 40L * 44100); jf_wait(500000);
      long pc = jf_now_pos(0), tc = jf_ms(); jf_put(0, pc, 0); jf_rate = 45.4; jf_wait(150000);   /* tempo +3 % half way into the line's 300 ms, no stall */
      JMARK(); JPRESS(0x4118, 1); jf_wait(2200000);
      long off = jf_now_pos(0) - (pc + (long)(45.4 * (double)(jf_ms() - tc)) + 18900L * 64);
      printf("F23b: deck 1 %+ld samples (%+.1f ms) off its own path, %d correction(s)\n", off, off / 44.1, jf_set_calls - sc);
      MCHECK(jf_set_calls <= sc + 1 && off > -661 && off < 661,
             "F23b tempo +3 % inside the line's window, no stall: no false lag over 15 ms (d39c: within 3 % of deck 2 the run may keep the phase to deck 2: a few ms; re-review: the line's rate is checked after the landing)");
      jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1; }
    /* d39b: deck 2 as the phase reference (d39 run 1: the 4 wrong beats came after presses with no line of their own) */
    { int sc = jf_set_calls; jf_rate = 44.1; jf_play = 0; jf_pos_set(0, 50L * 44100); jf_wait(400000);
      jf_put(0, 50L * 44100, 0); jf_play = 1; jf_wait(100000);       /* PLAY 0.1 s before the press: no line yet */
      jf_stall_ms = 150; long r0 = jf_rel(); JMARK(); JPRESS(0x4118, 1); jf_wait(2400000);
      long rd = jf_reldiff(r0, jf_rel());
      printf("F25: deck 1 %+ld samples (%+.1f ms) off its phase to deck 2 before the press\n", rd, rd / 44.1);
      MCHECK(jf_set_calls == sc + 1 && JLOGS("followed against the other deck \\(its own play: no steady play") && JLOGS("; corrected; .*; by the other deck; the other deck \\+1[2-7][0-9]\\.[0-9] ms") && rd > -441 && rd < 441,
             "F25 a press 0.1 s after PLAY (no line of its own), 150 ms stall: followed against deck 2, corrected back to its phase to deck 2 (+- 10 ms)");
      jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_play2 = 0; jf_stall_ms = 60; long t0 = jf_ms();
      /* Establish the steady reference this case requires, then resume noisy reads. */
      int noise = jf_noise; jf_noise = 0; jf_pos_set(0, 40L * 44100); jf_wait(700000); jf_noise = noise;
      JMARK(); JPRESS(0x4118, 1); jf_wait(2200000);
      long off = (40L * 44100 + 18900L * 64 + (long)(44.1 * (double)(jf_ms() - t0))) - jf_now_pos(0);
      MCHECK(jf_set_calls == sc + 1 && JLOGS("; corrected; .*; by the line; the other deck no \\(not playing at the press\\)") && off > -441 && off < 441,
             "F26 deck 2 paused: the d38c line as before (by the line), corrected, back on its phase");
      jf_play2 = 1; jf_put(1, jf_now_pos(1), 0); jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 300; long r0; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      r0 = jf_rel(); JMARK(); JPRESS(0x4118, 1); jf_wait(2000000);
      long rd = jf_reldiff(r0, jf_rel());
      MCHECK(jf_set_calls == sc + 1 && JLOGS("stall (2[5-9][0-9]|3[01][0-9]) ms, lag \\+1[2-4][0-9]{3} samples.*; corrected") && rd > -441 && rd < 441,
             "F27 a 300 ms stall (0.7 beat at 140 BPM; over the old 160 ms cap): corrected to the right beat (d39b cap 400 ms a landing)");
      jf_stall_ms = 0; }
    /* d39b review: the other deck off tempo, moving during the run, a press during the check, a bend before */
    { int sc = jf_set_calls; jf_stall_ms = 60; jf_put(1, jf_now_pos(1), 0); jf_rate2 = 44.65;   /* deck 2 +1.25 % (by hand, no Sync) */
      long t0 = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      long r0 = jf_rel(); JMARK(); JPRESS(0x4118, 1); jf_wait(2400000);
      long off = (40L * 44100 + 18900L * 64 + (long)(44.1 * (double)(jf_ms() - t0))) - jf_now_pos(0), rd = jf_reldiff(r0, jf_rel());
      long want = (long)((44.1 - 44.65) * (double)(jf_ms() - t0 - 700));   /* deck 1's natural drift to deck 2 since the press */
      printf("F28: deck 1 %+ld samples (%+.1f ms) off its own path, %+.1f ms off its phase to deck 2 less the drift since the press\n", off, off / 44.1, (rd - want) / 44.1);
      MCHECK(jf_set_calls == sc + 1 && ((JLOGS("; corrected; .*; by the line") && off > -441 && off < 441) || (JLOGS("; corrected; .*; by the other deck") && rd > want - 441 && rd < 441)),
             "F28 deck 2 at +1.25 % (by hand, no Sync), 60 ms stall: corrected; by the line: back on its own beat (+- 10 ms); by deck 2 (within 2 % after the landing; d39c, no drift term): the phase to deck 2 at the press kept, the drift only after the run");
      jf_put(1, jf_now_pos(1), 0); jf_rate2 = 44.1; jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 60; jf_put(1, jf_now_pos(1), 0); jf_rate2 = 44.45;   /* deck 2 +0.8 %: inside the 1 % band */
      long t0 = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(2400000);
      long off = (40L * 44100 + 18900L * 64 + (long)(44.1 * (double)(jf_ms() - t0))) - jf_now_pos(0);
      printf("F28b: deck 1 %+ld samples (%+.1f ms) off its own path\n", off, off / 44.1);
      MCHECK(jf_set_calls == sc + 1 && off > -882 && off < 882,
             "F28b deck 2 at +0.8 % (inside the 1 % band, no drift term): corrected, deck 1 within 20 ms of its own beat (the residual, CALC about 10 ms a second at 140 BPM)");
      jf_put(1, jf_now_pos(1), 0); jf_rate2 = 44.1; jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 150; long t0 = jf_ms(); jf_pos_set(0, 40L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(80000);
      jf_put(1, jf_now_pos(1) + 20L * 44100, 0);            /* a hot cue on deck 2 during the run */
      jf_wait(1800000);
      long off = (40L * 44100 + 18900L * 64 + (long)(44.1 * (double)(jf_ms() - t0))) - jf_now_pos(0);
      MCHECK(jf_set_calls == sc + 1 && JLOGS("; corrected; .*; by the line; the other deck no \\(the other deck jumped during the run\\)") && off > -441 && off < 441,
             "F29 a hot cue on deck 2 during the run: deck 2 dropped as the reference, corrected by the line, back on its beat");
      jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 150; long t0 = jf_ms();
      /* Establish the steady reference this case requires, then resume noisy reads. */
      int noise = jf_noise; jf_noise = 0; jf_pos_set(0, 40L * 44100); jf_wait(700000); jf_noise = noise;
      JMARK(); JPRESS(0x4118, 1); jf_wait(50000);
      long q = jf_now_pos(1); jf_put(1, q, 0); jf_play2 = 0; jf_wait(300000); jf_put(1, q, 0); jf_play2 = 1;   /* deck 2 paused 0.3 s */
      jf_wait(1600000);
      long off = (40L * 44100 + 18900L * 64 + (long)(44.1 * (double)(jf_ms() - t0))) - jf_now_pos(0);
      MCHECK(jf_set_calls == sc + 1 && JLOGS("; corrected; .*; by the line; the other deck no \\(the other deck stopped") && off > -441 && off < 441,
             "F30 deck 2 paused 0.3 s during the run: deck 2 dropped as the reference, corrected by the line, back on its beat");
      jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_play = 0; jf_pos_set(0, 50L * 44100); jf_wait(400000);
      jf_put(0, 50L * 44100, 0); jf_play = 1; jf_wait(100000);       /* no line of its own */
      jf_stall_ms = 150; long r0 = jf_rel(); JMARK(); JPRESS(0x4118, 1);
      for (int w = 0; w < 300 && jf_set_calls == sc; w++) jf_wait(10000);
      jf_stall_ms = 60; JPRESS(0x4118, 1);                   /* during the 300 ms check after the correction */
      jf_wait(2400000);
      long rd = jf_reldiff(r0, jf_rel());
      printf("F31: deck 1 %+ld samples (%+.1f ms) off its phase to deck 2, %d correction(s)\n", rd, rd / 44.1, jf_set_calls - sc);
      MCHECK(jf_set_calls == sc + 2 && rd > -441 && rd < 441,
             "F31 no line, a press during the 300 ms check after a correction: its own stall corrected (not the first one again), back to its phase to deck 2");
      jf_stall_ms = 0; }
    { int sc = jf_set_calls; jf_stall_ms = 60; jf_pos_set(0, 40L * 44100); jf_wait(500000);
      jf_put(0, jf_now_pos(0), 0); jf_rate = 45.0; jf_wait(400000);   /* a Sync bend just before the press (+2 %) */
      jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1;
      long r0 = jf_rel(); JMARK(); JPRESS(0x4118, 1); jf_wait(2400000);
      long rd = jf_reldiff(r0, jf_rel());
      printf("F32: deck 1 %+ld samples (%+.1f ms) off its phase to deck 2 at the press\n", rd, rd / 44.1);
      MCHECK(jf_set_calls == sc + 1 && JLOGS("; corrected; .*; by the other deck") && rd > -441 && rd < 441,
             "F32 a Sync bend just before the press (the line's rate 2 % off): corrected against deck 2, back to its phase to deck 2 (+- 10 ms)");
      jf_stall_ms = 0; }
    /* d39c review: a hot cue of exactly -128 beats while a +64 press waits (a phrase-aligned cue: whole 64-beat steps):
     * not a page 4 landing (the size or sign of no run press) */
    { int sc = jf_set_calls; jf_stall_ms = 40; jf_bj_reserve = 1; jf_pos_set(0, 80L * 44100); jf_wait(700000);
      JMARK(); JPRESS(0x4118, 1); jf_wait(60000);
      jf_pend_at[0] = 0; jf_put(0, jf_now_pos(0) - 128L * 18900, 0);
      jf_wait(2200000);
      MCHECK(jf_set_calls == sc && JLOGS("not corrected \\(a jump not made on page 4\\)"),
             "F36 a hot cue of exactly -128 beats while a +64 press waits: not taken for page 4's landing, the run ends, nothing corrected");
      jf_bj_reserve = 0; jf_stall_ms = 0; }
    /* d39c: a missed run, then the next run within 8 s restores the last good phase to deck 2 (d39b run 1: with Sync off a
     * run left late stayed late) */
    for (int hc = 0; hc < 4; hc++) {
      int sc = jf_set_calls; jf_stall_ms = 0; jf_rate = 44.1; jf_pos_set(0, 40L * 44100); jf_wait(700000);
      long r0 = jf_rel(), p0 = jf_now_pos(0), t0 = jf_ms(); JMARK(); JPRESS(0x4118, 1);           /* a good run first: its phase is kept */
      for (int w = 0; w < 150 && !JLOGS("JUMP_FAR_T deck 1: 1 press\\(es\\).*not corrected \\(lag under 5 ms\\); by the other deck"); w++) jf_wait(10000);
      jf_wait(700000); jf_stall_ms = 420; JPRESS(0x4118, 1);   /* a run missed: a 420 ms stall, over the 400 ms cap a landing */
      if (hc == 3) { jf_wait(480000); jf_put(0, jf_now_pos(0), 0); jf_rate = 30.0; jf_wait(300000); jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1; }   /* F37: a jog back during it */
      for (int w = 0; w < 300 && !JLOGS("not corrected \\(lag over 400 ms a landing"); w++) jf_wait(10000);
      long rm = jf_now_pos(0) - (p0 + (long)(44.1 * (double)(jf_ms() - t0)) + 2 * 18900L * 64);   /* off its own path (whole beats seen) */
      if (hc == 1) { jf_put(0, jf_now_pos(0) + 5L * 44100 + 3000, 0); jf_wait(500000); }   /* F34: a hot cue on deck 1 */
      if (hc == 2) { jf_put(0, jf_now_pos(0), 0); jf_rate = 30.0; jf_wait(300000); jf_put(0, jf_now_pos(0), 0); jf_rate = 44.1; jf_wait(200000); }   /* F35: a jog back on deck 1 (about 96 ms) */
      jf_wait(1000000); jf_stall_ms = 60; JPRESS(0x4118, 1); jf_wait(2200000);
      long rd = jf_reldiff(r0, jf_rel());
      long ro = jf_now_pos(0) - (p0 + (long)(44.1 * (double)(jf_ms() - t0)) + 3 * 18900L * 64);
      printf("F%d: after the missed run deck 1 %+.1f ms off its own path; after the next run %+.1f ms off its own path, %+.1f ms off its phase to deck 2, %d correction(s)\n", 33 + hc, rm / 44.1, ro / 44.1, rd / 44.1, jf_set_calls - sc);
      if (!hc)
          MCHECK(JLOGS("not corrected \\(lag over 400 ms a landing") && jf_set_calls == sc + 1 && JLOGS("; corrected; .*phase kept from [1-3]\\.[0-9] s before") && rm < -13230 && ro > -441 && ro < 441 && rd > -441 && rd < 441,
                 "F33 a run missed (a 420 ms stall, over the cap: its lag measured against deck 2), then a press 1 s later: the kept phase restored with its whole beat, deck 1 back on its first phase to deck 2 (+- 10 ms)");
      else if (hc == 1)
          MCHECK(JLOGS("not corrected \\(lag over 400 ms a landing") && jf_set_calls == sc + 1 && !JLOGS("phase kept from"),
                 "F34 the same, a hot cue on deck 1 between: no kept phase restored (the hand's move stands), its own stall corrected");
      else if (hc == 3)
          MCHECK(JLOGS("not corrected \\(lag over 400 ms a landing") && jf_set_calls == sc + 1 && !JLOGS("phase kept from"),
                 "F37 a jog back (about 96 ms) during the missed run itself: its lag and the stalls seen differ, no kept phase restored (review), the next run's own stall corrected");
      else
          MCHECK(JLOGS("not corrected \\(lag over 400 ms a landing") && jf_set_calls == sc + 1 && !JLOGS("phase kept from"),
                 "F35 the same, a jog back on deck 1 between (about 96 ms; review): the phase moved by more than the miss left, no kept phase restored (the jog stands), its own stall corrected");
      jf_stall_ms = 0; }
    system("grep -E 'JUMP' /dev/shm/rrmods/rrmods.log | cut -c1-200 | tail -40");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;                                     /* the J checks after this run in mode jump, on the device library */
    }
    { int lit = 0, dark = 0, rise = 0, was = 1, other = 0; long t0 = jf_ms();   /* one second of LED refreshes */
      while (jf_ms() - t0 < 1000) { sc_refresh(0); int s = sc_led(16, 1); if (s == 1) { lit++; if (!was) rise++; } else if (s == 0) dark++; else other++; was = s == 1; jf_wait(5000); }
      printf("page 4 LED over 1 s: lit %d, dark %d, other %d, flashes %d\n", lit, dark, other, rise);
      MCHECK(!other && rise >= 1 && rise <= 3 && lit * 100 > (lit + dark) * 12 && lit * 100 < (lit + dark) * 40, "J9z page 4: BEAT JUMP flashes twice a second with a pause (lit about 24 %), not page 3's even blink"); }
    k0 = g_onkey_calls;
    JPRESS(0x4114, 1);
    MCHECK(g_onkey_calls == k0 + 2 && JB_PAGE(0) == 0 && JLOG("JUMP deck 1 page 4 off \\(BEAT JUMP"), "J9d BEAT JUMP on page 4: the player's press, back to page 1");
    sc_refresh(0);
    MCHECK(sc_led(16, 1) == 1, "J9e page 1: BEAT JUMP LED as stock again");
    JPRESS(0x4117, 1);
    MCHECK(jb_n == -1 && jb_stock == s0 + 1, "J10 page 1 again: the player's own jumps");
    /* deck 2 */
    SC_MODE(1) = 4; JB_PAGE(1) = 1;
    JPRESS(0x4114, 2); JPRESS(0x4119, 2);
    MCHECK(jb_ch == 1 && jb_n == -32 && JB_PAGE(1) == 1 && JLOG("JUMP deck 2 page 3 on"), "J11 deck 2: page 3, engine channel 1");
    MCHECK(SC_MODE(0) == 4 && JB_PAGE(0) == 0, "J12 deck 1 untouched by deck 2");
    /* ways out */
    JPRESS(0x4112, 2);
    MCHECK(SC_MODE(1) == 0 && JLOG("JUMP deck 2 page 3 off \\(another pad mode\\)"), "J13 HOT CUE: page 3 off, the player's key");
    SC_MODE(0) = 4; JB_PAGE(0) = 1; JPRESS(0x4114, 1);
    s0 = jb_stock;
    JKEY(0x4103, 1, 0); JPRESS(0x4117, 1); JKEY(0x4103, 1, 2);
    MCHECK(jb_stock == s0 + 1 && jb_n == -4 && JLOG("page 3 off \\(SHIFT \\+ pad"), "J14 SHIFT + pad: page 3 off, the pad goes to the player");
    JPRESS(0x4114, 1);                                            /* page 2 -> 3 again */
    JPRESS(0x4310, 1);
    MCHECK(JLOG("JUMP deck 1 page 3 off \\(LOAD\\)"), "J15 LOAD on that deck: page 3 off");
    /* refusals */
    SC_MODE(0) = 4; JB_PAGE(0) = 1; JPRESS(0x4114, 1);
    *(uint32_t *)((char *)sc_inn[0] + 0x30) = 0x1234560;
    s0 = jb_stock; JPRESS(0x4117, 1);
    MCHECK(jb_stock == s0 + 1 && jb_n == -4 && JLOG("refused: the player.s engine 0x1234560 is not DjEngineIF") && JLOG("page 3 off \\(engine check failed\\)"),
           "J16 another engine object: refused, page 3 off, the pad goes to the player");
    *(uint32_t *)((char *)sc_inn[0] + 0x30) = (uint32_t)(uintptr_t)fake_dj;
    sc_pl[0][0] = 0x470ea0; JB_PAGE(0) = 1; k0 = g_onkey_calls;
    JPRESS(0x4114, 1);
    MCHECK(g_onkey_calls == k0 + 2 && JB_PAGE(0) == 0, "J17 ui::Player not as expected: BEAT JUMP is the player's (no page 3)");
    sc_pl[0][0] = 0x470ea8;
    /* issue #4: with jump_remember = on the page is remembered while another pad mode is on */
    if (remember) {
    JPRESS(0x4310, 1); SC_MODE(0) = 4; JB_PAGE(0) = 1; JPRESS(0x4114, 1);                       /* page 3 */
    for (int m = 0; m < 2; m++) {                                                               /* HOT CUE, then BEAT LOOP */
        JPRESS(0x4112 + m, 1);
        JPRESS(0x4114, 1); k0 = g_onkey_calls; s0 = jb_stock;
        JPRESS(0x4117, 1);
        MCHECK(SC_MODE(0) == 4 && JB_PAGE(0) == 1 && g_onkey_calls == k0 && jb_stock == s0 && jb_n == -16 && JLOG("JUMP deck 1 page 3 on again"),
               m ? "J19 page 3, BEAT LOOP, BEAT JUMP: the same" : "J19 page 3, HOT CUE, BEAT JUMP: page 3 again at once, pad 1 = -16");
    }
    sc_refresh(0);
    MCHECK(sc_led(16, 1) == 2 && JB_PER(16, 1) == 500, "J19b and the LED shows page 3");
    JPRESS(0x4114, 1); JPRESS(0x4112, 1); JPRESS(0x4114, 1);                                   /* page 4, away, back */
    MCHECK(JLOG("JUMP deck 1 page 4 on again"), "J20 the same for page 4");
    JPRESS(0x4112, 1); JPRESS(0x4310, 1); JPRESS(0x4114, 1);
    s0 = jb_stock; JPRESS(0x4117, 1);
    MCHECK(jb_stock == s0 + 1 && jb_n == -4, "J21 a load in between: the player's page 2 (-4), as stock");
    } else {                                                  /* jump_remember = off: as v1.1.0 */
    MCHECK(JLOG("JUMP ready: .*jump_remember off"), "J23 jump_remember off: logged, and the page is not remembered");
    JPRESS(0x4310, 1); SC_MODE(0) = 4; JB_PAGE(0) = 1; JPRESS(0x4114, 1);                       /* page 3 */
    JPRESS(0x4112, 1); JPRESS(0x4114, 1); s0 = jb_stock; JPRESS(0x4117, 1);
    MCHECK(jb_stock == s0 + 1 && jb_n == -4 && !JLOG("on again"), "J23 with it off, page 3, HOT CUE, BEAT JUMP: the player's page 2 (-4), as v1.1.0");
    }
    JPRESS(0x4114, 1); JPRESS(0x4112, 1);                                                       /* page 3, away */
    *(uint32_t *)((char *)sc_inn[0] + 0x7c) = 0x1000;                                          /* a pad is held: the player does not change the mode */
    JPRESS(0x4114, 1);
    MCHECK(SC_MODE(0) == 0, "J22 BEAT JUMP with a pad held: the player stays in hot cue mode");
    SC_LIST(0) = (uint32_t)(uintptr_t)sc_inn[0] + 0x7c; s0 = jb_calls; k0 = g_onkey_calls; JPRESS(0x4117, 1);
    MCHECK(jb_calls == s0 && g_onkey_calls == k0 + 2, "J22 so a pad is still the player's hot cue");
    JPRESS(0x4310, 1);
    MCHECK(JLOG("CORE_READY") && !JLOG("JUMP refused"), "J18 core ready, module on");
    system("grep -E 'JUMP' /dev/shm/rrmods/rrmods.log | cut -c1-200");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
#undef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
