/* bank_find.c -- run the RR's stems bank lookup (src/mods/stems/stembank.c, build d30) on a
 * stick laid out as <root>/usbN/<part>/CDJMODS/... and print what the unit would log.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 *   bank_find <root> <kind 2|3> <track id> <deck path> [<track id> <deck path> ...]
 * Build for the unit's CPU and run under qemu (stembank.c uses the ARM stat64 system call):
 *   arm-linux-gnueabi-gcc -O2 -o bank_find tools/stems/bank_find.c src/mods/stems/stembank.c src/platform/media.c
 *   qemu-arm-static -L /usr/arm-linux-gnueabi ./bank_find /media 2 980 "/media/usb1/sda1/Contents/x.flac"
 */
#include "../../src/core/rrm.h"
#include "../../src/mods/stems/stembank.h"
#include <time.h>

long rrm_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
void rrm_log(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); putchar('\n'); }

int main(int argc, char **argv)
{
    if (argc < 5 || (argc - 3) % 2) { fprintf(stderr, "usage: %s <root> <kind> <id> <path> [<id> <path> ...]\n", argv[0]); return 2; }
    int kind = atoi(argv[2]), bad = 0;
    for (int i = 3; i + 1 < argc; i += 2) {
        struct stm_bank b; char why[240];
        uint32_t id = (uint32_t)strtoul(argv[i], NULL, 10);
        long t0 = rrm_now_ms();
        int rc = stm_bank_find(argv[1], kind, id, argv[i + 1], &b, why, sizeof why);
        long ms = rrm_now_ms() - t0;
        if (rc == STM_FOUND)
            printf("id %u: %s bundle %s, 4 roles checked, %u frames, %u pages, three_part %d, %ld ms, index %u bytes %s%s\n",
                   id, b.fmt == STM_FMT_FLAC ? "FLAC" : "WAV", b.bundle, b.frames, b.role[0].pages, b.three_part, ms,
                   b.index_bytes, b.index_cached ? "cached" : "read", b.has_v2 ? ", index-v2 present" : "");
        else { printf("id %u: %s (%s)\n", id, rc == STM_NONE ? "none" : "refused", why); bad++; }
        stm_bank_free(&b);
    }
    return bad ? 1 : 0;
}
