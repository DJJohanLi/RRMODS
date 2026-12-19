/* Diagnose: which start a log is about, what it proves, and what it may not claim.
 * Fixtures follow the formats in source/src/loader/autoexec.in.sh, rbp_inject.c and
 * core/rrm_core.c, with made-up paths. Line meanings are in diagnostics-lines.test.js. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { NOT_SIMULATED, SIMULATOR_LABEL, parseDiagnostics, shown } from "../js/diagnostics-parse.js";
import { exportBugReport } from "../js/diagnostics-report.js";

const HEAD = ["RRMODS=1.1.0 BUILD=v1.1.0", "USB=/media/usb0/XDJ", "UPTIME=412.08", "SETTING rrfx = on", "SETTING menu = on", "RBP_IDENTITY=OK", "RBP_PID=812"];
const INJECTED = [
  "LIBDL_IDENTITY=OK", "RBP_STATE_BEFORE=S", "STAGED=OK", "RBP_INJECT=attaching pid=812", "RBP_INJECT=attached_and_stopped",
  "RBP_INJECT=dlopen_returned handle=00a1b2c3", "RBP_INJECT=detached", "RESULT=INJECT_OK handle=00a1b2c3", "INJECTOR_RC=0",
  "RBP_PID_AFTER=812", "RBP_STATE_AFTER=S",
];
/** A first insert: the loader injects, then looks for CORE_READY. */
const firstInsert = (coreLine, modules = [], result = "LOADED") => [...HEAD, ...INJECTED, coreLine, ...modules, ...(result ? [`RESULT=${result}`] : [])].join("\n");
/** A later insert in the same power-on: the library is already in the player. */
const reinsert = (uptime, result = "LOADED") => [...HEAD, "UILIB=ALREADY_LOADED", `RESULT=${result}`].join("\n").replace("412.08", uptime);
/** rrmods_log.txt of one power-on whose core started at ms. */
const coreLog = (ms, { ready = true, modules = ["MODULE rrfx ON"], pid = 812, version = "v1.1.0", last = null, more = [] } = {}) => [
  `${ms} tid=812 rrmods ${version} (${version}) loaded pid=${pid} is_msg_thread=0`,
  ...modules.map((line) => `${ms + 5} tid=812 ${line}`),
  ...(ready ? [`${ms + 90} tid=812 CORE_READY`] : []),
  ...more.map((line) => `${ms + 100} tid=830 ${line}`),
  ...(last === null ? [] : [`${last} tid=830 MEM player rss 167 MB (peak 170 MB), free 234 MB, cache 65 MB, buffers 0 MB -> available about 299 MB`]),
].join("\n");

test("a good first insert reads as loaded, from log.txt alone and with its core log", () => {
  const modules = ["MODULE rrfx ON", "MODULE colorfx READY", "MODULE mixer OFF"];
  for (const rrmodsLog of ["", coreLog(414_200, { modules })]) {
    const report = parseDiagnostics({ log: firstInsert("CORE=READY", modules), rrmodsLog });
    assert.equal(report.coreReady, true);
    assert.equal(report.result, "LOADED");
    assert.equal(report.injection.ok, true);
    assert.deepEqual([report.version, report.build, report.firmware], ["1.1.0", "v1.1.0", "1.08"]);
    assert.equal(report.latestModules.colorfx.state, "READY");
    assert.deepEqual([report.summary.severity, report.summary.status], ["ok", "Loaded; core ready"]);
    assert.deepEqual(report.notes, []);
    assert.doesNotMatch(exportBugReport(report), /\/media\/usb0/, "paths are redacted");
  }
});

