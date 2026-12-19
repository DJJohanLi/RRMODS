/*
 * RRMODS Studio: the Diagnose section. Reads log files the user chooses, or a
 * log Studio's simulator hands over (loadLog), shows the result and offers a
 * redacted Markdown report. Parsing is diagnostics-parse.js, the meaning of
 * lines and RESULT codes diagnostics-issues.js and diagnostics-results.js, the
 * report diagnostics-report.js.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { el, download, routeLink } from "./dom.js";
import { groupIssues } from "./diagnostics-issues.js";
import { MAX_LOG_BYTES, NOT_SIMULATED, SIMULATOR_LABEL, UNKNOWN, moduleRefused, moduleStarted, parseDiagnostics, shown } from "./diagnostics-parse.js";
import { exportBugReport } from "./diagnostics-report.js";
import { describeResult, readmeResults } from "./diagnostics-results.js";
import { loadReadme } from "./repo-files.js";

const MAX_EVIDENCE = 24;
const COLLECT = "A failed start leaves its log on the stick at once, in the newest RRMODS_LOG/attempt-N folder. "
  + "To collect what happened after a good start, put the stick back in, wait 10 seconds, then take it out.";
const LEVELS = { error: "Failed", warning: "Check", unrecognised: "Not recognised", note: "Note" };

async function readLocalLog(file) {
  if (!file) return "";
  if (file.size > MAX_LOG_BYTES) throw new Error(`${file.name} is too large; choose a log under ${MAX_LOG_BYTES} bytes.`);
  return new Uint8Array(await file.arrayBuffer());
}

function reasonText(report, refused) {
  const look = report.summary.severity === "warning" && report.issues.some((issue) => issue.level === "warning" || issue.level === "error");
  const some = refused.length ? " Some modules did not start." : look ? " Some lines need a look; they are listed below." : "";
  if (report.simulated) return report.coreReady ? `The simulated RRMODS core started.${some}` : "This simulated log does not show the core starting.";
  if (report.coreReady) return `The logs show the RRMODS core started.${some}`;
  if (report.alreadyLoaded) return "RRMODS was already loaded this boot. The loader copied the settings again.";
  if (report.unproven) return "One log shows a core start, but not that it belongs to this attempt.";
  if (report.injection.ok) return "The loader reported injection, but core startup is not confirmed. Add rrmods_log.txt from the same attempt folder.";
  return "These logs do not confirm startup.";
}

function nextText(report, refused) {
  if (report.simulated) return "This shows what the RRMODS C code did in the emulator. To check a player, choose the log files from its USB stick.";
  if (refused.length) return "Check the module lines above before using the mod live.";
  if (report.link?.status === "different") return "Choose log.txt and rrmods_log.txt from the same attempt folder, the one with the highest number.";
  if (report.coreReady || report.alreadyLoaded) return `If a feature misbehaved, export a report with the controls you used and when it happened. ${COLLECT}`;
  return `Check the firmware and USB root in Install. ${COLLECT}`;
}

const place = (entry) => `${entry.source}:${entry.line}`;

/** Lines that need attention, one row per meaning, with the newest line as it stands in the log. */
function issueList(report) {
  const groups = groupIssues(report.issues);
  if (!groups.length) return el("p", { text: "No problem lines found in these logs. That does not prove nothing went wrong." });
  return el("ul", { class: "result-issues" }, groups.map(({ level, meaning, count, last }) => el("li", { dataset: { level } }, [
    el("strong", { text: LEVELS[level] }), ` ${meaning}${count > 1 ? ` ${count} lines, the last one:` : ""}`,
    el("code", { text: `${place(last)} ${last.raw.trim()}` }),
  ])));
}

/** Settings the loader wrote down: the only proof of which RRMODS.txt the player received. */
function settingsView(report) {
  if (report.simulated || !report.loader.lines.length) return null;
  const { settings, requestedType, settingsChanged } = report;
  const lines = settings.map(({ setting }) => setting);
  return el("details", {}, [
    el("summary", { text: settings.length ? `Settings the player received (${settings.length} ${settings.length === 1 ? "line" : "lines"})` : "Settings the player received: none in this log" }),
    settings.length ? el("pre", { text: lines.join("\n") }) : el("p", { text: "The loader writes one SETTING line for each setting it copied. This log has none." }),
    settings.length >= 40 ? el("p", { text: "The loader copies 40 lines at most, so later lines in RRMODS.txt were not used." }) : null,
    requestedType ? el("p", { text: `Beat FX asked for on insertion: ${requestedType.value}.` }) : null,
    settingsChanged ? el("p", { text: `The running core picked up changed settings ${settingsChanged} time${settingsChanged === 1 ? "" : "s"}.` }) : null,
  ]);
}

