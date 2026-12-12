/*
 * mp3_feed_probe.c: decode an MP3 the way rbp 1.08 does (FileReadMp3),
 * to find where the player's sample 0 is.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * rbp 1.08 (CODE, 0x2fe38 decoderOpen / 0x3292c decode):
 *   mpg123_param(VERBOSE, 0); mpg123_param(FLAGS, 0x300)   -> SEEKBUFFER | FUZZY, GAPLESS off
 *   mpg123_param(INDEX_SIZE, -1); mpg123_format_none; mpg123_format(rate, ch, ENC_SIGNED_16)
 *   mpg123_open_feed; then per entry of its own frame table: mpg123_feed(one frame) and
 *   mpg123_decode_frame. A frame that returns MPG123_NEED_MORE (-10) still advances the
 *   position by 1152 samples and is served as zeros. The Xing / Info frame is entry 0.
 *
 * This probe does the same against the unit's own libmpg123 (1.13.3, from rootfs.cramfs),
 * run under qemu with the unit's rootfs as the sysroot. Nothing from the unit is in this
 * file or in the repo.
 *
 * Build: arm-linux-gnueabi-gcc -O2 -o mp3_feed_probe tools/stems/mp3_feed_probe.c \
 *          -L ROOTFS/usr/lib -Wl,-rpath-link,ROOTFS/lib -lmpg123
 * Run:   qemu-arm-static -L ROOTFS ./mp3_feed_probe IN.mp3 OUT.s16le [SEEK_ENTRY]
 *        OUT = interleaved s16 on rbp's timeline (zeros for NEED_MORE frames).
 *        With SEEK_ENTRY: after the full pass, mpg123_open_feed again on the same handle (as
 *        rbp's decode does on a jump) and feed from SEEK_ENTRY - 20 (getApproachFrameNum);
 *        prints the first return codes and whether the audio at SEEK_ENTRY sits where the
 *        linear pass put it. PRIME=N (environment) stops the first pass after N frames, as
 *        a load that decodes only the first frames before the first jump.
 *        RBP=1 (environment): exact emulation of rbp's load and read path instead (initial_decode,
 *        fileRead, decode; see the block above rbp_emulate). Writes rbp_load.s16le,
 *        rbp_jump.s16le (JUMP_S seconds, default 60) and rbp_back.s16le in the current folder;
 *        OUT.s16le is not written.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct mpg123_handle_struct mpg123_handle;
int mpg123_init(void);
mpg123_handle *mpg123_new(const char *decoder, int *error);
int mpg123_param(mpg123_handle *mh, int type, long value, double fvalue);
int mpg123_format_none(mpg123_handle *mh);
int mpg123_format(mpg123_handle *mh, long rate, int channels, int encodings);
int mpg123_open_feed(mpg123_handle *mh);
int mpg123_feed(mpg123_handle *mh, const unsigned char *in, size_t size);
int mpg123_decode_frame(mpg123_handle *mh, long *num, unsigned char **audio, size_t *bytes);

#define P_VERBOSE 0
#define P_FLAGS 1
#define P_INDEX_SIZE 15
#define ENC_SIGNED_16 0xd0
#define NEED_MORE (-10)

static const int br1[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
static const int br2[16] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};
static const int sr1[3] = {44100, 48000, 32000};

/* Layer III frame size, or 0 if h is not a usable header. */
static int frame_len(const unsigned char *h, int *rate, int *ch)
{
    if (h[0] != 0xff || (h[1] & 0xe0) != 0xe0) return 0;
    int ver = (h[1] >> 3) & 3;            /* 3 = MPEG1, 2 = MPEG2, 0 = MPEG2.5 */
    int lay = (h[1] >> 1) & 3;            /* 1 = Layer III */
    int bri = h[2] >> 4, sri = (h[2] >> 2) & 3, pad = (h[2] >> 1) & 1;
    if (ver == 1 || lay != 1 || bri == 0 || bri == 15 || sri == 3) return 0;
    int sr = sr1[sri] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
    int br = (ver == 3 ? br1 : br2)[bri];
    *rate = sr;
    *ch = ((h[3] >> 6) == 3) ? 1 : 2;
    return (ver == 3 ? 144000 : 72000) * br / sr + pad;
}

/* ---- RBP=1: exact emulation of rbp 1.08's MP3 read path (CODE, 2026-11-18) ----
 * analyze 0x32030 -> decoderOpen 0x2fe38 -> initial_decode 0x31d84: skips the entries inside the
 *   Info region (+3460 = 1152 when entry 0 is a Xing / Info / VBRI frame), then feeds entries from
 *   there on the fresh handle until mpg123_decode_frame returns anything but NEED_MORE (normally
 *   NEW_FORMAT on the first audio frame). The output is thrown away; target / skip stay untouched.
 * fileRead 0x2dc68: contiguous if pos == next (+1764, -1 after the constructor) or pos / 1152 ==
 *   target (+1768, -1 after the constructor); else target = pos / 1152 and
 *   decode(pos, max(0, target - 20), reopen = true).
 * decode 0x3292c: reopen -> mpg123_open_feed, skip = 0. Entries inside the Info region are never
 *   fed: when target <= entry there, a 1152-sample zero block is served for it. A NEED_MORE adds
 *   1152 to skip and 1 to target and feeds the next entry. Other returns: discarded while
 *   entry < target, else served with read offset (pos + skip - entry * 1152).
 * Writes rbp_load.s16le (linear from load, sample 0 on), rbp_jump.s16le (jump to JUMP_S seconds,
 * file sample 0 = that timeline position), rbp_back.s16le (then a jump back to 0).
 */
