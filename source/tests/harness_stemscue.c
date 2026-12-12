/* harness_stemscue.c -- XDJ-RR Mods bench: the cue checks of harness mode `stemsbank` (d30 step 7,
 * the stems pages kept at the player's buffered cues). Included by harness.c just before main();
 * kept apart so harness.c stays under the 256 KB source-file limit of tools/check_no_secrets.sh.
 * The cue slots themselves (reads through a window miss, sharing, moves) are in stemcache_test.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

/* Deck 1 has the WAV bank bbbb (silent PCM, shift 4) with the vocal muted. The fake PcmReader gets
 * the player's cue words: CUE point (state 3 at +168, in-point +172) and hot cue A (HotCueBuffer
 * at +0x42c170: state 2, in-point +4) at 296000 = stems page 9; hot cue B still storing (state 1). */
static void stems_cue_checks(void)
{
    char *rd = (char *)g_stm_rd[0];
    *(uint32_t *)(rd + 0xa8) = 3; *(uint32_t *)(rd + 0xac) = 44100;
    *(uint32_t *)(rd + 0x42c170) = 2; *(uint32_t *)(rd + 0x42c174) = 296000;
    *(uint32_t *)(rd + 0x42c170 + 0x17afc8) = 1; *(uint32_t *)(rd + 0x42c174 + 0x17afc8) = 100000;
    usleep(5800000);                                   /* STEMS_CUES: at most one line per 5 s per deck */
    system("grep STEMS_CUES /dev/shm/rrmods/rrmods.log | cut -c1-200");
    MCHECK(system("grep -q -E -- 'STEMS_CUES deck 1: 2 buffered cues CUE 0:00.9 A 0:06.7 \\(their stems pages are kept\\)' /dev/shm/rrmods/rrmods.log") == 0,
           "KC1 the player's buffered cues read from the reader (CUE point; hot cue A stored; B still storing = left out), on the stems timeline (shift 4)");
    stm_play(0, 296000, 512 * 2, 1, 0);
    int zero = 1;
    for (int i = 0; i < 1024; i++) if (g_stm_out[0][i] != 0.0f) { zero = 0; break; }
    MCHECK(zero, "KC2 a jump to hot cue A (page 9): its stems are there at once, the muted vocal stays muted");
    *(uint32_t *)(rd + 0xa8) = 0; *(uint32_t *)(rd + 0x42c170) = 0; *(uint32_t *)(rd + 0x42c170 + 0x17afc8) = 0;
    /* d30 step 9: the worker's placement is logged once; STEMS_POS gives frames per call and repeats,
     * and its counts never wrap (run 4: the first line after a load showed 4294862411) */
    MCHECK(system("grep -q -E 'STEMS_CPU worker: (SCHED_IDLE, (on cpu1|core move refused)|SCHED_IDLE refused)' /dev/shm/rrmods/rrmods.log") == 0,
           "KC3 step 9: the stems worker's placement is logged (SCHED_IDLE on cpu1, or why not)");
    for (int i = 0; i < 64; i++) { stm_play(0, 296000 + (uint32_t)i * 25, 25, 1, 0); stm_play(0, 296000 + (uint32_t)i * 25, 25, 1, 0); usleep(500000); }
    system("grep STEMS_POS /dev/shm/rrmods/rrmods.log | cut -c1-260");
    MCHECK(system("grep -q -E 'STEMS_POS deck 1 .*calls \\(512 frames each, [0-9]+ at the same position again\\), [0-9]{1,6} not ready' /dev/shm/rrmods/rrmods.log") == 0 &&
           system("grep STEMS_POS /dev/shm/rrmods/rrmods.log | grep -q -E '[0-9]{10}'") != 0,
           "KC4 step 9: STEMS_POS gives frames per call and the reads at the same position again; no wrapped count");
}
