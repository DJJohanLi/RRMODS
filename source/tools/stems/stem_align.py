#!/usr/bin/env python3
"""stem_align.py -- research tool (d29): compare OverCue stems with a decoded source.

Inputs are raw s16le stereo files:
  - the stem roles as written by pgz_check (vocal, drums, harmonics, full-mix) at --stem-rate
  - the source decoded at 44.1 kHz, e.g.
      ffmpeg -i SRC -f s16le -ac 2 -ar 44100 src_gapless.s16le
      ffmpeg -flags2 +skip_manual -i SRC -f s16le -ac 2 -ar 44100 src_raw.s16le   (MP3: keep encoder delay)

Prints: how well vocal + drums + harmonics add up to full-mix, then for each source file the
offset (source index - stem index, samples at 44.1 kHz, sub-sample), the gain source / full-mix
and the residual after alignment.

  python3 stem_align.py --stems DIR --stem-rate 96000 src_raw.s16le src_gapless.s16le
Needs numpy and scipy. Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
"""
import argparse, os
import numpy as np
from scipy.signal import resample_poly, fftconvolve


def load(path, f0, f1):
    a = np.memmap(path, dtype='<i2', mode='r').reshape(-1, 2)
    return np.asarray(a[f0:f1], dtype=np.float32) / 32768


def rms(x):
    return float(np.sqrt(np.mean(x ** 2)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--stems', required=True, help='folder with vocal/drums/harmonics/full-mix .s16le')
    ap.add_argument('--stem-rate', type=int, default=96000)
    ap.add_argument('--start', type=float, default=30.0, help='window start, seconds')
    ap.add_argument('--length', type=float, default=60.0, help='window length, seconds')
    ap.add_argument('--search', type=int, default=3000, help='max offset searched, samples at 44.1k')
    ap.add_argument('sources', nargs='*')
    a = ap.parse_args()
    R, t0, t1 = a.stem_rate, a.start, a.start + a.length
    roles = {r: load(os.path.join(a.stems, r + '.s16le'), int(t0 * R), int(t1 * R))
             for r in ('vocal', 'drums', 'harmonics', 'full-mix')}
    s3 = roles['vocal'] + roles['drums'] + roles['harmonics']
    fm = roles['full-mix']
    print('sum check %g-%g s: rms full-mix %.4f, sum of 3 %.4f, residual %.1f dB under full-mix'
          % (t0, t1, rms(fm), rms(s3), 20 * np.log10(rms(s3 - fm) / rms(fm))))
    if R != 44100:
        g = np.gcd(44100, R)
        fm = resample_poly(fm, 44100 // g, R // g, axis=0)
    m = fm[:, 0] + fm[:, 1]
    seg = m[44100 * 5: 44100 * 5 + int(44100 * min(30, a.length - 10))]
    S = a.search
    for src in a.sources:
        x = load(src, int(t0 * 44100) - S, int(t1 * 44100) + S)
        xm = x[:, 0] + x[:, 1]
        c = fftconvolve(xm, seg[::-1], mode='valid')
        k = int(np.argmax(c))
        lag = k - S - 44100 * 5
        y0, y1, y2 = c[k - 1], c[k], c[k + 1]
        frac = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2)
        seg_x = xm[k:k + len(seg)]
        gain = float(np.dot(seg_x, seg) / np.dot(seg, seg))
        res = seg_x / gain - seg
        print('%-28s offset src - stems %+.2f samples (%+.2f ms)  gain src/full-mix %.4f (1/%.4f)  residual %.1f dB'
              % (os.path.basename(src), lag + frac, (lag + frac) / 44.1, gain, 1 / gain,
                 20 * np.log10(rms(res) / rms(seg))))


if __name__ == '__main__':
    main()
