/* rrm_hook.c -- XDJ-RR Mods core: inline function hooks (d09).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * For player functions that are not reached through a vtable (e.g. the
 * waveform column drawer). Same safety model as the vtable swaps:
 *   - the first two instruction words must be exactly the expected stock
 *     words, or nothing is changed;
 *   - only the FIRST instruction is replaced, with one aligned 32-bit store
 *     (atomic for other threads: they run either the old or the new word);
 *   - the new word is a B (branch) to a small stub we place within the B
 *     range (+-32 MB) of the target, found in a free gap of the address map;
 *     the stub jumps to our function;
 *   - calling the original goes through a trampoline: the copied first
 *     instruction, then a jump to target + 4. The copied instruction must not
 *     use the PC (checked), so it behaves the same at its new address;
 *   - RAM only; a power-off returns the code to stock.
 */
#include "rrm.h"

#define HK_PAGE 4096
#define HK_RANGE (32u * 1024 * 1024 - 8)

static uint32_t *g_page;                          /* near page: stubs + trampolines */
static int g_used;                                /* words used in g_page */

static unsigned long hexnum(const char *p, const char **end)
{
    unsigned long v = 0;
    for (;; p++) {
        int c = *p, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) break;
        v = v * 16 + (unsigned)d;
    }
    *end = p;
    return v;
}

/* Is the page [a, a+HK_PAGE) inside a gap of /proc/self/maps? */
static int page_free(unsigned long a)
{
    int fd = open("/proc/self/maps", O_RDONLY);
    if (fd < 0) return 0;
    static char buf[32768];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    for (const char *l = buf; *l; ) {
        const char *e1, *e2;
        unsigned long lo = hexnum(l, &e1), hi = *e1 == '-' ? hexnum(e1 + 1, &e2) : 0;
        if (*e1 == '-' && a < hi && a + HK_PAGE > lo) return 0;
        const char *nl = strchr(l, '\n');
        if (!nl) break;
        l = nl + 1;
    }
    return 1;
}

/* One RWX page within branch range of target (all hooks so far are in
 * rbp's text, so one page near the first target serves them all). */
static int near_page(uint32_t target)
{
    if (g_page) {
        long d = (long)(uintptr_t)g_page - (long)target;
        return (d < (long)HK_RANGE && d > -(long)HK_RANGE) ? 0 : -1;
    }
    {   char b[32] = ""; int fd = open("/proc/sys/vm/mmap_min_addr", O_RDONLY);
        if (fd >= 0) { ssize_t n = read(fd, b, sizeof b - 1); close(fd); if (n > 0) b[n] = 0; }
        b[strcspn(b, "\n")] = 0;
        rrm_log("HOOK_PAGE looking near 0x%x (mmap_min_addr=%s)", target, b[0] ? b : "?"); }
    unsigned long lo = target > HK_RANGE ? target - HK_RANGE : HK_PAGE;
    unsigned long hi = (unsigned long)target + HK_RANGE - HK_PAGE;
    lo = (lo + HK_PAGE - 1) & ~(unsigned long)(HK_PAGE - 1);
    if (lo < 0x1000) lo = 0x1000;
    for (unsigned long a = lo; a <= hi; a += HK_PAGE) {
        if (!page_free(a)) continue;
        void *p = mmap((void *)a, HK_PAGE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) continue;
        if ((unsigned long)(uintptr_t)p != a) { munmap(p, HK_PAGE); continue; }
        g_page = p;
        rrm_log("HOOK_PAGE at %p (target 0x%x)", p, target);
        return 0;
    }
    rrm_log("HOOK_PAGE no free page within 32 MB of 0x%x -- hook refused, nothing changed", target);
    int fd = open("/proc/self/maps", O_RDONLY);                /* for the report: the first mappings */
    if (fd >= 0) {
        static char m[2048]; ssize_t n = read(fd, m, sizeof m - 1); close(fd);
        if (n > 0) { m[n] = 0; for (char *l = m, *e; *l && (e = strchr(l, '\n')); l = e + 1) { *e = 0; rrm_log("HOOK_MAP %s", l); } }
    }
    return -1;
}

/* ARM (A32) instruction that does not read or write the PC and is not a
 * branch: safe to run at another address. Conservative: any register field
 * equal to 15 refuses. */
static int pc_free(uint32_t w)
{
    if ((w >> 28) == 0xf) return 0;                       /* unconditional space: refuse */
    if (((w >> 25) & 7) == 5) return 0;                   /* B / BL */
    if ((w & 0x0ffffff0) == 0x012fff10) return 0;         /* BX */
    if ((w & 0x0e000000) == 0x08000000)                   /* LDM/STM: Rn, PC in list */
        return ((w >> 16) & 15) != 15 && !(w & 0x8000);  /* PC in the list: refuse */
    if ((w & 0x0fbf0f00) == 0x0d2d0b00) return 1;         /* VPUSH (sp-based) */
    if (((w >> 16) & 15) == 15 || ((w >> 12) & 15) == 15) return 0;
    if (!(w & 0x02000000) && (w & 15) == 15) return 0;
    return 1;
}

