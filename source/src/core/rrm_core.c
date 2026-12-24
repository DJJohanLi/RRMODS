/* rrm_core.c -- XDJ-RR Mods core: load, log, settings, poll thread, patches, keys.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#include "rrm.h"

extern const rrm_module *const rrm_modules[];    /* modules.c, NULL-terminated */

/* --------------------------------- log ----------------------------------- */
static FILE *g_log;
static pthread_mutex_t g_logmx = PTHREAD_MUTEX_INITIALIZER;

/* Raw ARM EABI clock_gettime (nr 263, 32-bit timespec): avoids the time64
 * symbol redirects of modern headers, which glibc 2.13 on the device lacks. */
#ifdef RRM_JUMP_BENCH
/* Only the separate timing-test library has an externally driven clock. */
static long bench_ms = 1000000;
__attribute__((visibility("default"))) void rrm_jump_bench_time(long ms) { bench_ms = ms; }
#endif
long rrm_now_ms(void)
{
#ifdef RRM_JUMP_BENCH
    return bench_ms;
#else
    struct { int32_t sec, nsec; } ts = {0, 0};
    syscall(263, 1 /* CLOCK_MONOTONIC */, &ts);
    return (long)ts.sec * 1000L + ts.nsec / 1000000L;
#endif
}

void rrm_log(const char *fmt, ...)
{
    pthread_mutex_lock(&g_logmx);
    if (g_log && ftell(g_log) <= 512 * 1024) {    /* cap: never fill tmpfs */
        va_list ap;
        fprintf(g_log, "%ld tid=%ld ", rrm_now_ms(), (long)syscall(SYS_gettid));
        va_start(ap, fmt);
        vfprintf(g_log, fmt, ap);
        va_end(ap);
        fputc('\n', g_log);
        fflush(g_log);
    }
    pthread_mutex_unlock(&g_logmx);
}

int rrm_is_msg_thread(void)
{
    void *mm = *(void **)(uintptr_t)A_MM_INSTANCE;
    return mm ? CALL(fn_ismsg, A_MM_ISMSGTHREAD)(mm) : -1;
}

void *rrm_dj(void) { return CALL(fn_getinst, A_DJ_GETINSTANCE)(); }

/* ------------------------------- settings -------------------------------- */
/* The poll thread is the only writer; readers copy under the lock. */
static char g_cfg[2048];
static pthread_mutex_t g_cfgmx = PTHREAD_MUTEX_INITIALIZER;

static int cfg_load(void)                         /* 1 if the content changed */
{
    char buf[sizeof g_cfg];
    ssize_t n = 0;
    int fd = open(RRM_CONFIG, O_RDONLY);
    if (fd >= 0) { n = read(fd, buf, sizeof buf - 1); close(fd); }
    buf[n > 0 ? n : 0] = 0;
    pthread_mutex_lock(&g_cfgmx);
    int changed = strcmp(buf, g_cfg) != 0;
    if (changed) memcpy(g_cfg, buf, sizeof g_cfg);
    pthread_mutex_unlock(&g_cfgmx);
    return changed;
}

int rrm_cfg(const char *key, char *out, size_t n)
{
    int found = 0;
    size_t kl = strlen(key);
    pthread_mutex_lock(&g_cfgmx);
    for (const char *line = g_cfg; *line; ) {
        const char *end = strchr(line, '\n');
        if (!end) end = line + strlen(line);
        const char *p = line;
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        if ((size_t)(end - p) > kl && strncasecmp(p, key, kl) == 0) {
            const char *q = p + kl;
            while (q < end && (*q == ' ' || *q == '\t')) q++;
            if (q < end && *q == '=') {
                q++;
                while (q < end && (*q == ' ' || *q == '\t')) q++;
                const char *e = end;
                while (e > q && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
                size_t L = (size_t)(e - q);
                if (L >= n) L = n - 1;
                for (size_t i = 0; i < L; i++) {
                    char c = q[i];
                    out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
                }
                out[L] = 0;
                found = 1;                        /* last occurrence wins */
            }
        }
        line = *end ? end + 1 : end;
    }
    pthread_mutex_unlock(&g_cfgmx);
    return found;
}

int rrm_cfg_on(const char *key, int def)
{
    char v[16];
    if (!rrm_cfg(key, v, sizeof v)) return def;
    if (!strcmp(v, "on") || !strcmp(v, "yes") || !strcmp(v, "1") || !strcmp(v, "true")) return 1;
    if (!strcmp(v, "off") || !strcmp(v, "no") || !strcmp(v, "0") || !strcmp(v, "false")) return 0;
    return def;
}

/* -------------------------------- patches -------------------------------- */
static int patch_slot(uint32_t slot, uint32_t expect, void *fn)
{
    uint32_t *p = (uint32_t *)(uintptr_t)slot;
    if (*p != expect) { rrm_log("PATCH_REFUSED slot=0x%x has 0x%x expected 0x%x", slot, *p, expect); return -1; }
    uintptr_t pg = slot & ~0xfffu;
    if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        rrm_log("MPROTECT_RW_FAILED slot=0x%x errno=%d", slot, errno); return -1;
    }
    __atomic_store_n(p, (uint32_t)(uintptr_t)fn, __ATOMIC_SEQ_CST);
    mprotect((void *)pg, 4096, PROT_READ | PROT_EXEC);
    rrm_log("PATCHED slot=0x%x 0x%x -> %p", slot, expect, fn);
    return 0;
}

