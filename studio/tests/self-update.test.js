/* Studio follows the repository: a made-up module, its settings, a module that is only
 * in the C source, a README section and a RESULT, added to a temporary copy, reach
 * Configure, Install, Learn, Discover and Diagnose with no Studio edit.
 * tests/browser/self-update.mjs checks the same copy on the page. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { parseConfig } from "../js/config.js";
import { settingDetails, parseReadme } from "../js/config-details.js";
import { derivedWarnings, deriveSetting, extraKeys, offeredValues } from "../js/config-derived.js";
import { SOURCE_ONLY_KEYS, fileNotes } from "../js/config-groups.js";
import { installProblem } from "../js/config-install.js";
import { loadSourceSettings, parseSource } from "../js/config-source.js";
import { parseDiagnostics } from "../js/diagnostics-parse.js";
import { describeResult, readmeResults } from "../js/diagnostics-results.js";
import { otherFeatures } from "../js/features.js";
import { learnIndex } from "../js/readme.js";
import { addMadeUpFeature, copySite } from "./fixtures/site-copy.mjs";
import { REPO_ROOT } from "./static-server.mjs";

const site = copySite();
test.after(() => site.remove());
addMadeUpFeature(site.root);
const read = (name) => fs.readFileSync(path.join(site.root, name), "utf8");
/** Studio's own fetches, answered from the copy. */
const fetchImpl = async (url) => {
  const file = path.join(site.root, path.relative(REPO_ROOT, fileURLToPath(url)));
  return fs.existsSync(file) ? { ok: true, status: 200, text: async () => fs.readFileSync(file, "utf8") } : { ok: false, status: 404 };
};
const config = read("source/config/RRMODS.txt");
const readme = read("README.md");
const notes = fileNotes(config);
const source = await loadSourceSettings(fetchImpl);
const spec = (key) => deriveSetting(key, { note: notes.get(key), source: source.get(key) });

test("Configure offers a new module and its settings with type, choices, default and help", () => {
  const keys = extraKeys({ notes, source });
  for (const key of ["looper", "looper_size", "looper_mix", "looper_debug", "phaser"]) assert.ok(keys.includes(key), key);
  for (const key of SOURCE_ONLY_KEYS) assert.ok(!keys.includes(key), `${key} stays hidden`);
  const pick = ({ type, values, min, max, fallback, section, label }) => ({ type, values, min, max, fallback, section, label });
  assert.deepEqual(pick(spec("looper")), { type: "boolean", values: [], min: null, max: null, fallback: "on", section: "Looper", label: "Loop roll" });
  assert.deepEqual(pick(spec("looper_size")), { type: "select", values: ["short", "medium", "long"], min: null, max: null, fallback: null, section: "Looper", label: "Loop length" });
  assert.deepEqual(pick(spec("looper_mix")), { type: "integer", values: [], min: 0, max: 100, fallback: "40", section: "Looper", label: "How much of the loop you hear" });
  assert.match(spec("looper").description, /hold a pad to repeat/);
  // Off by default and only in the C source: under Advanced, and said to be experimental.
  assert.deepEqual([spec("phaser").type, spec("phaser").fallback, spec("phaser").group], ["boolean", "off", "advanced"]);
  assert.match(spec("phaser").description, /^A phaser on the mic\. .*may be experimental/);
  const details = settingDetails("looper", { readme: parseReadme(readme), note: notes.get("looper"), value: "on", derived: spec("looper") });
  assert.equal(details.find((item) => item.link).link.route, "learn/manual/loop-roll");
  assert.match(details.find((item) => item.label === "If the line is missing").text, /uses "on"/);
});

test("a value the comments do not name warns, but never stops an install; known settings stay strict", () => {
  const changed = config.replace("looper_size = medium", "looper_size = huge").replace("looper_mix = 40", "looper_mix = 400").replace(/^cpu_log.*$/m, "");
  const specs = new Map(["looper", "looper_size", "looper_mix"].map((key) => [key, spec(key)]));
  assert.deepEqual(derivedWarnings(parseConfig(changed), specs).map((item) => item.key), ["looper_size", "looper_mix"]);
  assert.deepEqual(derivedWarnings(parseConfig(config), specs), []);
  assert.equal(installProblem("looper = on\nlooper_size = huge\n"), "", "a file whose only module is a new one is fine");
  assert.match(installProblem("looper = on\nmenu_alpha = 999\n"), /menu_alpha|0-255/);
});

test("the derivation reads the comment styles RRMODS.txt uses, and no more than they say", () => {
  assert.deepEqual(offeredValues("Which one: left / centre", "x", "left"), ["left", "centre"]);
  assert.deepEqual(offeredValues("mode = a / b. size = c / d", "size", "c"), ["c", "d"]);
  assert.deepEqual(offeredValues("Uses SHIFT / MENU and 1/2 speed", "x", "on"), []);
  assert.equal(deriveSetting("x", { note: { help: "Jump 16 to 32 beats", value: "on", section: "" } }).type, "boolean", "a range needs a number as the value");
  assert.equal(deriveSetting("x", { note: { help: "A name", value: "some text", section: "" } }).type, "text");
  assert.equal(deriveSetting("x").type, "text");
  assert.equal(parseSource({ "a.c": "/* nothing */" }).size, 0);
});

test("without the C source Configure only loses the experimental rows", async () => {
  assert.equal((await loadSourceSettings(async () => ({ ok: false, status: 404 }))).size, 0);
  assert.ok(extraKeys({ notes, source: new Map() }).includes("looper"));
});

test("Learn, Discover and the manual's settings show the new section", () => {
  const card = learnIndex(readme).flatMap((group) => group.cards).find((item) => item.id === "loop-roll");
  assert.equal(card.summary, "Hold a pad to repeat the last beats. Let go to carry on.");
  assert.deepEqual(card.how, [{ name: "Loop roll", how: "SHIFT + hold a pad" }]);
  assert.ok(otherFeatures(readme).some((item) => item.id === "loop-roll"));
});

test("Diagnose shows the new module's state, its RESULT and its failure lines", () => {
  const log = (state, more = "") => `1000 tid=2 rrmods v9.9.9 (v9.9.9) loaded pid=2 is_msg_thread=0\n1001 tid=2 MODULE looper ${state}\n1002 tid=2 CORE_READY\n${more}`;
  const ready = parseDiagnostics({ rrmodsLog: log("ON", "2000 tid=2 LOOPER could not find the beat\n") });
  assert.equal(ready.latestModules.looper.state, "ON");
  assert.deepEqual(ready.issues.map((issue) => issue.level), ["unrecognised"]);
  assert.equal(ready.summary.severity, "info");
  assert.equal(parseDiagnostics({ rrmodsLog: log("REFUSED (player left stock for this module)") }).summary.severity, "error");
  assert.equal(parseDiagnostics({ rrmodsLog: log("WAITING") }).latestModules.looper.state, "WAITING", "a new state word is kept as written");
  if (/^\|\s*RESULT\s*\|/m.test(readme)) assert.equal(describeResult("LOOPER_WAIT", { rows: readmeResults(readme) }), "The looper waits for a beat.");
});
