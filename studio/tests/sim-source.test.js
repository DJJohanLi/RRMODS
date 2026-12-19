/* Facts the simulator's JavaScript copies from the C source or its tables. A
 * test here fails only when a person has to change something, and says what. A
 * new module, setting or menu row does not: it is shown with RRMODS' own text,
 * and the test leaves a note. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { boot, bundled, source, KEY, OP } from "./fixtures/sim.mjs";
import { KNOWN_MODULES } from "../sim/module-notes.js";
import { ROW_HELP, GESTURES, LESSONS } from "../sim/hints.js";
import { PROGRAMS } from "../js/lessons.js";
import { Waveforms, OVERVIEW_SIZE } from "../sim/wave.js";
import { WAVE, LANES } from "../sim/screen.js";
import { PAD_MODE_KEYS } from "../sim/engine.js";

const REBUILD = "run `sh wasm/build-menu.sh` in studio/ and keep the new wasm/menu.wasm with the change";

test("menu.wasm knows every module in source/src/core/modules.c; a module Studio has no help for is only noted", async (t) => {
  const engine = await boot();
  const order = [...source("core/modules.c").matchAll(/&rrm_mod_(\w+)/g)].map(([, variable]) => variable);
  assert.equal(engine.menu.modules.length, order.length, `menu.wasm was built before a module was added or removed: ${REBUILD}`);
  for (const name of engine.menu.modules) {
    if (!KNOWN_MODULES.has(name)) t.diagnostic(`${name}: unsimulated or without help. Simulate lists it with RRMODS' own text. Nothing to do; a demo in sim/hints.js GESTURES is optional.`);
  }
});

test("a menu row without help is only noted; every row shows its own label", async (t) => {
  const engine = await boot();
  const rows = engine.menu.menuRows(0);
  assert.ok(rows.length > 10 && rows.every(Boolean));
  const labels = /LABEL\[IT_N\]\s*=\s*\{([^}]*)\}/.exec(source("mods/menu/menu.c"))?.[1].match(/"[^"]*"/g).map((label) => JSON.parse(label));
  if (labels) assert.deepEqual(rows, labels, `menu.c's rows changed after menu.wasm was built: ${REBUILD}`);
  for (const label of rows) if (!(label in ROW_HELP)) t.diagnostic(`${label}: no sentence in sim/hints.js ROW_HELP (optional)`);
  for (const label of Object.keys(ROW_HELP)) if (!rows.includes(label)) t.diagnostic(`${label}: sim/hints.js ROW_HELP has a sentence for a row that is gone (can be deleted)`);
});

test("key IDs in sim/input.js are the player's: input.h, rrfx.c and colorfx.c", () => {
  const header = Object.fromEntries([...source("platform/input.h").matchAll(/#define RRP_(KEY|OP)_(\w+)\s+(0x[0-9a-f]+|\d+)u/gi)]
    .map(([, kind, name, value]) => [`${kind}_${name}`, Number(value)]));
  const ALIAS = { AUX_LEVEL: "AUXLV", LEVEL_DEPTH: "LVDEPTH", SOURCE_FIRST: "SRC_FIRST", SOURCE_LAST: "SRC_LAST" };
  const elsewhere = { BEAT_LEFT: "mods/rrfx/rrfx.c", BEAT_RIGHT: "mods/rrfx/rrfx.c", COLOR_ECHO: "mods/colorfx/colorfx.c", COLOR_PITCH: "mods/colorfx/colorfx.c", COLOR_NOISE: "mods/colorfx/colorfx.c", COLOR_FILTER: "mods/colorfx/colorfx.c" };
  for (const [name, value] of Object.entries(KEY)) {
    if (elsewhere[name]) { assert.match(source(elsewhere[name]), new RegExp(`0x${value.toString(16)}`, "i"), `KEY.${name} is not in ${elsewhere[name]} any more: correct sim/input.js`); continue; }
    const cName = ALIAS[name] || name;
    const hit = header[`KEY_${cName}`] ?? header[`KEY_${cName.replace(/_/g, "")}`];
    assert.equal(hit, value, `KEY.${name} in sim/input.js should be RRP_KEY_${cName} from input.h`);
  }
  for (const name of ["DOWN", "HOLD", "UP", "CANCEL", "TURN"]) assert.equal(OP[name], header[`OP_${name}`], `OP.${name} in sim/input.js`);
});

test("the holds the demos wait for are the modules' own", async () => {
  const { HOLD_MS } = await import("../sim/engine.js");
  const read = (path, name) => Number(new RegExp(`#define ${name}\\s+(\\d+)`).exec(source(path))[1]);
  assert.equal(HOLD_MS.beatChord, read("mods/rrfx/rrfx.c", "HOLD_MS"), "sim/engine.js HOLD_MS.beatChord");
  assert.equal(HOLD_MS.colorBank, read("mods/colorfx/colorfx.c", "BANK_HOLD_MS"), "sim/engine.js HOLD_MS.colorBank");
});

test("menu.wasm exports every C function the simulator calls", () => {
  const exported = new Set(WebAssembly.Module.exports(bundled).map((entry) => entry.name));
  const called = new Set();
  for (const file of fs.readdirSync(new URL("../sim/", import.meta.url)).filter((name) => name.endsWith(".js"))) {
    const text = fs.readFileSync(new URL(`../sim/${file}`, import.meta.url), "utf8");
    for (const [, name] of text.matchAll(/\b(?:api|exports|x)\.(studio_\w+)/g)) called.add(name);
  }
  assert.ok(called.size > 40);
  assert.deepEqual([...called].filter((name) => !exported.has(name)), [], REBUILD);
});

test("tables read from the C build: settings, Beat FX names, brake steps", async () => {
  const { menu, settings } = await boot();
  assert.ok(["beatFxType", "keyNotation", "browserMods", "brake1", "brake2"].every((name) => menu.settingNames.includes(name)));
  assert.deepEqual(Object.keys(settings), menu.settingNames);
  assert.equal(menu.rrfxNames.length, 9, "type 0 plus the eight effects");
  assert.ok(menu.brakeSteps.length > 5 && menu.brakeSteps.every((step, i, all) => !i || (step > all[i - 1] && menu.brakeMs(step) >= menu.brakeMs(all[i - 1]))), "brake times rise");
});

test("screen geometry matches the C painter (screen_host.c)", async () => {
  const waveforms = new Waveforms((await boot()).menu);
  assert.deepEqual([WAVE.w, WAVE.h], [waveforms.width, waveforms.height]);
  assert.deepEqual(LANES.centres, waveforms.centers);
  assert.equal(LANES.extent, waveforms.extent);
  assert.deepEqual([OVERVIEW_SIZE.w, OVERVIEW_SIZE.h], ["OV_WIDTH", "OV_HEIGHT"].map((name) => Number(new RegExp(`#define ${name}\\s+(\\d+)`).exec(fs.readFileSync(new URL("../wasm/screen_host.c", import.meta.url), "utf8"))[1])));
});

test("Hints and lessons point at lessons and controls that exist", async (t) => {
  const { menu } = await boot();
  for (const gesture of GESTURES) if (!menu.modules.includes(gesture.module)) t.diagnostic(`${gesture.title}: module ${gesture.module} is gone, so Hints leaves it out (can be deleted)`);
  for (const [id] of LESSONS) assert.ok(PROGRAMS[id], `Hints links lesson ${id}, which js/lessons.js does not have`);
  for (const gesture of GESTURES) if (gesture.lesson) assert.ok(PROGRAMS[gesture.lesson], `${gesture.title}: lesson ${gesture.lesson}`);
  /* Every control a lesson highlights is a data-control name the panel builds:
   * a string literal there (numbers stand for ${channel} and ${pad}), or a
   * browse-section label, which the panel lower-cases. */
  const source = ["../sim/controller.js", "../sim/controls.js", "../sim/engine.js"].map((file) => fs.readFileSync(new URL(file, import.meta.url), "utf8")).join("\n");
  const tokens = new Set(source.match(/["'`][^"'`\n]*["'`]/g).flatMap((literal) => literal.slice(1, -1).replace(/\$\{[^}]*\}/g, "").split(/\s+/)));
  for (const mode of Object.keys(PAD_MODE_KEYS)) tokens.add(`${mode}-`);
  for (const name of new Set(Object.values(PROGRAMS).flat().flatMap((step) => step.controls))) {
    assert.ok(tokens.has(name.replace(/\d+/g, "")) || source.includes(`btn("${name.toUpperCase()}"`), `lesson control ${name} is on the panel`);
  }
});
