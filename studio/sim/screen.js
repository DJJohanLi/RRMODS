/* The XDJ-RR play screen, 800 x 480, drawn by Studio.
 *
 * Layout from the XDJ-RR Operating Instructions (p.17, "Normal playback
 * screen") and the firmware geometry RRMODS works with:
 *   - waveform window 536 x 268 at (132, 18): lanes centred on rows 65 and 201
 *     of the window, 52 rows each way (wave.c), playhead a 2 px line at column
 *     268, or 144 with Playhead LEFT (screen.c);
 *   - Beat FX panel 672..800 x 0..260 (menu.c, readout notes:
 *     Obj_WS_BROWSER_Normal_WIN_PLAY_MODE);
 *   - deck panels below y 312, each 400 wide, with a 300 x 34 overview
 *     (wave.c OV_W x OV_H);
 *   - the RRMODS overlay plane (fb1) on top at its own position and alpha.
 * The waveform pixels come from the C painter (wave.js); this file draws the
 * stock furniture around them. Original drawing: no Pioneer graphics, icons
 * or fonts. Offsets inside a panel are relative to that panel.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { toImageData, OVERVIEW_SIZE } from "./wave.js";
import { ENTRIES_PER_SECOND } from "./tracks.js";
import { HOT_CUE_NAMES } from "./pads.js";
import { beatText } from "./deck.js";
import { SAMPLE_LIBRARY } from "./library.js";

export const WIDTH = 800;
export const HEIGHT = 480;
export const WAVE = Object.freeze({ x: 132, y: 18, w: 536, h: 268 });
/* Lane centres and half height inside WAVE (wave.c CENTER, EXTENT; tests check them against screen_host.c). */
export const LANES = Object.freeze({ centres: [65, 201], extent: 52 });
const FX_PANEL = Object.freeze({ x: 672, y: 0, w: 128, h: 260 });
const PANELS_Y = 312;
const OVERVIEW = Object.freeze({ dx: 12, y: 424, ...OVERVIEW_SIZE });
const PLAYHEAD = Object.freeze({ centre: 268, left: 144 });

/* Upper deck strips (behind the lanes) and lower deck panels. */
const STRIP = Object.freeze({ y: [14, 160], w: 690, h: 146, tabW: 116, tabH: 30 });
const PANEL = Object.freeze({ w: 400, titleH: 30 });
/* The address bar flashes near the end of a track (manual p.18): slowly under 30 s, faster under 15 s. The speeds are ESTIMATES. */
const END_FLASH = Object.freeze([[15000, 250], [30000, 500]]);
/* The track's place in the sample library: Studio has no stock track list. */
const trackNumber = (deck) => SAMPLE_LIBRARY.tracks.filter((track) => track.source === deck.source).findIndex((track) => track.title === deck.title) + 1;
/* Marks on the lane edges and over cues. */
const TICK = Object.freeze({ w: 2, h: 6 });
const CUE_MARK = Object.freeze({ half: 5, top: 12, bottom: 5 });

const C = {
  frame: "#5b6066", frameActive: "#9aa3ad", label: "#c9ccd1", dim: "#8a9099", text: "#ffffff", ink: "#111",
  orange: "#ff9b21", red: "#ff3b30", green: "#2ecc71", blue: "#4aa3ff",
  title: "#203a86", tab: "#2c3d5c", tabIdle: "#1b2333", fxHead: "#e9ecf0", track: "#3a3f45",
  grid: "#ffffff", bar: "#ff3b30", playhead: "#ffffff", slip: "#ffe14d",
  loop: "rgba(255, 140, 20, 0.45)", loopIdle: "rgba(140, 140, 140, 0.25)", played: "rgba(0, 0, 0, 0.45)",
};
const FONT = '"Arial Narrow", "Roboto Condensed", "Helvetica Neue", Arial, sans-serif';
const font = (size, weight = 400) => `${weight} ${size}px ${FONT}`;

function box(ctx, x, y, w, h, color = C.frame, radius = 5) {
  ctx.strokeStyle = color;
  ctx.lineWidth = 1.5;
  ctx.beginPath();
  ctx.roundRect(x + 0.5, y + 0.5, w - 1, h - 1, radius);
  ctx.stroke();
}

