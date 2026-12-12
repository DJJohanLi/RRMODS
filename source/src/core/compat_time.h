/* compat_time.h -- forced include for third_party code (build.sh).
 * The host headers redirect time() to __time64, which the unit's glibc 2.13
 * does not have; route it to rrm_time32 (src/mods/wave/wave.c) instead.
 * GPL-3.0-or-later. */
#include <time.h>
time_t rrm_time32(time_t *t);
#define time(t) rrm_time32(t)
