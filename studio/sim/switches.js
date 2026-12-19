/* The mixer section's switches and knobs without a firmware key ID: what each
 * position is called on the panel, where it stands at first, and the value it
 * sends the simulated player (wasm/player_fx.c, studio_switch).
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
/* The panel's switches, left to right (manual p.23-24), and the value each position sends. */
export const STOCK_FX = Object.freeze([["ECHO", 5], ["REVERB", 1], ["FLANGER", 4]]);
export const FX_CHANNELS = Object.freeze([["1", 0], ["2", 1], ["MASTER", 5]]);
export const AUX_POSITIONS = Object.freeze(["OFF", "LINE", "PORTABLE"]);
export const MIC_POSITIONS = Object.freeze(["OFF", "ON", "TALK OVER"]);
/* studio_fx's channel and beat button numbers (player_fx.c). */
export const FX_CHANNEL_NAMES = { 0: "CH1", 1: "CH2", 2: "MIC", 5: "MASTER", 6: "AUX" };
export const FX_BEATS = ["1/16", "1/8", "1/4", "1/2", "3/4", "1", "2", "4", "8", "16", "32", "64"];
/* ESTIMATE: the manual does not say where the switches stand when the player is new. */
export const PANEL = Object.freeze({ "fx-switch": 0, "fx-channel": 2, "aux-select": 0, "mic-switch": 0, "mic-high": 512, "mic-low": 512, level: 512, aux: 512 });
export const PANEL_SEND = {
  "fx-switch": (menu, value) => menu.switch("effect", STOCK_FX[value][1]),
  "fx-channel": (menu, value) => menu.switch("channel", FX_CHANNELS[value][1]),
  "aux-select": (menu, value) => menu.switch("aux", value),
  "mic-switch": (menu, value) => menu.switch("mic", value),
  "mic-high": (menu, value) => menu.switch("micHigh", value),
  "mic-low": (menu, value) => menu.switch("micLow", value),
};
export const PANEL_MAX = { "fx-switch": 2, "fx-channel": 2, "aux-select": 2, "mic-switch": 2, "mic-high": 1023, "mic-low": 1023 };
