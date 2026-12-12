/* stemcache.c -- XDJ-RR Mods: the stems page cache (build d30 step 3).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * For each deck with a checked bank (stembank.c), the worker keeps a window of decoded pages
 * around the play position: STC_BEHIND pages behind and STC_AHEAD ahead of the play page, for
 * every role in the deck's role mask. Page p of role r lives in slot [r][p % STC_SLOTS].
 *
 *   FLAC (OVPGZ004): read the page's bytes from the table entry, check STREAMINFO (44.1 kHz,
 *     2 channels, 16 bit, the entry's frame count), decode with dr_flac, then check the SHA-256
 *     of the decoded PCM against the entry. WAV: read the page's PCM straight from the file (the
 *     WAV profile has no per-page hash; its header hash was checked at load).
 *   Any page that fails: the deck stops being live for this track (fail closed: stock), one log
 *     line says which role and page.
 *
 * Slot protocol (one writer, the worker; readers on the audio thread):
 *   writer: seq++ (odd), page = -1, write PCM, check, page = p, seq++ (even)
 *   reader: s = seq (odd: not ready), page == p?, copy, seq == s? (else not ready)
 * PCM buffers are allocated once per deck and never freed, so a late reader never touches freed
 * memory; a reader that raced a refill sees a changed seq and plays stock for that block.
 * Order of work: the play page in every role first, then +1, -1, +2, +3, then the cue pages, then
 * -2, +4, +5, -3, +6, +7, -4; the two decks take turns, one page per stc_work call.
 * Step 7 (d30 run 2: the muted stem was heard after a hot cue jump and while rewinding, as the
 * play page was not cached yet): the window is 12 pages and follows the play direction (the
 * order above is mirrored while the play position moves back), and the three stem roles keep
 * STC_CUE_PAGES pages from each cue the player has buffered (stc_set_cues; the CUE point and hot
 * cues 1-8). Those cue slots have their own memory (never replaced by the window); a read that
 * misses the window slot looks there.
 * Step 9 (d30 run 4: a hot cue jump on a busy unit let the vocal through for seconds): the window
 * does not decode again a page a cue slot already holds (right after a jump the play page and the
 * next one are cue pages); while a stem is muted the audible stems are filled first over the whole
 * window and the cues (stc_prio: those are the pages the mix reads), the muted ones after; the PCM
 * memory is mapped (mmap) and given back to the system when the deck has no stems track
 * (stc_release: madvise, the mapping stays, so a late reader never faults).
 */
#include <sys/mman.h>
#include <sys/syscall.h>
#include "../../core/rrm.h"
#include "../../platform/decks.h"
#include "stemcache.h"
#include "sha256.h"

#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_WCHAR
#include "../../../third_party/dr_libs/dr_flac.h"          /* implementation: dr_flac_impl.c */

#define BARRIER() __sync_synchronize()
#define HINT_FRESH_MS 300                 /* a hint older than this: use the transport instead */

struct slot { volatile uint32_t seq; volatile int32_t page; int16_t *pcm; };

#define NSTEM  3                          /* the stem roles (vocal, drums, harmonics): the mix reads only these */
#define NCSLOT (STC_CUES * STC_CUE_PAGES) /* cue slots per stem role */
#define DIR_MOVE 8192u                    /* frames moved before the play direction is decided (≈ 0.19 s) */

