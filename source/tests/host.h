/* host.h -- XDJ-RR Mods: shared part of the host tests (tests/host_*.c, run by tools/test_host.sh).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Each host test compiles one real module file against small stand-ins for the player and the core,
 * on the build machine, with the sanitizers on. The modules keep pointers in uint32_t (the unit is
 * 32-bit); here uint32_t is widened to uintptr_t, so the same code works with 64-bit pointers.
 * Fixed player addresses the test needs are redefined to stand-ins. These tests check logic, memory
 * and data races only: nothing here runs ARM code or the player's.
 *
 * Use: #include the third-party headers the module needs (they keep the real uint32_t), then
 *      "host.h", redefine addresses, then #include the module's .c.
 * A test that needs the real src/core/rrm_core.c takes it in through host_core.h.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/resource.h>
#undef _GNU_SOURCE
#define syscall(...) (-1L)                          /* the modules' raw system calls carry ARM numbers */
#ifndef __linux__
#define SYS_sched_setscheduler 0
#define __NR_gettid 0
#define SYS_getdents64 0
#endif
#define uint32_t uintptr_t
#include "../src/core/rrm.h"

static long h_ms_off;                               /* tests move the clock on */
static void later(long ms) { __atomic_add_fetch(&h_ms_off, ms, __ATOMIC_RELAXED); }
static long h_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L + __atomic_load_n(&h_ms_off, __ATOMIC_RELAXED); }
static char h_log[256][360]; static int h_nlog;
static pthread_mutex_t h_mx = PTHREAD_MUTEX_INITIALIZER;
long rrm_now_ms(void) { return h_now(); }
void rrm_log(const char *fmt, ...)
{
    va_list a; va_start(a, fmt);
    pthread_mutex_lock(&h_mx);
    vsnprintf(h_log[h_nlog % 256], sizeof h_log[0], fmt, a); h_nlog++;
    pthread_mutex_unlock(&h_mx);
    va_end(a);
}
static int log_has(const char *s)
{
    int n = 0; pthread_mutex_lock(&h_mx);
    for (int i = 0; i < 256 && i < h_nlog; i++) if (strstr(h_log[i], s)) n++;
    pthread_mutex_unlock(&h_mx); return n;
}
static int fails, checks;
#define CHECK(c, msg) do { checks++; if (c) printf("PASS %s\n", msg); else { fails++; printf("FAIL %s\n", msg); } fflush(stdout); } while (0)
#define RESULT() do { printf("RESULT %s (%d checks, %d failures)\n", fails ? "FAIL" : "ALL_PASS", checks, fails); return fails ? 1 : 0; } while (0)
