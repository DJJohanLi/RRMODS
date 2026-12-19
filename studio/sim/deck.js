/* A deck of the simulated XDJ-RR: transport, cue, jog, tempo, sync and loops,
 * following the XDJ-RR Operating Instructions (pages 11-16); pads are in
 * pads.js. Silent: it moves a play position over synthetic analysis
 * (tracks.js), no audio. Slip, reverse and the vinyl brake are states RRMODS
 * sets on the player's engine (slip.c); applyEngine() brings them here.
 * Serializable plain data; every change goes through the functions below.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { analyse, beatAt, beatMs } from "./tracks.js";

/* TEMPO RANGE, in the order each press goes through (manual p.12). 100 = WIDE. */
const TEMPO_RANGES = Object.freeze([100, 16, 10, 6]);
/* PlayerInnards' pad mode numbers (stemctl.c, jump.c). */
const PAD_MODE_NUMBER = Object.freeze({ "hot-cue": 0, "beat-loop": 2, "slip-loop": 3, "beat-jump": 4 });

/* Manual p.13: one frame step is 0.5 frame (6.7 ms); a turn of the jog is 1.8 s. */
const FRAME_MS = 1000 / 150;
/* ESTIMATES, not measured on a unit: how far a jog pulse bends the tempo, how
 * fast a bend fades, and the speed of SEARCH. */
const JOG_BEND = 0.004;
const BEND_HALF_LIFE_MS = 80;
const SEARCH_SPEED = 8;
const REVERSE_BEATS = 8;         /* the player ends a slip reverse by itself (slip.c) */
const AT_CUE_MS = 20;            /* this close to the cue point counts as "at the cue" */
const LOOP_LIMITS = Object.freeze({ min: 1 / 64, max: 512 });   /* ESTIMATE: halving and doubling stop here, in beats */

const clamp = (value, low, high) => Math.min(high, Math.max(low, value));

export function createDeck() {
  return {
    track: null, analysis: null,
    positionMs: 0, playing: false, spin: 0,      /* spin: 0 stopped .. 1 at speed (the vinyl brake) */
    cueMs: 0, cuePreview: false, memoryCues: [], cueMarks: [],
    tempo: 0, range: TEMPO_RANGES.indexOf(10), masterTempo: true, sync: false, bend: 0,
    vinyl: true, touching: false, last: "", scan: 0, quantize: true, elapsed: false,
    loop: null, slipMs: null,                     /* slipMs: where the track would be, while slipping */
    slip: false, reverse: false, reversedMs: 0, brake: { ms: 0, onStop: true, onStart: true },
    padMode: "hot-cue", pages: { "hot-cue": 1, "beat-loop": 1, "slip-loop": 1, "beat-jump": 1 }, modJumpPage: 0,
    hotCues: Array(8).fill(null),
  };
}

export function loadTrack(deck, track, { playing = false, positionMs } = {}) {
  deck.track = track || null;
  deck.analysis = analyse(track);
  deck.memoryCues = deck.analysis ? [...deck.analysis.cues] : [];
  deck.cueMs = deck.memoryCues[0] ?? 0;
  deck.positionMs = positionMs ?? deck.cueMs;
  deck.playing = Boolean(track && playing);
  deck.spin = deck.playing ? 1 : 0;
  Object.assign(deck, { cuePreview: false, loop: null, slipMs: null, reversedMs: 0, touching: false, bend: 0, scan: 0, hotCues: Array(8).fill(null) });
  return deck;
}

const lengthMs = (deck) => (deck.track ? deck.track.seconds * 1000 : 0);

/** Pitch in % from the slider, or from the master while SYNC is on. */
export function pitchPercent(deck, master) {
  if (deck.sync && master && master !== deck && master.track && deck.track) {
    return (bpm(master) / deck.track.bpm - 1) * 100;
  }
  return deck.tempo * TEMPO_RANGES[deck.range];
}

export function bpm(deck, master) {
  return deck.track ? deck.track.bpm * (1 + pitchPercent(deck, master) / 100) : 0;
}

export function quantized(deck, ms) {
  if (!deck.quantize || !deck.analysis) return ms;
  return beatMs(deck.analysis, Math.round(beatAt(deck.analysis, ms)));
}

export function seek(deck, ms) { deck.positionMs = clamp(ms, 0, lengthMs(deck)); }