static struct deck {
    volatile int live;                    /* reads allowed */
    volatile uint32_t frames;             /* per role */
    volatile unsigned mask;               /* roles to cache */
    volatile unsigned prio;               /* step 9: roles filled first (the audible stems while one is muted), 0 = none */
    volatile uint32_t hint, hint_seq;     /* written by the audio side */
    /* step 8: the play-hint filter (audio side, stc_hint_play) */
    volatile int have_m;
    uint32_t m, last_far, far_run, far_adv;
    volatile uint32_t held, taken;
    uint32_t pages, seen_seq, pos;
    long hint_ms;
    int fmt, bad, fd[STM_NROLES];
    const struct stm_bank *b;
    long t_attach;
    int first_done, window_done;
    struct stc_stats st;
    struct slot s[STM_NROLES][STC_SLOTS];
    int16_t *mem;
    /* step 7 */
    struct slot c[NSTEM][NCSLOT];         /* cue c, page j: slot c * STC_CUE_PAGES + j */
    int16_t *cmem;
    int released;                         /* step 9: the PCM memory was given back (stc_release) */
    unsigned applied;                     /* step 10: the role mask the slots were last cleared for */
    uint32_t cue[STC_CUES];               /* stems frames, STC_NOCUE = none (worker only) */
    int dir;                              /* +1 forward, -1 back */
    uint32_t anchor, last_p0;
    int have_anchor;
} g_dk[2] = { { .fd = { -1, -1, -1, -1 } }, { .fd = { -1, -1, -1, -1 } } };

static uint8_t *g_comp;                   /* worker: one compressed page */
#define COMP_MAX (STM_PAGE_BYTES + 65536u)
static int g_turn;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static int read_at(int fd, uint64_t off, void *b, size_t n)
{
    if (lseek(fd, (off_t)off, SEEK_SET) != (off_t)off) return -1;
    size_t got = 0;
    while (got < n) { ssize_t r = read(fd, (char *)b + got, n - got); if (r <= 0) return -1; got += (size_t)r; }
    return 0;
}

/* step 9: PCM memory as an anonymous mapping (page aligned, so stc_release can give it back) */
static int16_t *map_pcm(size_t n)
{
    void *m = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return m == MAP_FAILED ? NULL : (int16_t *)m;
}
#define MEM_BYTES  ((size_t)STM_NROLES * STC_SLOTS * STM_PAGE_BYTES)   /* 10 MB per deck (20 pages) */
#define CMEM_BYTES ((size_t)NSTEM * NCSLOT * STM_PAGE_BYTES)          /* 6.75 MB per deck */

/* ------------------------------ audio side ------------------------------- */

void stc_hint(int d, uint32_t frame)
{
    if (d < 0 || d > 1) return;
    g_dk[d].hint = frame;
    BARRIER();
    g_dk[d].hint_seq++;
}

/* step 8 (d30 run 3: the window was pulled back and forth): the hint follows the read stream it
 * is on (main position M). A read more than a page from M is held back unless the reads near M
 * have stopped (HOLD_RUN frames of far reads in a row: a jump) or the far reads stream on while M
 * stands still (HOLD_ADV frames of far reads that moved: the deck plays there, M was another
 * reader parked somewhere, e.g. at the CUE point). Reads near M that move it reset the latter. */
#define HOLD_RUN 2048u                    /* ≈ 46 ms of reads */
#define HOLD_ADV 8192u                    /* ≈ 0.19 s */
void stc_hint_play(int d, uint32_t frame, uint32_t n)
{
    if (d < 0 || d > 1) return;
    struct deck *k = &g_dk[d];
    if (k->have_m) {
        uint32_t dist = frame > k->m ? frame - k->m : k->m - frame;
        if (dist > STM_PAGE_FRAMES) {
            k->far_run += n;
            if (frame != k->last_far) k->far_adv += n;
            k->last_far = frame;
            if (k->far_run < HOLD_RUN && k->far_adv < HOLD_ADV) { k->held++; return; }
            k->taken++;
            k->far_adv = 0;
        } else if (frame != k->m) k->far_adv = 0;
        k->far_run = 0;
    }
    k->m = frame; k->have_m = 1;
    stc_hint(d, frame);
}

/* the slot holding page q of role r (window first, then the cue slots), with its seq; NULL = none */
static struct slot *find(struct deck *k, int r, uint32_t q, uint32_t *seq)
{
    struct slot *s = &k->s[r][q % STC_SLOTS];
    uint32_t s1 = s->seq;
    BARRIER();
    if (!(s1 & 1) && s->page == (int32_t)q) { *seq = s1; return s; }
    if (r >= NSTEM || !k->cmem) return NULL;
    for (unsigned i = 0; i < NCSLOT; i++) {
        s = &k->c[r][i];
        s1 = s->seq;
        BARRIER();
        if (!(s1 & 1) && s->page == (int32_t)q) { *seq = s1; return s; }
    }
    return NULL;
}

