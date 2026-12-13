/* rrm_cpu.c -- XDJ-RR Mods core: per-thread CPU log (d20 step 5 fixes).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Measured CPU per part, so features can be weighed against the RR's two cores.
 * Reads only /proc, writes only the log:
 *  - /proc/self/stat           the player's own utime + stime (all its threads, ended ones too)
 *  - /proc/self/task/<tid>/stat per thread: name (comm), utime + stime (fields 14-15),
 *    the core it last ran on (field 39; d20 step 6, logged as "cpuN")
 *  - /proc/stat                 per core: busy and iowait
 * Every 10 s (every 60 s after the first 30 minutes, so a long set does not
 * fill the 512 KB log): one CPU line and a CPU_T line for each thread over 1 %
 * in that window (8 at most, busiest first). 100 % = one core. Our threads
 * carry a tag (rrm_thread_tag) and, where they are ours, an rrm-* name.
 * A span (rrm_cpu_span_begin / _end) gives CPU per thread over a longer time,
 * e.g. while the shell was open.
 * Settings: cpu_log = off stops it. Test keys (the bench): cpu_log_ms, cpu_proc.
 * Also here (d20 step 6): a thread's own core affinity, by raw syscall
 * (rrm_thread_affinity / rrm_thread_set_affinity); only our own threads call it.
 */
#include "rrm.h"
#include <dirent.h>
#include <errno.h>
#include <sys/prctl.h>

#define MAXT   128
#define NTAG   16
#define TOP    8
#define LONG_MS (30L * 60 * 1000)

struct th { long tid; unsigned long long t; int cpu; char comm[20]; };   /* cpu: field 39, -1 unknown */
struct snap {
    long ms;
    unsigned long long proc;                      /* the player's utime + stime */
    unsigned long long tot[4], idle[4], iow[4];   /* /proc/stat: cpu0..cpu3 */
    int ncpu, n;
    struct th th[MAXT];
};

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static struct { long tid; char tag[12]; } g_tag[NTAG];
static int g_ntag;
static rrm_cpu_state_fn g_state;
static struct snap g_prev, g_cur, g_span;         /* all under g_mx */
static int g_have_prev, g_have_span;
static long g_start, g_hz;
static char g_root[96];

/* digits only (atol / strtol would bind to glibc 2.38 symbols the unit lacks) */
static long num(const char *p) { long v = 0; while (*p >= '0' && *p <= '9' && v < 100000000L) v = v * 10 + (*p++ - '0'); return v; }

static long now_us(void) { struct { int32_t sec, nsec; } t = { 0, 0 }; syscall(263, 1, &t); return (long)t.sec * 1000000L + t.nsec / 1000; }

void rrm_thread_tag(const char *tag, const char *name)
{
    long tid = (long)syscall(SYS_gettid);
    if (name) syscall(SYS_prctl, PR_SET_NAME, (unsigned long)name, 0UL, 0UL, 0UL);   /* raw: the host's prctl() is a time64 symbol */
    pthread_mutex_lock(&g_mx);
    int i = 0;
    while (i < g_ntag && g_tag[i].tid != tid) i++;
    if (i < NTAG) {
        g_tag[i].tid = tid;
        snprintf(g_tag[i].tag, sizeof g_tag[i].tag, "%s", tag);
        if (i == g_ntag) g_ntag++;
    }
    pthread_mutex_unlock(&g_mx);
}

/* d30 step 12 (run 8 E-8307): the calling thread's disk reads at the lowest best-effort level
 * (class 2, level 7; raw ioprio_set, ARM EABI 314), so a stick that has just gone in is read by
 * the player first. 0 = done, else the errno. */
int rrm_thread_io_low(void)
{
    long tid = (long)syscall(SYS_gettid);
    return syscall(314, 1 /* IOPRIO_WHO_PROCESS */, (int)tid, (2 << 13) | 7) == 0 ? 0 : errno;
}

/* d33 (d32 run [3]: our library re-read on cpu0 at 100 % with the GUI and a searching deck's reader:
 * the deck dropped out). The calling worker gets only idle time, on cpu1: SCHED_IDLE first, then the
 * core mask 0x2. Every player thread goes first; cpu1 is ~70 % idle with two decks playing (the audio
 * thread is there). Refused parts are logged and the thread stays as it was. who = log name. */
