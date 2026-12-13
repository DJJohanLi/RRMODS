/* harness_stemsmix.c -- XDJ-RR Mods bench: the mix checks of harness mode `stemsbank` (d30 steps
 * 4-10: the playing threads, the mix on the hook, the timing check, the two mix modes). Included by
 * harness.c just before main(); kept apart so harness.c stays under the 256 KB source-file limit of
 * tools/check_no_secrets.sh. The mix's samples are checked in tests/stemmix_test.c.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif
#define BLOGQ(pat) (system("grep -q -E -- '" pat "' /dev/shm/rrmods/rrmods.log") == 0)
#define BREC(d) (*(volatile uint32_t *)(uintptr_t)(0x1e291a4 + 0x1610 + (d) * 0x5c))
#define BKIND(d) (*(volatile uint8_t *)(uintptr_t)(0x1e291a4 + 0x1610 + (d) * 0x5c + 9))
#define BID(d) (*(volatile uint32_t *)(uintptr_t)(0x1e291a4 + 0x1610 + (d) * 0x5c + 12))
#define BLOAD(d, kind, id, rel) do { BREC(d) = 7; usleep(300000); snprintf(g_stm_path[d], sizeof g_stm_path[d], SB_ROOT "%s", rel); \
BKIND(d) = (kind); BID(d) = (id); BREC(d) = 18; usleep(700000); nload++; } while (0)
#define XSTOCK(d, p) ({ int ok_ = 1; for (int i_ = 0; i_ < 512; i_++) { float v_ = (float)stm_nz((p) + 16 + i_) / 32768.0f; if (g_stm_out[d][2 * i_] != v_ || g_stm_out[d][2 * i_ + 1] != -v_) { ok_ = 0; break; } } ok_; })
#define XZERO(d) ({ int ok_ = 1; for (int i_ = 0; i_ < 1024; i_++) if (g_stm_out[d][i_] != 0.0f) { ok_ = 0; break; } ok_; })
static int nload;                                   /* loads made by BLOAD (mode stemsbank) */

/* step 10 (a): a Master Tempo worker named before it reads: it waits past a thread scan (1 s),
 * then reads deck 1 once (512 frames at page 9) */
static float g_stm_late_out[1024];
static void *stm_mt_late(void *a)
{
    stm_fn f = (stm_fn)(uintptr_t)W32(0x3a7cd0);
    prctl(PR_SET_NAME, "FGPR:2", 0, 0, 0);
    usleep(1600000);
    for (int i = 0; i < 512; i++) { float v = (float)stm_nz(296000 + 16 + (uint32_t)i) / 32768.0f; g_stm_late_out[2 * i] = v; g_stm_late_out[2 * i + 1] = -v; }
    f(g_stm_rd[0], 296000, g_stm_late_out, 512);
    return a;
}