int stc_read(int d, int r, uint32_t f, uint32_t n, int16_t *out)
{
    if (d < 0 || d > 1 || r < 0 || r >= STM_NROLES) return -1;
    struct deck *k = &g_dk[d];
    if (!k->live) return -1;
    BARRIER();
    uint32_t fr = k->frames;
    if (f >= fr || n > fr - f) return -1;
    while (n) {
        uint32_t q = f / STM_PAGE_FRAMES, o = f % STM_PAGE_FRAMES, take = STM_PAGE_FRAMES - o;
        if (take > n) take = n;
        uint32_t s1;
        struct slot *s = find(k, r, q, &s1);
        if (!s) return -1;
        memcpy(out, s->pcm + 2 * (size_t)o, (size_t)take * 4);
        BARRIER();
        if (s->seq != s1) return -1;
        f += take; out += 2 * (size_t)take; n -= take;
    }
    return 0;
}

int stc_live(int d) { return d >= 0 && d <= 1 && g_dk[d].live; }
void stc_prio(int d, unsigned mask) { if (d >= 0 && d <= 1) g_dk[d].prio = mask & ((1u << STM_NROLES) - 1); }

/* worker (step 9): deck d has no stems track: give its PCM memory back to the system. The slots
 * are already cleared (stc_detach), so no reader copies from them; the mapping stays, so a reader
 * that raced the detach reads zeros and then sees the changed seq. 1 = memory was given back. */
int stc_release(int d)
{
    if (d < 0 || d > 1) return 0;
    struct deck *k = &g_dk[d];
    if (k->b || k->released || (!k->mem && !k->cmem)) return 0;
    if (k->mem) syscall(SYS_madvise, k->mem, MEM_BYTES, MADV_DONTNEED);
    if (k->cmem) syscall(SYS_madvise, k->cmem, CMEM_BYTES, MADV_DONTNEED);
    k->released = 1;
    return 1;
}
size_t stc_mem_bytes(void) { return MEM_BYTES + CMEM_BYTES; }
void stc_roles(int d, unsigned mask) { if (d >= 0 && d <= 1) g_dk[d].mask = mask & ((1u << STM_NROLES) - 1); }
void stc_get_stats(int d, struct stc_stats *s) { if (d >= 0 && d <= 1) *s = g_dk[d].st; }

/* ------------------------------ worker side ------------------------------ */

static void slot_clear(struct slot *s)
{
    s->seq++; BARRIER();
    s->page = -1; BARRIER();
    s->seq++; BARRIER();
}

void stc_detach(int d, const char *reason)
{
    struct deck *k = &g_dk[d];
    int was = k->b != NULL;
    k->live = 0; BARRIER();
    for (int r = 0; r < STM_NROLES; r++) {
        for (unsigned i = 0; i < STC_SLOTS; i++) if (k->s[r][i].pcm) slot_clear(&k->s[r][i]);
        if (r < NSTEM) for (unsigned i = 0; i < NCSLOT; i++) if (k->c[r][i].pcm) slot_clear(&k->c[r][i]);
        if (k->fd[r] >= 0) close(k->fd[r]);
        k->fd[r] = -1;
    }
    if (was) {
        struct stc_stats *t = &k->st;
        rrm_log("STEMS_CACHE deck %d done (%s): %u pages (%u for cues), %u ms max, %u ms avg per page, %u replaced, %u failed; %u jumps, %u pages played backwards; %u reads elsewhere held back, %u moves after a hold",
                d + 1, reason, t->pages, t->cue_pages, t->max_ms, t->pages ? t->sum_ms / t->pages : 0, t->evicted, t->fails, t->jumps, t->reverse, k->held, k->taken);
    }
    for (int c = 0; c < STC_CUES; c++) k->cue[c] = STC_NOCUE;
    k->b = NULL;
}

