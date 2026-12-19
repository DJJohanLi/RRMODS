/* What Studio can say about a RRMODS module. Studio's own demos and help name
 * the modules in KNOWN_MODULES; any other module, such as a new or experimental
 * one, is shown with the text RRMODS itself has for it (RRMODS.txt or
 * modules.c, read when the C code is built). Nothing to add here for it.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
export const NOT_SIMULATED = "Studio does not simulate this yet.";

/* Modules Studio has a demo or help for (hints.js, explain.js). */
export const KNOWN_MODULES = Object.freeze(new Set(["rrfx", "colorfx", "menu", "fxtime", "mixer", "jump", "wave", "screen", "fxeq", "parameter", "keys", "beatx", "browse", "slip", "stems"]));

/**
 * The modules that run but have no demo: [{ name, text }], text with RRMODS'
 * own words when there are some. about: menu.about; notSimulated: names whose
 * code Studio cannot run.
 */
export function otherModules(modules, about, notSimulated = []) {
  return Object.keys(modules).filter((name) => modules[name] && (!KNOWN_MODULES.has(name) || (notSimulated.includes(name) && name !== "stems")))
    .map((name) => ({ name, text: [about[name]?.text, notSimulated.includes(name) ? NOT_SIMULATED : "Its code runs here, but Studio has no demo for it yet."].filter(Boolean).join(" ") }));
}

/** Help for a MODS menu row Studio has no sentence for, from the module of that name if there is one. */
export function unknownRowHelp(label, about) {
  const words = label.toLowerCase().replace(/[^a-z0-9]/g, "");
  const name = Object.keys(about).find((module) => words.includes(module.replace(/[^a-z0-9]/g, "")));
  return [name && about[name].text, "Studio has no help for this row yet."].filter(Boolean).join(" ");
}
