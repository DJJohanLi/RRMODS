/*
 * RRMODS Studio: which log lines mean trouble, in plain words. Rules are tried
 * in order and the first match wins. A line no rule knows, but whose words
 * suggest a failure, is "unrecognised": shown, never called an error, so a new
 * RRMODS module needs no edit here. Pure.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * Levels: error (a module or the load failed), warning (it works in a reduced
 * way), note (nothing is wrong with the player), unrecognised.
 */
import { proof, UNKNOWN } from "./diagnostics-lines.js";
import { plainText } from "./markdown.js";

const ok = null;
const some = (value) => Number(value) > 0;

/** [pattern, level or function(match) -> level, meaning]. Each names the C or shell line that writes it. */
const RULES = [
  [/^(?:SETTING|USB=|REQUESTED_TYPE)/, ok],                                        // autoexec.in.sh:132, 140, 158
  [/^RESULT=(\S+)/, (m) => (resultKind(m[1]) === "failed" ? "error" : ok), "The loader stopped."],
  [/^INJECTOR_RC=[1-9]/, "error", "The injector reported a failure."],             // autoexec.in.sh:201
  [/^MODULE \S+ REFUSED/, "error", "A module found something unexpected and left the player stock for that part."], // rrm_core.c:348
  [/^MODULE \S+ and later NOT STARTED/, "error", "This build has more modules than the core can start."],           // rrm_core.c:340
  [/_CPU worker: SCHED_IDLE refused/, ok],                                         // rrm_cpu.c:94, stems.c:279: the worker just keeps its normal priority
  [/^PROF_XRUN audio underruns so far (\d+)/, "warning", "The audio output ran dry (underrun). The sound may have dropped out."], // prof.c:133
  [/^PROF_AUDIO .*?underruns (\d+), other errors (\d+)/, (m) => (some(m[1]) || some(m[2]) ? "warning" : ok),
    "The audio output had underruns or errors. The sound may have dropped out."],  // prof.c:144
  [/^BRW_LOAD .*(?:\bNOT (?:confirmed|loaded)\b|\brefused\b)/, "warning", "A track chosen in the MODS browser did not load. A playing deck does not take a load."], // decks.c:135, 175, 180
  [/^MIX_FX_CHECK .*\bNOT TAKEN\b/, "warning", "The player did not take the new Beat FX channel."], // mixer.c:348
  [/\bfb1 not available\b|^MENU_FB1.*(?:\bnot shown\b|\bfailed\b)/, "warning", "A MODS screen could not be shown."], // menu.c:758, 873, 1070; display.c:61-90
  [/^MENU_RELEASED/, "warning", "The MODS menu stopped answering, so its controls went back to the player."], // menu.c:132
  [/^BRW_FALLBACK/, "warning", "The MODS browser could not open, so BROWSE went back to the stock browser."], // menu.c:1052
  [/^CFX_\w+_SKIPPED/, "warning", "A Color FX slot was changed by something else, so RRMODS left it alone."], // colorfx.c:323, 452
  [/^CFX_REFUSED .*\breboot$/, "warning", "Color FX used up its memory. Power the player off and on to change banks again."], // colorfx.c:349, 375
  [/^CFX_REFUSED invalid setting/, "warning", "A Color FX bank in RRMODS.txt is not valid, so all Color FX stayed stock."], // colorfx.c:613
  [/^SLIP_KEEP .*\bgave up\b/, "warning", "SLIP did not come back on after a track load."], // slip.c:351
  [/^FLAC_LOAD failed/, "warning", "A FLAC file could not be played. Its format or sample rate may not be supported."], // flac.c:284
  [/^FLAC_STAT .*?\bfailed (\d+)/, (m) => (some(m[1]) ? "warning" : ok), "Some FLAC files could not be played."], // flac.c:440
  [/^WAVE deck=\d+ no 3-band analysis/, "note", "A track has no 3-band analysis, so it shows the stock waveform. Export it again from a recent rekordbox."], // wave.c:251
  [/^BROWSE_DB .*(?:\bcannot read\b|\brefused\b|\bcorrupt pages [1-9]|\bio errors [1-9])/, "warning", "The rekordbox library on a stick could not be read in full."], // browse.c:292-333
  [/^BROWSE_SHOT limit/, "note", "The screenshot limit for this power-on was reached."], // probe.c:92
  [/^BROWSE_SHOT .*(?:\bfailed\b|\bno shot\b)/, "warning", "A screenshot could not be saved."], // probe.c:96-129
  [/^STEMS_SYNC deck \d+ no match at/, "note", "One timing check of the stems did not match. RRMODS tries again by itself."], // stemsync.c:241
  [/^STEMS_SYNC deck \d+ no match/, "warning", "The stems did not match the track's sound, so the deck played stock sound."], // stemsync.c:246
  [/^STEMS_MIX deck \d+ (?:done|ready)/, ok],                                      // stems.c:96, 159
  [/^STEMS_CACHE deck \d+ (?:done|ready)/, (m) => (/\b[1-9]\d* failed\b/.test(m.input) ? "warning" : ok), "Some stems pages could not be read."], // stemcache.c:229, 485
  [/^STEMS_(?:CACHE|MIX) deck \d+ refused/, "warning", "Stems stayed off for one track. The deck played stock sound."], // stemcache.c:366, stems.c:138, 146
  [/^STEMS(?:_CTL)?\b.*(?:\brefused\b|\bfailed\b)/, "warning", "Stems, or their pad controls, are not available."], // stems.c:668-683, stemctl.c:187, 332, 342
  [/^JUMP\w* .*?\b(\d+) refused\b/, (m) => (some(m[1]) ? "warning" : ok), "The player refused some beat jumps."], // jump.c:117, 1098
  [/^SPLASH shown .*?\b(\d+) refused/, (m) => (some(m[1]) ? "warning" : ok), "The splash counted modules that refused."], // menu.c:871
  [/^MENU_PUSH .*: not available/, ok],                                             // menu.c:959: a greyed-out row was pushed
  [/^FXEQ start: engine not found/, "warning", "FX EQ stays flat until the MIC switch is moved."], // fxeq.c:322
  [/^\w+_READY\b.*\brefused\b/, "warning", "A module started with part of it left out."], // prof.c:123, mixer.c:475
  [/\b(?:worker|thread) (?:failed|not started)\b/, "warning", "A background task did not start, so one feature is missing."], // browse.c:518, menu.c:1177, wave.c:575, jump.c:1122
  [/\bnot hooked\b/, "warning", "One connection to the player was not made, so a feature works in part or stays stock."], // flac.c:461, keys.c:501, rrm_bfx.c:134
  [/^[A-Z][A-Z0-9_]*_(?:REFUSED|FAILED)\b|\bREFUSED\b|\bnot stock\b|^(?:JUMP|FXEQ|SCREEN|HOOK_PAGE|MIX_FX)\b.*\brefused\b/, "warning",
    "A part of RRMODS found something unexpected and left the player stock there."], // the refusal convention, source/AGENTS.md rule 2
];

