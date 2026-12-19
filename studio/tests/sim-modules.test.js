/* RRMODS' modules in the simulator: each runs its own C code, so these check
 * that Studio's player gives it what it needs, and that off means off. */
import test from "node:test";
import assert from "node:assert/strict";
import { boot, press, shift, withShift, openMenu, menuRow, turn, logged, explained, source, RELEASE, KEY, OP } from "./fixtures/sim.mjs";
import { SAMPLE_LIBRARY } from "../sim/library.js";

const ALL = "colorfx = stock\ncolorfx_bank2 = crush pitch\nmixer = on\njump = on\nwave = on\nscreen = on\nfxeq = on\nparameter = on\nflac = on\nbrowse = on\nslip = on\nstems = on\n";
const chord = (engine, ms) => {
  for (const id of [KEY.BEAT_LEFT, KEY.BEAT_RIGHT]) engine.key(id, 0, OP.DOWN);
  engine.step(ms);
  for (const id of [KEY.BEAT_LEFT, KEY.BEAT_RIGHT]) engine.key(id, 0, OP.UP);
  engine.step(30);
};

test("every module RRMODS lists starts on Studio's player with its own code", async () => {
  const engine = await boot("", { config: RELEASE });
  engine.step(3500);
  const { moduleStates, notSimulated } = engine.snapshot();
  const order = [...source("core/modules.c").matchAll(/&rrm_mod_(\w+)/g)];
  assert.equal(Object.keys(moduleStates).length, order.length);
  assert.deepEqual(notSimulated.filter((name) => name !== "flac"), [],
    "these start in the release file but Studio could not run their code; their STUDIO line in the simulator's log says what is missing (wasm/player.c)");
  const log = logged(engine);
  assert.ok(!log.some((line) => /REFUSED|refused:/.test(line)), "no stock check failed on the simulated player");
  for (const line of [/^INSTALL_OK/, /^FXTIME_READY/, /^MIX_READY/, /^JUMP ready/, /^WAVE 3-band/, /^SCREEN_READY/, /^PARAM_READY/, /^KEYS /, /^BEATX ready/, /^SLIP_CTL_READY/, /^CFX_BANKS_READY/, /^CORE_READY/]) assert.ok(log.some((text) => line.test(text)), `E12: ${line} is in the log, from the C`);
});

test("A01: decks, browser and TRACK SEARCH share one load record, and the key text follows it", async () => {
  const engine = await boot(`${ALL}browser = mods\n`);
  engine.step(300);
  const marks = () => logged(engine).filter((line) => /BROWSE_ID/.test(line)).map((line) => /deck=(\d) device kind (\d) track id (\d+)/.exec(line).slice(1).join(":"));
  assert.deepEqual(marks(), ["1:2:103", "2:2:105"], "the decks' first tracks are known at boot");
  engine.player("track-search", 1, 1);
  engine.step(1500);
  assert.equal(marks().at(-1), "2:2:106", "a track loaded without the browser");
  press(engine, KEY.BROWSE); press(engine, KEY.KNOB); press(engine, KEY.KNOB);
  press(engine, KEY.LOAD, 2);
  engine.step(1500);
  const { track } = engine.decks[1];
  assert.equal(track.title, "Afterimage");
  assert.equal(marks().at(-1), `2:2:${track.id}`);
  assert.ok(logged(engine).some((line) => /BRW_LOAD deck=2 confirmed: load record shows USB1/.test(line)));
  engine.player("track-search", 1, 1);
  engine.step(1500);
  assert.equal(marks().at(-1), `2:2:${engine.decks[1].track.id}`, "and one after a browser load");
  assert.equal(engine.screenState().decks[1].key, engine.decks[1].track.exportedKey);
});

test("A03, E03: menu = off: no menu, splash, readout or kept keys, and the press explains itself", async () => {
  const engine = await boot("", { config: `${ALL}menu = off\n` });
  engine.step(300);
  assert.equal(engine.snapshot().overlay, "none", "no splash");
  openMenu(engine);
  assert.equal(engine.snapshot().overlay, "none");
  assert.match(explained(engine).join(" "), /menu = off/);
  engine.key(KEY.INFO, 0, OP.DOWN); engine.step(500); engine.key(KEY.INFO, 0, OP.UP);
  assert.equal(engine.snapshot().overlay, "none");
  assert.ok(!logged(engine).some((line) => /^MENU/.test(line)));
  assert.equal(engine.snapshot().modules.menu, 0);
  assert.equal(engine.snapshot().modules.wave, 1, "the others run");
});

