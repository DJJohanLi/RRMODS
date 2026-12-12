/* peek.c -- XDJ-RR Mods platform: fault-safe reads of the player's memory.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#include "../core/rrm.h"
#include "peek.h"

static int g_pipe[2] = { -1, -1 };
static pthread_mutex_t g_peek_mx = PTHREAD_MUTEX_INITIALIZER;

int rrp_peek(uint32_t a, void *out, size_t n)
{
    if (a < 0x1000 || n > 4096) return -1;
    int result = -1;
    pthread_mutex_lock(&g_peek_mx);
    if (g_pipe[0] >= 0 || pipe(g_pipe) == 0) {
        ssize_t written = write(g_pipe[1], (const void *)(uintptr_t)a, n);
        if (written >= 0) {
            ssize_t got;
            do { got = read(g_pipe[0], out, (size_t)written); } while (got < 0 && errno == EINTR);
            if (got == (ssize_t)n) result = 0;
            else if (got != written) {           /* bytes may be left in the pipe: start a fresh one */
                close(g_pipe[0]); close(g_pipe[1]); g_pipe[0] = g_pipe[1] = -1;
            }
        }
    }
    pthread_mutex_unlock(&g_peek_mx);
    return result;
}
