/* stemsrc.c -- XDJ-RR Mods: a source file's timing on the RR against a 44.1 kHz OverCue bank
 * (build d30 step 4).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * shift = RR getStreamAt position − stems frame of the same sample. OverCue's 44.1 kHz banks
 * (`decoded-timeline/1`) sit on the gapless decode for tagged MP3s and on the raw decode
 * otherwise; the RR plays (unit, d29 run):
 *   WAV / FLAC / AIFF 44.1 kHz   0        (WAV, FLAC measured; AIFF taken as WAV, *unconfirmed*)
 *   AAC in .m4a / .mp4           0        (the RR keeps the priming, so do the banks)
 *   MP3, LAME Info / Xing frame  2257     (Info frame as 1152 silent samples + 576 + 529)
 *   MP3, ffmpeg (Lavc / Lavf)    1105     (the RR does not count ffmpeg's Info frame)
 *   MP3 without Info / Xing      0        (bank and RR both on the raw decode, + 1105)
 *   48 kHz WAV / FLAC / AIFF     4        (RR + 3 (unit), stems − 1.05 (HOST); *unconfirmed*)
 * Anything else (VBRI, other encoders' Info frames, other rates, .aac, ALAC ...) was never
 * measured: refused, the deck plays stock.
 * Worker-thread code. Reads at most a few small blocks from the head of the file.
 */
#include "../../core/rrm.h"
#include "stemsrc.h"
#include <strings.h>

#define WHY(...) do { snprintf(why, wn, __VA_ARGS__); } while (0)
#define HEAD 65536u

typedef int (*rd_fn)(void *ctx, uint64_t off, void *b, size_t n);   /* 0 = all n bytes read */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* skip ID3v2 tags (one or more); returns the offset after them, or -1 */
static int64_t skip_id3(rd_fn rd, void *c)
{
    uint64_t off = 0;
    for (int k = 0; k < 4; k++) {
        uint8_t h[10];
        if (rd(c, off, h, 10) || memcmp(h, "ID3", 3)) return (int64_t)off;
        if ((h[6] | h[7] | h[8] | h[9]) & 0x80) return -1;
        uint32_t sz = (uint32_t)h[6] << 21 | (uint32_t)h[7] << 14 | (uint32_t)h[8] << 7 | h[9];
        off += 10 + sz + (h[5] & 0x10 ? 10 : 0);
    }
    return (int64_t)off;
}

static int shift_for_rate(uint32_t rate, const char *fmt, struct stm_src *o, char *why, size_t wn)
{
    if (rate == 44100) { o->shift = 0; snprintf(o->kind, sizeof o->kind, "%s 44.1 kHz", fmt); return 0; }
    if (rate == 48000) { o->shift = 4; snprintf(o->kind, sizeof o->kind, "%s 48 kHz (shift unconfirmed)", fmt); return 0; }
    WHY("%s at %u Hz: timing not measured yet", fmt, rate);
    return -1;
}

/* ---------------------------------- MP3 ----------------------------------- */

