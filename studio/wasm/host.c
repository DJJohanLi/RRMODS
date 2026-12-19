/* host.c -- RRMODS Studio: what Linux gives RRMODS on the unit, for the
 * WebAssembly build: a virtual clock, RRMODS.txt and /proc as files, the log,
 * threads (run one pass at a time, in order), code hooks (kept in a list
 * instead of being written as ARM code), and the module list's entries.
 * rrm_core.c itself runs unchanged: it reads the settings, starts the modules
 * in modules.c order, polls them and hands every key to their hooks.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include "player.h"
#include "../../source/src/platform/peek.h"
#include <dirent.h>
#include <sys/resource.h>
#include <sys/prctl.h>

void sim_core_start(void);                       /* glue/rrm_core.c */
static long g_clock;

/* --------------------------------- files ---------------------------------- */
/* Info's CPU, load and RAM lines come from /proc. A browser has no player to
 * measure, so Studio serves SAMPLE values (Developer tools can change them)
 * and menu.c parses and formats them as on the unit. utime + stime advance
 * with the virtual clock at g_proc.cpu % of one core.
 *   2 cores: rrm_cpu.c. 100 ticks a second: Linux's user tick, and menu.c's
 *     own fallback; the unit's value is not documented in this repo.
 *   CPU 95 %: an estimate from two notes, not a measurement: the GUI thread
 *     takes about 65 % of a core (prof.c) and cpu1 is about 70 % idle with two
 *     decks playing (rrm_cpu.c).
 *   Load 1.00 and RAM 200 MB free + 100 MB cache: round numbers, no figures. */
#define PROC_HZ 100
#define PROC_CORES 2
static struct { int cpu, load100, free_mb, cache_mb; } g_proc = { 95, 100, 200, 100 };
static unsigned long g_proc_ticks;
static unsigned long long g_proc_rem;
static long g_proc_at;
static void proc_advance(void)                    /* ticks up to now at the current rate */
{
    if (g_clock > g_proc_at) {
        g_proc_rem += (unsigned long long)(g_clock - g_proc_at) * PROC_HZ * (unsigned)g_proc.cpu;
        g_proc_ticks += (unsigned long)(g_proc_rem / 100000);
        g_proc_rem %= 100000;
    }
    g_proc_at = g_clock;
}
long sysconf(int name) { return name == _SC_CLK_TCK ? PROC_HZ : name == _SC_NPROCESSORS_ONLN ? PROC_CORES : -1; }

static char g_config[2048];                       /* what the loader leaves in RRM_CONFIG */
static char g_request[64];                        /* rrfx_select, as the loader passes it on */
#define FIRST_FD 3
#define N_FD 8
#define SHOT_BYTES (800u * 480u * 2u)
static struct { const char *data; size_t at, size; char text[256]; int used, shot; } g_file[N_FD];
static uint8_t g_pipe[4096];
static size_t g_piped;
enum { PIPE_IN = 30, PIPE_OUT = 31 };