#ifndef SCHED_IDLE
#define SCHED_IDLE 5
#endif
void rrm_thread_background(const char *who)
{
    struct { int prio; } sp = { 0 };
    long tid = (long)syscall(SYS_gettid);
    unsigned long m0 = rrm_thread_affinity();
    char v[16];
    if (rrm_cfg("worker_cpu", v, sizeof v) && !strcmp(v, "stock")) { rrm_log("%s_CPU worker: stock placement (worker_cpu = stock)", who); return; }
    if (syscall(SYS_sched_setscheduler, tid, SCHED_IDLE, &sp) != 0) {
        rrm_log("%s_CPU worker: SCHED_IDLE refused (%d): stays as it was (core mask 0x%lx)", who, errno, m0);
        return;
    }
    int rc = rrm_thread_set_affinity(2);
    rrm_log("%s_CPU worker: SCHED_IDLE, %s (core mask 0x%lx -> 0x%lx): it takes only idle time there",
            who, rc ? "core move refused" : "on cpu1", m0, rrm_thread_affinity());
}

void rrm_cpu_state_provider(rrm_cpu_state_fn fn) { g_state = fn; }

static const char *tag_of(long tid)               /* under g_mx */
{
    for (int i = 0; i < g_ntag; i++) if (g_tag[i].tid == tid) return g_tag[i].tag;
    return NULL;
}

static ssize_t slurp(const char *path, char *buf, size_t n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    size_t got = 0;
    for (;;) {                                    /* /proc gives about a page per read */
        ssize_t k = read(fd, buf + got, n - 1 - got);
        if (k <= 0) break;
        got += (size_t)k;
        if (got >= n - 1) break;
    }
    close(fd);
    buf[got] = 0;
    return (ssize_t)got;
}

/* "<pid> (<comm>) S f4 ... f14 f15 ... f39": comm may hold spaces and ')'; fields counted after the last ')' */
static int parse_stat(const char *s, char *comm, size_t cn, unsigned long long *t, int *cpu)
{
    const char *a = strchr(s, '('), *b = strrchr(s, ')');
    if (!a || !b || b < a) return -1;
    if (comm) { size_t k = (size_t)(b - a - 1); if (k >= cn) k = cn - 1; memcpy(comm, a + 1, k); comm[k] = 0; }
    const char *p = b + 1;
    unsigned long long f[40] = { 0 };
    int last = 2;
    for (int field = 3; field <= 39 && *p; field++) {
        while (*p == ' ') p++;
        unsigned long long v = 0;
        while (*p >= '0' && *p <= '9') v = v * 10 + (unsigned)(*p++ - '0');
        f[field] = v;
        last = field;
        while (*p && *p != ' ' && *p != '\n') p++;
        if (*p == '\n') break;
    }
    *t = f[14] + f[15];
    if (cpu) *cpu = last >= 39 && f[39] < 64 ? (int)f[39] : -1;
    return 0;
}

static void take(struct snap *s)                  /* under g_mx */
{
    static char buf[4096];
    char path[384];
    memset(s, 0, sizeof *s);
    s->ms = rrm_now_ms();
    snprintf(path, sizeof path, "%s/self/stat", g_root);
    if (slurp(path, buf, sizeof buf) > 0) parse_stat(buf, NULL, 0, &s->proc, NULL);
    snprintf(path, sizeof path, "%s/stat", g_root);
    if (slurp(path, buf, sizeof buf) > 0) {
        for (const char *line = buf; *line; ) {
            if (!strncmp(line, "cpu", 3) && line[3] >= '0' && line[3] <= '3') {
                int c = line[3] - '0';
                unsigned long long v[10] = { 0 }, tot = 0;
                const char *p = line + 4;
                for (int i = 0; i < 10; i++) {
                    while (*p == ' ') p++;
                    if (*p < '0' || *p > '9') break;
                    while (*p >= '0' && *p <= '9') v[i] = v[i] * 10 + (unsigned)(*p++ - '0');
                }
                for (int i = 0; i < 8; i++) tot += v[i];      /* user nice system idle iowait irq softirq steal */
                s->tot[c] = tot; s->idle[c] = v[3]; s->iow[c] = v[4];
                if (c + 1 > s->ncpu) s->ncpu = c + 1;
            }
            const char *e = strchr(line, '\n');
            line = e ? e + 1 : line + strlen(line);
        }
    }
    snprintf(path, sizeof path, "%s/self/task", g_root);
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) && s->n < MAXT) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        snprintf(path, sizeof path, "%s/self/task/%s/stat", g_root, de->d_name);
        if (slurp(path, buf, sizeof buf) <= 0) continue;
        struct th *t = &s->th[s->n];
        if (parse_stat(buf, t->comm, sizeof t->comm, &t->t, &t->cpu)) continue;
        t->tid = num(de->d_name);
        s->n++;
    }
    closedir(d);
}