static volatile int g_keys_on;

int rrm_patch_all(const rrm_patch *p, int n)
{
    for (int i = 0; i < n; i++) {                 /* all-or-nothing gate */
        uint32_t have = *(uint32_t *)(uintptr_t)p[i].slot;
        if (have != p[i].expect) {
            rrm_log("PATCH_GROUP_REFUSED %s slot=0x%x has 0x%x expected 0x%x -- nothing patched",
                    p[i].what, p[i].slot, have, p[i].expect);
            return -1;
        }
    }
    for (int i = 0; i < n; i++) {
        if (patch_slot(p[i].slot, p[i].expect, p[i].fn) == 0) continue;
        int stuck = 0;                            /* this one could not be written: put the earlier ones back */
        for (int k = i - 1; k >= 0; k--)
            if (patch_slot(p[k].slot, (uint32_t)(uintptr_t)p[k].fn, (void *)(uintptr_t)p[k].expect) != 0) {
                stuck++;
                if (p[k].slot == MX_SLOT_AEC) g_keys_on = 1;   /* still ours */
            }
        rrm_log("PATCH_GROUP_UNDONE %s slot=0x%x could not be written: %d slots put back to stock, %d could not be",
                p[i].what, p[i].slot, i - stuck, stuck);
        return stuck ? -2 : -1;
    }
    for (int i = 0; i < n; i++) if (p[i].slot == MX_SLOT_AEC) g_keys_on = 1;
    return 0;
}

/* ---------------------------------- keys --------------------------------- */
#define RRM_MAXKEYFN 8
static rrm_key_fn g_keyfn[RRM_MAXKEYFN];
static int g_nkeyfn;
static volatile int g_debug;

/* the hook may be live already: the key thread must not see the count before the handler */
void rrm_key_subscribe(rrm_key_fn fn)
{
    int n = __atomic_load_n(&g_nkeyfn, __ATOMIC_ACQUIRE);
    if (n < RRM_MAXKEYFN) { g_keyfn[n] = fn; __atomic_store_n(&g_nkeyfn, n + 1, __ATOMIC_RELEASE); }
}

/* DEBUG ONLY (debug = on): record every unhandled mixer key. Rate-limited per
 * (id, action): a repeat within 250 ms is not logged. Never changes the event. */
#define KEYLOG_N 64
static uint16_t g_kl_id[KEYLOG_N];
static uint8_t  g_kl_act[KEYLOG_N];
static long     g_kl_ms[KEYLOG_N];
static void keylog(uint16_t id, const uint8_t *b, int r)
{
    long now = rrm_now_ms();
    unsigned i = (id * 2654435761u) >> 26;        /* 0..63 */
    if (g_kl_id[i] == id && g_kl_act[i] == b[11] && now - g_kl_ms[i] < 250) return;
    g_kl_id[i] = id; g_kl_act[i] = b[11]; g_kl_ms[i] = now;
    /* the value is at key+12 (op 5 analog, op 4 rotate delta; as PcControl*Data::updateValue
     * reads it). d22 printed key+32, which is always 0. */
    rrm_log("KEYLOG id=0x%04x b10=%02x b11=%02x v12=%d -> ev=0x%x", id, b[10], b[11],
            *(const int32_t *)(b + 12), r);
}

static int h_aec(void *mixer, const void *key, int *x)
{
    int r = CALL(fn_aec, MX_ORIG_AEC)(mixer, key, x);
    const uint8_t *b = (const uint8_t *)key;
    unsigned id = *(const uint16_t *)(b + 8);
    int handled = 0;
    int n = __atomic_load_n(&g_nkeyfn, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n && !handled; i++) r = g_keyfn[i](mixer, id, b, r, &handled);
    if (!handled && g_debug) keylog((uint16_t)id, b, r);
    return r;
}