function text(ctx, value, x, y, size, color = C.text, align = "left", weight = 400) {
  ctx.font = font(size, weight);
  ctx.fillStyle = color;
  ctx.textAlign = align;
  ctx.textBaseline = "alphabetic";
  ctx.fillText(value, x, y);
}

function clock(ms) {
  const total = Math.max(0, ms);
  const minutes = Math.floor(total / 60000);
  const seconds = Math.floor(total / 1000) % 60;
  return { main: `${String(minutes).padStart(2, "0")}:${String(seconds).padStart(2, "0")}`, ms: String(Math.floor(total % 1000)).padStart(3, "0") };
}

/* ---------------------------- upper deck strips --------------------------- */
function deckStrip(ctx, index, deck, state) {
  const y = STRIP.y[index];
  const active = state.activeDeck === index;
  box(ctx, 0, y, STRIP.w, STRIP.h, active ? C.frameActive : C.frame, 6);
  ctx.fillStyle = active ? C.tab : C.tabIdle;
  ctx.beginPath();
  ctx.roundRect(1, y + 1, STRIP.tabW, STRIP.tabH, [6, 0, 14, 0]);
  ctx.fill();
  text(ctx, `DECK ${index + 1}`, 12, y + 24, 21, C.text, "left", 600);
  if (deck.source) text(ctx, `USB ${deck.source - 1}`, 34, y + 60, 19, C.label);      /* the library's 2 = USB1, 3 = USB2 */
  ctx.strokeStyle = C.label;
  ctx.strokeRect(12.5, y + 46.5, 14, 14);
  if (!deck.loaded) return;
  text(ctx, deck.key, 34, y + 92, 21, C.text);
  ctx.fillStyle = C.label;
  ctx.fillRect(12, y + 78, 15, 15);
  const bars = deck.barsToCue;
  /* Beat count down (manual p.17, item 8): orange to the next stored cue, "--.-" in white when there is none. */
  const colour = bars == null ? C.text : C.orange;
  text(ctx, bars == null ? "--.-" : `${Math.floor(bars)}.${Math.floor((bars % 1) * 4) + 1}`, 12, y + 128, 21, colour, "left", 600);
  text(ctx, "Bars", 64, y + 128, 13, colour);
}

/* Beat ticks along the lane edges, red on the first beat of a bar, cue and loop marks. */
function laneMarks(ctx, index, deck, analysis, state) {
  if (!analysis) return;
  const centre = WAVE.y + LANES.centres[index];
  const top = centre - LANES.extent;
  const bottom = centre + LANES.extent;
  const head = state.playheadLeft ? PLAYHEAD.left : PLAYHEAD.centre;
  const msPerColumn = state.zoom * 1000 / ENTRIES_PER_SECOND;
  const left = deck.elapsedMs - head * msPerColumn;
  const right = WAVE.x + WAVE.w;
  const column = (ms) => WAVE.x + (ms - left) / msPerColumn;
  if (deck.loop?.outMs != null) {
    const x0 = column(deck.loop.inMs);
    const x1 = column(deck.loop.outMs);
    ctx.fillStyle = deck.loop.active ? C.loop : C.loopIdle;
    ctx.fillRect(Math.max(WAVE.x, x0), top, Math.min(right, x1) - Math.max(WAVE.x, x0), bottom - top);
  }
  const firstBeat = Math.ceil((left - analysis.firstBeatMs) / analysis.beatMs);
  for (let beat = Math.max(0, firstBeat); ; beat += 1) {
    const x = Math.round(column(analysis.firstBeatMs + beat * analysis.beatMs));
    if (x >= right) break;
    if (x < WAVE.x) continue;
    ctx.fillStyle = beat % 4 === 0 ? C.bar : C.grid;
    ctx.fillRect(x, top - TICK.h, TICK.w, TICK.h);
    ctx.fillRect(x, bottom, TICK.w, TICK.h);
  }
  const cue = (ms, color, label) => {
    const x = column(ms);
    if (x < WAVE.x || x > right) return;
    ctx.fillStyle = color;
    ctx.beginPath();
    ctx.moveTo(x - CUE_MARK.half, top - CUE_MARK.top); ctx.lineTo(x + CUE_MARK.half, top - CUE_MARK.top); ctx.lineTo(x, top - CUE_MARK.bottom);
    ctx.fill();
    if (label) text(ctx, label, x, top - 14, 11, color, "center", 700);
  };
  cue(deck.cueMs, C.orange);
  for (const ms of deck.memoryCues) cue(ms, C.red);
  deck.hotCues.forEach((ms, n) => { if (ms != null) cue(ms, C.green, HOT_CUE_NAMES[n]); });
}

