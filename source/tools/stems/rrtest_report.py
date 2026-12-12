#!/usr/bin/env python3
"""rrtest_report.py -- research tool (d29): measure one OverCue stems bank made from the RRTEST
test track against the decoded sources and the truth stems.

  python3 -I tools/stems/rrtest_report.py RUN SRC BANK_DIR OUT.json --dec DEC --src-dir SRC_DIR

BANK_DIR  the bank folder (its overcue-manifest.json is read).
DEC       folder with DEC/RUN_SRC/<role>.s16le, the roles expanded by pgz_check / wav_check.
SRC_DIR   T1.s16le (16/44.1 source, the truth timeline), optional T3_raw / T3_gapless /
          T5_raw / T5_gapless / T4_swr44 .s16le, and truth_{vocal,drums,bass,harmonics}.f32
          (f32le stereo 44.1 kHz). ffmpeg lines:
            ffmpeg -i T1_wav44.wav -f s16le -ac 2 T1.s16le
            ffmpeg -flags2 +skip_manual -i T3_lame320.mp3 -f s16le -ac 2 T3_raw.s16le   (keeps MP3 delay)
            ffmpeg -i T3_lame320.mp3 -f s16le -ac 2 T3_gapless.s16le
            ffmpeg -ignore_editlist 1 -i T5_aac256.m4a -f s16le -ac 2 T5_raw.s16le     (keeps AAC priming)
            ffmpeg -i T5_aac256.m4a -f s16le -ac 2 T5_gapless.s16le
            ffmpeg -i T4_wav48.wav -f s16le -ac 2 -ar 44100 T4_swr44.s16le
            ffmpeg -i RRTEST_stem_vocal_24-44.wav -f f32le -ac 2 truth_vocal.f32   (and the other three)
RUN, SRC  labels only (SRC picks the extra references: T3, T4, T5).

Prints and writes: D = stem index - reference index of the same event, at 44.1 kHz, sub-sample
(D > 0: the stems are later than that reference), gain, how the roles add up (as stored and
with loudness_gain undone), SI-SDR of each role against the truth (Harmonics also against
vocal + bass + harmonics), and leakage (role level where its truth part is silent, against the
role's whole-track level). Section times follow the RRTEST arrangement (128 BPM, 96 bars).
96 kHz banks are brought to 44.1 kHz with a zero-phase polyphase filter (resample_poly 147/320).
Needs numpy and scipy. Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
"""
import json
import numpy as np
from scipy.signal import resample_poly, fftconvolve

R44 = 44100
DEC = SRC = None

def s16(path):
    return np.fromfile(path, dtype='<i2').reshape(-1, 2).astype(np.float32) / 32768
def f32(path):
    return np.fromfile(path, dtype='<f4').reshape(-1, 2)
def rms(x):
    return float(np.sqrt(np.mean(np.asarray(x, np.float64) ** 2))) if len(x) else 0.0
def db(x):
    return 20 * np.log10(max(x, 1e-12))

def lag(stem, ref, a=50.0, L=20.0, S=4000):
    """D = stem index - ref index, sub-sample; also gain stem/ref and residual after alignment."""
    m = stem[:, 0] + stem[:, 1]; x = ref[:, 0] + ref[:, 1]
    i0, n = int(a * R44), int(L * R44)
    s = m[i0:i0 + n]
    seg = x[i0 - S:i0 + n + S]
    c = fftconvolve(seg, s[::-1], mode='valid')
    k = int(np.argmax(c))
    y0, y1, y2 = c[k - 1], c[k], c[k + 1]
    frac = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2)
    D = S - (k + frac)
    return D, float(c[k] / np.dot(x[i0 - S + k:i0 - S + k + n], x[i0 - S + k:i0 - S + k + n]))

def shift(x, D, n_out):
    """aligned[j] = x[j + D] (fractional, FFT), length n_out."""
    N = 1 << int(np.ceil(np.log2(max(len(x), n_out) + 8192)))
    X = np.fft.rfft(x, n=N, axis=0)
    f = np.fft.rfftfreq(N)
    X *= np.exp(2j * np.pi * f * D)[:, None]
    return np.fft.irfft(X, n=N, axis=0)[:n_out].astype(np.float32)

def si_sdr(e, t):
    e = e.astype(np.float64).ravel(); t = t.astype(np.float64).ravel()
    a = np.dot(e, t) / np.dot(t, t)
    p = a * t
    return 10 * np.log10(np.dot(p, p) / np.dot(e - p, e - p)), a

# sections (s) where each truth part is silent / active (README arrangement, 128 BPM: bar = 1.875 s)
B = 1.875
SILENT = {'vocal': [(8 * B, 40 * B), (48 * B, 96 * B)],
          'drums': [(40 * B + 0.5, 48 * B - 0.5)],
          'harmonics': [(0.5, 8 * B - 0.5)]}