/* ticks over ms as % of one core, x10 */
static unsigned pct10(unsigned long long dt, long ms) { return ms > 0 ? (unsigned)(dt * 1000000ULL / ((unsigned long long)g_hz * (unsigned long long)ms)) : 0; }

/* A thread's ticks since a; a counter lower than before (the tid reused by a new thread) counts from zero. */
static unsigned long long dthread(const struct snap *a, const struct th *t, int *fresh)
{
    for (int i = 0; i < a->n; i++) if (a->th[i].tid == t->tid) { *fresh = t->t < a->th[i].t; return *fresh ? t->t : t->t - a->th[i].t; }
    *fresh = 1;
    return t->t;
}

static void log_threads(const char *kind, const struct snap *a, const struct snap *b)   /* under g_mx */
{
    long ms = b->ms - a->ms;
    int used[TOP], nu = 0;
    for (int k = 0; k < TOP; k++) {               /* the busiest over 1 %, one at a time (n is small) */
        int best = -1; unsigned bp = 0;
        for (int i = 0; i < b->n; i++) {
            int skip = 0, fresh;
            for (int j = 0; j < nu; j++) if (used[j] == i) skip = 1;
            if (skip) continue;
            unsigned p = pct10(dthread(a, &b->th[i], &fresh), ms);
            if (p > 10 && p > bp) { bp = p; best = i; }
        }
        if (best < 0) break;
        used[nu++] = best;
        int fresh; dthread(a, &b->th[best], &fresh);
        const char *tg = tag_of(b->th[best].tid);
        char core[16] = "";
        if (b->th[best].cpu >= 0) snprintf(core, sizeof core, " cpu%d", b->th[best].cpu);   /* the core it last ran on */
        rrm_log("%s tid %ld '%s' %u.%u %%%s%s%s%s%s", kind, b->th[best].tid, b->th[best].comm, bp / 10, bp % 10,
                tg ? " [" : "", tg ? tg : "", tg ? "]" : "", core, fresh ? " (new in this window)" : "");
    }
}

static void window(const struct snap *a, const struct snap *b, long cost_us)   /* under g_mx */
{
    long ms = b->ms - a->ms;
    unsigned long long dp = b->proc >= a->proc ? b->proc - a->proc : 0;
    unsigned pp = pct10(dp, ms);
    char cores[160] = "", *c = cores;
    for (int i = 0; i < b->ncpu && i < 4; i++) {
        unsigned long long dt = b->tot[i] - a->tot[i], di = b->idle[i] - a->idle[i], dw = b->iow[i] - a->iow[i];
        unsigned busy = dt ? (unsigned)((dt - di - dw) * 1000ULL / dt) : 0, iow = dt ? (unsigned)(dw * 1000ULL / dt) : 0;
        c += snprintf(c, sizeof cores - (size_t)(c - cores), "%scpu%d busy %u.%u %% iowait %u.%u %%", i ? ", " : "", i, busy / 10, busy % 10, iow / 10, iow % 10);
    }
    char st[128] = "";
    if (g_state) g_state(st, sizeof st);
    int ended = 0;                                 /* threads of the last window gone now */
    for (int i = 0; i < a->n; i++) { int found = 0; for (int j = 0; j < b->n; j++) if (b->th[j].tid == a->th[i].tid) found = 1; ended += !found; }
    rrm_log("CPU %ld.%ld s: player %u.%u %% (100 %% = one core); %s; threads %d (%d ended); %s%scost %ld us",
            ms / 1000, (ms % 1000) / 100, pp / 10, pp % 10, cores[0] ? cores : "cores unknown", b->n, ended,
            st, st[0] ? "; " : "", cost_us);
    log_threads("CPU_T", a, b);
}