/* ------------------------------- Beat FX -------------------------------- */
function fxPanel(ctx, fx, knobMode) {
  const x = FX_PANEL.x + 18;
  const w = FX_PANEL.w - 20;
  const mid = x + w / 2;
  box(ctx, x, 14, w, 62);
  ctx.fillStyle = C.fxHead;
  ctx.fillRect(x + 1, 15, w - 2, 26);
  text(ctx, "BEAT FX", mid, 34, 16, C.ink, "center", 600);
  text(ctx, fx.name.toUpperCase(), mid, 66, 19, C.blue, "center", 600);      /* RRMODS' choice, or the switch's */
  box(ctx, x, 82, w, 46);
  text(ctx, "CH SELECT", mid, 99, 12, C.dim, "center");
  text(ctx, fx.channel, mid, 121, 19, C.blue, "center", 600);
  box(ctx, x, 134, w, 66);
  text(ctx, "PARAMETER", mid, 150, 12, C.dim, "center");
  text(ctx, "QUANTIZE", mid, 167, 12, fx.quantize ? C.red : C.dim, "center", 600);
  text(ctx, fx.bpm ? fx.bpm.toFixed(1) : "---.-", x + w - 26, 192, 24, C.text, "right");
  text(ctx, fx.tapped ? "TAP" : "BPM", x + w - 4, 192, 11, fx.tapped ? C.green : C.label, "right");
  box(ctx, x, 206, w, 32);
  text(ctx, fx.value, x + w - 40, 230, 20, fx.on ? C.orange : C.text, "right", 600);
  text(ctx, fx.unit, x + w - 6, 230, 11, C.label, "right");
  /* What the rotary selector does on this screen (manual p.18, item s): the active mode is lit. */
  const grid = knobMode === "grid";
  box(ctx, x - 2, 258, w + 4, 20, C.frame, 3);
  text(ctx, "ZOOM", x + 22, 273, 12, grid ? C.dim : C.text, "center", grid ? 400 : 600);
  text(ctx, "GRID", x + w - 22, 273, 12, grid ? C.text : C.dim, "center", grid ? 600 : 400);
  text(ctx, "AUTO PLAY", mid, 296, 13, C.dim, "center");
}

/* ------------------------------ deck panels ------------------------------ */
/* The overview with its cues above it (manual p.17, items c and d) and the
 * address bar under it (item i): filled up to the position when elapsed time
 * is shown, from it when remaining time is, with a tick a minute. */
function overview(ctx, x, deck, image, time) {
  const ox = x + OVERVIEW.dx;
  const at = (ms) => Math.round(ox + OVERVIEW.w * ms / deck.lengthMs);
  ctx.putImageData(image, ox, OVERVIEW.y);
  ctx.fillStyle = C.red;
  for (const ms of deck.memoryCues) ctx.fillRect(at(ms), OVERVIEW.y - 7, 2, 5);
  deck.hotCues.forEach((ms, n) => { if (ms != null) text(ctx, HOT_CUE_NAMES[n], at(ms), OVERVIEW.y - 1, 10, C.green, "center", 700); });
  const barY = OVERVIEW.y + OVERVIEW.h + 3;
  const cue = at(deck.cueMs);
  ctx.fillStyle = C.orange;
  ctx.beginPath(); ctx.moveTo(cue - 4, barY + 10); ctx.lineTo(cue + 4, barY + 10); ctx.lineTo(cue, barY + 5); ctx.fill();
  const position = at(deck.elapsedMs);
  const flash = deck.playing && END_FLASH.find(([under]) => deck.remainMs < under);
  ctx.fillStyle = C.track;
  ctx.fillRect(ox, barY, OVERVIEW.w, 4);
  if (!flash || Math.floor(time / flash[1]) % 2 === 0) {
    ctx.fillStyle = C.label;
    if (deck.elapsed) ctx.fillRect(ox, barY, position - ox, 4); else ctx.fillRect(position, barY, ox + OVERVIEW.w - position, 4);
  }
  ctx.fillStyle = C.ink;
  for (let minute = 1; minute * 60000 < deck.lengthMs; minute += 1) ctx.fillRect(at(minute * 60000), barY, 1, 4);
  ctx.fillStyle = C.playhead;
  ctx.fillRect(position, OVERVIEW.y - 2, 2, OVERVIEW.h + 9);
}

