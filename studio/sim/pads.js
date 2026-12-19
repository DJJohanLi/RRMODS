/* The four performance pads and their mode buttons on the simulated XDJ-RR
 * (Operating Instructions p.14-16). Each mode has two pages; pressing the
 * mode's button again changes page. Beat Jump pages 3 and 4 and the stems pads
 * are RRMODS (jump.c, stemctl.c): their presses never get here.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { seek, startLoop, endSlip, startSlip, jumpBeats, beatText, quantized } from "./deck.js";

const JUMP_BEATS = Object.freeze([[-1, 1, -2, 2], [-4, 4, -8, 8]]);
const LOOP_BEATS = Object.freeze([[2, 4, 8, 16], [1 / 8, 1 / 4, 1 / 2, 1]]);
const SLIP_LOOP_BEATS = Object.freeze([[1 / 16, 1 / 8, 1 / 4, 1 / 2], [1, 2, 1 / 3, 3 / 4]]);
const SLIP_LOOP_LIMIT_MS = 8000;      /* a longer slip loop does not start (p.15) */
export const HOT_CUE_NAMES = "ABCDEFGH";

/** A pad mode button: its mode, or the mode's other page when it is on already. Each mode keeps its page. */
export function setPadMode(deck, mode) {
  if (deck.padMode === mode) deck.pages[mode] = 3 - deck.pages[mode];
  deck.padMode = mode;
}

/**
 * A pad went down or up. Returns what happened, for Studio's status line and
 * lessons, or "" when nothing did.
 */
export function pad(deck, index, down, { shift = false } = {}) {
  if (!deck.track) return "";
  const page = deck.pages[deck.padMode] - 1;
  switch (deck.padMode) {
  case "hot-cue": return down ? hotCue(deck, page * 4 + index, shift) : "";
  case "beat-loop": return down ? beatLoop(deck, LOOP_BEATS[page][index]) : "";
  case "slip-loop": return down ? slipLoop(deck, SLIP_LOOP_BEATS[page][index]) : slipLoopUp(deck);
  default: {
    if (!down) return "";
    const beats = JUMP_BEATS[page][index];
    return jumpBeats(deck, beats) ? `JUMP ${beats > 0 ? "+" : ""}${beats}` : "";
  }
  }
}

/* A set hot cue is called, never set again; SHIFT + pad deletes it. */
function hotCue(deck, index, shift) {
  const name = `HOT CUE ${HOT_CUE_NAMES[index]}`;
  if (shift) {
    if (deck.hotCues[index] == null) return "";
    deck.hotCues[index] = null;
    return `${name} deleted`;
  }
  if (deck.hotCues[index] == null) { deck.hotCues[index] = quantized(deck, deck.positionMs); return `${name} set`; }
  if (deck.slip && deck.playing) startSlip(deck);
  seek(deck, deck.hotCues[index]);
  deck.playing = true;
  return name;
}

function beatLoop(deck, beats) {
  if (deck.loop?.active && deck.loop.beats === beats) {
    deck.loop.active = false;
    if (deck.slip) endSlip(deck);
    return "LOOP EXIT";
  }
  startLoop(deck, beats);
  return `LOOP ${beatText(beats)} BEAT`;
}

function slipLoop(deck, beats) {
  if (!deck.analysis || beats * deck.analysis.beatMs > SLIP_LOOP_LIMIT_MS) return "";
  startSlip(deck);
  startLoop(deck, beats);
  deck.loop.slip = true;
  return `SLIP LOOP ${beatText(beats)}`;
}
function slipLoopUp(deck) {
  if (!deck.loop?.slip) return "";
  deck.loop = null;
  endSlip(deck);
  return "";
}

/** The pads' lights: "on", "blink" or "" (p.14-15). */
export function padLights(deck) {
  const page = deck.pages[deck.padMode] - 1;
  return [0, 1, 2, 3].map((index) => {
    if (!deck.track) return "";
    if (deck.padMode === "hot-cue") return deck.hotCues[page * 4 + index] != null ? "on" : "";
    const beats = deck.padMode === "beat-loop" ? LOOP_BEATS : deck.padMode === "slip-loop" ? SLIP_LOOP_BEATS : null;
    return beats && deck.loop?.active && deck.loop.beats === beats[page][index] ? "blink" : "";
  });
}