test("E03: wave, keys and colorfx off are READY, show as stock, and the menu cannot switch them", async () => {
  const engine = await boot("wave = off\nkeys = off\ncolorfx = off\n");
  engine.step(300);
  const { modules, moduleStates, settings } = engine.snapshot();
  assert.deepEqual([moduleStates.wave, moduleStates.keys, moduleStates.colorfx], [2, 2, 2], "dynamic modules start READY");
  assert.deepEqual([modules.wave, modules.keys, modules.colorfx], [0, 0, 0]);
  assert.deepEqual([settings.waveform, settings.keyNotation, settings.colorFxOn], [false, -1, false]);
  assert.equal(engine.screenState().waveform, -1);
  assert.equal(engine.screenState().decks[0].key, SAMPLE_LIBRARY.tracks[2].exportedKey);
  openMenu(engine);
  assert.ok(menuRow(engine, "Waveform"));
  press(engine, KEY.KNOB);
  assert.equal(engine.snapshot().settings.waveform, false, "PUSH does nothing");
});

test("C05, E03: browse = off: no library is read, and a screenshot is refused and explained", async () => {
  const engine = await boot("browse = off\n");
  engine.step(2000);
  withShift(engine, () => press(engine, KEY.TAG_LIST));
  engine.step(1000);
  assert.ok(!logged(engine).some((line) => /^BROWSE_|^BRW_/.test(line)));
  assert.ok(logged(engine).some((line) => /^MENU_SHOT .*rc=-1/.test(line)), "menu.c's own line");
  assert.ok(!engine.seen.some((event) => event.type === "screenshot"));
  assert.match(explained(engine).join(" "), /needs browse = on/);
});

test("a screenshot is taken by the C, up to its limit of 9 per power-on", async () => {
  const engine = await boot("browse = on\n");
  engine.step(1000);
  for (let i = 0; i < 11; i += 1) { withShift(engine, () => press(engine, KEY.TAG_LIST)); engine.step(500); }
  assert.deepEqual(engine.seen.filter((event) => event.type === "screenshot").map((event) => event.number), [1, 2, 3, 4, 5, 6, 7, 8, 9]);
  assert.ok(logged(engine).some((line) => /BROWSE_SHOT limit of 9 reached/.test(line)));
});

test("E07: the Beat FX choice follows rrfx.c: on release after 1.2 s, name only, 10 s timeout, the switch cancels", async () => {
  const engine = await boot("rrfx_select = delay\n");
  assert.equal(engine.fxView().name, "Delay", "rrfx_select is read (a name or 1 to 8)");
  chord(engine, 1185);
  press(engine, KEY.BEAT_RIGHT);
  assert.equal(engine.fxView().name, "Delay", "too short");
  for (const id of [KEY.BEAT_LEFT, KEY.BEAT_RIGHT]) engine.key(id, 0, OP.DOWN);
  engine.step(2000);
  press(engine, KEY.PAD1, 1);
  assert.ok(!logged(engine).some((line) => /SELECT_MODE_ENTER/.test(line)), "still held: nothing yet");
  for (const id of [KEY.BEAT_LEFT, KEY.BEAT_RIGHT]) engine.key(id, 0, OP.UP);
  press(engine, KEY.BEAT_RIGHT);
  const shown = engine.fxView().name;
  assert.notEqual(shown, "Delay");
  assert.doesNotMatch(shown, /\?/);
  assert.equal(engine.settings.beatFxType, 6, "only shown so far");
  engine.step(10500);
  assert.equal(engine.fxView().name, "Delay", "10 s without a press: back to what plays");
  chord(engine, 1300); press(engine, KEY.BEAT_RIGHT); chord(engine, 1300);
  assert.equal(engine.fxView().name, shown);
  assert.equal(engine.settings.beatFxType, engine.fxView().type);
  engine.player("fx-switch", 0, 1);
  engine.step(30);
  assert.equal(engine.fxView().name, "Reverb", "the switch picks a stock effect again");
});

