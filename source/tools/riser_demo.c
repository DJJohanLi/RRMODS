/* riser_demo.c -- XDJ-RR Mods: render listening examples of the noise riser and the mid isolator
 * with the exact DSP of src/mods/riser and src/mods/midiso, on a synthetic house loop (124 BPM).
 * Host tool, not part of the library: cc -O2 -o riser_demo tools/riser_demo.c -lm
 * Writes riser_demo.wav and midiso_demo.wav (44.1 kHz, 16-bit stereo) to the current folder.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../src/mods/midiso/midiso_dsp.h"
#include "../src/mods/riser/riser_dsp.h"

#define SR 44100
#define BPM 124.0
#define BEAT (60.0 / BPM)
#define BAR (4 * BEAT)
#define BLK 512

static uint32_t rnd = 12345;
static float nz(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return (float)(int32_t)rnd / 2147483648.0f; }

/* the loop: kick (on/off), clap, hats, bass, a mid-range chord stab and a small lead */
static void synth(float *out, long frames, int kick_from_bar, int kick_to_bar, int kick_again_bar)
{
    static const double chord[4] = { 220.0, 261.63, 329.63, 392.0 };      /* Am7 */
    static const double lead[8] = { 659.3, 587.3, 523.3, 587.3, 659.3, 784.0, 659.3, 523.3 };
    double hp_z = 0; float lp = 0;
    for (long i = 0; i < frames; i++) {
        double t = (double)i / SR, b = t / BEAT; int bar = (int)(t / BAR);
        double tb = fmod(t, BEAT), te = fmod(t + BEAT / 2, BEAT);           /* time in beat / in the offbeat */
        double s = 0, sl = 0, sr = 0;
        int kick = (bar >= kick_from_bar && bar < kick_to_bar) || bar >= kick_again_bar;
        if (kick) { double f = 50 + 100 * exp(-tb * 30); s += 0.9 * sin(2 * M_PI * f * tb) * exp(-tb * 7); }
        int bt = (int)b % 4;
        if (bt == 1 || bt == 3) { double c = nz() * exp(-tb * 28); s += 0.18 * c; }       /* clap */
        { double h = nz(); hp_z = 0.6 * hp_z + 0.4 * h; s += 0.12 * (h - hp_z) * exp(-te * 60); }   /* offbeat hat */
        if (kick) s += 0.35 * sin(2 * M_PI * 55 * te) * exp(-te * 5) * (te < BEAT * 0.45);          /* offbeat bass */
        /* chord stab on the "and" of 2 and 4, plus a soft pad: the mids */
        double st = fmod(t + BEAT * 0.5, 2 * BEAT), env = exp(-st * 5), pad = 0;
        for (int k = 0; k < 4; k++) { double ph = fmod(chord[k] * t, 1.0); pad += (2 * ph - 1) * 0.06 * (0.35 + env); }
        lp += 0.25f * ((float)pad - lp);                                     /* tame the saw */
        double ln = lead[(int)(b * 2) % 8], lph = fmod(ln * t, 1.0), le = exp(-fmod(t, BEAT / 2) * 6);
        double lead_s = (lph < 0.5 ? 0.05 : -0.05) * le;
        sl = s + lp * 1.1 + lead_s * 0.8; sr = s + lp * 0.9 + lead_s * 1.2;
        out[2 * i] = (float)(0.8 * sl); out[2 * i + 1] = (float)(0.8 * sr);
    }
}

static void write_wav(const char *name, const float *x, long frames)
{
    FILE *f = fopen(name, "wb"); if (!f) { perror(name); exit(1); }
    uint32_t data = (uint32_t)frames * 4, riff = 36 + data, sr = SR, br = SR * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    for (long i = 0; i < 2 * frames; i++) { float v = x[i] > 1 ? 1 : x[i] < -1 ? -1 : x[i]; int16_t s = (int16_t)lrintf(v * 32767); fwrite(&s, 2, 1, f); }
    fclose(f);
}

static float g_mem[30000];
int main(void)
{
    /* ---- riser: 2 bars breakdown, 4 bars build with the knob going up, drop at bar 6 (knob to zero), 4 bars on ---- */
    {
        long frames = (long)(10 * BAR * SR);
        float *m = calloc((size_t)frames * 2, sizeof(float));
        synth(m, frames, 99, 99, 6);                                         /* no kick until the drop */
        riser_t r; riser_init(&r, SR, -6.0f, g_mem, 30000);
        for (long i = 0; i < frames; i += BLK) {
            double t = (double)i / SR, bars = t / BAR;
            float knob = 0.0f;
            if (bars >= 2 && bars < 6) { double u = (bars - 2) / 4.0; knob = (float)(0.03 + 0.97 * pow(u, 1.6)); }   /* a hand turning up, faster at the end */
            riser_set(&r, riser_amount(knob));
            int n = frames - i < BLK ? (int)(frames - i) : BLK;
            riser_process(&r, m + 2 * i, n);
        }
        write_wav("riser_demo.wav", m, frames);
        free(m);
    }
    /* ---- mid isolator: 2 bars full, 2 bars the mids slowly pulled back, 1 bar held low,
     *      the last beat before the drop a full kill, mids slammed back on the downbeat ---- */
    {
        long frames = (long)(10 * BAR * SR);
        float *m = calloc((size_t)frames * 2, sizeof(float));
        synth(m, frames, 0, 4, 6);                                           /* kick out for bars 4-5 */
        midiso_t x; midiso_init(&x, SR, MIDISO_LO_HZ, MIDISO_HI_HZ);
        for (long i = 0; i < frames; i += BLK) {
            double t = (double)i / SR, bars = t / BAR;
            float knob = 0.5f;                                               /* centre = off */
            if (bars >= 2 && bars < 4) knob = (float)(0.5 - 0.35 * (bars - 2) / 2.0);   /* slow pull back to about -14 dB */
            else if (bars >= 4 && bars < 5.75) knob = 0.15f;
            else if (bars >= 5.75 && bars < 6) knob = 0.0f;                  /* last beat: kill */
            midiso_set(&x, midiso_knob_gain(knob));
            int n = frames - i < BLK ? (int)(frames - i) : BLK;
            midiso_process(&x, m + 2 * i, n);
        }
        write_wav("midiso_demo.wav", m, frames);
        free(m);
    }
    printf("wrote riser_demo.wav and midiso_demo.wav (%.1f s each)\n", 10 * BAR);
    return 0;
}
