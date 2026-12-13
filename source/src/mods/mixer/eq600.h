/* eq600.h -- XDJ-RR Mods: DJM-600 style boost tables for the stock channel EQ (d40).
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Pure math, no rbp access, no libm (device glibc 2.13; used by src/mods/mixer and the bench).
 * Rows are 5 floats {b0 b1 b2 a1 a2}, y = b0x + b1x1 + b2x2 - a1y1 - a2y2, at 44.1 kHz.
 */
#ifndef RRM_EQ600_H
#define RRM_EQ600_H
#include <stddef.h>

#define EQ600_ROWS      256
#define EQ600_FIRST     131          /* rows 0..130 (cut side and centre) stay stock, bit-exact */
#define EQ600_FS        44100.0

enum { EQ600_HI = 0, EQ600_MID = 1, EQ600_LOW = 2 };

/* The stock boost shape per band (CALC: an RBJ fit of the stock row 255, rms 0.00 dB):
 * HI high shelf f0 2587 Hz Q 0.50, MID peak 1000 Hz Q 0.156, LOW low shelf 210 Hz Q 0.67. */
typedef struct { int kind; double f0, q, fref; } eq600_shape;
extern const eq600_shape EQ600_SHAPE[3];

/* One RBJ row of a band's shape with gain db. */
void   eq600_row(int band, double db, float out[5]);
/* A row's gain in dB at f (Hz). */
double eq600_gain_db(const float row[5], double f);
/* Largest pole radius of a row (>= 1: unstable). */
double eq600_pole(const float row[5]);

/* Build a band's new table from its stock table: rows 0..130 copied, rows 131..255 redrawn with
 * the band's shape and scale x the stock row's own gain at the band's reference frequency (2.0:
 * stock +6 dB -> +12 dB). Checks the stock table first (row 128 flat, row 255 = the shape within
 * 0.1 dB) and the result (finite, poles < 1, gain non-decreasing over 131..255). 0 = done; -1 =
 * refused, why says which check failed (out is then undefined). */
int    eq600_build(int band, const float *stock, float *out, double scale, char *why, size_t n);

/* d41, ISOLATOR (EQ CURVE = ISOLATOR): the stock gain table has 256 plain gains (0 = kill at step
 * 0, exactly 1.0 over ISO600_UNITY_FIRST..LAST, +6 dB at the top). The new table keeps steps
 * 0..ISO600_UNITY_LAST bit-exact and squares each gain above (twice the stock dB: +6 -> +12 dB).
 * Checks the stock table first (0 at step 0, the unity steps exactly 1.0, non-decreasing, top
 * +6.0 dB within 0.05) and the result (finite, non-decreasing, top +12.0 dB within 0.1). 0 = done;
 * -1 = refused, why says which check failed. */
#define ISO600_ROWS        256
#define ISO600_UNITY_FIRST 124
#define ISO600_UNITY_LAST  131
int    iso600_build(const float *stock, float *out, char *why, size_t n);
double iso600_db(float g);                       /* 20 log10 g; -200 for g <= 0 */

#endif