static void stems_mix_checks(void)
{
    SETCFG("rrfx = on\nstems = on\nstems_media = " SB_ROOT "\nbrowse = off\nstems_mix = sum\nstems_mute = vocal\n"); usleep(600000);
    MCHECK(BLOGQ("STEMS_MUTE deck 1: vocal MUTED, drums on, harmonics on \\(test setting stems_mute\\)"), "KM2 test setting stems_mute = vocal: deck 1 vocal muted (deck 2 has no live bank)");
    stm_play(0, 1000, 512 * 8, 1, 0);
    MCHECK(XSTOCK(0, 1000 + 512 * 7) && !BLOGQ("STEMS_THREAD"), "KM3 audio thread not learned yet: stock output although a stem is muted");
    g_stm_side_run = 1; pthread_t xth; pthread_create(&xth, NULL, stm_side, NULL);
    g_stm_bulk_run = 1; pthread_t bth; pthread_create(&bth, NULL, stm_bulk, NULL);
    prctl(PR_SET_NAME, "JuceALSA", 0, 0, 0);                         /* the playing thread, named as on the unit */
    for (int i = 0; i < 80; i++) stm_play(0, 2000 + (i % 20) * 512 * 20, 512 * 20, 1, 4000);       /* ~6.5 s inside pages 0-6 */
    g_stm_bulk_run = 0; pthread_join(bth, NULL);
    system("grep STEMS_THREAD /dev/shm/rrmods/rrmods.log | cut -c1-260");
    MCHECK(BLOGQ("STEMS_THREAD playing thread tid [0-9]+ .JuceALSA. learned by name") && !BLOGQ("STEMS_THREAD playing thread tid [0-9]+ .(CueBuffer|AutoCue)."),
           "KM4 the audio thread is learned by its name (JuceALSA, step 10: from the 1 s scan of the process's threads); the bulk reader (CueBuffer, more calls) and AutoCue never");
    MCHECK(BLOGQ("STEMS_SYNC deck 1 confirmed: shift 4 frames \\(predicted 4\\), corr 1.0000 .*full mix no longer cached"),
           "KS1 step 5: the timing check confirms the predicted shift on the stock output (corr 1.0000) and drops the full mix");
    stm_play(0, 50000, 512 * 40, 1, 2000);                         /* the jump: the worker moves the window (pages 0-7) */
    MCHECK(XZERO(0), "KM5 vocal muted, after the fade: the output = drums + harmonics of the bank (silent here), not the stock block");
    stm_play(0, 296000, 512 * 2, 1, 0);
    MCHECK(XZERO(0), "KM6 a jump to page 9 (filled while playing page 5: the window reaches 7 pages ahead, step 7): the muted vocal stays muted (a page not ready = stock: stemmix_test M13)");
    stems_cue_checks();                                  /* d30 step 7: tests/harness_stemscue.c */
    stm_play(0, 1000000, 512, 1, 0);
    MCHECK(XSTOCK(0, 1000000), "KM6b past the end of the stems: the stock block");
    {   /* step 10 (a): a Master Tempo worker that exists before it reads (as FGPR:N on the unit) is
         * learned by its name from the 1 s thread scan, so its first call is already mixed */
        stm_play(0, 296000 - 512 * 4, 512 * 4, 1, 2000); usleep(300000);   /* the window at page 9 (KM6b read past the end) */
        pthread_t ft; pthread_create(&ft, NULL, stm_mt_late, NULL); pthread_join(ft, NULL);
        int z = 1; for (int i = 512; i < 1024; i++) if (g_stm_late_out[i] != 0.0f) { z = 0; printf("  KM12: frame %d = %g\n", i / 2, g_stm_late_out[i]); break; }
        usleep(1200000);                                   /* its STEMS_THREAD line comes with the next scan */
        MCHECK(z && BLOGQ("STEMS_THREAD playing thread tid [0-9]+ .FGPR:2. learned by name \\(before its first call\\)"),
               "KM12 step 10: a thread named FGPR:2 that starts reading after the scan is mixed on its first call (vocal muted from the first block, after the 256-frame fade)");
        usleep(1000000);
        MCHECK(BLOGQ("STEMS_THREAD tid [0-9]+ .FGPR:2. ended: its playing slot is free again"), "KM13 step 10: a playing thread that ended frees its slot within the next scan");
    }
    /* step 10 (c): stems_mix = diff (a test setting since step 11): only the muted vocal stays cached; the bank's
     * stems are silent here, so stock − vocal = the stock block (the samples: stemmix_test D1-D8) */
    SETCFG("rrfx = on\nstems = on\nstems_media = " SB_ROOT "\nbrowse = off\nstems_mix = diff\nstems_mute = vocal\n"); usleep(700000);
    stm_play(0, 296000, 512 * 2, 1, 0);
    MCHECK(BLOGQ("STEMS_MIX mode diff") && BLOGQ("STEMS_CACHE deck 1: drums, harmonics no longer cached \\([0-9]+ KB given back\\)") && XSTOCK(0, 296000 + 512),
           "KM14 step 10: stems_mix = diff (test setting): only the muted stem stays cached (drums and harmonics given back); output = stock − vocal");
    SETCFG("rrfx = on\nstems = on\nstems_media = " SB_ROOT "\nbrowse = off\nstems_mute = none\n"); usleep(600000);
    MCHECK(BLOGQ("STEMS_MUTE deck 1: vocal on, drums on, harmonics on"), "KM7 stems_mute = none: every stem on again");
    MCHECK(system("grep 'STEMS_MIX mode' /dev/shm/rrmods/rrmods.log | tail -1 | grep -q 'mode sum (the audible stems added up)$'") == 0,
           "KM15 step 11 (run 7): no stems_mix line = sum, the default again");
    stm_play(0, 60000, 512 * 2, 1, 0); stm_play(0, 61024, 512, 1, 0);
    MCHECK(XSTOCK(0, 61024), "KM8 every stem on (after the fade back): the stock block untouched, bit-exact");
    g_stm_side_run = 0; pthread_join(xth, NULL);
    SETCFG("rrfx = on\nstems = on\nstems_media = " SB_ROOT "\nbrowse = off\nstems_mix = sum\nstems_mute = drums\n"); usleep(600000);
    BLOAD(0, 2, 983, "/usb1/sda1/Contents/x/T5.m4a");
    MCHECK(BLOGQ("STEMS_BANK deck 1 id 983: refused \\(file_path /Contents/x/other.mp3 is not the deck.s /Contents/x/T5.m4a\\)"), "K5 file_path differs from the deck's file: refused");
    MCHECK(BLOGQ("STEMS_MIX deck 1 done \\(unloaded\\): [1-9][0-9]* calls mixed \\([0-9.]+ s read\\), [1-9][0-9]* calls stock while a page was not ready, [0-9]+ while the timing was not confirmed; timing confirmed \\(shift 4\\)"), "KM9 the next load: one summary line for the last track (calls mixed, calls stock, timing)");
    MCHECK(BLOGQ("STEMS_MUTE deck 1: vocal on, drums MUTED, harmonics on \\(test setting stems_mute, at load\\)"), "KM10 mutes reset at each load; the test setting applies again at the load");
    { pthread_t mth; pthread_create(&mth, NULL, stm_mt, NULL); pthread_join(mth, NULL); }
    MCHECK(BLOGQ("STEMS_THREAD playing thread tid [0-9]+ .FGPR:0. learned by name"), "KM11 Master Tempo: the FGPR:N worker that reads the deck becomes another playing thread (named after it started: learned at the next 1 s scan)");
}