test("A02: an older core start never confirms a later failed attempt", () => {
  const log = firstInsert("CORE=NOT_CONFIRMED_SEE_rrmods_log");
  const alone = parseDiagnostics({ log });
  assert.deepEqual([alone.coreReady, alone.summary.severity, alone.summary.status], [false, "error", "Core startup not confirmed"]);
  // The same attempt's own core log does confirm it: the core was slower than the loader's 1 s look.
  const own = parseDiagnostics({ log, rrmodsLog: coreLog(414_200) });
  assert.equal(own.link.status, "same");
  assert.equal(own.coreReady, true);
  // A core log that started long before this attempt is from another start.
  const old = parseDiagnostics({ log, rrmodsLog: coreLog(90_000, { modules: ["MODULE stems ON"] }) });
  assert.equal(old.link.status, "different");
  assert.equal(old.coreReady, false);
  assert.equal(old.summary.status, "Core startup not confirmed");
  assert.deepEqual(old.modules, [], "its modules are not this attempt's");
  assert.match(old.notes.join(" "), /not from the same attempt.*started before this attempt/);
  // Without times nothing ties them together, so it is not a success either.
  const unproven = parseDiagnostics({ log: log.replace("UPTIME=412.08\n", ""), rrmodsLog: coreLog(414_200) });
  assert.equal(unproven.link.status, "unknown");
  assert.deepEqual([unproven.coreReady, unproven.summary.severity], [false, "warning"]);
  assert.match(exportBugReport(unproven), /Core ready: \*\*not confirmed\*\*/);
});

test("A02: a different version, process or a stale copy is left out, and said so", () => {
  const log = firstInsert("CORE=READY");
  const version = parseDiagnostics({ log, rrmodsLog: coreLog(414_200, { version: "v1.0.0" }) });
  assert.equal(version.version, "1.1.0");
  assert.match(version.notes[0], /RRMODS 1\.1\.0 \(v1\.1\.0\), rrmods_log\.txt from 1\.0\.0/);
  assert.deepEqual([version.coreReady, version.summary.severity], [true, "warning"], "the loader's own CORE=READY stands, but not as a clean ok");
  assert.equal(parseDiagnostics({ log, rrmodsLog: coreLog(414_200, { pid: 640 }) }).link.status, "different");
  const late = parseDiagnostics({ log: reinsert("5000.00"), rrmodsLog: coreLog(414_200, { last: 900_000 }) });
  assert.match(late.link.reason, /ends 68 min before this attempt/);
});

test("A02: a re-insert is ready only with a core log from the same power-on", () => {
  const alone = parseDiagnostics({ log: reinsert("900.00") });
  assert.deepEqual([alone.summary.severity, alone.coreReady], ["info", false]);
  assert.match(alone.summary.status, /Already loaded/);
  const same = parseDiagnostics({ log: reinsert("900.00"), rrmodsLog: coreLog(414_200, { last: 870_000 }) });
  assert.deepEqual([same.summary.severity, same.summary.status, same.coreReady], ["ok", "Already loaded; core ready", true]);
  const neverReady = parseDiagnostics({ log: reinsert("900.00"), rrmodsLog: coreLog(414_200, { ready: false, last: 870_000 }) });
  assert.deepEqual([neverReady.summary.severity, neverReady.coreReady], ["warning", false]);
  const other = parseDiagnostics({ log: reinsert("900.00"), rrmodsLog: coreLog(1_200_000) });
  assert.deepEqual([other.link.status, other.summary.severity, other.coreReady], ["different", "warning", false]);
});

test("A02: several starts in one file: only the last one counts", () => {
  const rrmodsLog = `${coreLog(400_000, { modules: ["MODULE wave ON"] })}\n${coreLog(90_000, { ready: false, modules: ["MODULE rrfx ON"] })}\n`;
  const report = parseDiagnostics({ rrmodsLog });
  assert.equal(report.core.starts, 2);
  assert.equal(report.coreReady, false, "the first start's CORE_READY is not the second's");
  assert.deepEqual(Object.keys(report.latestModules), ["rrfx"]);
  assert.match(report.notes[0], /holds 2 starts/);
  // A clock that goes back is another boot, even when its first line is missing.
  const cut = parseDiagnostics({ rrmodsLog: `${coreLog(400_000)}\n2000 tid=9 SETTINGS_CHANGED\n` });
  assert.deepEqual([cut.core.starts, cut.coreReady], [2, false]);
  assert.match(cut.notes.join(" "), /beginning of the last start is not in/);
  const attempts = parseDiagnostics({ log: `${firstInsert("CORE=READY")}\n${HEAD.slice(0, 3).join("\n")}\nRESULT=RBP_IDENTITY_REFUSED\n` });
  assert.deepEqual([attempts.summary.status, attempts.coreReady, attempts.injection.ok], ["Load failed: RESULT=RBP_IDENTITY_REFUSED", false, false]);
});