int open(const char *path, int flags, ...)
{
    (void)flags;
    if (!strcmp(path, "/dev/fb1")) return SIM_FB1;
    int i = 0;
    while (i < N_FD && g_file[i].used) i++;
    if (i == N_FD) return -1;
    char *b = g_file[i].text;
    const size_t n = sizeof g_file[0].text;
    const int l = g_proc.load100;
    g_file[i].data = b;
    g_file[i].size = 0;
    if (!strncmp(path, RRM_DIR "/shot-", sizeof RRM_DIR + 5)) g_file[i].shot = path[sizeof RRM_DIR + 5] - '0';
    else if (!strcmp(path, "/dev/fb0")) g_file[i].size = SHOT_BYTES;       /* zeros: JavaScript has the picture */
    else if (!sim_stick_file(path, (const uint8_t **)&g_file[i].data, &g_file[i].size)) {}
    else if (!strcmp(path, RRM_CONFIG)) g_file[i].data = g_config;
    else if (!strcmp(path, RRM_DIR "/rrfx_req") && g_request[0]) g_file[i].data = g_request;
    else if (!strcmp(path, "/proc/self/stat")) {
        proc_advance();
        unsigned long st = g_proc_ticks / 5;      /* a fifth in the kernel, the rest the player's own */
        snprintf(b, n, "1 (rbp) S 0 1 1 0 -1 4194560 0 0 0 0 %lu %lu 0 0 20 0 14 0 0\n", g_proc_ticks - st, st);
    } else if (!strcmp(path, "/proc/loadavg")) snprintf(b, n, "%d.%02d %d.%02d %d.%02d 1/80 1\n", l / 100, l % 100, l / 100, l % 100, l / 100, l % 100);
    else if (!strcmp(path, "/proc/meminfo")) snprintf(b, n, "MemFree:        %lu kB\nBuffers:        0 kB\nCached:         %lu kB\n",
                                                      (unsigned long)g_proc.free_mb * 1024, (unsigned long)g_proc.cache_mb * 1024);
    else return -1;
    if (!g_file[i].size) g_file[i].size = strlen(g_file[i].data);
    g_file[i].at = 0; g_file[i].used = 1;
    return FIRST_FD + i;
}
ssize_t read(int fd, void *buf, size_t n)
{
    if (fd == PIPE_IN) { if (n > g_piped) n = g_piped; memcpy(buf, g_pipe, n); g_piped = 0; return (ssize_t)n; }
    if (fd < FIRST_FD || fd >= FIRST_FD + N_FD || !g_file[fd - FIRST_FD].used) return -1;
    size_t left = g_file[fd - FIRST_FD].size - g_file[fd - FIRST_FD].at;
    if (n > left) n = left;
    if (g_file[fd - FIRST_FD].size == SHOT_BYTES) memset(buf, 0, n);
    else memcpy(buf, g_file[fd - FIRST_FD].data + g_file[fd - FIRST_FD].at, n);
    g_file[fd - FIRST_FD].at += n;
    return (ssize_t)n;
}
off_t lseek(int fd, off_t to, int from)
{
    if (fd < FIRST_FD || fd >= FIRST_FD + N_FD || !g_file[fd - FIRST_FD].used) return -1;
    g_file[fd - FIRST_FD].at = from == SEEK_END ? g_file[fd - FIRST_FD].size : (size_t)to;
    return (off_t)g_file[fd - FIRST_FD].at;
}
ssize_t pread(int fd, void *buf, size_t n, off_t at) { return lseek(fd, at, SEEK_SET) < 0 ? -1 : read(fd, buf, n); }
/* Only the pipes of the fault-safe reads, and Screenshot's file: there the
 * picture on the canvas is what JavaScript saves. */
IMPORT(screenshot) void js_screenshot(int number);
ssize_t write(int fd, const void *buf, size_t n)
{
    if (fd >= FIRST_FD && fd < FIRST_FD + N_FD && g_file[fd - FIRST_FD].shot) { js_screenshot(g_file[fd - FIRST_FD].shot); return (ssize_t)n; }
    if (fd != PIPE_OUT || n > sizeof g_pipe) return -1;
    memcpy(g_pipe, buf, n);
    g_piped = n;
    return (ssize_t)n;
}
int dev_ioctl(int fd, unsigned long request, ...)   /* fb1 only. fb0 is not a real screen: probe.c then reads 800 x 480 */
{
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return fd == SIM_FB1 ? sim_fb1_ioctl(request, arg) : -1;
}
int access(const char *path, int mode) { (void)path; (void)mode; return -1; }
DIR *opendir(const char *path) { (void)path; return NULL; }
struct dirent *readdir(DIR *d) { (void)d; return NULL; }
int closedir(DIR *d) { (void)d; return 0; }
int pipe(int fd[2]) { fd[0] = PIPE_IN; fd[1] = PIPE_OUT; return 0; }
int close(int fd) { if (fd >= FIRST_FD && fd < FIRST_FD + N_FD) g_file[fd - FIRST_FD].used = g_file[fd - FIRST_FD].shot = 0; return 0; }
int rename(const char *from, const char *to) { (void)from; (void)to; return -1; }      /* the bench's menu_dump file only */
int unlink(const char *path) { if (!strcmp(path, RRM_DIR "/rrfx_req")) g_request[0] = 0; return 0; }
int rrp_peek(uint32_t a, void *out, size_t n) { if (a < 0x1000 || n > 4096) return -1; memcpy(out, (const void *)(uintptr_t)a, n); return 0; }

/* ----------------------------------- log ----------------------------------- */
/* rrm_core.c's rrm_log writes through these: each finished line goes into a
 * ring Studio reads. tid is always 1: one thread does everyone's work. */
