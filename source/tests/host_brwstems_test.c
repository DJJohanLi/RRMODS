/* host_brwstems_test.c -- XDJ-RR Mods: host test of the stems marks in src/mods/browse/browse.c (index.json not readable at first).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * See tests/host.h. One library is in the list; stm_index_ids is a stand-in that fails as told.
 */
#include "pdb/pdb.h"
#include "host.h"
#include "../src/mods/browse/browse.c"

static int t_fail, t_none, t_reads, t_stems = 1;
const char *rrp_media_root(void) { return "/media"; }
int rrp_peek(uint32_t a, void *o, size_t n) { (void)a; (void)o; (void)n; return -1; }
int rrm_cfg(const char *k, char *o, size_t n) { (void)k; (void)o; (void)n; return 0; }
int rrm_cfg_on(const char *k, int d) { return strcmp(k, "stems") ? d : t_stems; }
int stm_index_ids(const char *m, uint32_t **ids, uint32_t *n)
{
    (void)m; t_reads++; *ids = NULL; *n = 0;
    if (t_none) return 0;
    if (t_fail > 0) { t_fail--; return -1; }
    *ids = malloc(sizeof **ids); (*ids)[0] = 7; *n = 1; return 1;
}
static struct lib *fresh(void) { struct lib *l = calloc(1, sizeof *l); strcpy(l->dir, "/stick"); l->n = 1; l->t = calloc(1, sizeof *l->t); l->t[0].id = 7; g_lib[0] = l; t_reads = 0; return l; }
static long g_t = 100000;
static void run(int sec) { for (int i = 0; i < sec; i++) { g_t += 1000; stems_follow(g_t); } }

int main(void)
{
    struct lib *l = fresh(); run(5); CHECK(brw_lib_has_stems(l, 7) && t_reads == 1, "F16 a good index.json: marked after one read");
    run(120); CHECK(t_reads == 1, "F16 and not read again");
    t_fail = 1; l = fresh(); run(5); CHECK(!brw_lib_has_stems(l, 7) && t_reads == 1, "F16 the first read fails: no mark yet");
    run(15); CHECK(brw_lib_has_stems(l, 7) && t_reads == 2, "F16 the next try brings the marks");
    t_fail = 1000; l = fresh(); run(600); CHECK(t_reads > 1 && t_reads <= 4, "F16 an index.json that never reads is given up after 4 tries"); t_fail = 0;
    t_none = 1; l = fresh(); run(600); CHECK(t_reads == 1, "F16 a stick without index.json is looked at once"); t_none = 0;
    t_stems = 0; l = fresh(); run(60); CHECK(t_reads == 0 && !brw_lib_has_stems(l, 7), "F16 stems = off: nothing is read");
    RESULT();
}