function deckPanel(ctx, index, deck, state, image) {
  const x = index * PANEL.w;
  ctx.fillStyle = C.title;
  ctx.fillRect(x + 2, PANELS_Y, PANEL.w - 4, PANEL.titleH);
  text(ctx, "♪", x + 10, PANELS_Y + 23, 20, C.text);
  ctx.save();
  ctx.beginPath(); ctx.rect(x + 30, PANELS_Y, PANEL.w - 36, PANEL.titleH); ctx.clip();
  text(ctx, deck.loaded ? deck.title : "No track", x + 32, PANELS_Y + 23, 22, C.text, "left", 500);
  ctx.restore();
  const y = PANELS_Y + PANEL.titleH;
  if (deck.playing) { box(ctx, x + 6, y + 6, 70, 16, C.red, 3); text(ctx, `((DECK${index + 1}))`, x + 41, y + 19, 12, C.red, "center", 600); }
  else text(ctx, `DECK${index + 1}`, x + 41, y + 19, 12, C.label, "center");
  if (!deck.elapsed) text(ctx, "REMAIN", x + 168, y + 19, 12, C.label, "center");     /* lit for remaining time only (manual p.17, item g) */
  text(ctx, "QUANTIZE:1", x + 206, y + 19, 12, deck.quantize ? C.red : C.dim, "left", 600);
  text(ctx, "TEMPO", x + 330, y + 19, 12, C.label, "right");
  ctx.fillStyle = C.tab;
  ctx.beginPath(); ctx.roundRect(x + 334, y + 6, 58, 17, 3); ctx.fill();
  text(ctx, deck.range === 100 ? "WIDE" : `±${deck.range}`, x + 363, y + 20, 13, C.text, "center", 600);
  text(ctx, "TRACK", x + 30, y + 40, 12, C.label, "center");
  text(ctx, deck.loaded ? String(trackNumber(deck)) : "--", x + 30, y + 60, 18, C.text, "center");
  /* A.HOTCUE white: "rekordbox SETTING", the player's default (manual p.15, p.28); red would be ON */
  box(ctx, x + 66, y + 30, 60, 15, C.label, 2); text(ctx, "A.HOTCUE", x + 96, y + 42, 10, C.label, "center");
  if (state.autoCue) { box(ctx, x + 66, y + 49, 60, 15, C.label, 2); text(ctx, "A.CUE", x + 96, y + 61, 10, C.label, "center"); }
  if (deck.loaded) {
    const { main, ms } = clock(deck.elapsed ? deck.elapsedMs : deck.remainMs);
    text(ctx, main, x + 266, y + 70, 40, C.text, "right", 400);
    text(ctx, `.${ms}`, x + 268, y + 70, 22, C.text, "left");
    text(ctx, `${deck.pitch >= 0 ? "+" : "-"}${Math.abs(deck.pitch).toFixed(2)}%`, x + 392, y + 52, 20, C.text, "right");
  }
  const master = state.masterDeck === index;
  box(ctx, x + 313, y + 60, 82, master ? 46 : 44, master ? C.orange : C.label, 3);
  text(ctx, deck.loaded ? deck.bpm.toFixed(1) : "---.-", x + 391, y + 88, 24, master ? C.orange : C.text, "right");
  if (master) { ctx.fillStyle = C.orange; ctx.fillRect(x + 314, y + 92, 80, 13); text(ctx, "MASTER", x + 354, y + 103, 11, C.ink, "center", 700); }
  else text(ctx, "BPM", x + 391, y + 102, 11, C.label, "right");
  if (deck.loop?.active) {
    text(ctx, "↻", x + 322, y + 128, 18, C.orange);
    ctx.fillStyle = C.orange; ctx.fillRect(x + 344, y + 113, 50, 20);
    text(ctx, beatText(deck.loop.beats), x + 369, y + 128, 15, C.ink, "center", 700);
  }
  if (deck.loaded && image) overview(ctx, x, deck, image, state.time);
}