#define LOG_N 256
#define LOG_W 640
static char g_log[LOG_N][LOG_W];
static unsigned g_log_w;
static size_t g_log_at;
static FILE g_log_file;
FILE *fopen(const char *path, const char *mode) { (void)path; (void)mode; g_log_file.written = 0; return &g_log_file; }
static void log_text(const char *s)
{
    for (; *s; s++) {
        g_log_file.written++;
        if (*s == '\n') { g_log[g_log_w++ % LOG_N][g_log_at] = 0; g_log_at = 0; }
        else if (g_log_at < LOG_W - 1) g_log[g_log_w % LOG_N][g_log_at++] = *s;
    }
}
int vfprintf(FILE *f, const char *fmt, va_list ap)
{
    char line[LOG_W];
    (void)f;
    int n = vsnprintf(line, sizeof line, fmt, ap);
    log_text(line);
    return n;
}
int fprintf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int n = vfprintf(f, fmt, ap); va_end(ap); return n; }
int fputs(const char *s, FILE *f) { (void)f; log_text(s); return 0; }
int fclose(FILE *f) { (void)f; return 0; }
int fputc(int c, FILE *f) { (void)f; const char s[2] = { (char)c, 0 }; log_text(s); return c; }
int fflush(FILE *f) { (void)f; return 0; }
long ftell(FILE *f) { return f->written; }         /* rrm_core.c stops at 512 KB, as on the unit */

/* ---------------------------------- threads --------------------------------- */
int sim_woken;
static struct thread { void *(*run)(void *); void *arg; long due; int begun, owner; } g_thread[24];
static int g_threads, g_running = -1;              /* the thread whose pass this is */
static int g_module = -1;                          /* the module whose code runs (for faults) */

int sim_thread(void *(*run)(void *), void *arg, int steps)
{
    if (!steps || g_threads == (int)(sizeof g_thread / sizeof *g_thread)) return 0;      /* started, but Studio never runs it */
    g_thread[g_threads++] = (struct thread){ run, arg, g_clock, 0, g_module };
    return 0;
}
void sim_sleep(unsigned us) { if (g_running >= 0) g_thread[g_running].due = g_clock + (long)(us / 1000); }
static void threads(void)
{
    int was = g_module;
    for (int i = 0; i < g_threads; i++) {
        struct thread *t = &g_thread[i];
        if (g_clock < t->due) continue;
        g_running = i; g_module = t->owner;
        sim_woken = t->begun; t->begun = 1;
        t->run(t->arg);
    }
    g_running = -1; g_module = was;
}
/* A wait outside a thread's loop returns at once. Code that keeps waiting for something only another
 * thread or the player would do never ends here, so it traps: its module is then shown as not simulated. */
#define MAX_WAITS 100000
static int g_waits;                                /* since the last tick */
int usleep(unsigned us) { (void)us; if (++g_waits > MAX_WAITS) __builtin_trap(); return 0; }
int pthread_attr_init(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int s) { (void)a; (void)s; return 0; }
int pthread_attr_setstacksize(pthread_attr_t *a, size_t n) { (void)a; (void)n; return 0; }
int pthread_detach(pthread_t t) { (void)t; return 0; }
int pthread_mutex_lock(pthread_mutex_t *m) { m->locked++; return 0; }
int pthread_mutex_unlock(pthread_mutex_t *m) { m->locked--; return 0; }
int setpriority(int what, int who, int level) { (void)what; (void)who; (void)level; return 0; }
int prctl(int what, ...) { (void)what; return 0; }
int getpid(void) { return 1; }
int mprotect(void *a, size_t n, int p) { (void)a; (void)n; (void)p; return 0; }
long syscall(long number, ...)                     /* clock_gettime (263, ARM) and gettid */
{
    if (number != 263) return 1;
    va_list ap;
    va_start(ap, number);
    (void)va_arg(ap, int);
    int32_t *ts = va_arg(ap, int32_t *);
    va_end(ap);
    ts[0] = (int32_t)(g_clock / 1000); ts[1] = (int32_t)(g_clock % 1000) * 1000000;
    return 0;
}

