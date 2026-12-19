/*
 * RRMODS Studio: what the loader's last RESULT= line means. The wording comes
 * from the README's RESULT table at runtime, so it has one home. This file
 * only sorts a code by the loader's own naming, and says what the attempt's
 * other lines prove when the README has no row for it. Pure.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { plainText } from "./markdown.js";
import { UNKNOWN } from "./diagnostics-lines.js";

/**
 * loaded: the loader reached its end. choice: only the rrfx_select request
 * went wrong. failed: the loader stopped. unrecognised: a code whose name says
 * none of these, so Studio claims nothing. none: no final RESULT.
 */
export function resultKind(code) {
  if (!code || code === UNKNOWN) return "none";
  if (code === "LOADED" || code === "INJECT_OK" || /^SELECT_OK_/.test(code)) return "loaded";
  if (/^(?:RRFX_SELECT_|REQUEST_|SELECT_)/.test(code)) return "choice";
  if (/REFUSED|FAILED|INVALID|UNEXPECTED|NOT_FOUND|RETURNED_NULL|TOO_LONG|REBOOT_FIRST|CHECK_LOG/.test(code)) return "failed";
  return "unrecognised";
}

const escapeRegExp = (text) => text.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");

/** Rows of the README table headed "RESULT": [{ code, pattern, meaning }]. The catch-all row is left out. */
export function readmeResults(readme) {
  const rows = [];
  let inside = false;
  for (const line of String(readme ?? "").split(/\r?\n/)) {
    if (!line.trim().startsWith("|")) { inside = false; continue; }
    const cells = line.trim().replace(/^\||\|$/g, "").split("|").map((cell) => cell.trim());
    if (/^RESULT$/i.test(cells[0])) { inside = true; continue; }
    const code = /^`([^`]+)`$/.exec(cells[0])?.[1];
    if (!inside || !code || !cells[1]) continue;
    const pattern = new RegExp(`^${code.split(/(\.{3}|<[^>]+>)/).map((part) => (/^(?:\.{3}|<)/.test(part) ? ".+" : escapeRegExp(part))).join("")}$`);
    rows.push({ code, pattern, meaning: plainText(cells[1]).replace(/\s+/g, " ").trim() });
  }
  return rows;
}

/** One or two plain sentences for a RESULT code. attempt: the parsed loader attempt it ended. */
export function describeResult(code, { attempt = null, rows = [] } = {}) {
  const kind = resultKind(code);
  if (kind === "none") return "log.txt has no final RESULT line. The stick may have been removed, or the player switched off, before the loader finished.";
  const row = rows.find(({ pattern }) => pattern.test(code));
  if (row) return row.meaning;
  if (code === "LOADED") return "The loader reached its end.";
  if (kind === "loaded") return "The loader reached its end and the Beat FX choice was applied.";
  if (/^RRFX_SELECT_/.test(code)) return "The rrfx_select value in RRMODS.txt is not valid, so the loader stopped there. On the first insert, RRMODS was not loaded.";
  if (kind === "choice") return "The loader asked for the Beat FX in rrfx_select but saw no confirmation. This is about that choice only, not the other mods.";
  const ran = attempt?.injection.attempted;
  if (kind === "unrecognised") return "Studio and the manual do not list this result, so Studio cannot say if RRMODS loaded. Please report it.";
  return ran
    ? "The loader stopped after it began loading RRMODS. Power the player off and on before you try again, and please report it."
    : "The loader stopped before it loaded anything in this attempt. Please report it.";
}