test("E10: SHIFT + LEVEL/DEPTH runs fxtime.c: its own curve, limits and quantize, and Reverb in %", async () => {
  const engine = await boot();
  const before = engine.fxView();
  const ms = {};
  withShift(engine, () => { for (let v = 512; v <= 800; v += 16) { engine.key(KEY.LEVEL_DEPTH, 0, OP.ABSOLUTE, v); engine.step(15); ms[v] = engine.fxView().ms; } });
  const after = engine.fxView();
  assert.ok(Math.abs(ms[800] / ms[544] - 2) < 0.02, `x2 over 256 knob steps (${ms[544]} -> ${ms[800]} ms)`);
  assert.deepEqual([before.quantize, after.quantize], [true, false], "FX quantize goes off");
  assert.equal(engine.snapshot().overlay, "readout");
  engine.step(1600);
  assert.equal(engine.snapshot().overlay, "none", "the readout goes after 1.5 s");
  engine.player("fx-switch", 0, 1);
  engine.step(30);
  const percent = Number(engine.fxView().value);
  withShift(engine, () => { for (let v = 800; v <= 1023; v += 16) { engine.key(KEY.LEVEL_DEPTH, 0, OP.ABSOLUTE, v); engine.step(15); } });
  assert.equal(engine.fxView().unit, "%");
  assert.ok(Number(engine.fxView().value) > percent);
});

test("E06: SHIFT + AUX is slip.c's brake: AUX / 4, every deck with SHIFT held, both decks start at 0", async () => {
  const engine = await boot("slip = on\n");
  engine.step(300);
  assert.deepEqual([engine.settings.brake1, engine.settings.brake2], [0, 0]);
  withShift(engine, () => { engine.key(KEY.AUX_LEVEL, 0, OP.ABSOLUTE, 600); engine.step(300); }, 2);
  assert.deepEqual([engine.settings.brake1, engine.settings.brake2], [0, 600 >> 2]);
  assert.equal(engine.snapshot().overlay, "readout", "BRAKE D2");
  shift(engine, true, 1); shift(engine, true, 2);
  engine.key(KEY.AUX_LEVEL, 0, OP.ABSOLUTE, 512); engine.step(300);
  shift(engine, false, 1); shift(engine, false, 2);
  assert.deepEqual([engine.settings.brake1, engine.settings.brake2], [128, 128]);
  assert.ok(Math.abs(engine.menu.brakeMs(128) - 330) <= 5 && engine.menu.brakeMs(0) === 0 && Math.abs(engine.menu.brakeMs(255) - 5540) <= 100, "the three times slip.c names");
  engine.player("play", 0);
  engine.step(150);
  const { spin } = engine.decks[0];
  assert.ok(spin > 0.4 && spin < 0.7, `half way down after 150 ms (${spin})`);
});