/** A zero count is not a failure: "0 refused", "failed 0", "io errors 0". */
const ZERO_COUNT = /\b0 (?:refused|failed|errors?|missing)\b|\b(?:refused|failed|errors?|missing) 0\b/gi;
/** Track titles in quotes and file paths are the user's words, not the log's. */
const USER_TEXT = /(?<=^|[\s(=])'[^']*'(?=$|[\s:,;.)])|(?<=\s)\/\S.*$/g;
const FAILURE_WORDS = new RegExp(`\\b(?:${[
  "refused", "failed", "failure", "fault", "crash(?:ed)?", "errors?", "aborted", "gave up", "could not", "cannot", "missing", "unexpected",
  "not (?:loaded|started|confirmed|available|shown|taken|hooked|stock|found)",
].join("|")})\\b|_(?:REFUSED|FAILED|ERROR)\\b`, "i");

const UNRECOGNISED = "Studio does not recognise this line. It may or may not matter.";

/** { level, meaning } for one normalized line, or null when it needs no attention. */
export function classifyLine(text) {
  for (const [pattern, level, meaning] of RULES) {
    const match = pattern.exec(text);
    if (!match) continue;
    const value = typeof level === "function" ? level(match) : level;
    return value ? { level: value, meaning } : null;
  }
  const words = text.replace(USER_TEXT, " ").replace(ZERO_COUNT, " ");
  return FAILURE_WORDS.test(words) ? { level: "unrecognised", meaning: UNRECOGNISED } : null;
}

/** Every line that needs attention: { level, meaning, ...proof }. */
export const findIssues = (entries) => entries.flatMap((entry) => {
  const found = classifyLine(entry.text);
  return found ? [{ ...found, ...proof(entry) }] : [];
});

const ORDER = ["error", "warning", "unrecognised", "note"];

/** Issues with the same meaning as one row: { level, meaning, count, last }, worst first. */
export function groupIssues(issues) {
  const groups = new Map();
  for (const issue of issues) {
    const group = groups.get(issue.meaning) ?? { level: issue.level, meaning: issue.meaning, count: 0, last: null };
    groups.set(issue.meaning, Object.assign(group, { count: group.count + 1, last: issue }));
  }
  return [...groups.values()].sort((a, b) => ORDER.indexOf(a.level) - ORDER.indexOf(b.level));
}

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