/* ------------------------------ what RRMODS set ------------------------------ */
/** Take over slip, reverse and the brake from the C side (menu-host.js deckState). */
export function applyEngine(deck, state, brakeMs) {
  if (deck.slip && !state.slip) endSlip(deck);
  deck.slip = Boolean(state.slip);
  if (!deck.reverse && state.reverse) { deck.reversedMs = 0; if (deck.slip) startSlip(deck); }
  if (deck.reverse && !state.reverse && deck.slip) endSlip(deck);
  deck.reverse = Boolean(state.reverse);
  deck.brake = { ms: brakeMs, onStop: Boolean(state.brakeOnTouch), onStart: Boolean(state.brakeOnRelease) };
  deck.modJumpPage = state.jumpPage;
}

export function startSlip(deck) { deck.slipMs ??= deck.positionMs; }
export function endSlip(deck) {
  if (deck.slipMs == null) return;
  seek(deck, deck.slipMs);
  deck.slipMs = null;
}

/** The deck as RRMODS' C code sees it on the player. */
export function deckForC(deck, master) {
  return {
    playing: deck.playing, ms: deck.positionMs, totalMs: lengthMs(deck), bpm: bpm(deck, master), loop: deck.loop?.active,
    padMode: PAD_MODE_NUMBER[deck.padMode], jumpPage: deck.pages["beat-jump"] - 1, loopPage: deck.pages["beat-loop"] - 1, slipping: deck.slipMs != null,
    trackBpm: deck.track?.bpm ?? 0, firstBeatMs: deck.analysis?.firstBeatMs ?? 0, cueMs: deck.track ? deck.cueMs : -1,
  };
}

/* ---------------------------------- time ---------------------------------- */
/**
 * Advance `ms` of virtual time. master is the deck that SYNC follows. Returns
 * "reverse-ended" when a slip reverse reached its 8 beats, else "".
 */
export function stepDeck(deck, ms, master) {
  if (!deck.track) return "";
  const held = deck.touching && deck.vinyl;
  const target = deck.playing && !held ? 1 : 0;
  const ramp = deck.vinyl && (target ? deck.brake.onStart : deck.brake.onStop) ? deck.brake.ms : 0;
  deck.spin = held || !ramp ? target : deck.spin < target ? Math.min(target, deck.spin + ms / ramp) : Math.max(target, deck.spin - ms / ramp);
  const speed = 1 + pitchPercent(deck, master) / 100;
  if (deck.slipMs != null && deck.playing) deck.slipMs = Math.min(lengthMs(deck), deck.slipMs + ms * speed);
  const moved = ms * (speed + deck.bend) * deck.spin * (deck.reverse ? -1 : 1);
  deck.bend *= 0.5 ** (ms / BEND_HALF_LIFE_MS);
  if (Math.abs(deck.bend) < 1e-4) deck.bend = 0;
  deck.positionMs += moved;
  wrapLoop(deck);
  if (deck.scan) deck.positionMs += deck.scan * ms;
  deck.positionMs = clamp(deck.positionMs, 0, lengthMs(deck));
  if (deck.positionMs >= lengthMs(deck)) { deck.playing = false; deck.spin = 0; }
  if (!deck.reverse || !deck.slip || !deck.analysis) return "";
  deck.reversedMs += ms * speed;
  return deck.reversedMs >= REVERSE_BEATS * deck.analysis.beatMs ? "reverse-ended" : "";
}

function wrapLoop(deck) {
  const { loop } = deck;
  if (!loop?.active) return;
  const length = loop.outMs - loop.inMs;
  if (deck.positionMs >= loop.outMs && !deck.reverse) deck.positionMs = loop.inMs + ((deck.positionMs - loop.inMs) % length);
  if (deck.positionMs < loop.inMs && deck.reverse) deck.positionMs += length;
}

/* ------------------------------ transport ------------------------------- */
export function play(deck) {
  if (!deck.track) return;
  if (deck.cuePreview) { deck.cuePreview = false; return; }   /* PLAY during a cue preview keeps playing */
  deck.playing = !deck.playing;
}

function stopAt(deck, ms) {
  Object.assign(deck, { playing: false, spin: 0, slipMs: null });
  seek(deck, ms);
}