int rrm_inline_hook(uint32_t target, uint32_t w0, uint32_t w1, void *fn, void **orig)
{
    volatile uint32_t *t = (volatile uint32_t *)(uintptr_t)target;
    if (t[0] != w0 || t[1] != w1) {
        rrm_log("HOOK_REFUSED 0x%x holds %08x %08x, expected %08x %08x -- not changed", target, t[0], t[1], w0, w1);
        return -1;
    }
    if (!pc_free(w0)) { rrm_log("HOOK_REFUSED 0x%x first instruction %08x uses the PC", target, w0); return -1; }
    if (near_page(target) != 0) return -1;
    if (g_used + 5 > HK_PAGE / 4) { rrm_log("HOOK_REFUSED hook page full"); return -1; }
    uint32_t *stub = g_page + g_used;
    stub[0] = 0xe51ff004u;                                /* ldr pc, [pc, #-4] */
    stub[1] = (uint32_t)(uintptr_t)fn;
    uint32_t *tr = stub + 2;                              /* trampoline: original */
    tr[0] = w0;
    tr[1] = 0xe51ff004u;
    tr[2] = target + 4;
    __builtin___clear_cache((char *)stub, (char *)(stub + 5));
    long off = ((long)(uintptr_t)stub - (long)(target + 8)) >> 2;
    uint32_t b = 0xea000000u | ((uint32_t)off & 0x00ffffffu);
    uintptr_t pg = target & ~0xfffu;
    if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        rrm_log("HOOK_REFUSED mprotect 0x%x errno=%d", target, errno); return -1;
    }
    g_used += 5;
    *orig = tr;                                           /* before the hook goes live */
    __atomic_store_n(t, b, __ATOMIC_SEQ_CST);
    __builtin___clear_cache((char *)t, (char *)(t + 1));
    mprotect((void *)pg, 4096, PROT_READ | PROT_EXEC);
    rrm_log("HOOKED 0x%x: %08x -> %08x (stub %p, original via %p)", target, w0, b, (void *)stub, (void *)tr);
    return 0;
}

/* d27: BL at `site` -> stub { mov r1, sp; ldr pc, [pc, #-4]; fn }. The stub keeps lr
 * (= site + 4), so fn returns straight to the caller. */
static uint32_t bl_word(uint32_t site, uint32_t to)
{
    return 0xeb000000u | ((uint32_t)(((long)to - (long)(site + 8)) >> 2) & 0x00ffffffu);
}
static int call_hook(uint32_t site, uint32_t callee, void *fn, int plain);
int rrm_call_hook(uint32_t site, uint32_t callee, void *fn) { return call_hook(site, callee, fn, 0); }
/* d34: the stub only jumps (ldr pc): fn gets the callee's own arguments r0-r3 and stack, unchanged */
int rrm_call_hook_plain(uint32_t site, uint32_t callee, void *fn) { return call_hook(site, callee, fn, 1); }
static int call_hook(uint32_t site, uint32_t callee, void *fn, int plain)
{
    volatile uint32_t *t = (volatile uint32_t *)(uintptr_t)site;
    uint32_t want = bl_word(site, callee);
    if (t[0] != want) {
        rrm_log("HOOK_REFUSED call site 0x%x holds %08x, expected %08x (bl 0x%x) -- not changed", site, t[0], want, callee);
        return -1;
    }
    if (near_page(site) != 0) return -1;
    if (g_used + 3 > HK_PAGE / 4) { rrm_log("HOOK_REFUSED hook page full"); return -1; }
    uint32_t *stub = g_page + g_used;
    if (plain) {
        stub[0] = 0xe51ff004u;                            /* ldr pc, [pc, #-4] */
        stub[1] = (uint32_t)(uintptr_t)fn;
        stub[2] = 0xe7f000f0u;                            /* never reached (udf) */
    } else {
        stub[0] = 0xe1a0100du;                            /* mov r1, sp */
        stub[1] = 0xe51ff004u;                            /* ldr pc, [pc, #-4] */
        stub[2] = (uint32_t)(uintptr_t)fn;
    }
    __builtin___clear_cache((char *)stub, (char *)(stub + 3));
    uint32_t bl = bl_word(site, (uint32_t)(uintptr_t)stub);
    uintptr_t pg = site & ~0xfffu;
    if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        rrm_log("HOOK_REFUSED mprotect 0x%x errno=%d", site, errno); return -1;
    }
    g_used += 3;
    __atomic_store_n(t, bl, __ATOMIC_SEQ_CST);
    __builtin___clear_cache((char *)t, (char *)(t + 1));
    mprotect((void *)pg, 4096, PROT_READ | PROT_EXEC);
    rrm_log("HOOKED call site 0x%x: %08x -> %08x (stub %p)", site, want, bl, (void *)stub);
    return 0;
}
