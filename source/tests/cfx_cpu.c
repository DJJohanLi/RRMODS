/* cfx_cpu.c -- workload for counting executed instructions per frame.
 * Usage: cfx_cpu <crush|sweep|space|noiseplus|pitchplus|jet|gatecomp|filterecho|tremolo|zip|classicsweep|vowel|copy> <amount -1..1> <blocks> [parameter -1..1]
 * tools/cfx_cpu.sh runs it under qemu twice (B and 2B blocks) and divides the
 * difference in executed instructions by B*256 frames, which cancels start-up.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
#include <stdlib.h>
#include <string.h>
#include "../src/mods/colorfx/cfx_dsp.h"

static float in[2 * 256], out[2 * 256], mem[70000];
static cfx_trem t; static cfx_zip z; static cfx_csweep cw; static cfx_vowel vw;
static cfx_crush c; static cfx_sweep s; static cfx_space p; static cfx_noise nz; static cfx_pitch q;
static cfx_jet j; static cfx_gcomp g; static cfx_fecho e;

int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    float amt = (float)atof(argv[2]);
    int blocks = atoi(argv[3]);
    float v = amt == 0 ? 0.5f : amt < 0 ? (126 - (-amt * 126) + 0.5f) * 4 / 1023 : (129 + amt * 126 + 0.5f) * 4 / 1023;
    unsigned seed = 1;
    for (int i = 0; i < 512; i++) { seed = seed * 1664525u + 1013904223u; in[i] = (float)(seed >> 9) / 4194304.0f - 1.0f; }
    float par = argc > 4 ? (float)atof(argv[4]) : 0.0f;
    char k = !strcmp(argv[1], "noiseplus") ? 'n' : !strcmp(argv[1], "pitchplus") ? 'q' : !strcmp(argv[1], "jet") ? 'j'
           : !strcmp(argv[1], "gatecomp") ? 'g' : !strcmp(argv[1], "filterecho") ? 'e' : !strcmp(argv[1], "tremolo") ? 't'
           : !strcmp(argv[1], "zip") ? 'z' : !strcmp(argv[1], "classicsweep") ? 'c' : !strcmp(argv[1], "vowel") ? 'v'
           : argv[1][1];   /* r(crush) w(sweep) p(space) o(copy) */
    if (k == 'r') cfx_crush_init(&c, 44100, v);
    if (k == 'w') cfx_sweep_init(&s, 44100, v);
    if (k == 'p') { cfx_space_init(&p, 44100, v, mem, 70000); cfx_space_param(&p, par, 1); }
    if (k == 'j') { cfx_jet_init(&j, 44100, v, mem, 70000); cfx_jet_param(&j, par, 1); }
    if (k == 'g') { cfx_gcomp_init(&g, 44100, v); cfx_gcomp_param(&g, par, 1); }
    if (k == 'e') { cfx_fecho_init(&e, 44100, v, mem, 70000); cfx_fecho_param(&e, par, 1); }
    if (k == 'n') { cfx_noise_init(&nz, 44100, v); cfx_noise_param(&nz, par, 1); }
    if (k == 'q') { cfx_pitch_init(&q, 44100, v, mem, 70000); cfx_pitch_param(&q, par, 1); }
    if (k == 't') { cfx_trem_init(&t, 44100, v); cfx_trem_param(&t, par, 1); }
    if (k == 'z') { cfx_zip_init(&z, 44100, v, mem, 70000); cfx_zip_param(&z, par, 1); }
    if (k == 'c') { cfx_csweep_init(&cw, 44100, v); cfx_csweep_param(&cw, par, 1); }
    if (k == 'v') { cfx_vowel_init(&vw, 44100, v); cfx_vowel_param(&vw, par, 1); }
    for (int b = 0; b < blocks; b++) {
        if (k == 'r') cfx_crush_process(&c, in, out, 256);
        if (k == 'w') cfx_sweep_process(&s, in, out, 256);
        if (k == 'p') cfx_space_process(&p, in, out, 256);
        if (k == 'n') cfx_noise_process(&nz, in, out, 256);
        if (k == 'q') cfx_pitch_process(&q, in, out, 256);
        if (k == 'j') cfx_jet_process(&j, in, out, 256);
        if (k == 'g') cfx_gcomp_process(&g, in, out, 256);
        if (k == 'e') cfx_fecho_process(&e, in, out, 256);
        if (k == 't') cfx_trem_process(&t, in, out, 256);
        if (k == 'z') cfx_zip_process(&z, in, out, 256);
        if (k == 'c') cfx_csweep_process(&cw, in, out, 256);
        if (k == 'v') cfx_vowel_process(&vw, in, out, 256);
        if (k == 'o') memcpy(out, in, sizeof in);
        in[b & 511] = out[(b * 7) & 511] * 0.5f;   /* keep the data moving */
    }
    return out[3] > 1e9f;
}
