/* stemsrc.h -- XDJ-RR Mods: where a source file's samples sit on the RR against a 44.1 kHz
 * OverCue stems bank (build d30 step 4).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Worker-thread code (reads the head of the file). shift = the RR's getStreamAt position minus
 * the stems frame of the same sample, predicted from the file kind (measured on the unit in d29).
 * Kinds that were never measured are refused (the deck plays stock); step 5's correlator will
 * confirm the shift on the audio itself.
 */
#ifndef RRM_STEMSRC_H
#define RRM_STEMSRC_H
#include <stddef.h>
#include <stdint.h>

struct stm_src {
    int32_t shift;            /* frames at 44.1 kHz */
    char kind[64];            /* for the log, e.g. "MP3 LAME Info frame (LAME3.100)" */
};

/* 0 = shift known; -1 = refused (why says why) */
int stm_src_shift(const char *path, struct stm_src *o, char *why, size_t wn);

/* the same, from the first bytes of a file already in memory (bench); ext = ".mp3" etc. */
int stm_src_shift_mem(const char *ext, const uint8_t *b, size_t n, struct stm_src *o, char *why, size_t wn);

#endif
