/* What RRMODS' loader makes of the stick's RRMODS.txt before the core reads it
 * (source/src/loader/autoexec.in.sh).
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
const MAX_LINES = 40;
const MAX_BYTES = 2047;              /* rrm_core.c cfg_load reads this much */

/**
 * The loader's filter ("Settings"): CRs and comments dropped, only
 * A-Z a-z 0-9 _ = , ; . space kept, lines with '=', 40 lines at most.
 */
export function loaderSettings(text) {
  return String(text).replace(/\r/g, "").split("\n")
    .map((line) => line.replace(/#.*/, "").replace(/[^A-Za-z0-9_=,;. ]/g, ""))
    .filter((line) => line.includes("="))
    .slice(0, MAX_LINES)
    .map((line) => `${line}\n`).join("")
    .slice(0, MAX_BYTES);
}

/** Loader settings with modules switched on or off by name. The file's other lines for them stay out of the way. */
export function withModules(settings, modules = {}) {
  const names = Object.keys(modules);
  if (!names.length) return settings;
  const kept = settings.split("\n").filter((line) => line && !names.includes(line.split("=")[0].trim().toLowerCase()));
  return `${[...kept, ...names.map((name) => `${name} = ${modules[name] ? "on" : "off"}`)].join("\n")}\n`.slice(0, MAX_BYTES);
}

/**
 * rrfx_select: the Beat FX to start with, as a type 1..8, or 0. names: the C
 * code's effect names by type. The loader takes a number or a name; with
 * anything else it stops before RRMODS starts (RRFX_SELECT_INVALID).
 */
export function beatFxRequest(settings, names) {
  const value = settings.split("\n").map((line) => /^ *rrfx_select *= *(.*)$/.exec(line)?.[1]).filter((found) => found != null).at(-1)?.replace(/ /g, "").toUpperCase();
  if (!value) return 0;
  const type = /^[1-8]$/.test(value) ? Number(value) : names.findIndex((name, index) => index && name.toUpperCase() === value);
  return Math.max(0, type);
}