test("a log that stops early, or a load that failed after the core started, is never a clean success", () => {
  const cut = parseDiagnostics({ log: [...HEAD, ...INJECTED.slice(0, 8)].join("\n") });
  assert.deepEqual([cut.result, cut.summary.severity, cut.summary.status], ["unknown", "error", "This attempt did not finish"], "INJECT_OK is the injector's RESULT, not the loader's");
  const waiting = parseDiagnostics({ log: firstInsert("CORE=READY", [], null) });
  assert.deepEqual([waiting.summary.severity, waiting.summary.status], ["warning", "Core ready, but log.txt stops early"]);
  const crashed = parseDiagnostics({ log: firstInsert("", [], "RBP_PID_CHANGED_CHECK_LOG"), rrmodsLog: coreLog(414_200) });
  assert.deepEqual([crashed.coreReady, crashed.summary.severity], [false, "error"]);
  assert.match(exportBugReport(crashed), /Core ready: \*\*not confirmed\*\*/);
});

test("a Beat FX choice that failed is not reported as a failed load", () => {
  const report = parseDiagnostics({ log: firstInsert("CORE=READY", ["MODULE rrfx ON"], "REQUEST_NOT_PICKED_UP") });
  assert.deepEqual([report.coreReady, report.summary.severity], [true, "warning"]);
  assert.match(report.summary.status, /^Loaded; the Beat FX choice/);
  assert.match(parseDiagnostics({ log: [...HEAD.slice(0, 5), "RESULT=RRFX_SELECT_INVALID_USE_1_TO_8_OR_A_NAME"].join("\n") }).summary.status, /^Load stopped/);
});

test("bug 3: MODULE <name> and later NOT STARTED is parsed as a failure", () => {
  const rrmodsLog = coreLog(414_200, { modules: [
    "MODULE rrfx ON", "MODULE wave REFUSED (player left stock for this module)", "MODULE observe and later NOT STARTED: more than 16 modules",
  ] });
  const report = parseDiagnostics({ log: firstInsert("CORE=READY"), rrmodsLog });
  assert.equal(report.latestModules.observe.state, "NOT STARTED");
  assert.equal(report.latestModules.observe.andLater, true);
  assert.equal(report.latestModules.wave.state, "REFUSED");
  assert.deepEqual([report.summary.severity, report.summary.status], ["error", "2 modules refused or not started"]);
  assert.match(exportBugReport(report), /observe.*NOT STARTED \(and later modules\)/);
});

test("injection alone is not readiness; only formats the source emits are parsed", () => {
  const injected = parseDiagnostics({ log: "RRMODS=1.1.0 BUILD=v1.1.0\nRESULT=INJECT_OK handle=1\nRESULT=LOADED\n" });
  assert.deepEqual([injected.injection.ok, injected.coreReady, injected.summary.severity], [true, false, "error"]);
  const report = parseDiagnostics({ log: "FIRMWARE=2.00\nHARDWARE=XDJ-XZ\nCORE=READY_OR_NOT\n" });
  assert.deepEqual([report.firmware, report.coreReady, "hardware" in report], ["unknown", false, false]);
});

