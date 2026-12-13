/* harness_prof.c -- XDJ-RR Mods bench: harness mode `prof` (d34: watch-only frame and audio probe,
 * src/mods/prof). Included by harness.c just before main().
 *
 * Stand-ins: the audio thread's two `bl snd_pcm_writei@plt` sites (0x34d138, 0x34d274) inside tiny
 * callers, a fake snd_pcm_writei at the PLT address that returns what the test asks (frames, or
 * -32 = an underrun); the screen table word 0x4c4388 with a fake ui_PLAYMODE_Set at 0x1f6474; the
 * `bl DS_GR_UpdateScreen` site 0x145b54 with a fake update. Checks: arguments and return values pass
 * through unchanged, underruns and errors are counted and logged, timings are reported.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

static volatile long pf_ret = 256;
static volatile uint32_t pf_pcm, pf_buf, pf_frames, pf_wr_n, pf_set_args[4], pf_set_n, pf_upd_r0 = 99, pf_upd_n;
static long pf_writei(uint32_t pcm, uint32_t buf, uint32_t frames)
{
    pf_pcm = pcm; pf_buf = buf; pf_frames = frames; pf_wr_n++;
    return pf_ret;
}
static void pf_set(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    pf_set_args[0] = a; pf_set_args[1] = b; pf_set_args[2] = c; pf_set_args[3] = d; pf_set_n++;
    usleep(5000);
}
static void pf_upd(uint32_t r0) { pf_upd_r0 = r0; pf_upd_n++; usleep(3000); }
static uint32_t pf_bl(uint32_t site, uint32_t to) { return 0xeb000000u | (((to - (site + 8)) >> 2) & 0xffffffu); }

static int prof_mode(void)
{
    #define PLOG(pat) (system("grep -q -E -- '" pat "' /dev/shm/rrmods/rrmods.log") == 0)
    map_page(0xe000); map_page(0x34d000); map_page(0x145000); map_page(0x157000); map_page(0x4c4000);
    map_page(0x1f6000); map_page(0x1f7000);
    stub(0xe8c8, (void *)pf_writei);
    /* callers: push {lr}; nop; bl <site>; pop {pc} */
    W32(0x34d130) = 0xe52de004u; W32(0x34d134) = 0xe320f000u; W32(0x34d138) = pf_bl(0x34d138, 0xe8c8); W32(0x34d13c) = 0xe49df004u;
    W32(0x34d26c) = 0xe52de004u; W32(0x34d270) = 0xe320f000u; W32(0x34d274) = pf_bl(0x34d274, 0xe8c8); W32(0x34d278) = 0xe49df004u;
    __builtin___clear_cache((char *)0x34d000, (char *)0x34e000);
    stub(0x15736c, (void *)pf_upd);
    W32(0x145b4c) = 0xe52de004u; W32(0x145b50) = 0xe3a00000u; W32(0x145b54) = pf_bl(0x145b54, 0x15736c); W32(0x145b58) = 0xe49df004u;
    __builtin___clear_cache((char *)0x145000, (char *)0x146000);
    stub(0x1f6474, (void *)pf_set);
    W32(0x4c4388) = 0x1f6474u; W32(0x4c438c) = 0x1f7b74u;
    typedef long (*wr)(uint32_t, uint32_t, uint32_t);
    typedef void (*f4)(uint32_t, uint32_t, uint32_t, uint32_t);
    long r = ((wr)(uintptr_t)0x34d130)(0x1111, 0x2222, 256);
    MCHECK(r == 256 && pf_pcm == 0x1111 && pf_buf == 0x2222 && pf_frames == 256, "P0 bench: the fake write site passes pcm, buffer, frames and the result (before loading)");

    SETCFG("rrfx = on\nprof = on\nprof_stat_ms = 3000\n");
    if (!dlopen("./" RRM_LIB, RTLD_NOW)) { printf("DLOPEN FAIL %s\n", dlerror()); return 2; }
    usleep(500000);
    MCHECK(PLOG("PROF_READY watch only: audio writes counted, PLAY screen timed, screen update timed") &&
           W32(0x34d138) != pf_bl(0x34d138, 0xe8c8) && W32(0x34d274) != pf_bl(0x34d274, 0xe8c8) && W32(0x4c4388) != 0x1f6474u &&
           W32(0x145b54) != pf_bl(0x145b54, 0x15736c), "P1 ready: both write sites, the table word and the update site point at the probe");
    pf_wr_n = 0;
    for (int i = 0; i < 40; i++) {
        r = ((wr)(uintptr_t)(i & 1 ? 0x34d26c : 0x34d130))(0x3333 + i, 0x4444, 512);
        if (r != 256 || pf_pcm != 0x3333u + i || pf_buf != 0x4444 || pf_frames != 512) break;
        usleep(5000);
    }
    MCHECK(pf_wr_n == 40, "P2 40 writes through both sites: the player's pcm, buffer and frame count reach snd_pcm_writei unchanged, its result comes back");
    pf_ret = -32; r = ((wr)(uintptr_t)0x34d130)(1, 2, 3); pf_ret = -77; long r2 = ((wr)(uintptr_t)0x34d26c)(1, 2, 3); pf_ret = 256;
    MCHECK(r == -32 && r2 == -77, "P3 an underrun (-32) and another error (-77) come back to the player as they were");
    usleep(400000);                                               /* a long gap between writes */
    ((wr)(uintptr_t)0x34d130)(1, 2, 3);
    for (int i = 0; i < 5; i++) {                                 /* PLAY frames: set + update */
        ((f4)(uintptr_t)W32(0x4c4388))(7, 8, 9, 10);
        ((void (*)(void))(uintptr_t)0x145b4c)();
    }
    MCHECK(pf_set_n == 5 && pf_set_args[0] == 7 && pf_set_args[3] == 10 && pf_upd_n == 5 && pf_upd_r0 == 0,
           "P4 the PLAY screen's Set gets r0-r3 unchanged; DS_GR_UpdateScreen still gets r0 = 0");
    for (int i = 0; i < 60 && !PLOG("PROF_AUDIO"); i++) usleep(100000);
    for (int i = 0; i < 70 && !PLOG("PROF_XRUN"); i++) usleep(100000);
    system("grep PROF_ /dev/shm/rrmods/rrmods.log | cut -c1-240");
    MCHECK(PLOG("PROF_XRUN audio underruns so far 1 \\(\\+1\\)"), "P5 an underrun gets its own line within 5 s (PROF_XRUN)");
    MCHECK(PLOG("PROF_AUDIO [0-9]+ s: 43 writes, [0-9]+ frames/s, underruns 1, other errors 1 \\(last -77\\), gap avg [0-9]+\\.[0-9] ms max (39|4[0-9])[0-9]\\.[0-9] ms$"),
           "P6 PROF_AUDIO: 43 writes, 1 underrun, 1 other error (-77), the ~400 ms gap as the longest");
    MCHECK(PLOG("PROF_SCREEN [0-9]+ s: PLAY screen 5 frames, avg [5-9]\\.[0-9] ms .*; update 5, avg [3-9]\\.[0-9] ms"),
           "P7 PROF_SCREEN: 5 PLAY frames (~5 ms each), 5 updates (~3 ms each)");
    printf("\nRESULT %s (%d failures)\n", fails ? "FAIL" : "ALL_PASS", fails);
    return fails ? 1 : 0;
}