int stc_attach(int d, const struct stm_bank *b, char *why, size_t wn)
{
    struct deck *k = &g_dk[d];
    stc_detach(d, "new track");
    if (!g_comp && !(g_comp = malloc(COMP_MAX))) { snprintf(why, wn, "memory"); return -1; }
    if (!k->mem) {
        k->mem = map_pcm(MEM_BYTES);
        if (!k->mem) { snprintf(why, wn, "memory (%u KB)", (unsigned)(MEM_BYTES >> 10)); return -1; }
        for (int r = 0; r < STM_NROLES; r++)
            for (unsigned i = 0; i < STC_SLOTS; i++) {
                k->s[r][i].pcm = k->mem + ((size_t)r * STC_SLOTS + i) * (STM_PAGE_BYTES / 2);
                k->s[r][i].page = -1;
            }
    }
    if (!k->cmem) {
        k->cmem = map_pcm(CMEM_BYTES);
        if (!k->cmem) { snprintf(why, wn, "memory (%u KB for cue pages)", (unsigned)(CMEM_BYTES >> 10)); return -1; }
        for (int r = 0; r < NSTEM; r++)
            for (unsigned i = 0; i < NCSLOT; i++) {
                k->c[r][i].pcm = k->cmem + ((size_t)r * NCSLOT + i) * (STM_PAGE_BYTES / 2);
                k->c[r][i].page = -1;
            }
    }
    for (int r = 0; r < STM_NROLES; r++) {
        k->fd[r] = open(b->role[r].file, O_RDONLY);
        if (k->fd[r] < 0) { snprintf(why, wn, "%s: file did not open", STM_ROLE_NAME[r]); stc_detach(d, "open"); return -1; }
    }
    k->released = 0;
    memset(&k->st, 0, sizeof k->st);
    k->st.first_ms = k->st.window_ms = -1;
    k->b = b; k->fmt = b->fmt; k->bad = 0;
    k->pages = (uint32_t)(((uint64_t)b->frames * 4 + STM_PAGE_BYTES - 1) / STM_PAGE_BYTES);
    k->first_done = k->window_done = 0;
    k->seen_seq = k->hint_seq; k->hint_ms = 0; k->pos = 0;
    k->have_m = 0; k->far_run = k->far_adv = 0; k->held = k->taken = 0;
    k->dir = 1; k->have_anchor = 0; k->last_p0 = 0;
    for (int c = 0; c < STC_CUES; c++) k->cue[c] = STC_NOCUE;
    if (!k->mask) k->mask = (1u << STM_NROLES) - 1;
    k->applied = (1u << STM_NROLES) - 1;              /* step 10: every role's memory may hold pages */
    k->t_attach = rrm_now_ms();
    k->frames = b->frames;
    BARRIER();
    k->live = 1;
    return 0;
}

/* the play position on the stems timeline (worker view) */
static uint32_t play_pos(int d)
{
    struct deck *k = &g_dk[d];
    long now = rrm_now_ms();
    uint32_t hs = k->hint_seq;
    if (hs != k->seen_seq) { k->seen_seq = hs; BARRIER(); k->pos = k->hint; k->hint_ms = now; return k->pos; }
    if (k->hint_ms && now - k->hint_ms < HINT_FRESH_MS) return k->pos;
    /* no fresh hint (before step 4's hook, or the deck is paused): the stock elapsed time.
     * It is on the player's timeline (± the source's offset D, ≤ 2,257 frames): close enough
     * to pick pages; step 4's hint replaces it while audio runs. */
    struct rrp_transport t; uint32_t seen;
    if (!rrp_deck_transport(d, &t, &seen) && t.elapsed_ms >= 0) k->pos = (uint32_t)((uint64_t)t.elapsed_ms * 441 / 10);
    return k->pos;
}