void rrm_cpu_tick(void)
{
    if (!rrm_cfg_on("cpu_log", 1)) { g_have_prev = 0; return; }
    long now = rrm_now_ms();
    char v[32];
    long every = rrm_cfg("cpu_log_ms", v, sizeof v) ? num(v) : 10000;
    if (every < 200) every = 200;
    if (!g_start) g_start = now;
    if (every == 10000 && now - g_start > LONG_MS) every = 60000;
    pthread_mutex_lock(&g_mx);
    if (g_have_prev && now - g_prev.ms < every) { pthread_mutex_unlock(&g_mx); return; }
    char root[96];
    if (!rrm_cfg("cpu_proc", root, sizeof root)) snprintf(root, sizeof root, "/proc");
    if (strcmp(root, g_root)) { snprintf(g_root, sizeof g_root, "%s", root); g_have_prev = 0; }
    if (!g_hz) g_hz = sysconf(_SC_CLK_TCK) > 0 ? sysconf(_SC_CLK_TCK) : 100;
    long t0 = now_us();
    take(&g_cur);
    if (!g_have_prev) {
        rrm_log("CPU log on: every %ld s (60 s after 30 minutes), %d cores, %ld ticks/s, %d threads now (%s)",
                every / 1000, g_cur.ncpu, g_hz, g_cur.n, g_root);
    } else {
        long took = now_us() - t0;
        window(&g_prev, &g_cur, took);
        if (every == 60000 && g_prev.ms - g_start <= LONG_MS) rrm_log("CPU log: every 60 s from now on (30 minutes up)");
    }
    g_prev = g_cur; g_have_prev = 1;
    pthread_mutex_unlock(&g_mx);
}

void rrm_cpu_span_begin(void)
{
    pthread_mutex_lock(&g_mx);
    if (!g_root[0]) snprintf(g_root, sizeof g_root, "/proc");
    if (!g_hz) g_hz = sysconf(_SC_CLK_TCK) > 0 ? sysconf(_SC_CLK_TCK) : 100;
    take(&g_span); g_have_span = 1;
    pthread_mutex_unlock(&g_mx);
}

void rrm_cpu_span_end(const char *what)
{
    pthread_mutex_lock(&g_mx);
    if (g_have_span) {
        take(&g_cur);
        long ms = g_cur.ms - g_span.ms;
        unsigned pp = pct10(g_cur.proc >= g_span.proc ? g_cur.proc - g_span.proc : 0, ms);
        rrm_log("CPU_SPAN %s: %ld.%ld s, player %u.%u %% (100 %% = one core); threads over 1 %%:", what, ms / 1000, (ms % 1000) / 100, pp / 10, pp % 10);
        log_threads("CPU_SPAN_T", &g_span, &g_cur);
        g_have_span = 0;
    }
    pthread_mutex_unlock(&g_mx);
}

/* d20 step 6: the calling thread's core mask, by raw syscall like prctl above (the
 * unit's glibc 2.13 has sched_setaffinity too, GLIBC_2.4; the raw call needs no cpu_set_t).
 * get: the mask, 0 if unknown. */
unsigned long rrm_thread_affinity(void)
{
    unsigned long m = 0;
    long r = syscall(SYS_sched_getaffinity, 0, sizeof m, &m);
    return r > 0 ? m : 0;
}

int rrm_thread_set_affinity(unsigned long mask)    /* 0 or -errno */
{
    return syscall(SYS_sched_setaffinity, 0, sizeof mask, &mask) == 0 ? 0 : -errno;
}
