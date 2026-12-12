/* keys.h -- XDJ-RR Mods: public interface of the key notation module (src/mods/keys).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Live controls for the MODS menu: safe to call from the menu thread. Nothing is
 * saved: a power-off (or the next stick insert for Color FX) brings back RRMODS.txt.
 */
#ifndef RRM_KEYS_H
#define RRM_KEYS_H
#include <stddef.h>
#include <stdint.h>

/* 0 as exported, 1 Camelot, 2 classic, 3 Open Key. <0 = n/a. */
int   rrm_keys_info(int *k);
int   rrm_keys_set(int k);
const char *rrm_keys_name(int k);
/* key text from the export in the notation chosen in the MODS menu */
void  rrm_keys_text(const char *in, char *out, size_t cap);

#endif