typedef struct { long off; int len; } ent_t;
static struct {
    mpg123_handle *mh; const unsigned char *d; ent_t *e; long ne; int ch; long info;
    long target, skip, next; const short *buf; long boff, blen; long total;
} R;
static short rzero[1152 * 2];
static int r_decode(long pos, long r4, int reopen)
{
    if (reopen) { mpg123_open_feed(R.mh); R.skip = 0; }
    while (r4 < R.ne) {
        if (R.info > r4 * 1152) {
            if (R.target <= r4) {
                R.target++; R.buf = rzero; R.blen = 1152 * R.ch;
                R.boff = R.ch * (pos + R.skip - r4 * 1152);
                return 1;
            }
            r4++; continue;
        }
        mpg123_feed(R.mh, R.d + R.e[r4].off, R.e[r4].len);
        long num = 0; unsigned char *audio = NULL; size_t bytes = 0;
        int ret = mpg123_decode_frame(R.mh, &num, &audio, &bytes);
        if (ret == NEED_MORE && r4 + 1 < R.ne) { R.skip += 1152; R.target++; r4++; continue; }
        if (r4 < R.target) { r4++; continue; }
        R.target++; R.buf = (const short *)audio; R.blen = bytes / 2;
        R.boff = R.ch * (pos + R.skip - r4 * 1152);
        return R.blen > 0;
    }
    return 0;
}
static void r_read(long pos, short *out, long n)
{
    if (pos != R.next) {
        long fr = pos / 1152;
        if (fr != R.target) { R.target = fr; if (!r_decode(pos, fr > 20 ? fr - 20 : 0, 1)) { memset(out, 0, n * 2 * R.ch); R.next = pos + n; return; } }
    }
    for (long i = 0; i < n; i++, pos++) {
        if (pos >= R.total) { memset(out + i * R.ch, 0, 2 * R.ch); continue; }
        while (R.boff >= R.blen) if (!r_decode(pos, R.target, 0)) { memset(out + i * R.ch, 0, (n - i) * 2 * R.ch); R.next = pos + (n - i); return; }
        if (R.boff < 0) memset(out + i * R.ch, 0, 2 * R.ch);
        else memcpy(out + i * R.ch, R.buf + R.boff, 2 * R.ch);
        R.boff += R.ch;
    }
    R.next = pos;
}
static void r_run(const char *name, long from, long frames)
{
    FILE *o = fopen(name, "wb");
    short blk[512 * 2];
    for (long p = from; p < from + frames; p += 512) { r_read(p, blk, 512); fwrite(blk, 2, 512 * R.ch, o); }
    fclose(o);
}
static int rbp_emulate(const unsigned char *d, long n, long off, mpg123_handle *mh, int ch, int rate)
{
    int r0, c0, len;
    R.e = malloc(sizeof(ent_t) * (n / 24 + 1)); R.ne = 0;
    for (long p = off; p + 4 <= n && (len = frame_len(d + p, &r0, &c0)) && p + len <= n; p += len) { R.e[R.ne].off = p; R.e[R.ne].len = len; R.ne++; }
    const unsigned char *f0 = d + off;
    int side = ((f0[1] >> 3) & 3) == 3 ? (ch == 1 ? 17 : 32) : (ch == 1 ? 9 : 17);
    R.info = (!memcmp(f0 + 4 + side, "Xing", 4) || !memcmp(f0 + 4 + side, "Info", 4) || !memcmp(f0 + 36, "VBRI", 4)) ? 1152 : 0;
    R.mh = mh; R.d = d; R.ch = ch; R.total = R.ne * 1152;
    /* initial_decode */
    long r4 = 0; int ret = 0;
    while (r4 < R.ne && R.info > r4 * 1152) r4++;
    for (; r4 < R.ne; r4++) {
        mpg123_feed(mh, d + R.e[r4].off, R.e[r4].len);
        long num = 0; unsigned char *audio = NULL; size_t bytes = 0;
        ret = mpg123_decode_frame(mh, &num, &audio, &bytes);
        if (ret != NEED_MORE) break;
    }
    printf("initial_decode: info %ld, stopped at entry %ld, ret %d\n", R.info, r4, ret);
    R.target = -1; R.next = -1;
    double js = getenv("JUMP_S") ? atof(getenv("JUMP_S")) : 60.0;
    long jump = (long)(js * rate);
    r_run("rbp_load.s16le", 0, 20L * rate);
    r_run("rbp_jump.s16le", jump, 10L * rate);
    r_run("rbp_back.s16le", 0, 20L * rate);
    printf("entries %ld, wrote rbp_load / rbp_jump (from sample %ld) / rbp_back\n", R.ne, jump);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3 && argc != 4) { fprintf(stderr, "usage: %s IN.mp3 OUT.s16le [SEEK_ENTRY]\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *d = malloc(n);
    if (!d || fread(d, 1, n, f) != (size_t)n) { fprintf(stderr, "read failed\n"); return 1; }
    fclose(f);

    long off = 0;
    if (n > 10 && !memcmp(d, "ID3", 3))
        off = 10 + ((d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127));
    int rate = 0, ch = 0, r0, c0;
    if (off + 4 > n || !frame_len(d + off, &rate, &ch)) { fprintf(stderr, "no frame at %ld\n", off); return 1; }

    mpg123_init();
    int err = 0;
    mpg123_handle *mh = mpg123_new(NULL, &err);
    if (!mh) { fprintf(stderr, "mpg123_new %d\n", err); return 1; }
    if (mpg123_param(mh, P_VERBOSE, 0, 0.0) || mpg123_param(mh, P_FLAGS, 0x300, 0.0) ||
        mpg123_param(mh, P_INDEX_SIZE, -1, 0.0) || mpg123_format_none(mh) ||
        mpg123_format(mh, rate, ch, ENC_SIGNED_16) || mpg123_open_feed(mh)) {
        fprintf(stderr, "mpg123 setup failed\n"); return 1;
    }

    if (getenv("RBP")) return rbp_emulate(d, n, off, mh, ch, rate);
    FILE *o = fopen(argv[2], "wb");
    if (!o) { perror(argv[2]); return 1; }
    static unsigned char zeros[1152 * 2 * 2];
    long frames = 0, need_more = 0, other = 0, samples = 0;
    char first[256] = "";
    size_t fl = 0;
    long limit = getenv("PRIME") ? atol(getenv("PRIME")) : -1;   /* PRIME=N: first pass stops after N frames */
    for (;;) {
        int len;
        if (limit >= 0 && frames >= limit) break;
        if (off + 4 > n || !(len = frame_len(d + off, &r0, &c0)) || off + len > n) break;
        mpg123_feed(mh, d + off, len);
        long num = 0; unsigned char *audio = NULL; size_t bytes = 0;
        int ret = mpg123_decode_frame(mh, &num, &audio, &bytes);
        if (frames < 6 && fl < sizeof first - 40)
            fl += snprintf(first + fl, sizeof first - fl, " f%ld:ret=%d,bytes=%u", frames, ret, (unsigned)bytes);
        if (ret == NEED_MORE) {
            need_more++;
            fwrite(zeros, 1, 1152 * ch * 2, o);       /* rbp: +1152 and a zero buffer */
            samples += 1152;
        } else {
            if (ret != 0) other++;
            if (bytes) { fwrite(audio, 1, bytes, o); samples += bytes / (2 * ch); }
        }
        off += len;
        frames++;
    }
    fclose(o);
    if (argc > 3) {
        long seek = atol(argv[3]), e0 = seek > 20 ? seek - 20 : 0, e = 0, pos = 0;
        long nf = 0, *offs = malloc(sizeof(long) * (n / 24 + 1));   /* >= 24 bytes per frame */
        int len;
        for (pos = (n > 10 && !memcmp(d, "ID3", 3)) ?
                 10 + ((d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127)) : 0;
             pos + 4 <= n && (len = frame_len(d + pos, &r0, &c0)) && pos + len <= n; e++) { offs[e] = pos; pos += len; }
        nf = e;
        mpg123_open_feed(mh);
        /* rbp's mapping: a NEED_MORE adds 1152 to the skip counter; call k's buffer belongs to
           entry k, read at offset (p + skip - k*1152). Collect what lands at entries >= seek. */
        long skip = 0;
        FILE *so = fopen("seek_out.s16le", "wb");
        char codes[256] = ""; size_t cl = 0;
        for (e = e0; e < nf && e < seek + 400; e++) {
            frame_len(d + offs[e], &r0, &c0);
            mpg123_feed(mh, d + offs[e], frame_len(d + offs[e], &r0, &c0));
            long num = 0; unsigned char *audio = NULL; size_t bytes = 0;
            int ret = mpg123_decode_frame(mh, &num, &audio, &bytes);
            if (e < e0 + 4 && cl < sizeof codes - 40)
                cl += snprintf(codes + cl, sizeof codes - cl, " e%ld:ret=%d,bytes=%u", e, ret, (unsigned)bytes);
            if (ret == NEED_MORE) { skip += 1152; continue; }
            if (e >= seek && bytes) fwrite(audio, 1, bytes, so);
        }
        fclose(so);
        printf("seek entry %ld from %ld:%s skip %ld\n", seek, e0, codes, skip);
        printf("seek_out.s16le = what rbp would place at sample %ld onward (entry*1152 - skip)\n",
               seek * 1152 - skip);
    }
    printf("rate %d ch %d frames %ld need_more %ld other_ret %ld samples %ld\nfirst:%s\n",
           rate, ch, frames, need_more, other, samples, first);
    return 0;
}