/* ----------------------------------- hooks ---------------------------------- */
static struct { uint32_t site; void *fn; } g_hook[48];
static int g_hooks;
static int hook(uint32_t site, void *fn)
{
    if (g_hooks == (int)(sizeof g_hook / sizeof *g_hook)) return -1;
    g_hook[g_hooks].site = site; g_hook[g_hooks++].fn = fn;
    return 0;
}
int sim_hook_at(uint32_t site, void **fn)
{
    for (int i = g_hooks - 1; i >= 0; i--) if (g_hook[i].site == site) { *fn = g_hook[i].fn; return 1; }
    return 0;
}
int rrm_inline_hook(uint32_t target, uint32_t w0, uint32_t w1, void *fn, void **orig)
{
    (void)w0; (void)w1;
    for (int i = 0; i < g_hooks; i++) if (g_hook[i].site == target) return -1;
    *orig = (void *)sim_known(target, 0);         /* NULL: the player would call it, Studio never does */
    return hook(target, fn);
}
int rrm_call_hook(uint32_t site, uint32_t callee, void *fn) { (void)callee; return hook(site, fn); }
int rrm_call_hook_plain(uint32_t site, uint32_t callee, void *fn) { (void)callee; return hook(site, fn); }

/* ---------------------------------- modules ---------------------------------- */
/* Whether each module's own code runs here: 1 yes, 0 not started, 2 no (it
 * still starts as ON, so the rest of RRMODS sees what it would on a unit). */
#define MAX_MODULES RRM_MAX_MODULES
static int g_runs[MAX_MODULES], g_blocked[MAX_MODULES], g_want[MAX_MODULES];

static int stand_in(int i, const char *why)
{
    g_runs[i] = 2;
    rrm_log("STUDIO %s is not simulated: %s", SIM_MODULES[i].name, why);
    return 0;
}
int sim_module_init(int i)
{
    const sim_module *m = &SIM_MODULES[i];
    if (m->skip[0]) return stand_in(i, m->skip);
    if (!m->real || !m->real->name) return stand_in(i, "its code does not build for a browser");
    if (g_blocked[i]) return stand_in(i, "its code needs something of the player Studio does not have");
    g_module = i; g_runs[i] = 1;
    int rc = m->real->init ? m->real->init() : 0;
    g_module = -1;
    if (rc == SIM_REFUSED) { g_runs[i] = 0; return -1; }
    return rc ? stand_in(i, "the simulated player lacks what it checks for (see the line above)") : 0;
}
void sim_module_poll(int i)
{
    const sim_module *m = &SIM_MODULES[i];
    if (g_runs[i] != 1 || !m->real->poll) return;
    int was = g_module;
    g_module = i;
    m->real->poll();
    g_module = was;
}
void sim_module_live(int i, void (*live)(int), int on)
{
    if (g_runs[i] != 1 || !live) return;
    int was = g_module;
    g_module = i;
    live(on);
    g_module = was;
}
int sim_module_on(const char *name)
{
    int state;
    for (int i = 0; i < SIM_N_MODULES; i++)
        if (!strcmp(SIM_MODULES[i].name, name)) return rrm_module_state(i, &state) && state == 1;
    return 0;
}

/* Every module's key hook is called through one of these, so a fault in it has
 * a name (build-menu.sh: --wrap=rrm_onkey_subscribe). */
void __real_rrm_onkey_subscribe(rrm_onkey_fn fn);
static struct { rrm_onkey_fn fn; int owner; } g_keyfn[8];
static int g_keyfns;
static int key_hook(int n, unsigned id, unsigned ch, unsigned op, const uint8_t *key)
{
    g_module = g_keyfn[n].owner;
    int kept = g_keyfn[n].fn(id, ch, op, key);
    g_module = -1;
    return kept;
}
#define KEY_HOOK(n) static int key_hook_##n(unsigned id, unsigned ch, unsigned op, const uint8_t *key) { return key_hook(n, id, ch, op, key); }
KEY_HOOK(0) KEY_HOOK(1) KEY_HOOK(2) KEY_HOOK(3) KEY_HOOK(4) KEY_HOOK(5) KEY_HOOK(6) KEY_HOOK(7)
void __wrap_rrm_onkey_subscribe(rrm_onkey_fn fn)
{
    static const rrm_onkey_fn HOOK[] = { key_hook_0, key_hook_1, key_hook_2, key_hook_3, key_hook_4, key_hook_5, key_hook_6, key_hook_7 };
    if (g_keyfns == (int)(sizeof HOOK / sizeof *HOOK)) { __real_rrm_onkey_subscribe(fn); return; }
    g_keyfn[g_keyfns].fn = fn; g_keyfn[g_keyfns].owner = g_module;
    __real_rrm_onkey_subscribe(HOOK[g_keyfns++]);
}

/* --------------------------------- exports ---------------------------------- */
EXPORT(studio_config) char *studio_config(void) { return g_config; }
EXPORT(studio_config_size) unsigned studio_config_size(void) { return sizeof g_config; }
EXPORT(studio_request) char *studio_request(void) { return g_request; }
EXPORT(studio_request_size) unsigned studio_request_size(void) { return sizeof g_request; }

