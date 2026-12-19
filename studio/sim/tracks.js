/* Synthetic analysis for Studio's sample tracks: a beat grid, memory cues and
 * a 3-band waveform in rekordbox's PWV7 shape (three bytes, low/mid/high, per
 * 1/150 s). Generated from each track's BPM and a seed: no audio, no real music.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */

/* Waveform entries per second, as PWV7 and the player use (wave.c). */
export const ENTRIES_PER_SECOND = 150;

function random(seed) {
  let state = seed >>> 0 || 1;
  return () => {
    state ^= state << 13; state >>>= 0;
    state ^= state >>> 17;
    state ^= state << 5; state >>>= 0;
    return state / 0x100000000;
  };
}

/* Song form in bars: intro, build, drop, breakdown, drop, outro. */
function section(bar, bars) {
  if (bar < 16) return { kick: 1, bass: 0.35, mid: 0.35, hats: 0.6 };
  if (bar < 32) return { kick: 1, bass: 0.8, mid: 0.6, hats: 0.8 };
  if (bar < 64) return { kick: 1, bass: 1, mid: 0.9, hats: 1 };
  if (bar < 80) return { kick: 0, bass: 0.25, mid: 0.85, hats: 0.35 };
  if (bar < bars - 16) return { kick: 1, bass: 1, mid: 1, hats: 1 };
  return { kick: 1, bass: 0.4, mid: 0.3, hats: 0.5 };
}

/**
 * The analysis of one sample track. Cached per track id.
 *   bands: Uint8Array(count * 3), normalization: the largest low+mid+high,
 *   firstBeatMs, beatMs, cues (memory cue ms, as a rekordbox export stores).
 */
const cache = new Map();
export function analyse(track) {
  if (!track) return null;
  if (cache.has(track.id)) return cache.get(track.id);
  const count = Math.floor(track.seconds * ENTRIES_PER_SECOND);
  const bands = new Uint8Array(count * 3);
  const beatMs = 60000 / track.bpm;
  const firstBeatMs = 40 + (track.id % 7) * 9;
  const bars = Math.floor((track.seconds * 1000 - firstBeatMs) / (beatMs * 4));
  const next = random(track.id * 2654435761);
  let normalization = 1;
  for (let index = 0; index < count; index += 1) {
    const ms = index * 1000 / ENTRIES_PER_SECOND;
    const beats = (ms - firstBeatMs) / beatMs;
    if (beats < 0) continue;
    const beat = Math.floor(beats);
    const phase = beats - beat;
    const form = section(Math.floor(beat / 4), bars);
    const kick = form.kick * Math.exp(-phase * 4.5);
    const snare = beat % 2 === 1 ? Math.exp(-phase * 14) : 0;
    const hat = Math.exp(-Math.abs(phase - 0.5) * 30);
    const grain = 0.75 + next() * 0.5;
    const low = Math.min(255, (150 * kick + 22 * form.bass * (0.6 + 0.4 * Math.sin(beats * Math.PI))) * grain);
    const mid = Math.min(255, (20 * form.mid + 55 * snare * form.mid) * grain);
    const high = Math.min(255, (6 + 26 * hat * form.hats + 10 * snare) * grain);
    bands.set([low, mid, high], index * 3);
    normalization = Math.max(normalization, Math.round(low) + Math.round(mid) + Math.round(high));
  }
  const bar = beatMs * 4;
  const cues = [0, 16, 32, 64, 80].map((at) => Math.round(firstBeatMs + at * bar)).filter((ms) => ms < track.seconds * 1000);
  const analysis = Object.freeze({ count, bands, normalization, firstBeatMs, beatMs, cues: Object.freeze(cues) });
  cache.set(track.id, analysis);
  return analysis;
}

/** Beat number (0-based, may be fractional) at a position in ms. */
export function beatAt(analysis, ms) {
  return (ms - analysis.firstBeatMs) / analysis.beatMs;
}

/** Position in ms of a beat number. */
export function beatMs(analysis, beat) {
  return analysis.firstBeatMs + beat * analysis.beatMs;
}