/** CUE pressed (manual p.13): back to the cue while playing; set or preview it while paused. */
export function cueDown(deck) {
  if (!deck.track) return;
  if (deck.playing) { stopAt(deck, deck.cueMs); return; }
  if (Math.abs(deck.positionMs - deck.cueMs) > AT_CUE_MS) { deck.cueMs = quantized(deck, deck.positionMs); seek(deck, deck.cueMs); return; }
  deck.cuePreview = true;
  deck.playing = true;
}

export function cueUp(deck) {
  if (!deck.cuePreview) return;
  deck.cuePreview = false;
  stopAt(deck, deck.cueMs);
}

/** SEARCH held: direction -1 back, 1 forward, 0 released. Scans while held, playing or not. */
export function search(deck, direction) { deck.scan = direction * SEARCH_SPEED; }

/** TRACK SEARCH back: to the start of the track. True when it was there already, so the previous track is next (p.12). */
export function toStart(deck) {
  const there = deck.positionMs <= (deck.memoryCues[0] ?? 0) + AT_CUE_MS;
  seek(deck, 0);
  if (!deck.playing) deck.cueMs = deck.positionMs;
  return there;
}

/* -------------------------------- stored cues ------------------------------ */
/** MEMORY (p.14): keep the cue point. */
export function storeCue(deck) {
  if (!deck.track || deck.memoryCues.includes(deck.cueMs)) return false;
  deck.memoryCues = [...deck.memoryCues, deck.cueMs].sort((a, b) => a - b);
  return true;
}

/** DELETE (p.14): forget the stored cue that was called. */
export function deleteCue(deck) {
  if (!deck.memoryCues.includes(deck.cueMs)) return false;
  deck.memoryCues = deck.memoryCues.filter((ms) => ms !== deck.cueMs);
  return true;
}

/** CUE/LOOP CALL (p.14): in a loop, halve (-1) or double (1) it; else go to the stored cue before or after, and pause. */
export function callOrResize(deck, direction) {
  const { loop, analysis } = deck;
  if (!analysis) return "";
  if (loop?.active) {
    const beats = loop.beats * 2 ** direction;
    if (beats < LOOP_LIMITS.min || beats > LOOP_LIMITS.max) return "";
    Object.assign(loop, { outMs: loop.inMs + beats * analysis.beatMs, beats });
    return `LOOP ${beatText(beats)} BEAT`;
  }
  const list = direction > 0 ? deck.memoryCues.filter((ms) => ms > deck.positionMs + AT_CUE_MS) : deck.memoryCues.filter((ms) => ms < deck.positionMs - AT_CUE_MS).reverse();
  if (!list.length) return "";
  deck.cueMs = list[0];
  stopAt(deck, deck.cueMs);
  return "CUE CALL";
}

/* ---------------------------------- jog --------------------------------- */
export function jog(deck, pulses) {
  if (!deck.track || !pulses) return;
  if (deck.playing && !(deck.vinyl && deck.touching)) deck.bend = clamp(deck.bend + pulses * JOG_BEND, -0.5, 0.5);
  else seek(deck, deck.positionMs + pulses * FRAME_MS);   /* frame search, or scratch while touched */
}

/** Touching the platter in VINYL mode holds the record; letting go resumes (manual p.13). */
export function jogTouch(deck, down) {
  if (down && deck.vinyl && deck.slip && deck.playing) startSlip(deck);
  if (!down && deck.touching && deck.slip && !deck.loop?.active) endSlip(deck);
  deck.touching = Boolean(down);
}

/** VINYL: a hand on the platter does not stop the track once it is off. */
export function toggleVinyl(deck) { deck.vinyl = !deck.vinyl; }

/* --------------------------------- tempo -------------------------------- */
export function setTempo(deck, value) { deck.tempo = clamp(Number(value) || 0, -1, 1); }
export function nextRange(deck) { deck.range = (deck.range + 1) % TEMPO_RANGES.length; }
export function toggleMasterTempo(deck) { deck.masterTempo = !deck.masterTempo; }

/** SYNC on: match the master's BPM and snap to its beat phase (manual p.16). */
export function toggleSync(deck, master) {
  deck.sync = !deck.sync;
  if (!deck.sync || !master || master === deck || !master.analysis || !deck.analysis) return;
  const theirs = beatAt(master.analysis, master.positionMs);
  const mine = beatAt(deck.analysis, deck.positionMs);
  let shift = (theirs - Math.floor(theirs)) - (mine - Math.floor(mine));
  if (shift > 0.5) shift -= 1;
  if (shift < -0.5) shift += 1;
  seek(deck, beatMs(deck.analysis, mine + shift));
}