rrm_patch rrm_key_patch(void)
{
    rrm_patch p = { MX_SLOT_AEC, MX_ORIG_AEC, (void *)h_aec, "Mixer::asEventCode" };
    return p;
}

int rrm_keys_install(void)
{
    if (g_keys_on) return 0;
    rrm_patch p = rrm_key_patch();
    return rrm_patch_all(&p, 1);
}

/* ------------------------------ central keys ------------------------------- */
#define RRM_MAXONKEY 8
static rrm_onkey_fn g_onkeyfn[RRM_MAXONKEY];
static int g_nonkeyfn, g_onkey_on;
typedef int (*fn_onkey)(void *km, void *key);

void rrm_onkey_subscribe(rrm_onkey_fn fn)
{
    int n = __atomic_load_n(&g_nonkeyfn, __ATOMIC_ACQUIRE);
    if (n < RRM_MAXONKEY) { g_onkeyfn[n] = fn; __atomic_store_n(&g_nonkeyfn, n + 1, __ATOMIC_RELEASE); }
}

/* Kept keys still count as activity. The player's power manager is
 * one of the key manager's listeners: on each key it restarts the auto-standby
 * and screen-saver timers (and wakes a dimmed screen). A key a mod keeps never
 * reaches the listeners, so it is handed to the power manager's own onKey, on
 * this (the key) thread as stock does. Nothing is re-implemented: which key
 * restarts which timer stays the player's rule. Stock-checked at install. */
typedef void *(*fn_pmget)(void);
typedef int (*fn_pmkey)(void *pm, const void *key);
static int g_pm_ok, g_pm_obj;                     /* functions checked; object: 0 not yet, 1 ok, -1 not stock */
static volatile unsigned g_pm_passed;

unsigned rrm_pm_passed(void) { return g_pm_passed; }

static void pm_check(void)
{
    const uint32_t *g = (const uint32_t *)(uintptr_t)A_PM_GET, *k = (const uint32_t *)(uintptr_t)A_PM_ONKEY;
    g_pm_ok = g[0] == PMG_W0 && g[1] == PMG_W1 && k[0] == PMK_W0 && k[1] == PMK_W1;
    if (g_pm_ok) rrm_log("PM_ONKEY stock check OK: keys kept by a mod are passed to the player's power manager (screen saver, auto standby)");
    else rrm_log("PM_ONKEY stock check REFUSED (getPowerManager 0x%x 0x%x, onKey 0x%x 0x%x) -- kept keys do not reach the power manager",
                 g[0], g[1], k[0], k[1]);
}

static void pm_pass(void *key)
{
    if (!g_pm_ok || g_pm_obj < 0) return;
    void *pm = CALL(fn_pmget, A_PM_GET)();
    if (!pm) return;                              /* early boot: not made yet */
    if (!g_pm_obj) {                              /* once: the object's onKey slot (vtable +0xc) is stock's */
        uint32_t vt = *(const uint32_t *)pm, slot = vt ? ((const uint32_t *)(uintptr_t)vt)[3] : 0;
        g_pm_obj = slot == A_PM_ONKEY ? 1 : -1;
        if (g_pm_obj < 0) { rrm_log("PM_ONKEY power manager's onKey slot is 0x%x, not stock -- not called", slot); return; }
    }
    CALL(fn_pmkey, A_PM_ONKEY)(pm, key);          /* its result (1 only while going to standby) is not used */
    g_pm_passed++;
}

static int h_onkey(void *km, void *key)
{
    int hold = 0;
    static int tagged;
    if (!tagged) { tagged = 1; rrm_thread_tag("key", NULL); }   /* the player's key thread: tagged, not renamed */
    if (key) {
        const uint8_t *b = (const uint8_t *)key;
        unsigned id = *(const uint16_t *)(b + 8), ch = b[10], op = b[11] & 0x0f;
        int n = __atomic_load_n(&g_nonkeyfn, __ATOMIC_ACQUIRE);
        for (int i = 0; i < n; i++) hold |= g_onkeyfn[i](id, ch, op, b);
    }
    /* Held back: the player never sees the key. Stock onKey is void (r0 is
     * left as 'this' on its early exits), so hand back the same. */
    if (hold) { if (key) pm_pass(key); return (int)(uintptr_t)km; }
    return CALL(fn_onkey, KM_ORIG_ONKEY)(km, key);
}

int rrm_onkey_install(void)
{
    if (g_onkey_on) return 0;
    rrm_patch p = { KM_SLOT_ONKEY, KM_ORIG_ONKEY, (void *)h_onkey, "KeyManager::onKey" };
    if (rrm_patch_all(&p, 1) != 0) return -1;
    g_onkey_on = 1;
    pm_check();
    return 0;
}