function rawView(report) {
  const raw = el("details", {}, el("summary", { text: report.simulated ? "View the simulated log" : "View selected local logs" }));
  raw.addEventListener("toggle", () => {
    if (!raw.open || raw.childElementCount > 1) return;
    for (const source of report.sources) {
      if (source.lines.length) raw.append(el("h4", { text: source.source }), el("pre", { class: "raw-log", text: source.raw }));
    }
  });
  return raw;
}

function renderSummary(summary, report, resultText) {
  const modules = Object.values(report.latestModules);
  const active = modules.filter(moduleStarted);
  const refused = modules.filter(moduleRefused);
  const other = modules.filter((module) => !moduleStarted(module) && !moduleRefused(module) && module.state !== "OFF");
  const describe = ({ name, state, andLater }) => `${name} · ${state}${andLater ? " (and later modules)" : ""}`;
  const evidenceText = [
    `CORE_READY: ${report.coreReady ? "found" : report.unproven ? "found, but not tied to this attempt" : "not confirmed"}`,
    `INJECT_OK: ${report.injection.ok ? "found" : shown(report, "not confirmed")}`,
    `Version ${report.version} · build ${report.build} · firmware ${shown(report, report.firmware)}`,
    ...(report.link ? [`log.txt and rrmods_log.txt: ${report.link.status === "same" ? "same start" : report.link.status === "different" ? "different starts" : "cannot compare"} (${report.link.reason.replace(/\.$/, "")})`] : []),
    ...(report.simulated ? [`log.txt, CPU and RAM: ${NOT_SIMULATED}`] : []),
    ...report.results.map((entry) => `${place(entry)} RESULT=${entry.value}`),
    ...report.issues.slice(-MAX_EVIDENCE).map((entry) => `${place(entry)} ${entry.raw.trim()}`),
  ];
  summary.hidden = false;
  summary.dataset.severity = report.summary.severity;
  summary.dataset.origin = report.origin;
  summary.replaceChildren(...[
    el("h3", { text: report.summary.status }),
    report.simulated ? el("p", { class: "result-origin", text: SIMULATOR_LABEL }) : null,
    el("p", { text: reasonText(report, refused) }),
    resultText ? el("p", { class: "result-code" }, [el("code", { text: report.result === UNKNOWN ? "No RESULT" : `RESULT=${report.result}` }), ` ${resultText}`]) : null,
    ...report.notes.map((note) => el("p", { class: "result-limit", text: note })),
    el("h4", { text: "Modules" }),
    el("p", { text: active.length ? active.map(describe).join(", ") : "No loaded modules recorded." }),
    el("p", { text: refused.length ? refused.map(describe).join(", ") : "No module refusals recorded." }),
    other.length ? el("p", { text: `Other states: ${other.map(describe).join(", ")}` }) : null,
    el("h4", { text: "Lines to check" }),
    issueList(report),
    el("h4", { text: "What to do next" }),
    el("p", { text: nextText(report, refused) }),
    el("p", {}, [routeLink("Open USB setup and recovery →", "install"), " · ", routeLink("Read troubleshooting →", "learn/manual/troubleshooting")]),
    settingsView(report),
    el("details", {}, [el("summary", { text: "Evidence and result codes" }), el("pre", { text: evidenceText.join("\n") })]),
    rawView(report),
  ].filter(Boolean));
}

/**
 * Mount Diagnose. Returns { element, getReport, loadLog, destroy }.
 * loadLog(text, { source: "simulator" }) analyses a log handed over by Studio
 * instead of the chosen files; choosing a file afterwards replaces it.
 */