/* fill slot for page q of role r. 0 = ok */
static int fill(struct deck *k, int r, uint32_t q, int16_t *pcm, char *why, size_t wn)
{
    uint64_t total = (uint64_t)k->frames * 4;
    uint32_t exp = q + 1 < k->pages ? STM_PAGE_BYTES : (uint32_t)(total - (uint64_t)STM_PAGE_BYTES * q);
    if (k->fmt == STM_FMT_WAV) {
        if (read_at(k->fd[r], 44 + (uint64_t)STM_PAGE_BYTES * q, pcm, exp)) { snprintf(why, wn, "read"); return -1; }
        return 0;
    }
    const uint8_t *e = k->b->role[r].table + 48 * (size_t)q;
    uint64_t off = be64(e); uint32_t len = be32(e + 8);
    if (be32(e + 12) != exp || !len || len > COMP_MAX) { snprintf(why, wn, "table entry"); return -1; }
    if (read_at(k->fd[r], off, g_comp, len)) { snprintf(why, wn, "read"); return -1; }
    const uint8_t *p = g_comp;
    if (len < 42 || memcmp(p, "fLaC", 4) || (p[4] & 0x7f) != 0 || (p[5] << 16 | p[6] << 8 | p[7]) != 34) { snprintf(why, wn, "no STREAMINFO"); return -1; }
    const uint8_t *si = p + 8;
    unsigned rate = (unsigned)si[10] << 12 | (unsigned)si[11] << 4 | si[12] >> 4;
    unsigned ch = ((si[12] >> 1) & 7) + 1, bps = (((si[12] & 1u) << 4) | (si[13] >> 4)) + 1;
    uint64_t ts = ((uint64_t)(si[13] & 0x0f) << 32) | be32(si + 14);
    if (rate != 44100 || ch != 2 || bps != 16 || ts * 4 != exp) { snprintf(why, wn, "STREAMINFO %u Hz %u ch %u bit %llu frames", rate, ch, bps, (unsigned long long)ts); return -1; }
    drflac *fl = drflac_open_memory(p, len, NULL);
    if (!fl) { snprintf(why, wn, "FLAC did not open"); return -1; }
    drflac_uint64 got = drflac_read_pcm_frames_s16(fl, exp / 4, pcm);
    drflac_close(fl);
    if (got * 4 != exp) { snprintf(why, wn, "decoded %llu of %u frames", (unsigned long long)got, exp / 4); return -1; }
    stm_sha256 s; uint8_t dg[32];
    stm_sha_init(&s); stm_sha_add(&s, pcm, exp); stm_sha_end(&s, dg);
    if (memcmp(dg, e + 16, 32)) { snprintf(why, wn, "PCM SHA-256 differs from the page table"); return -1; }
    return 0;
}

void stc_set_cues(int d, const uint32_t frame[STC_CUES])
{
    if (d < 0 || d > 1) return;
    for (int c = 0; c < STC_CUES; c++) g_dk[d].cue[c] = frame[c];
}

/* window order, forward (mirrored while playing backwards); the cue pages go after entry CUE_AFTER */
static int ORDER[STC_SLOTS];             /* 0, 1, -1, 2, 3, -2, 4, 5, -3, … (two ahead, one behind) */
#define CUE_AFTER 4
__attribute__((constructor)) static void order_init(void)
{
    unsigned n = 0; int a = 1, b = 1;
    ORDER[n++] = 0;
    if (n < STC_SLOTS && STC_AHEAD >= 1) ORDER[n++] = a++;
    if (n < STC_SLOTS && STC_BEHIND >= 1) ORDER[n++] = -b++;
    while (n < STC_SLOTS) {
        for (int k = 0; k < 2 && n < STC_SLOTS; k++) if (a <= STC_AHEAD) ORDER[n++] = a++;
        if (n < STC_SLOTS && b <= STC_BEHIND) ORDER[n++] = -b++;
        if (a > STC_AHEAD && b > STC_BEHIND) break;
    }
}