test("E05: the settings the player received come from the loader's SETTING lines", () => {
  const report = parseDiagnostics({
    log: firstInsert("CORE=READY").replace("RBP_IDENTITY", "REQUESTED_TYPE=7(Spiral)\nRBP_IDENTITY"),
    rrmodsLog: coreLog(414_200, { more: ["SETTINGS_CHANGED"] }),
  });
  assert.deepEqual(report.settings.map((item) => item.setting), ["rrfx = on", "menu = on"]);
  assert.equal(report.requestedType.value, "7(Spiral)");
  assert.equal(report.settingsChanged, 1);
  const markdown = exportBugReport(report);
  assert.match(markdown, /## Settings the loader copied\n\n- rrfx = on\n- menu = on\n- Beat FX asked for: 7\(Spiral\)/);
});

const SIMULATED = fs.readFileSync(new URL("./fixtures/simulator-rrmods_log.txt", import.meta.url), "utf8");

test("a simulated log reads as a normal start, labelled as the simulator", () => {
  const report = parseDiagnostics({ rrmodsLog: SIMULATED, origin: "simulator" });
  assert.deepEqual([report.simulated, report.coreReady, report.summary.severity, report.summary.status], [true, true, "ok", "Simulated: core ready"]);
  assert.ok(report.summary.message.includes(SIMULATOR_LABEL));
  assert.deepEqual(Object.fromEntries(Object.values(report.latestModules).map((m) => [m.name, m.state])),
    { rrfx: "ON", colorfx: "ON", wave: "ON", menu: "ON", mixer: "OFF", stemprobe: "OFF" });
  assert.deepEqual(report.issues, [], "module states and CORE_READY are not issues");
});

test("a simulated log has no loader, injection, firmware, CPU or RAM lines, and says so", () => {
  const report = parseDiagnostics({ log: "RESULT=RBP_IDENTITY_REFUSED\n", rrmodsLog: SIMULATED, origin: "simulator" });
  assert.equal(report.loader.lines.length, 0, "a loader log never mixes with a simulated one");
  assert.equal(shown(report, report.firmware), NOT_SIMULATED);
  assert.equal(shown(report, report.memory.value), NOT_SIMULATED);
  assert.equal(shown(report, report.version), "1.1.0", "what the log does say is kept");
  const markdown = exportBugReport(report);
  assert.match(markdown, /From Studio's emulator \(simulated player\)/);
  assert.match(markdown, /Injection succeeded: \*\*not part of a simulated log\*\*/);
  for (const title of ["Firmware identity", "CPU", "Memory"]) assert.match(markdown, new RegExp(`### ${title}\\n\\nnot part of a simulated log`));
  assert.match(markdown, /- log\.txt: not part of a simulated log/);
  assert.doesNotMatch(markdown, /RBP_IDENTITY=OK only matches/);
  const player = parseDiagnostics({ rrmodsLog: SIMULATED });
  assert.equal(shown(player, player.firmware), "unknown", "the same lines from a player stay unknown where the log is silent");
  assert.match(exportBugReport(player), /Injection succeeded: \*\*unknown\*\*/);
});

test("C08: a shortened simulator log says it is incomplete and keeps its boot lines", () => {
  const lines = SIMULATED.trimEnd().split("\n");
  const rrmodsLog = [...lines.slice(0, 8), "# studio: 1200 lines omitted", ...lines.slice(8)].join("\n");
  const report = parseDiagnostics({ rrmodsLog, origin: "simulator" });
  assert.equal(report.core.omitted, 1200);
  assert.equal(report.coreReady, true);
  assert.equal(report.summary.severity, "warning", "an incomplete log is never a clean ok");
  assert.match(report.notes.join(" "), /incomplete: the emulator left out 1200 lines/);
  assert.match(exportBugReport(report), /Limit: This log is incomplete/);
  assert.equal(parseDiagnostics({ rrmodsLog: "# studio: 1 line omitted\n", origin: "simulator" }).core.omitted, 1);
});

test("a player log that reached the core's 512 KB limit says later events are missing", () => {
  const filler = "500000 tid=9 DIAG select display on stat=0x1\n".repeat(12_000);
  const report = parseDiagnostics({ rrmodsLog: `${coreLog(414_200)}\n${filler}` });
  assert.equal(report.summary.severity, "warning");
  assert.match(report.notes.join(" "), /512 KB limit/);
});