extern const rrm_module *const rrm_modules[];
static int known(int i) { return i >= 0 && i < SIM_N_MODULES; }
EXPORT(studio_module_count) int studio_module_count(void) { return SIM_N_MODULES; }
EXPORT(studio_module_name) const char *studio_module_name(int i) { return known(i) ? SIM_MODULES[i].name : ""; }
EXPORT(studio_module_about) const char *studio_module_about(int i) { return known(i) ? SIM_MODULES[i].about : ""; }
EXPORT(studio_module_default) int studio_module_default(int i) { return known(i) ? rrm_modules[i]->def_on : 0; }
/* As the core keeps it: 1 ON, 2 READY (a dynamic module that is not wanted), 0 OFF. */
EXPORT(studio_module_state) int studio_module_state(int i)
{
    int state = 0;
    if (!known(i) || !rrm_module_state(i, &state)) return 0;
    return state == 1 ? 1 : rrm_module_loaded(i) ? 2 : 0;
}
EXPORT(studio_module_simulated) int studio_module_simulated(int i) { return known(i) && g_runs[i] != 2; }
/* After a trap: the module whose code ran (-1 none), and "do not run it again". */
EXPORT(studio_fault) int studio_fault(void) { return g_module; }
EXPORT(studio_block) void studio_block(int i) { if (known(i) && i < MAX_MODULES) g_blocked[i] = 1; }

/* Boot. stock: the player as shipped, RRMODS is not loaded. */
static int g_stock;
EXPORT(studio_start) void studio_start(long now, int stock)
{
    g_clock = now;
    g_stock = stock;
    sim_player_reset();
    if (!stock) sim_core_start();
}

static int g_passed;                               /* stock KeyManager::onKey ran: no module kept the key */
static int g_shift[3];
int sim_stock_key(void *km, void *key)
{
    (void)km;
    const uint8_t *b = key;
    unsigned id = *(const uint16_t *)(b + 8), ch = b[10], op = b[11] & 15;
    g_passed = 1;
    if (id == 0x4103u && ch < 3) g_shift[ch] = op < 2;
    if (!g_shift[1] && !g_shift[2]) sim_screen_key(id, op);
    sim_fx_key(b, g_shift[1] || g_shift[2]);
    return 0;
}
/* One key event, through the central key stream (rrm_core.c h_onkey). value is
 * the int32 at byte 12 of the key data: the TURN delta or a 10-bit absolute
 * value. 1 = a module kept it from the player. */
EXPORT(studio_key) int studio_key(unsigned id, unsigned ch, unsigned op, int value)
{
    typedef int (*key_fn)(void *km, void *key);
    _Alignas(4) uint8_t key[48] = { 0 };
    *(uint16_t *)(key + 8) = (uint16_t)id; key[10] = (uint8_t)ch; key[11] = (uint8_t)op;
    memcpy(key + 12, &value, sizeof value);
    g_passed = 0;
    uint32_t slot = *(volatile uint32_t *)(uintptr_t)KM_SLOT_ONKEY;
    if (slot == KM_ORIG_ONKEY) sim_stock_key(NULL, key); else ((key_fn)(uintptr_t)slot)(sim_dj, key);
    return !g_passed;
}

/* One 15 ms pass: every thread that is due, then the panel and the screen. */
EXPORT(studio_tick) void studio_tick(long now)
{
    g_clock = now;
    g_waits = 0;
    if (!g_stock) threads();
    sim_frames(now);
}
/* Info's sample numbers: CPU % of one core, load x100, RAM free and cache in MB (-1 keeps one). */
EXPORT(studio_proc) void studio_proc(int cpu, int load100, int free_mb, int cache_mb)
{
    proc_advance();
    if (cpu >= 0) g_proc.cpu = cpu;
    if (load100 >= 0) g_proc.load100 = load100;
    if (free_mb >= 0) g_proc.free_mb = free_mb;
    if (cache_mb >= 0) g_proc.cache_mb = cache_mb;
}
EXPORT(studio_log_capacity) unsigned studio_log_capacity(void) { return LOG_N; }
EXPORT(studio_log_count) unsigned studio_log_count(void) { return g_log_w; }
EXPORT(studio_log_line) const char *studio_log_line(unsigned n) { return g_log[n % LOG_N]; }
