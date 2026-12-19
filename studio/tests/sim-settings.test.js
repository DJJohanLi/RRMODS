/* The MODS menu's Settings page, through the production C: every row does what
 * it says while the player runs, off is the player's own behaviour with nothing
 * left held, and both looks of the menu show the same state. Skipped for a
 * version of RRMODS whose source has no such page. */
import test from "node:test";
import assert from "node:assert/strict";
import { boot, press, shift, withShift, openMenu, menuRow, turn, logged, bundled, hasSettingsPage, RELEASE, KEY, OP } from "./fixtures/sim.mjs";
import { createMenu } from "../sim/menu-host.js";
import { loaderSettings } from "../js/config-io.js";

const SETTINGS = 4;
const inSource = hasSettingsPage();
const skip = inSource ? false : "this version of RRMODS has no Settings page in its menu";
const start = async (lines = "", config = RELEASE) => {
  const engine = await boot("", { config: `${config}\nsplash = off\n${lines}` });
  engine.step(1500);
  return engine;
};
const state = (engine) => engine.snapshot().menu;
/* menuRow looks downwards only */
const mainRow = (engine, label) => { for (let i = 0; i < 30; i += 1) turn(engine, -1); return menuRow(engine, label); };
function openSettings(engine) {
  if (engine.snapshot().overlay !== "menu") openMenu(engine);
  assert.ok(mainRow(engine, "Settings"));
  press(engine, KEY.KNOB);
  assert.equal(state(engine).page, "settings");
}
function go(engine, label) {
  for (let i = 0; i < 40; i += 1) turn(engine, -1);
  for (let i = 0; i < 40 && state(engine).label !== label; i += 1) turn(engine, 1);
  assert.equal(state(engine).label, label);
}
const flip = (engine, label) => { go(engine, label); press(engine, KEY.KNOB); engine.step(600); return state(engine).value; };
const close = (engine) => { while (engine.snapshot().overlay === "menu") press(engine, KEY.BACK); };

test("the Settings page is in the menu exactly when it is in the source", async () => {
  const menu = await createMenu(bundled);
  assert.deepEqual([menu.menuRows(SETTINGS).length > 0, menu.menuRows().includes("Settings")], [inSource, inSource]);
});

test("every on / off row switches while the player runs, and back; Info and the log say so", { skip }, async () => {
  const engine = await start("cpu_log = on\ndebug = on\n");
  openSettings(engine);
  const rows = engine.menu.menuRows(SETTINGS);
  let switched = 0;
  for (const label of rows) {
    go(engine, label);
    const was = state(engine).value;
    if (was !== "ON") continue;
    const now = flip(engine, label);
    if (now === "ON") { assert.ok(["Splash", "Color FX banks"].includes(label), `${label} only counts in RRMODS.txt`); continue; }
    assert.equal(now, "OFF", label);
    assert.equal(flip(engine, label), "ON", label);
    switched += 1;
  }
  assert.ok(switched >= 9, `${switched} rows switched`);
  const log = logged(engine);
  for (const [, name] of log.map((line) => /^MODULE (\w+) PAUSED/.exec(line)).filter(Boolean)) assert.ok(log.includes(`MODULE ${name} ON again`), name);
  assert.ok(!rows.some((label) => /^menu$/i.test(label)), "the menu cannot switch itself off");
});

test("the Playhead row and the Settings page are one setting", { skip }, async () => {
  const engine = await start();
  openSettings(engine);
  assert.equal(flip(engine, "Playhead"), "CENTRE");
  assert.equal(engine.settings.playheadLeft, false);
  press(engine, KEY.BACK);
  assert.ok(mainRow(engine, "Playhead"));
  press(engine, KEY.KNOB); engine.step(600);
  assert.equal(engine.settings.playheadLeft, true);
  openSettings(engine); go(engine, "Playhead");
  assert.equal(state(engine).value, "LEFT");
});

test("a module that did not start stays off; a setting the file changes counts again", { skip }, async () => {
  const off = RELEASE.replace("jump = on", "jump = off");
  const engine = await start("", off);
  openSettings(engine);
  assert.equal(flip(engine, "Beat jump 3 + 4"), "OFF");
  assert.equal(engine.snapshot().moduleStates.jump, 0);
  assert.equal(flip(engine, "FX EQ"), "OFF");
  const insert = (text) => { engine.menu._write(engine.menu.api.studio_config(), loaderSettings(text), engine.menu.api.studio_config_size()); engine.step(600); };
  insert(`${off}\nsplash = off\n# another note\n`);
  assert.equal(engine.snapshot().modules.fxeq, 0, "the same fxeq line: the menu's choice stays");
  insert(`${off.replace("fxeq = on", "fxeq = off")}\nsplash = off\n`);
  assert.equal(engine.snapshot().modules.fxeq, 0);
  insert(`${off}\nsplash = off\n`);
  assert.equal(engine.snapshot().modules.fxeq, 1, "the file changed it: the file counts");
});

