/* peek.h -- XDJ-RR Mods platform: fault-safe reads of the player's memory.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * The bytes go through a pipe, so a bad address makes write() fail (EFAULT)
 * instead of crashing the player. Any thread; at most 4096 bytes per call.
 */
#ifndef RRP_PEEK_H
#define RRP_PEEK_H
#include <stddef.h>
#include <stdint.h>

int rrp_peek(uint32_t addr, void *out, size_t n);            /* 0 = read */
static inline int rrp_peek_word(uint32_t addr, uint32_t *v) { return rrp_peek(addr, v, 4); }

#endif