/* --------------------------------- life ---------------------------------- */
static int g_enabled[RRM_MAX_MODULES];
static int g_state[RRM_MAX_MODULES];              /* 1 on, 0 off, -1 refused */
static int g_nmod;

static volatile int g_core_ready;               /* v1.0.0: every module's init has run */

int rrm_module_count(void) { return g_nmod; }
int rrm_core_ready(void) { return g_core_ready; }
int rrm_module_loaded(int i) { return i >= 0 && i < g_nmod && g_enabled[i]; }
const char *rrm_module_state(int i, int *state)
{
    if (i < 0 || i >= g_nmod) return NULL;
    *state = g_state[i];
    return rrm_modules[i]->name;
}

/* Memory report once a minute (d12: free RAM dropped during the d11 test).
 * Player RSS from /proc/self/status, free + cache from /proc/meminfo. */
static unsigned long kb_after(const char *buf, const char *key)
{
    const char *p = strstr(buf, key);
    if (!p) return 0;
    p += strlen(key);
    while (*p == ' ' || *p == '\t') p++;
    unsigned long v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (unsigned long)(*p++ - '0');
    return v;
}
static void mem_report(void)
{
    static long last;
    long now = rrm_now_ms();
    if (last && now - last < 60000) return;
    last = now;
    char a[2048], b[2048]; int fd; ssize_t n;
    a[0] = b[0] = 0;
    if ((fd = open("/proc/self/status", O_RDONLY)) >= 0) { n = read(fd, a, sizeof a - 1); close(fd); a[n > 0 ? n : 0] = 0; }
    if ((fd = open("/proc/meminfo", O_RDONLY)) >= 0) { n = read(fd, b, sizeof b - 1); close(fd); b[n > 0 ? n : 0] = 0; }
    unsigned long fr = kb_after(b, "MemFree:"), ca = kb_after(b, "\nCached:"), bu = kb_after(b, "Buffers:");
    rrm_log("MEM player rss %lu MB (peak %lu MB), free %lu MB, cache %lu MB, buffers %lu MB -> available about %lu MB",
            kb_after(a, "VmRSS:") / 1024, kb_after(a, "VmHWM:") / 1024, fr / 1024, ca / 1024, bu / 1024, (fr + ca + bu) / 1024);
}

static void *poll_thread(void *arg)
{
    (void)arg;
    rrm_thread_tag("mem", "rrm-mem");             /* the poll thread: settings, MEM and CPU lines */
    for (;;) {
        usleep(250 * 1000);
        mem_report();
        rrm_cpu_tick();
        rrm_bfx_poll();                          /* d22: Beat FX tail counter */
        if (cfg_load()) rrm_log("SETTINGS_CHANGED");
        int dbg = rrm_cfg_on("debug", 0);
        if (dbg != g_debug) {
            if (dbg && !g_keys_on && rrm_keys_install() != 0) dbg = 0;
            g_debug = dbg;
            rrm_log("DEBUG_KEYLOG %s", dbg ? "ON" : "OFF");
        }
        for (int i = 0; i < g_nmod; i++)       /* d30: bounded by the slots (17 modules overran 16) */
            if (g_enabled[i] && rrm_modules[i]->poll) rrm_modules[i]->poll();
    }
    return NULL;
}

__attribute__((constructor)) static void rrm_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    g_log = fopen(RRM_LOG, "a");
    cfg_load();
    rrm_log("rrmods v%s (%s) loaded pid=%d is_msg_thread=%d", RRM_VERSION, RRM_BUILD,
            (int)getpid(), rrm_is_msg_thread());
    int any = 0;
    for (int i = 0; rrm_modules[i]; i++) {
        if (i >= RRM_MAX_MODULES) { rrm_log("MODULE %s and later NOT STARTED: more than %d modules", rrm_modules[i]->name, RRM_MAX_MODULES); break; }
        const rrm_module *m = rrm_modules[i];
        int want = rrm_cfg_on(m->name, m->def_on);
        g_nmod = i + 1;
        if (!want && !m->dynamic) { rrm_log("MODULE %s OFF", m->name); continue; }
        int rc = m->init ? m->init() : 0;
        g_enabled[i] = rc == 0;
        g_state[i] = rc ? -1 : want;
        rrm_log("MODULE %s %s", m->name, rc == 0 ? (want ? "ON" : "READY") : "REFUSED (player left stock for this module)");
        any |= g_enabled[i];
    }
    rrm_log("CORE_READY");
    g_core_ready = 1;
#ifndef RRM_JUMP_BENCH
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &at, poll_thread, NULL);
#endif
    (void)any;
}