def sect(x, spans):
    return np.concatenate([x[int(a * R44):int(b * R44)] for a, b in spans])

def main(run, src, bank_dir, out):
    m = json.load(open(bank_dir + '/overcue-manifest.json'))
    R = m['runtime']['sample_rate']
    res = {'run': run, 'src': src, 'bundle': m['bundle'], 'rate': R, 'frames': m['runtime']['frames'],
           'pad': m['runtime']['latency_pad_frames'], 'policy': m['runtime']['source_timing_policy'],
           'headroom': m['headroom'], 'loudness_gain': {k: v['loudness_gain'] for k, v in m['roles'].items()}}
    roles = {}
    for r in m['roles']:
        x = s16('%s/%s_%s/%s.s16le' % (DEC, run, src, r))
        if R != R44:
            x = resample_poly(x, 147, 320, axis=0).astype(np.float32)
        roles[r] = x
    fm = roles['full-mix']
    s3 = roles['vocal'] + roles['drums'] + roles['harmonics']
    res['sum3_resid_db'] = db(rms(s3 - fm)) - db(rms(fm))
    lg = res['loudness_gain']
    s3u = roles['vocal'] / lg['vocal'] + roles['drums'] / lg['drums'] + roles['harmonics'] / lg['harmonics']
    res['sum3_untrimmed_resid_db'] = db(rms(s3u - fm)) - db(rms(fm))
    res['sum3_level_db'] = db(rms(s3)) - db(rms(fm))
    res['role_rms_db'] = {r: round(db(rms(x)), 1) for r, x in roles.items()}
    for combo, parts in (('instrumental', ('drums', 'harmonics')), ('vocals-drums', ('vocal', 'drums')),
                         ('vocals-harmonics', ('vocal', 'harmonics'))):
        if combo in roles:
            s = sum(roles[p] for p in parts)
            res['combo_%s_resid_db' % combo] = db(rms(s - roles[combo])) - db(rms(roles[combo]))
            res['combo_%s_gain' % combo] = float(np.dot(s.ravel(), roles[combo].ravel()) / np.dot(s.ravel(), s.ravel()))
    # timing / level against references
    T1 = s16(SRC + '/T1.s16le')
    refs = {'T1': T1}
    extra = {'T3': ['T3_raw', 'T3_gapless'], 'T5': ['T5_raw', 'T5_gapless'], 'T4': ['T4_swr44']}.get(src, [])
    for e in extra:
        refs[e] = s16('%s/%s.s16le' % (SRC, e))
    res['lag'] = {}
    for name, ref in refs.items():
        D, g = lag(fm, ref)
        res['lag'][name] = {'D': round(D, 2), 'gain': round(g, 5)}
    # align to the truth timeline (T1) and measure separation
    D1 = res['lag']['T1']['D']
    n = len(T1)
    tr = {k: f32('%s/truth_%s.f32' % (SRC, k)) for k in ('vocal', 'drums', 'bass', 'harmonics')}
    truth = {'vocal': tr['vocal'], 'drums': tr['drums'], 'harmonics': tr['bass'] + tr['harmonics'],
             'harm+vox': tr['vocal'] + tr['bass'] + tr['harmonics']}
    al = {r: shift(roles[r], D1, n) for r in ('vocal', 'drums', 'harmonics', 'full-mix')}
    lo, hi = int(1 * R44), int(179 * R44)
    fmr = al['full-mix'][lo:hi]; t1r = T1[lo:hi]
    res['fullmix_vs_T1'] = {'si_sdr': round(si_sdr(fmr, t1r)[0], 2), 'gain': round(si_sdr(fmr, t1r)[1], 5)}
    res['sep'] = {}
    al['harm+vox'] = al['harmonics']
    SILENT['harm+vox'] = [(88 * B + 0.5, 96 * B - 0.5)]
    for r in ('vocal', 'drums', 'harmonics', 'harm+vox'):
        e, t = al[r][lo:hi], truth[r][lo:hi]
        sdr, a = si_sdr(e, t)
        es = sect(al[r], SILENT[r]); ea = al[r][lo:hi]
        res['sep'][r] = {'si_sdr': round(sdr, 2), 'gain': round(a, 4),
                         'leak_db': round(db(rms(es)) - db(rms(ea)), 1)}
    json.dump(res, open(out, "w"), indent=1, default=float)
    print(json.dumps(res, default=float))

if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('run'); ap.add_argument('src'); ap.add_argument('bank'); ap.add_argument('out')
    ap.add_argument('--dec', required=True); ap.add_argument('--src-dir', required=True)
    a = ap.parse_args()
    DEC, SRC = a.dec, a.src_dir
    main(a.run, a.src, a.bank, a.out)