/* fill slot s with page q of role r; 1 always (worked or failed: the deck stops) */
static int fill_slot(int d, struct deck *k, struct slot *s, int r, uint32_t q, int cue)
{
    if (s->page >= 0) k->st.evicted++;
    s->seq++; BARRIER();
    s->page = -1; BARRIER();
    char why[96];
    long t0 = rrm_now_ms();
    int rc = fill(k, r, q, s->pcm, why, sizeof why);
    uint32_t ms = (uint32_t)(rrm_now_ms() - t0);
    if (!rc) { BARRIER(); s->page = (int32_t)q; }
    BARRIER();
    s->seq++;
    if (rc) {
        k->st.fails++; k->bad = 1; k->live = 0;
        rrm_log("STEMS_CACHE deck %d refused: %s page %u%s: %s (deck stays stock until the next load)",
                d + 1, STM_ROLE_NAME[r], (unsigned)q, cue ? " (cue)" : "", why);
        return 1;
    }
    k->st.pages++; k->st.sum_ms += ms;
    if (cue) k->st.cue_pages++;
    if (ms > k->st.max_ms) k->st.max_ms = ms;
    return 1;
}

/* step 9: a cue slot of stem role r holds page q */
static int cue_has(const struct deck *k, int r, uint32_t q)
{
    if (r >= NSTEM || !k->cmem) return 0;
    for (unsigned i = 0; i < NCSLOT; i++) if (k->c[r][i].page == (int32_t)q) return 1;
    return 0;
}

/* window entry i around page p0: 1 = a page was filled */
static int window_step(int d, struct deck *k, uint32_t p0, unsigned i, unsigned mask)
{
    int64_t q = (int64_t)p0 + k->dir * ORDER[i];
    if (q < 0 || q >= (int64_t)k->pages) return 0;
    for (int r = 0; r < STM_NROLES; r++) {
        if (!(mask >> r & 1)) continue;
        struct slot *s = &k->s[r][q % STC_SLOTS];
        if (s->page == (int32_t)q) continue;
        if (cue_has(k, r, (uint32_t)q)) continue;          /* step 9: a cue slot has it: no second decode */
        if (i > 0 && !k->first_done) {              /* the play page is in for every role */
            k->first_done = 1; k->st.first_ms = rrm_now_ms() - k->t_attach;
        }
        return fill_slot(d, k, s, r, (uint32_t)q, 0);
    }
    return 0;
}

/* the cue pages (stem roles): 1 = a page was filled */
static int cue_step(int d, struct deck *k, unsigned mask)
{
    for (int c = 0; c < STC_CUES; c++) {
        if (k->cue[c] == STC_NOCUE) continue;
        for (unsigned j = 0; j < STC_CUE_PAGES; j++) {
            uint32_t q = k->cue[c] / STM_PAGE_FRAMES + j;
            if (q >= k->pages) continue;
            for (int r = 0; r < NSTEM; r++) {
                if (!(mask >> r & 1)) continue;
                struct slot *s = &k->c[r][c * STC_CUE_PAGES + j];
                if (s->page == (int32_t)q) continue;                              /* kept even while the window has it too */
                int dup = 0;                                                   /* another cue has it */
                for (unsigned x = 0; x < (unsigned)(c * STC_CUE_PAGES + j) && !dup; x++) dup = k->c[r][x].page == (int32_t)q;
                if (dup) continue;
                return fill_slot(d, k, s, r, q, 1);
            }
        }
    }
    return 0;
}

/* the play direction from the play position's moves (jumps leave it as it was) */
static void track_dir(struct deck *k, uint32_t pos, uint32_t p0)
{
    if (!k->have_anchor) { k->anchor = pos; k->last_p0 = p0; k->have_anchor = 1; return; }
    int64_t dl = (int64_t)pos - k->anchor;
    if (dl > (int64_t)STM_PAGE_FRAMES || dl < -(int64_t)STM_PAGE_FRAMES) { k->st.jumps++; k->anchor = pos; }
    else if (dl >= (int64_t)DIR_MOVE) { k->dir = 1; k->anchor = pos; }
    else if (dl <= -(int64_t)DIR_MOVE) { k->dir = -1; k->anchor = pos; }
    if (p0 != k->last_p0) { if (p0 + 1 == k->last_p0) k->st.reverse++; k->last_p0 = p0; }
}

