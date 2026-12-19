/*
 * RRMODS Studio: Configure's file in and out. Loads the release RRMODS.txt and
 * prepares the two exports (the full file and the loader copy). Pure, so Node
 * tests run them; the panel (config-panel.js) does the downloading.
 */
import { CORE_CONFIG_MAX_BYTES, getLoaderReport, serializeConfig, validateConfig } from "./config.js";
import { RELEASE_CONFIG_URL, fetchText } from "./repo-files.js";

/** Fetch the release RRMODS.txt. Throws a plain-language error instead of returning an empty file. */
export async function loadReleaseConfig(fetchImpl, url = RELEASE_CONFIG_URL) {
  const text = await fetchText(url, { name: "the release RRMODS.txt", fetchImpl, cache: "no-store" });
  if (!getLoaderReport(text).lineCount) throw new Error("The release RRMODS.txt was empty.");
  return text;
}

/**
 * Text to save, or an error message. The full export keeps comments and
 * order; the loader copy is exactly what the player copies to RAM.
 */
export function prepareExport(state, { loaderCopy = false } = {}) {
  if (!state) return { error: "No settings are loaded yet. Import an RRMODS.txt first." };
  const validation = validateConfig(state);
  if (!validation.valid) return { error: `Fix these settings before exporting: ${validation.errors.join(" ")}` };
  const text = serializeConfig(state);
  const report = getLoaderReport(text);
  if (!report.lineCount) return { error: "These settings are empty. Studio will not export an empty RRMODS.txt." };
  return loaderCopy
    ? { filename: "RRMODS-loader.txt", text: report.text, lines: report.lineCount }
    : { filename: "RRMODS.txt", text, lines: report.lineCount };
}

/** The effective settings read by the core after the loader has filtered the file. */
export function loaderSettings(text) {
  return getLoaderReport(String(text)).text.slice(0, CORE_CONFIG_MAX_BYTES);
}

/** Loader settings with modules switched on or off by name. The file's other lines for them stay out of the way. */
export function withModules(settings, modules = {}) {
  const names = Object.keys(modules);
  if (!names.length) return settings;
  const kept = settings.split("\n").filter((line) => line && !names.includes(line.split("=")[0].trim().toLowerCase()));
  return `${[...kept, ...names.map((name) => `${name} = ${modules[name] ? "on" : "off"}`)].join("\n")}\n`.slice(0, CORE_CONFIG_MAX_BYTES);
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