test("E09: slip, reverse, stems, MIC/AUX routing, PARAMETER and FX EQ all answer", async () => {
  const engine = await boot(ALL);
  engine.step(1000);
  const deck = engine.decks[0];
  withShift(engine, () => press(engine, KEY.CUE_MEMORY, 1));
  assert.equal(deck.slip, true);
  shift(engine, true);
  engine.key(KEY.CUE_DELETE, 1, OP.DOWN);
  const at = deck.positionMs;
  engine.step(600);
  assert.ok(deck.positionMs < at, "plays backwards");
  engine.key(KEY.CUE_DELETE, 1, OP.UP); shift(engine, false); engine.step(15);
  assert.ok(Math.abs(deck.positionMs - at - 615) < 40, "and goes on where it would have been");
  shift(engine, true); engine.key(KEY.CUE_DELETE, 1, OP.DOWN);
  engine.step(8 * deck.analysis.beatMs + 60);
  assert.equal(deck.reverse, false, "a slip reverse ends by itself after 8 beats");
  engine.key(KEY.CUE_DELETE, 1, OP.UP); shift(engine, false); engine.step(15);

  engine.key(KEY.BEAT_LOOP, 1, OP.DOWN); engine.step(600); engine.key(KEY.BEAT_LOOP, 1, OP.UP); engine.step(15);
  press(engine, KEY.PAD1, 1);
  assert.equal(engine.snapshot().decks[0].stems & 3, 3, "stems pads on, vocal muted");
  assert.equal(deck.padMode, "hot-cue", "stemctl puts the pad mode back");
  assert.equal(deck.loop, null, "and the pad did not reach the player");

  withShift(engine, () => { engine.player("fx-channel", 0, 0); engine.step(15); });
  assert.equal(engine.fxView().channel, "MIC");
  withShift(engine, () => { engine.player("fx-channel", 0, 1); engine.step(15); });
  assert.equal(engine.fxView().channel, "AUX");
  engine.player("fx-channel", 0, 2); engine.step(15);
  assert.equal(engine.fxView().channel, "MASTER");

  engine.key(KEY.AUX_LEVEL, 0, OP.ABSOLUTE, 900); engine.step(200);
  engine.player("mic-high", 0, 900); engine.step(200);
  assert.ok(logged(engine).some((line) => /^PARAM_KNOB .*amount=\+0\.[5-9]/.test(line)));
  assert.ok(logged(engine).some((line) => /^FXEQ knob: mic OFF .*high \+[1-9]/.test(line)));
  assert.match(explained(engine).join(" "), /PARAMETER: .*FX EQ: /);
});

test("jump.c's pages 3 and 4: the light, SHIFT + pad and another mode leave them", async () => {
  const engine = await boot("jump = on\n");
  engine.step(300);
  const page = () => engine.snapshot().decks[0].jumpPage;
  for (let i = 0; i < 4; i += 1) press(engine, KEY.BEAT_JUMP, 1);
  assert.equal(page(), 4);
  withShift(engine, () => press(engine, KEY.PAD1 + 1, 1));
  assert.ok(page() < 3, "SHIFT + pad turns the page off (jump.c)");
  press(engine, KEY.HOT_CUE, 1);
  assert.equal(engine.snapshot().decks[0].padMode, "hot-cue");
});

test("holding a Color FX button 1 s switches the bank; colorfx.c reads the key itself", async () => {
  const engine = await boot("colorfx = stock\ncolorfx_bank2 = crush pitch\ncolorfx_bank3 = sweep noise\n");
  engine.step(500);
  engine.key(KEY.COLOR_NOISE, 1, OP.DOWN); engine.step(1100); engine.key(KEY.COLOR_NOISE, 1, OP.UP);
  assert.equal(engine.settings.colorFxBank, 2);
  assert.ok(logged(engine).some((line) => /^CFX_BANK_HOLD NOISE -> bank 3/.test(line)));
});

test("wave_overview = off keeps the stock overview", async () => {
  const picture = async (lines) => {
    const { Waveforms, OVERVIEW_SIZE } = await import("../sim/wave.js");
    globalThis.ImageData ??= class { constructor(w, h) { this.data = new Uint8ClampedArray(w * h * 4); } };
    const engine = await boot(lines);
    engine.step(1500);
    assert.equal(OVERVIEW_SIZE.w, 300);
    return new Waveforms(engine.menu).overview(0).data.join();
  };
  const on = await picture("wave = on\n");
  assert.notEqual(await picture("wave = on\nwave_overview = off\n"), on);
  assert.equal(await picture("wave = on\nwave_overview = off\n"), await picture("wave = off\n"));
});

test("setter lines in the log come from the modules (E12)", async () => {
  const engine = await boot("wave = on\n");
  openMenu(engine);
  menuRow(engine, "Waveform"); press(engine, KEY.KNOB);
  menuRow(engine, "Keys"); press(engine, KEY.KNOB); turn(engine, 1); press(engine, KEY.KNOB);
  engine.step(100);
  const log = logged(engine);
  assert.ok(log.some((line) => /^MENU_WAVE/.test(line)) && log.some((line) => /^KEYS notation ->/.test(line)), log.slice(-8).join("\n"));
});