/* step 10: roles that left the mask: their slots are cleared and their PCM memory goes back to the
 * system (madvise; the mapping stays, as stc_release). A role that comes back is decoded again. */
static void roles_apply(int d, struct deck *k, unsigned mask)
{
    unsigned drop = k->applied & ~mask;
    k->applied = mask;
    if (!drop) return;
    unsigned kb = 0; char names[48]; int n = 0; names[0] = 0;
    for (int r = 0; r < STM_NROLES; r++) {
        if (!(drop >> r & 1)) continue;
        for (unsigned i = 0; i < STC_SLOTS; i++) if (k->s[r][i].pcm) slot_clear(&k->s[r][i]);
        if (k->mem) { syscall(SYS_madvise, k->mem + (size_t)r * STC_SLOTS * (STM_PAGE_BYTES / 2), (size_t)STC_SLOTS * STM_PAGE_BYTES, MADV_DONTNEED); kb += STC_SLOTS * (STM_PAGE_BYTES >> 10); }
        if (r < NSTEM) {
            for (unsigned i = 0; i < NCSLOT; i++) if (k->c[r][i].pcm) slot_clear(&k->c[r][i]);
            if (k->cmem) { syscall(SYS_madvise, k->cmem + (size_t)r * NCSLOT * (STM_PAGE_BYTES / 2), (size_t)NCSLOT * STM_PAGE_BYTES, MADV_DONTNEED); kb += NCSLOT * (STM_PAGE_BYTES >> 10); }
        }
        n += snprintf(names + n, sizeof names - (size_t)n, "%s%s", n ? ", " : "", STM_ROLE_NAME[r]);
        k->st.dropped++;
    }
    rrm_log("STEMS_CACHE deck %d: %s no longer cached (%u KB given back)", d + 1, names, kb);
}

/* one page of deck d. 1 = worked, 0 = nothing to do */
static int work_deck(int d)
{
    struct deck *k = &g_dk[d];
    if (!k->live || !k->b) return 0;
    if (k->mask != k->applied) roles_apply(d, k, k->mask);
    uint32_t pos = play_pos(d), p0 = pos / STM_PAGE_FRAMES;
    if (p0 >= k->pages) p0 = k->pages - 1;
    track_dir(k, pos, p0);
    unsigned mask = k->mask, pm = mask & k->prio;
    for (int pass = 0; pass < 2; pass++) {               /* step 9: the audible stems first, then all */
        unsigned m = pass ? mask : pm;
        if (!pass && (!pm || pm == mask)) continue;
        for (unsigned i = 0; i < STC_SLOTS; i++) {
            if (window_step(d, k, p0, i, m)) return 1;
            if (i == CUE_AFTER && cue_step(d, k, m)) {
                if (!k->first_done) { k->first_done = 1; k->st.first_ms = rrm_now_ms() - k->t_attach; }
                return 1;
            }
        }
    }
    if (!k->first_done) { k->first_done = 1; k->st.first_ms = rrm_now_ms() - k->t_attach; }
    if (!k->window_done) {
        k->window_done = 1; k->st.window_ms = rrm_now_ms() - k->t_attach;
        unsigned nr = 0, np = 0, nc = 0;
        for (int r = 0; r < STM_NROLES; r++) nr += mask >> r & 1;
        for (unsigned i = 0; i < STC_SLOTS; i++) { int64_t q = (int64_t)p0 + k->dir * ORDER[i]; np += q >= 0 && q < (int64_t)k->pages; }
        for (int c = 0; c < STC_CUES; c++) nc += k->cue[c] != STC_NOCUE;
        rrm_log("STEMS_CACHE deck %d ready: play page %u in %ld ms, window (%u pages x %u roles) in %ld ms, %u ms max per page; %u cues known",
                d + 1, p0, k->st.first_ms, np, nr, k->st.window_ms, k->st.max_ms, nc);
    }
    return 0;
}

int stc_work(void)
{
    int a = g_turn; g_turn ^= 1;
    if (work_deck(a)) return 1;
    return work_deck(a ^ 1);
}