export function mountDiagnostics(container) {
  if (!container) throw new Error("mountDiagnostics requires a browser container.");
  const fileField = (name) => {
    const input = el("input", { type: "file", accept: ".txt,text/plain" });
    return { input, label: el("label", { class: "file-field" }, [`${name} `, input]) };
  };
  const log = fileField("log.txt");
  const core = fileField("rrmods_log.txt");
  const handed = el("p", { class: "status-line", "aria-live": "polite" });
  const analyze = el("button", { type: "button", class: "button primary", text: "Analyze logs" });
  const save = el("button", { type: "button", class: "button secondary", text: "Download sanitized Markdown", disabled: true });
  const output = el("p", { class: "status-line", "aria-live": "polite" });
  const summary = el("section", { class: "result-panel", hidden: true, "aria-label": "Result", dataset: { rrmodsSummary: "" } });
  const preview = el("pre", { dataset: { rrmodsBugReportPreview: "" } });
  const reportDetails = el("details", { class: "panel", hidden: true }, [el("summary", { text: "Review the sanitized report" }), preview]);
  let report = null;
  let markdown = "";
  let revision = 0;
  let given = null; // { text, origin } from loadLog, used until a file is chosen
  // The README's RESULT table; without it the log's own evidence still explains the code.
  const rows = loadReadme().then(readmeResults, () => []);

  const forget = () => { given = null; handed.textContent = ""; };
  /** A result never stays on screen next to files it was not made from. */
  const clear = () => {
    revision += 1;
    report = null;
    save.disabled = true;
    reportDetails.hidden = true;
    summary.hidden = true;
  };
  for (const input of [log.input, core.input]) input.addEventListener("change", () => { forget(); clear(); output.textContent = ""; });

  async function run() {
    clear();
    const current = revision;
    try {
      const [logFile, coreFile] = [log.input.files?.[0], core.input.files?.[0]];
      let parsed;
      if (given) {
        if (given.text.length > MAX_LOG_BYTES) throw new Error(`This log is too large; Studio reads logs under ${MAX_LOG_BYTES} bytes.`);
        parsed = parseDiagnostics({ rrmodsLog: given.text, origin: given.origin });
      } else {
        if (!logFile && !coreFile) throw new Error("Choose at least one RRMODS log.");
        parsed = parseDiagnostics({ log: await readLocalLog(logFile), rrmodsLog: await readLocalLog(coreFile) });
      }
      const resultText = parsed.loader.lines.length ? describeResult(parsed.result, { attempt: parsed.loader, rows: await rows }) : "";
      if (current !== revision) return report; // other files were chosen meanwhile
      report = parsed;
      renderSummary(summary, report, resultText);
      markdown = exportBugReport(report, { resultText });
      preview.textContent = markdown;
      reportDetails.hidden = false;
      output.textContent = "Review the redacted Markdown preview before downloading.";
      save.disabled = false;
    } catch (error) {
      if (current !== revision) return report;
      clear();
      output.textContent = error.message;
    }
    return report;
  }

  analyze.addEventListener("click", run);
  save.addEventListener("click", () => {
    if (report) download(report.simulated ? "rrmods-emulator-report.md" : "rrmods-bug-report.md", markdown, "text/markdown;charset=utf-8");
  });
  const root = el("section", { class: "panel tool-panel", dataset: { rrmodsDiagnostics: "" } }, [
    el("h2", { text: "RRMODS diagnostics" }),
    el("p", { text: "Choose log.txt and rrmods_log.txt from the same RRMODS_LOG/attempt-N folder, the one with the highest number. Files are read locally; this is not a hardware test." }),
    log.label, core.label, handed,
    el("div", { class: "button-row" }, [analyze, save]),
    output, summary, reportDetails,
  ]);
  container.append(root);
  return {
    element: root,
    getReport: () => report,
    /** Analyse rrmods_log.txt text handed over by Studio. source: "simulator" (default) or "player". */
    loadLog(text, { source = "simulator" } = {}) {
      log.input.value = "";
      core.input.value = "";
      given = { text: String(text ?? ""), origin: source === "player" ? "player" : "simulator" };
      const lines = given.text.split(/\r?\n/).filter((line) => line.trim()).length;
      handed.textContent = given.origin === "simulator"
        ? `Using the log from Studio's emulator (${lines} lines). Choose a file to check a player instead.`
        : `Using the log Studio was given (${lines} lines). Choose a file to replace it.`;
      return run();
    },
    destroy: () => root.remove(),
  };
}
