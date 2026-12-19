/* What a press did when nothing on screen changes: the stock screens Studio
 * does not draw, and what Studio leaves out. The engine emits these as
 * "explain" events; the toolbar status line shows them.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { KEY, OP } from "./input.js";

const SOURCE_CLOSES = (e) => (e.stock ? "" : " It also closes MODS views.");
const on = (e, name) => !e.stock && e.menu.moduleStates()[name] === 1;

/* A press (DOWN) the player got: (engine, shifted, deck) => text, or "". */
const PRESS = {
  [KEY.MENU]: (e, shifted) => {
    if (e.stock) return "MENU opens the player's own menu screen. Studio does not draw it.";
    if (shifted) return on(e, "menu") ? "" : "The MODS menu is off in this RRMODS.txt (menu = off).";
    return `MENU opens the player's own menu screen, which Studio does not draw.${on(e, "menu") ? " Hold SHIFT and press MENU for the MODS menu." : ""}`;
  },
  [KEY.INFO]: (e) => `INFO shows the stock track details (not drawn in Studio).${on(e, "menu") ? " Hold INFO to open the MODS menu." : ""}`,
  [KEY.BROWSE]: (e) => `BROWSE opens the stock browser, which Studio does not draw.${on(e, "browse") && on(e, "menu") ? " Set MODS menu > Browser to MODS to use the MODS browser." : ""}`,
  [KEY.TAG_LIST]: (e, shifted) => {
    if (shifted && on(e, "menu")) return on(e, "browse") ? "" : "RRMODS refused the screenshot: it needs browse = on in RRMODS.txt.";
    return `TAG LIST opens the stock tag list (not drawn in Studio).${on(e, "menu") && on(e, "browse") ? " SHIFT + TAG LIST saves a screenshot with RRMODS." : ""}`;
  },
  [KEY.BACK]: (e) => `BACK goes up one level in the stock browser. Hold it 1 s for the top.${on(e, "menu") ? " Hold SHIFT + BACK to open the MODS menu." : ""}`,
  [KEY.KNOB]: () => "On the play screen the rotary selector zooms both waveforms when turned. Hold it 1 s to switch ZOOM and GRID ADJUST.",
  [KEY.LOAD]: (e) => `LOAD sends the highlighted browser track to a deck.${on(e, "browse") ? " Open the MODS browser first." : " Studio does not draw the stock browser. Use TRACK SEARCH to change tracks."}`,
  [KEY.SOURCE_FIRST]: (e) => `rekordbox shows a computer's library over PRO DJ LINK (not simulated).${SOURCE_CLOSES(e)}`,
  [KEY.SOURCE_FIRST + 1]: (e) => `MIDI hands the unit to DJ software (not simulated).${SOURCE_CLOSES(e)}`,
  [KEY.SOURCE_FIRST + 2]: (e) => `USB 1 opens the stock browser for that stick, which Studio does not draw.${SOURCE_CLOSES(e)}`,
  [KEY.SOURCE_LAST]: (e) => `USB 2 opens the stock browser for that stick, which Studio does not draw.${SOURCE_CLOSES(e)}`,
  [KEY.USB_STOP]: (e) => `USB STOP: hold it over 2 s before you pull a stick. Studio's sticks stay in.${SOURCE_CLOSES(e)}`,
  [KEY.BEAT_LEFT]: (_engine, shifted) => (shifted ? "AUTO: the Beat FX follow the track's BPM." : ""),
  [KEY.BEAT_RIGHT]: (_engine, shifted) => (shifted ? "TAP: tap in time to set the Beat FX BPM by hand. SHIFT + BEAT ◀ goes back to AUTO." : ""),
};

/* Presses RRMODS kept, or values it may take: after a key, whoever had it. */
export function explainKey(id, { engine, shifted, op, channel }) {
  if (id === KEY.AUX_LEVEL && op === OP.ABSOLUTE) {
    if (shifted && on(engine, "slip")) return "";                         /* the BRAKE readout says it */
    if (engine.panel["aux-select"] === 0 && on(engine, "parameter")) return `PARAMETER: changes the Color FX that is on, both channels. No sound here. AUX TRIM is at ${Math.round(engine.panel.aux / 10.23)} %.`;
    return "AUX TRIM sets the AUX input's level. Studio plays no sound.";
  }
  if (op !== OP.DOWN) return "";
  if (id === KEY.BEAT_LOOP && on(engine, "stems") && channel) return "Hold BEAT LOOP half a second for the stems pads (a track with stems: the MODS browser marks them).";
  return PRESS[id]?.(engine, shifted, channel) ?? "";
}

/** A key held over 1 s: the player's own long presses that Studio does not do. */
export function explainHold(id, engine) {
  if (id === KEY.MENU) return "MENU held opens UTILITY, the player's settings. Studio does not draw it.";
  if (id === KEY.HOT_CUE) return "HOT CUE held calls a track's stored hot cues. Studio's sample tracks have none, so nothing happens here.";
  if (id === KEY.BACK && !engine.shift[1] && !engine.shift[2]) return "BACK held goes to the top level of the stock browser (not drawn in Studio).";
  return "";
}

const FX_EQ = "FX EQ: with the MIC switch on OFF, the mic's HI and LOW knobs set the EQ of the Beat FX and Color FX. No sound here.";
/** A control without a key ID. */
export function explainAction(action, { engine, deck, value }) {
  switch (action) {
  case "loop-in": return deck.loop?.active ? "IN ADJUST: in a loop, LOOP IN fine-tunes the loop's start with the jog. Studio does not simulate that." : "";
  case "loop-out": return deck.loop?.active && deck.loop.outMs < deck.positionMs ? "OUT ADJUST: in a loop, LOOP OUT fine-tunes the loop's end with the jog. Studio does not simulate that." : "";
  case "mic-high": case "mic-low": return engine.panel["mic-switch"] === 0 && on(engine, "fxeq") ? FX_EQ : "The mic's EQ. Studio plays no sound.";
  case "mic-switch": return on(engine, "fxeq") ? (Number(value) === 0 ? FX_EQ : "The mic is on, so its HI and LOW knobs are the mic's EQ again. Studio plays no sound.") : "The mic input. Studio plays no sound.";
  case "aux-select": return on(engine, "parameter") ? (Number(value) === 0 ? "AUX is OFF, so AUX TRIM is the Color FX PARAMETER knob." : "AUX is on: AUX TRIM sets its level and PARAMETER is neutral.") : "The AUX input. Studio plays no sound.";
  default: return "";
  }
}
