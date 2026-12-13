/* cfx_ref.h -- reference run for the Color FX cores: a fixed signal through Crush and
 * Sweep at 9 COLOR positions, odd block sizes, one knob move, hashed (FNV-1a 64 over
 * the output float bits). Used by cfx_test.c to prove that PARAMETER at neutral is
 * bit-identical to d22: the expected hashes were made with d22's cfx_dsp.h (main
 * bf1a52e) by this same file, with CFX_REF_PARAM undefined. Sweep's was re-made
 * with d24's cfx_dsp.h (its gate changed on purpose).
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
#ifndef CFX_REF_H
#define CFX_REF_H
#include <stdint.h>

static uint64_t cfx_ref_fnv(uint64_t h, const float *x, int n)
{
    const uint8_t *b = (const uint8_t *)x;
    for (int i = 0; i < n * 4; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

/* deterministic test signal: two sines + LCG noise, about -6 dBFS peaks */
static float cfx_ref_sig(uint32_t *seed, long t, int ch)
{
    *seed = *seed * 1664525u + 1013904223u;
    float nz = ((float)(*seed >> 9) / 8388608.0f - 0.5f) * 0.2f;
    float a = (float)(t % 441) / 441.0f, b = (float)(t % 37) / 37.0f;
    float s1 = a < 0.5f ? 4.0f * a - 1.0f : 3.0f - 4.0f * a;     /* 100 Hz triangle */
    float s2 = b < 0.5f ? 4.0f * b - 1.0f : 3.0f - 4.0f * b;     /* 1.19 kHz triangle */
    float env = (t / 11025) % 2 ? 1.0f : 0.25f;                  /* loud / quiet every 0.25 s */
    return env * (0.3f * s1 + 0.15f * s2 * (ch ? -1.0f : 1.0f)) + nz;
}

/* kind 0 = Crush, 1 = Sweep. Returns the hash of 9 positions x 1 s each. */
static uint64_t cfx_ref_run(int kind)
{
    static const float AMT[9] = { -1.0f, -0.6f, -0.2f, -0.03f, 0.0f, 0.03f, 0.2f, 0.6f, 1.0f };
    static float in[2 * 600], out[2 * 600];
    uint64_t h = 1469598103934665603ull;
    for (int k = 0; k < 9; k++) {
        float v0 = (float)((int)(127.5f + AMT[k] * 127.0f) * 4 + 2) / 1023.0f;
        float v1 = (float)((int)(127.5f - AMT[k] * 90.0f) * 4 + 2) / 1023.0f;   /* the knob move */
        cfx_crush c; cfx_sweep s;
        if (kind == 0) cfx_crush_init(&c, 44100.0f, v0); else cfx_sweep_init(&s, 44100.0f, v0);
#ifdef CFX_REF_PARAM
        if (kind == 0) cfx_crush_param(&c, 0.0f, 1); else cfx_sweep_param(&s, 0.0f, 1);
#endif
        uint32_t seed = 12345u + (uint32_t)k;
        long t = 0;
        for (int blk = 0; t < 44100; blk++) {
            int n = 37 + (blk * 131) % 563;                         /* 37 .. 599 frames */
            for (int i = 0; i < n; i++, t++) { in[2 * i] = cfx_ref_sig(&seed, t, 0); in[2 * i + 1] = cfx_ref_sig(&seed, t, 1); }
            float v = t < 22050 ? v0 : v1;
            if (kind == 0) { cfx_crush_set(&c, v);
#ifdef CFX_REF_PARAM
                             cfx_crush_param(&c, 0.0f, 0);
#endif
                             cfx_crush_process(&c, in, out, n); }
            else           { cfx_sweep_set(&s, v);
#ifdef CFX_REF_PARAM
                             cfx_sweep_param(&s, 0.0f, 0);
#endif
                             cfx_sweep_process(&s, in, out, n); }
            h = cfx_ref_fnv(h, out, 2 * n);
        }
    }
    return h;
}
#endif