/* A stock screen Studio knows is up but does not draw: say so, over the play screen. */
const NOTE = Object.freeze({ x: 190, y: 196, w: 420, h: 88 });
function stockNote(ctx, name) {
  ctx.fillStyle = "#000";
  ctx.fillRect(NOTE.x, NOTE.y, NOTE.w, NOTE.h);
  box(ctx, NOTE.x, NOTE.y, NOTE.w, NOTE.h, C.frameActive);
  const mid = NOTE.x + NOTE.w / 2;
  text(ctx, name, mid, NOTE.y + 36, 24, C.text, "center", 600);
  text(ctx, `The player's own screen is up here. Studio does not draw it. ${name === "UTILITY" ? "MENU" : name} goes back.`, mid, NOTE.y + 64, 14, C.label, "center");
}

/**
 * The play screen renderer. draw(state) paints one frame from
 * StudioEngine.screenState():
 *   decks: [deckView + key, ...], analyses: [analysis|null, ...],
 *   playheadLeft, zoom (entries per column), knobMode ("zoom" | "grid"), autoCue,
 *   activeDeck, masterDeck, fx {name, channel, bpm, tapped, value, unit, on, quantize}, time,
 *   stockScreen: "play", or the name of a stock screen Studio does not draw,
 *   overlay: the menu plane view or null.
 */
export class PlayScreen {
  constructor(canvas, waveforms) {
    this.canvas = canvas;
    this.ctx = canvas.getContext("2d", { alpha: false });
    this.waveforms = waveforms;
    this.lanes = this.ctx.createImageData(WAVE.w, WAVE.h);
    this.plane = document.createElement("canvas");
    this.planeCtx = this.plane.getContext("2d");
    this.planeImage = null;
    this.positions = [0, 0];
    this.timing = { frameMs: 0, wasmMs: 0, overlayMs: 0 };
  }

  draw(state) {
    const started = performance.now();
    const { ctx } = this;
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, WIDTH, HEIGHT);
    const head = state.playheadLeft ? PLAYHEAD.left : PLAYHEAD.centre;
    state.decks.forEach((deck, index) => { this.positions[index] = deck.elapsedMs; });
    const pixels = this.waveforms.lanes(this.positions, head, state.zoom);
    ctx.putImageData(toImageData(pixels, this.lanes), WAVE.x, WAVE.y);
    state.decks.forEach((deck, index) => {
      deckStrip(ctx, index, deck, state);
      laneMarks(ctx, index, deck, state.analyses[index], state);
    });
    /* one playhead line; SLIP on turns a deck's half yellow (rr108.h, "The playhead line") */
    state.decks.forEach((deck, index) => {
      ctx.fillStyle = deck.slip ? C.slip : C.playhead;
      ctx.fillRect(WAVE.x + head, WAVE.y + (index ? WAVE.h / 2 : 8), 2, WAVE.h / 2 - 8);
    });
    fxPanel(ctx, state.fx, state.knobMode);
    state.decks.forEach((deck, index) => {
      deckPanel(ctx, index, deck, state, state.analyses[index] ? this.waveforms.overview(index) : null);
    });
    ctx.fillStyle = C.frame;
    ctx.fillRect(PANEL.w - 1, PANELS_Y, 2, HEIGHT - PANELS_Y);
    const overlayStarted = performance.now();
    if (state.stockScreen !== "play") stockNote(ctx, state.stockScreen);
    if (state.overlay) this.composite(state.overlay);
    const done = performance.now();
    this.timing.frameMs = done - started;
    this.timing.wasmMs = this.waveforms.timing.laneMs;
    this.timing.overlayMs = done - overlayStarted;
  }

  /* The fb1 plane: one global alpha over the whole picture, like the i.MX overlay. */
  composite(view) {
    const { plane, planeCtx, ctx } = this;
    if (plane.width !== view.w || plane.height !== view.h) { plane.width = view.w; plane.height = view.h; this.planeImage = null; }
    this.planeImage ??= planeCtx.createImageData(view.w, view.h);
    planeCtx.putImageData(toImageData(view.pixels, this.planeImage), 0, 0);
    ctx.save();
    ctx.globalAlpha = view.alpha / 255;
    ctx.drawImage(plane, view.x, view.y);
    ctx.restore();
  }
}