/* --------------------------------- loops -------------------------------- */
/** LOOP IN (p.13): also a Real Time Cue, so it moves the cue point. */
export function loopIn(deck) {
  if (!deck.track || deck.loop?.active) return;
  deck.cueMs = quantized(deck, deck.positionMs);
  deck.loop = { inMs: deck.cueMs, outMs: null, active: false, beats: null };
}

/** LOOP IN held over 1 s (p.13): a 4-beat loop from the loop-in point. */
export function fourBeatLoop(deck) {
  if (deck.loop && deck.loop.outMs == null) startLoop(deck, 4, deck.loop.inMs);
}

export function loopOut(deck) {
  if (!deck.loop || deck.loop.outMs != null) return;
  const out = quantized(deck, deck.positionMs);
  if (out <= deck.loop.inMs + 10) return;
  if (deck.slip) startSlip(deck);
  Object.assign(deck.loop, { outMs: out, active: true, beats: (out - deck.loop.inMs) / deck.analysis.beatMs });
}

export function reloopExit(deck) {
  if (!deck.loop?.outMs) return;
  if (deck.loop.active) { deck.loop.active = false; if (deck.slip) endSlip(deck); return; }
  deck.loop.active = true;
  if (deck.slip) startSlip(deck);
  seek(deck, deck.loop.inMs);
}

export function startLoop(deck, beats, from) {
  const a = deck.analysis;
  if (!a) return;
  const start = from ?? (deck.quantize ? beatMs(a, Math.floor(beatAt(a, deck.positionMs))) : deck.positionMs);
  if (deck.slip) startSlip(deck);
  deck.loop = { inMs: start, outMs: start + beats * a.beatMs, active: true, beats };
  wrapLoop(deck);
}

/** Move by beats; a running loop moves along (p.16). False when it would leave the track. */
export function jumpBeats(deck, beats) {
  if (!deck.analysis) return false;
  const by = beats * deck.analysis.beatMs;
  if (deck.positionMs + by < 0 || deck.positionMs + by > lengthMs(deck)) return false;
  if (deck.loop?.active) { deck.loop.inMs += by; deck.loop.outMs += by; }
  seek(deck, deck.positionMs + by);
  return true;
}

const FRACTIONS = { 0.015625: "1/64", 0.03125: "1/32", 0.0625: "1/16", 0.125: "1/8", 0.25: "1/4", 0.3333: "1/3", 0.5: "1/2", 0.75: "3/4" };
/** Beats as the player writes them: 1/16, 3/4, 8. */
export function beatText(beats) { return FRACTIONS[Number(beats.toFixed(4))] ?? FRACTIONS[beats] ?? String(Math.round(beats * 10) / 10); }

/* --------------------------------- view --------------------------------- */
/** What the screen and the panel show for this deck. */
export function deckView(deck, master) {
  const a = deck.analysis;
  const length = lengthMs(deck);
  const nextCue = a ? [...deck.memoryCues, ...deck.hotCues.filter((ms) => ms != null)].filter((ms) => ms > deck.positionMs + 1).sort((x, y) => x - y)[0] : null;
  return {
    loaded: Boolean(deck.track), source: deck.track?.source ?? null,
    title: deck.track?.title || "",
    bpm: bpm(deck, master), pitch: pitchPercent(deck, master), range: TEMPO_RANGES[deck.range],
    remainMs: Math.max(0, length - deck.positionMs), elapsedMs: deck.positionMs, lengthMs: length,
    barsToCue: nextCue != null && a ? (nextCue - deck.positionMs) / a.beatMs / 4 : null,
    playing: deck.playing, sync: deck.sync, masterTempo: deck.masterTempo, quantize: deck.quantize, elapsed: deck.elapsed,
    loop: deck.loop ? { ...deck.loop } : null, hotCues: [...deck.hotCues], cueMs: deck.cueMs, memoryCues: [...deck.memoryCues],
    padMode: deck.padMode, padPage: deck.pages[deck.padMode], jumpPage: deck.modJumpPage || deck.pages["beat-jump"],
    vinyl: deck.vinyl, touching: deck.touching, slip: deck.slip, reverse: deck.reverse, brakeMs: deck.brake.ms, last: deck.last || "",
  };
}