static const uint16_t BR1[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
static const uint16_t BR2[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
static const uint32_t SR[4][3] = { { 11025, 12000, 8000 }, { 0, 0, 0 }, { 22050, 24000, 16000 }, { 44100, 48000, 32000 } };

/* a Layer III frame header at p: frame length in bytes (0 = not one) */
static uint32_t l3_frame(const uint8_t *p, uint32_t *rate, int *mpeg1, int *mono)
{
    if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0) return 0;
    int ver = (p[1] >> 3) & 3, layer = (p[1] >> 1) & 3, bi = p[2] >> 4, si = (p[2] >> 2) & 3;
    if (ver == 1 || layer != 1 || bi == 0 || bi == 15 || si == 3) return 0;
    uint32_t sr = SR[ver][si], br = (ver == 3 ? BR1 : BR2)[bi] * 1000u, pad = (p[2] >> 1) & 1;
    *rate = sr; *mpeg1 = ver == 3; *mono = (p[3] >> 6) == 3;
    return (ver == 3 ? 144u : 72u) * br / sr + pad;
}

static int mp3_shift(rd_fn rd, void *c, struct stm_src *o, char *why, size_t wn)
{
    int64_t a = skip_id3(rd, c);
    if (a < 0) { WHY("MP3: bad ID3v2 tag size"); return -1; }
    static uint8_t b[HEAD];                       /* worker thread only */
    size_t got = HEAD;
    while (got >= 4096 && rd(c, (uint64_t)a, b, got)) got /= 2;      /* short files: read less */
    if (got < 4096) { WHY("MP3: file too short"); return -1; }
    for (size_t i = 0; i + 200 < got; i++) {
        uint32_t rate, r2; int m1, mono, m1b, monob;
        uint32_t fl = l3_frame(b + i, &rate, &m1, &mono);
        if (!fl || i + fl + 4 > got) continue;
        uint32_t f2 = l3_frame(b + i + fl, &r2, &m1b, &monob);         /* the next frame must follow */
        if (!f2 || r2 != rate || m1b != m1) continue;
        if (rate != 44100) { WHY("MP3 at %u Hz: timing not measured yet", rate); return -1; }
        size_t x = i + 4 + (m1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
        if (!memcmp(b + i + 36, "VBRI", 4)) { WHY("MP3 with a VBRI frame: timing not measured yet"); return -1; }
        if (memcmp(b + x, "Xing", 4) && memcmp(b + x, "Info", 4)) {
            o->shift = 0; snprintf(o->kind, sizeof o->kind, "MP3 without Info / Xing frame"); return 0;
        }
        uint32_t fx = be32(b + x + 4);
        size_t t = x + 8 + (fx & 1 ? 4 : 0) + (fx & 2 ? 4 : 0) + (fx & 4 ? 100 : 0) + (fx & 8 ? 4 : 0);
        char enc[10] = "";
        if (t + 9 <= got) for (int k = 0; k < 9; k++) { uint8_t ch = b[t + k]; enc[k] = ch >= 0x20 && ch < 0x7f ? (char)ch : 0; if (!ch) break; }
        enc[9] = 0;
        const char *tag = !memcmp(b + x, "Xing", 4) ? "Xing" : "Info";
        if (!strncmp(enc, "LAME", 4) || !strncmp(enc, "L3.99", 5)) {
            o->shift = 2257; snprintf(o->kind, sizeof o->kind, "MP3 LAME %s frame (%s)", tag, enc); return 0;
        }
        if (!strncmp(enc, "Lavc", 4) || !strncmp(enc, "Lavf", 4)) {
            o->shift = 1105; snprintf(o->kind, sizeof o->kind, "MP3 ffmpeg %s frame (%s)", tag, enc); return 0;
        }
        WHY("MP3 %s frame from encoder '%s': timing not measured yet", tag, enc[0] ? enc : "?");
        return -1;
    }
    WHY("MP3: no Layer III frame in the first %u KB after the tags", (unsigned)(got >> 10));
    return -1;
}

/* ------------------------------- WAV / AIFF / FLAC ------------------------ */

static int wav_shift(rd_fn rd, void *c, struct stm_src *o, char *why, size_t wn)
{
    uint8_t h[12], ch[8], f[16];
    if (rd(c, 0, h, 12) || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { WHY("WAV: not RIFF / WAVE"); return -1; }
    uint64_t off = 12;
    for (int k = 0; k < 64; k++) {
        if (rd(c, off, ch, 8)) break;
        uint32_t len = le32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            if (len < 16 || rd(c, off + 8, f, 16)) break;
            uint16_t tag = le16(f);
            if (tag != 1 && tag != 3 && tag != 0xfffe) { WHY("WAV format tag 0x%04x: timing not measured yet", tag); return -1; }
            return shift_for_rate(le32(f + 4), "WAV", o, why, wn);
        }
        off += 8 + (uint64_t)len + (len & 1);
    }
    WHY("WAV: no fmt chunk");
    return -1;
}

static int aiff_shift(rd_fn rd, void *c, struct stm_src *o, char *why, size_t wn)
{
    uint8_t h[12], ch[8], m[18];
    if (rd(c, 0, h, 12) || memcmp(h, "FORM", 4) || (memcmp(h + 8, "AIFF", 4) && memcmp(h + 8, "AIFC", 4))) { WHY("AIFF: not FORM / AIFF"); return -1; }
    uint64_t off = 12;
    for (int k = 0; k < 64; k++) {
        if (rd(c, off, ch, 8)) break;
        uint32_t len = be32(ch + 4);
        if (!memcmp(ch, "COMM", 4)) {
            if (len < 18 || rd(c, off + 8, m, 18)) break;
            int e = ((m[8] & 0x7f) << 8 | m[9]) - 16383;                /* 80-bit float rate */
            uint32_t hi = be32(m + 10), rate = e >= 0 && e < 32 ? hi >> (31 - e) : 0;
            return shift_for_rate(rate, "AIFF", o, why, wn);
        }
        off += 8 + (uint64_t)len + (len & 1);
    }
    WHY("AIFF: no COMM chunk");
    return -1;
}

static int flac_shift(rd_fn rd, void *c, struct stm_src *o, char *why, size_t wn)
{
    int64_t a = skip_id3(rd, c);                  /* d29 step 2: FLAC with an ID3v2 tag in front */
    uint8_t h[26];
    if (a < 0 || rd(c, (uint64_t)a, h, 26) || memcmp(h, "fLaC", 4) || (h[4] & 0x7f) != 0) { WHY("FLAC: no STREAMINFO"); return -1; }
    const uint8_t *si = h + 8;
    uint32_t rate = (uint32_t)si[10] << 12 | (uint32_t)si[11] << 4 | si[12] >> 4;
    return shift_for_rate(rate, "FLAC", o, why, wn);
}

/* ---------------------------------- entry --------------------------------- */

static int by_ext(const char *ext, rd_fn rd, void *c, struct stm_src *o, char *why, size_t wn)
{
    memset(o, 0, sizeof *o);
    if (!strcasecmp(ext, ".mp3")) return mp3_shift(rd, c, o, why, wn);
    if (!strcasecmp(ext, ".wav")) return wav_shift(rd, c, o, why, wn);
    if (!strcasecmp(ext, ".aif") || !strcasecmp(ext, ".aiff")) return aiff_shift(rd, c, o, why, wn);
    if (!strcasecmp(ext, ".flac")) return flac_shift(rd, c, o, why, wn);
    if (!strcasecmp(ext, ".m4a") || !strcasecmp(ext, ".mp4")) { o->shift = 0; snprintf(o->kind, sizeof o->kind, "AAC (priming kept)"); return 0; }
    WHY("file type %s: timing not measured yet", ext[0] ? ext : "(none)");
    return -1;
}

static int rd_fd(void *c, uint64_t off, void *b, size_t n)
{
    int fd = *(int *)c;
    if (lseek(fd, (off_t)off, SEEK_SET) != (off_t)off) return -1;
    size_t got = 0;
    while (got < n) { ssize_t r = read(fd, (char *)b + got, n - got); if (r <= 0) return -1; got += (size_t)r; }
    return 0;
}

struct memc { const uint8_t *b; size_t n; };
static int rd_mem(void *c, uint64_t off, void *b, size_t n)
{
    struct memc *m = c;
    if (off > m->n || n > m->n - off) return -1;
    memcpy(b, m->b + off, n);
    return 0;
}

static const char *ext_of(const char *path)
{
    const char *s = strrchr(path, '/'), *d = strrchr(path, '.');
    return d && (!s || d > s) ? d : "";
}

int stm_src_shift(const char *path, struct stm_src *o, char *why, size_t wn)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { memset(o, 0, sizeof *o); WHY("source did not open"); return -1; }
    int rc = by_ext(ext_of(path), rd_fd, &fd, o, why, wn);
    close(fd);
    return rc;
}

int stm_src_shift_mem(const char *ext, const uint8_t *b, size_t n, struct stm_src *o, char *why, size_t wn)
{
    struct memc m = { b, n };
    return by_ext(ext, rd_mem, &m, o, why, wn);
}
