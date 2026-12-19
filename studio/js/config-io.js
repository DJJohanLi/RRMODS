/*
 * RRMODS Studio: Configure's file in and out. Loads the release RRMODS.txt and
 * prepares the two exports (the full file and the loader copy). Pure, so Node
 * tests run them; the panel (config-panel.js) does the downloading.
 */
import { getLoaderReport, serializeConfig, validateConfig } from "./config.js";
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
