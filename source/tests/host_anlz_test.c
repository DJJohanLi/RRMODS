/* host_anlz_test.c -- XDJ-RR Mods: host test of the PPTH reader in XZ's layered_wave_source.c with our patches.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * size_t is made 32 bits wide while that file is compiled, as on the unit. Each damaged file is read
 * in a child process from a buffer of exactly its size, so a read outside it is seen as a crash.
 * The prepared XZ folder goes in with -I.
 */
#include <errno.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#define size_t uint32_t
#include "ui/layered_wave_source.c"
#undef size_t

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (c) printf("PASS %s\n", msg); else { fails++; printf("FAIL %s\n", msg); } fflush(stdout); } while (0)
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint8_t g_f[4096]; static uint32_t g_n;
static void make(const char *path, uint32_t header, uint32_t head, uint32_t total, uint32_t len, int nul)
{
    uint32_t L = (uint32_t)strlen(path) + (nul ? 1 : 0);
    memset(g_f, 0, sizeof g_f); memcpy(g_f, "PMAI", 4); put32(g_f + 4, header); g_n = 28 + 16 + 2 * L; put32(g_f + 8, g_n);
    memcpy(g_f + 28, "PPTH", 4); put32(g_f + 32, head); put32(g_f + 36, total ? total : 16 + 2 * L); put32(g_f + 40, len ? len : 2 * L);
    for (uint32_t i = 0; i < L; i++) g_f[45 + 2 * i] = (uint8_t)path[i];
}
/* 0 read (path in out), 1 refused, 2 read outside the file */
static int run(char *out)
{
    int fd[2]; if (pipe(fd)) return 3;
    fflush(stdout);
    pid_t p = fork();
    if (!p) {                                       /* the file ends where 4 GB of unreadable pages start: file + a wrapped 32-bit offset lands there */
        unsigned long pg = (unsigned long)sysconf(_SC_PAGESIZE);
        char *m = mmap(NULL, 0x100000000ul + 4 * pg, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
        if (m == MAP_FAILED || mprotect(m + pg, pg, PROT_READ | PROT_WRITE)) _exit(9);
        uint8_t *f = (uint8_t *)m + 2 * pg - g_n; memcpy(f, g_f, g_n);
        char o[512] = ""; int r = xz_anlz_track_path(f, g_n, o, sizeof o);
        if (write(fd[1], o, sizeof o) < 0) _exit(9);
        _exit(r ? 1 : 0);
    }
    close(fd[1]); int st = 0; long k = read(fd[0], out, 512); close(fd[0]); waitpid(p, &st, 0);
    return k == 512 && WIFEXITED(st) && WEXITSTATUS(st) < 2 ? WEXITSTATUS(st) : 2;
}

int main(void)
{
    char o[512];
    make("/Contents/A/one.mp3", 28, 16, 0, 0, 1); CHECK(run(o) == 0 && !strcmp(o, "/Contents/A/one.mp3"), "S03 a good file: the path is read");
    make("/Contents/A/one.mp3", 28, 16, 0, 0, 0); CHECK(run(o) == 0 && !strcmp(o, "/Contents/A/one.mp3"), "S03 a path without its final NUL: the same");
    make("/Contents/A/one.mp3", 28, 16, 0xffffffffu, 0xffffffd8u, 0); CHECK(run(o) == 1, "S03 path length 0xffffffd8 (the sum wraps to 4): refused");
    make("/Contents/A/one.mp3", 0xfffffff4u, 16, 0, 0, 1); CHECK(run(o) == 1, "S03 header length 0xfffffff4 (wraps to 4): refused");
    make("/Contents/A/one.mp3", 28, 0xfffffff0u, 0xffffffffu, 2, 1); CHECK(run(o) == 1, "S03 section header length 0xfffffff0: refused");
    make("/Contents/A/one.mp3", 28, 16, 0, 4000, 1); CHECK(run(o) == 1, "S03 a path longer than its section: refused (as before)");
    int bad = 0; uint32_t s = 12345;                /* every field damaged at random, small and huge values */
    for (int i = 0; i < 400; i++) {
        make("/Contents/A/one.mp3", 28, 16, 0, 0, 1);
        for (int k = 0; k < 2; k++) { s = s * 1103515245u + 12345; static const int AT[5] = { 4, 8, 32, 36, 40 }; uint32_t v = s >> 8; put32(g_f + AT[(s >> 4) % 5], s & 1 ? v % 64 : s & 2 ? 0u - v % 64 : v * 256u); }
        if (run(o) == 2) bad++;
    }
    printf("     400 damaged files: %d read outside the buffer\n", bad);
    CHECK(!bad, "S03 400 damaged files: never a read outside the file");
    printf("RESULT %s (%d checks, %d failures)\n", fails ? "FAIL" : "ALL_PASS", checks, fails);
    return fails ? 1 : 0;
}
