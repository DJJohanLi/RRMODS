/*
 * RRMODS Studio: the bug report Diagnose offers for download. Compact Markdown
 * with local paths and emails redacted and bounded evidence, no raw log dump.
 * Pure. Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { UNKNOWN } from "./diagnostics-lines.js";
import { NOT_SIMULATED, SIMULATOR_LABEL, shown } from "./diagnostics-parse.js";

const MAX_ISSUES = 20;

function sanitize(value, max = 4000) {
  return String(value ?? UNKNOWN)
    .replace(/[\u0000-\u0008\u000B\u000C\u000E-\u001F\u007F]/g, "")
    .replace(/[<>]/g, "")
    // Folder and track names hold spaces, so a path is cut to the next quote or the line's end.
    .replace(/\b[A-Z]:\\(?:Users|Documents and Settings)\\[^\r\n'"]+/gi, "[local path]")
    .replace(/\/(?:Users|home|private|var\/folders|Volumes|mnt|media)\/[^\r\n'"]+/g, "[local path]")
    .replace(/\b[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b/g, "[redacted email]")
    .slice(0, max);
}
const md = (value) => sanitize(value).replace(/([\\`*_[\]#|])/g, "\\$1").replace(/\r?\n/g, " ");
const cite = (ref) => (ref ? `${sanitize(ref.source)}:${ref.line}` : UNKNOWN);
const reference = (entry) => (entry ? { source: entry.source, line: entry.line } : null);
const withoutEvidence = (items) => items.map(({ evidence, ...item }) => ({ ...item, evidence: reference(evidence) }));

function section(lines, title, value, ref) {
  const text = value != null && typeof value === "object" ? JSON.stringify(value) : value;
  lines.push(`### ${title}`, "", md(text), "", `Evidence: ${cite(ref)}`, "");
}

/** The report as Markdown. resultText: what the last RESULT means, when the caller knows it (diagnostics-results.js). */
export function exportBugReport(report, { notes = "", includeTelemetry = true, resultText = "" } = {}) {
  const s = report.summary;
  const lines = [
    "# RRMODS Studio bug report", "",
    ...(report.simulated ? [`> ${SIMULATOR_LABEL} The RRMODS C code ran in a browser; nothing here describes hardware.`, ""] : []),
    "> Review before sharing. Logs are processed locally; static hosting may have ordinary server logs.", "",
    "## Summary", "",
    `- Severity: **${s.severity}**`,
    `- Status: ${md(s.status)}`,
    `- Core ready: **${report.coreReady ? "yes (CORE_READY found)" : "not confirmed"}**`,
    `- Injection succeeded: **${report.injection.ok ? "INJECT_OK found" : shown(report, UNKNOWN)}**`,
    report.simulated
      ? "- Hardware: **none; this log came from Studio's emulator.**"
      : "- Hardware: **not established by these logs; RBP_IDENTITY=OK only matches the 1.08 player program.**",
    ...report.notes.map((note) => `- Limit: ${md(note)}`),
    "",
    `User notes: ${md(notes || "none")}`, "",
    "## Identity and result", "",
  ];
  section(lines, "Version", report.version, report.versionEvidence);
  section(lines, "Build", report.build, report.versionEvidence);
  section(lines, "Firmware identity", shown(report, report.firmware === UNKNOWN ? UNKNOWN : "1.08 (RBP_IDENTITY=OK)"), report.identity.evidence);
  section(lines, "Last RESULT", shown(report, resultText && report.result !== UNKNOWN ? `${report.result}: ${resultText}` : report.result),
    report.results.findLast((entry) => !entry.injector));
  section(lines, "Core readiness", report.coreReady ? "CORE_READY observed" : UNKNOWN, report.coreEvidence);
  section(lines, "Injection", report.injection.ok ? "INJECT_OK observed; not readiness" : shown(report, UNKNOWN), report.injection.evidence);
  lines.push("## Modules", "");
  const modules = Object.values(report.latestModules);
  if (!modules.length) lines.push(`${UNKNOWN} (evidence: unknown)`, "");
  for (const m of modules) lines.push(`- **${md(m.name)}**: ${md(m.andLater ? `${m.state} (and later modules)` : m.state)} (${cite(m)})`);
  lines.push("", "## Settings the loader copied", "");
  if (!report.settings.length) lines.push(shown(report, UNKNOWN));
  for (const { setting } of report.settings) lines.push(`- ${md(setting)}`);
  if (report.requestedType) lines.push(`- Beat FX asked for: ${md(report.requestedType.value)}`);
  lines.push("", "## Lines to check", "");
  const issues = report.issues.slice(-MAX_ISSUES);
  if (!issues.length) lines.push("Studio found no problem lines in these logs. That does not prove nothing went wrong.", "");
  if (report.issues.length > issues.length) lines.push(`The last ${issues.length} of ${report.issues.length}:`, "");
  for (const item of issues) lines.push(`- ${item.level === "unrecognised" ? "not recognised" : item.level}, ${md(item.source)}:${item.line}: ${md(item.raw.trim())}`);
  if (includeTelemetry) {
    lines.push("", "## Latest telemetry", "");
    section(lines, "Memory", shown(report, report.memory.value), report.memory.evidence);
    section(lines, "CPU", shown(report, report.cpu.value), report.cpu.evidence);
    section(lines, "Screen", report.screen.value, report.screen.evidence);
    section(lines, "Audio output", shown(report, report.audio.value), report.audio.evidence);
    section(lines, "Audio underruns so far", shown(report, report.audio.underrunsSoFar), report.audio.underrunEvidence);
    section(lines, "CFX memory", report.cfx.memory.value, report.cfx.memory.evidence);
    section(lines, "Stems cache", report.stems.cache.length ? withoutEvidence(report.stems.cache) : UNKNOWN, report.stems.evidence);
    section(lines, "Stems sync", report.stems.sync.length ? withoutEvidence(report.stems.sync) : UNKNOWN, report.stems.evidence);
    section(lines, "Stems misses", report.stems.missCount, report.stems.misses.at(-1));
  }
  const coverage = (source) => `${source.lines.length || "no"} lines${source.starts > 1 ? `, ${source.starts} starts` : ""}${report.link?.status === "different" && source === report.core ? ", not used" : ""}`;
  lines.push(
    "## Source coverage", "",
    report.simulated ? `- log.txt: ${NOT_SIMULATED}` : `- log.txt: ${coverage(report.loader)}`,
    `- rrmods_log.txt: ${coverage(report.core)}`, "",
    "Missing fields are unknown; absence is not treated as a successful check.", "",
  );
  return lines.join("\n");
}