test("slip = off lets go of SLIP and reverse, gives the brake time back, and its keys are the player's", { skip }, async () => {
  const engine = await start();
  const [deck] = engine.decks;
  const { brake1 } = engine.settings;
  withShift(engine, () => press(engine, KEY.CUE_MEMORY, 1));
  withShift(engine, () => { engine.key(KEY.AUX_LEVEL, 0, OP.ABSOLUTE, 600); engine.step(300); });
  assert.notEqual(engine.settings.brake1, brake1);
  shift(engine, true); engine.key(KEY.CUE_DELETE, 1, OP.DOWN); engine.step(200);
  assert.deepEqual([deck.slip, deck.reverse], [true, true]);
  openSettings(engine);
  flip(engine, "SLIP and REV");
  assert.deepEqual([deck.slip, deck.reverse], [false, false]);
  const log = logged(engine).filter((line) => /^SLIP_CTL .*slip = off/.test(line));
  assert.equal(log.length, 2);
  assert.match(log[0], new RegExp(`brake value ${brake1} `));
  engine.key(KEY.CUE_DELETE, 1, OP.UP); shift(engine, false);
  close(engine);
  withShift(engine, () => press(engine, KEY.CUE_MEMORY, 1));
  assert.equal(deck.slip, false);
  openMenu(engine);
  assert.ok(!mainRow(engine, "Deck settings"), "its page is gone too");
});

test("jump = off leaves page 4, stems = off gives the full mix, and neither comes back by a pad", { skip }, async () => {
  const engine = await start();
  for (let i = 0; i < 4; i += 1) press(engine, KEY.BEAT_JUMP, 2);
  assert.equal(engine.snapshot().decks[1].jumpPage, 4);
  engine.key(KEY.BEAT_LOOP, 1, OP.DOWN); engine.step(600); engine.key(KEY.BEAT_LOOP, 1, OP.UP); engine.step(15);
  press(engine, KEY.PAD1, 1);
  assert.equal(engine.snapshot().decks[0].stems & 3, 3, "stems pads on, vocal muted");
  openSettings(engine);
  flip(engine, "Beat jump 3 + 4");
  flip(engine, "Stems");
  assert.ok(engine.snapshot().decks[1].jumpPage < 3);
  assert.equal(engine.snapshot().decks[0].stems, 0);
  close(engine);
  for (let i = 0; i < 4; i += 1) press(engine, KEY.BEAT_JUMP, 2);
  assert.ok(engine.snapshot().decks[1].jumpPage < 3);
  engine.key(KEY.BEAT_LOOP, 1, OP.DOWN); engine.step(600); engine.key(KEY.BEAT_LOOP, 1, OP.UP); engine.step(15);
  assert.equal(engine.snapshot().decks[0].stems, 0);
  openSettings(engine);
  assert.equal(flip(engine, "Stems"), "ON");
  close(engine);
  engine.key(KEY.BEAT_LOOP, 1, OP.DOWN); engine.step(600); engine.key(KEY.BEAT_LOOP, 1, OP.UP); engine.step(15);
  assert.equal(engine.snapshot().decks[0].stems & 1, 1, "on again: the track loaded all along has its stems");
});

test("mixer, fxtime, PARAMETER, FX EQ and browse off are the player's own, at once", { skip }, async () => {
  const engine = await start("eqcurve = djm600\n");
  withShift(engine, () => { engine.player("fx-channel", 0, 0); engine.step(15); });
  assert.deepEqual([engine.fxView().channel, engine.settings.eq600], ["MIC", true]);
  engine.key(KEY.AUX_LEVEL, 0, OP.ABSOLUTE, 900); engine.player("mic-high", 0, 900); engine.step(200);
  openSettings(engine);
  for (const label of ["Beat FX time", "Parameter", "FX EQ", "Mixer", "Library reader"]) assert.equal(flip(engine, label), "OFF", label);
  assert.notEqual(engine.fxView().channel, "MIC");
  const log = () => logged(engine).join("\n");
  assert.match(log(), /PARAM_LIVE off: amount=\+0\.000, stock Color FX get 0\.500/);
  assert.match(log(), /EQ.*STOCK|stock EQ/i);
  close(engine);
  const before = engine.fxView();
  withShift(engine, () => { for (let v = 512; v <= 800; v += 16) { engine.key(KEY.LEVEL_DEPTH, 0, OP.ABSOLUTE, v); engine.step(15); } });
  assert.equal(engine.fxView().ms, before.ms);
  openMenu(engine);
  for (const label of ["Mixer", "Screenshot", "Browser"]) assert.ok(!mainRow(engine, label), label);
  openSettings(engine);
  for (const label of ["Mixer", "Parameter", "Library reader"]) assert.equal(flip(engine, label), "ON", label);
  assert.equal(engine.settings.eq600, true, "the EQ as it was");
  assert.match(log(), /PARAM_LIVE on: amount=\+0\.[5-9]/);
});

test("menu_style and the see-through value count at once; a file without menu_style shows the original", { skip }, async () => {
  const engine = await start("", RELEASE.replace(/^menu_style = .*$/m, ""));
  const style = () => engine.menu._string(engine.menu.api.studio_menu_style());
  assert.equal(style(), "original");
  openSettings(engine);
  assert.equal(state(engine).label, "Menu style");
  const picture = () => engine.screenState().overlay.pixels.join();
  const first = picture();
  press(engine, KEY.KNOB); engine.step(50);
  assert.equal(style(), "professional");
  assert.notEqual(picture(), first);
  press(engine, KEY.KNOB); engine.step(50);
  assert.equal(picture(), first, "and back, to the pixel");
  go(engine, "See-through");
  press(engine, KEY.KNOB); turn(engine, -1); press(engine, KEY.KNOB); engine.step(50);
  assert.equal(engine.screenState().overlay.alpha, 235);
  assert.equal(state(engine).page, "settings", "still where it was");
});
