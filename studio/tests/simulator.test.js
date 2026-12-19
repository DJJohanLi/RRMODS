/* The simulator: the bundled menu.wasm (RRMODS' own C code) driven through
 * StudioEngine on the virtual clock: boot, the MODS menu, the browser, the
 * waveforms, STOCK, the selector, Info and the layout. See also sim-modules
 * (each RRMODS module), sim-player (the stock player), sim-replay (recordings,
 * the log), sim-source (facts copied from the C) and sim-build (the C build).
 */
import test from "node:test";
import { effectStatus } from "../sim/live-effects.js";
import assert from "node:assert/strict";
import { createMenu } from "../sim/menu-host.js";
import { SAMPLE_STATS } from "../sim/engine.js";
import { loaderSettings, withModules, beatFxRequest } from "../js/config-io.js";
import * as Deck from "../sim/deck.js";
import { SAMPLE_LIBRARY } from "../sim/library.js";
import { analyse } from "../sim/tracks.js";
import { Waveforms } from "../sim/wave.js";
import { planLayout, DESIGNS } from "../sim/layout.js";
import { boot, press, openMenu, menuRow, turn, logged, explained, bundled, RELEASE, KEY, OP } from "./fixtures/sim.mjs";

test("loader settings mirror autoexec: comments, CR and stray characters go, 40 lines with '=' stay", () => {
  const text = "# header\r\nmenu = on # trailing\r\nkeys=camelot\nno equals here\nbad$chars=o<n>\n"
    + Array.from({ length: 50 }, (_, i) => `x${i} = 1`).join("\n");
  const lines = loaderSettings(text).split("\n").filter(Boolean);
  assert.deepEqual(lines.slice(0, 3), ["menu = on ", "keys=camelot", "badchars=on"]);
  assert.equal(lines.length, 40);
  assert.ok(loaderSettings(RELEASE).length <= 2047, "the release file fits the core's 2047-byte read");
});

test("rrfx_select is a type 1 to 8 or a name, as the loader takes it; switches replace their lines", () => {
  const names = ["?", "Reverb", "Roll", "Trans", "Flanger", "Echo", "Delay", "Pitch", "Filter"];
  const request = (text) => beatFxRequest(loaderSettings(text), names);
  assert.deepEqual(["rrfx_select = 6", "rrfx_select = delay", "# rrfx_select = delay", "rrfx_select = nine", ""].map(request), [6, 6, 0, 0, 0]);
  assert.equal(withModules("wave = on\nkeys = on\n", { wave: 0, stems: 1 }), "keys = on\nwave = off\nstems = on\n");
});

test("the release RRMODS.txt boots: splash for 3 s, then the play screen", async () => {
  const engine = await boot("", { config: RELEASE });
  engine.step(400);
  assert.equal(engine.snapshot().overlay, "splash");
  engine.step(3000);                             /* hidden 3 s after it was first shown */
  assert.equal(engine.snapshot().overlay, "none");
  assert.ok(logged(engine).some((line) => /^SPLASH shown \d+x\d+ at \d+,\d+: RRMODS v[\d.]+, \d+ modules loaded/.test(line)));
});

test("SHIFT + MENU opens the production menu, the selector moves it, BACK closes it", async () => {
  const engine = await boot();
  openMenu(engine);
  const menu = engine.snapshot().menu;
  assert.deepEqual([menu.overlay, menu.page, menu.label], ["menu", "main", "Beat FX mod"]);
  turn(engine, 1);
  assert.equal(engine.snapshot().menu.label, "Beat FX");
  const view = engine.screenState().overlay;
  assert.ok(view.x >= 0 && view.y >= 0 && view.x + view.w <= 800 && view.y + view.h <= 480, "on the screen");
  assert.equal(view.alpha, 215, "menu_alpha's default");
  assert.ok(new Set(view.pixels).size > 5, "menu.c drew text, borders and state colours");
  press(engine, KEY.BACK);
  assert.equal(engine.snapshot().overlay, "none");
});

test("holding INFO opens the menu once the player's HOLD arrives at 330 ms", async () => {
  const engine = await boot();
  engine.key(KEY.INFO, 0, OP.DOWN);
  engine.step(300);
  assert.equal(engine.snapshot().overlay, "none");
  engine.step(60);
  assert.equal(engine.snapshot().overlay, "menu");
  engine.key(KEY.INFO, 0, OP.UP);
});

test("MODS browser: LOAD 2 loads the highlighted track onto the paused deck", async () => {
  const engine = await boot("browse = on\nbrowser = mods\n");
  engine.step(1500);                             /* browse.c reads the sticks about a second after the boot */
  press(engine, KEY.BROWSE);
  assert.equal(engine.snapshot().overlay, "browser");
  press(engine, KEY.KNOB);                       /* USB1 */
  press(engine, KEY.KNOB);                       /* TRACK */
  turn(engine, 1);
  const before = engine.snapshot().decks[1].title;
  press(engine, KEY.LOAD, 2);
  engine.step(600);
  const after = engine.snapshot().decks[1];
  assert.notEqual(after.title, before);
  assert.equal(after.playing, false);
  assert.ok(logged(engine).some((line) => /^BRW_LOAD deck=2 .*asked the player/.test(line)));
});

test("a playing deck refuses a browser LOAD", async () => {
  const engine = await boot("browse = on\nbrowser = mods\n");
  engine.step(1500);
  const title = engine.snapshot().decks[0].title;
  press(engine, KEY.BROWSE); press(engine, KEY.KNOB); press(engine, KEY.KNOB);
  press(engine, KEY.LOAD, 1);
  engine.step(1200);                             /* browser.c gives up after 1 s (XZ's rule) */
  assert.equal(engine.snapshot().decks[0].title, title);
  assert.ok(logged(engine).some((line) => /^BRW_LOAD deck=1 NOT loaded/.test(line)));
});

test("Beat Jump pages 3 and 4 jump ±16/32 and ±64/128 beats, where the track has room", async () => {
  const engine = await boot("jump = on\n");
  engine.step(300);
  engine.player("play", 0);                      /* pause deck 1 */
  const deck = engine.decks[0];
  const jump = (pad) => { const at = deck.positionMs; press(engine, KEY.PAD1 + pad, 1); return Math.round((deck.positionMs - at) / deck.analysis.beatMs); };
  for (let i = 0; i < 3; i += 1) press(engine, KEY.BEAT_JUMP, 1);
  assert.equal(engine.snapshot().decks[0].jumpPage, 3);
  assert.deepEqual([jump(1), jump(3), jump(0)], [16, 32, -16]);
  assert.equal(deck.last, "JUMP -16");
  press(engine, KEY.BEAT_JUMP, 1);
  assert.deepEqual([jump(3), jump(2), jump(2)], [128, -128, 0], "the last one would leave the track");
});

test("the deck model: CUE sets and returns, tempo scales speed, loops wrap", () => {
  const deck = Deck.createDeck();
  Deck.loadTrack(deck, SAMPLE_LIBRARY.tracks[0]);
  Deck.play(deck);
  Deck.stepDeck(deck, 1000, deck);
  Deck.cueDown(deck);
  assert.equal(deck.playing, false);
  Deck.setTempo(deck, 1);
  assert.ok(Deck.pitchPercent(deck) > 0);
  Deck.play(deck);
  Deck.loopIn(deck);
  Deck.stepDeck(deck, 500, deck);
  Deck.loopOut(deck);
  const loop = deck.loop;
  Deck.stepDeck(deck, 2000, deck);
  assert.ok(deck.positionMs >= loop.inMs && deck.positionMs <= loop.outMs);
});

test("track analysis gives 150 three-band entries per second, each 0..255", () => {
  const track = SAMPLE_LIBRARY.tracks[2];
  const analysis = analyse(track);
  assert.equal(analysis.count, Math.floor(track.seconds * 150));
  assert.equal(analysis.bands.length, analysis.count * 3);
  assert.ok(analysis.bands.every((value) => value >= 0 && value <= 255));
  assert.ok(Math.abs(analysis.beatMs - 60000 / track.bpm) < 1e-9);
});

test("the C waveform painter draws both lanes; a lane moves only while its deck plays", async () => {
  const engine = await boot("wave = on\n");
  engine.step(2000);
  const waveforms = new Waveforms(engine.menu);
  const { width, centers, extent } = waveforms;
  const draw = () => {
    const pixels = waveforms.lanes(engine.decks.map((deck) => deck.positionMs), 268, 2);
    return [0, 1].map((deck) => pixels.slice((centers[deck] - extent) * width, (centers[deck] + extent) * width));
  };
  const [a0, b0] = draw();
  assert.ok(new Set(a0).size > 3, "lane 1 has waveform colours");
  engine.step(500);
  const [a1, b1] = draw();
  assert.notDeepEqual(a1, a0, "deck 1 plays");
  assert.deepEqual(b1, b0, "deck 2 is paused");
  engine.reset();                                /* a reboot clears WASM memory: the lanes load again */
  engine.step(2000);
  assert.ok(new Set(draw()[0]).size > 3);
});

test("C02: the overlay picture is the caller's own: waveform loads and memory growth do not touch it", async () => {
  const engine = await boot("wave = on\n");
  openMenu(engine);
  const { overlay } = engine.screenState();
  const before = overlay.pixels.slice();
  assert.notEqual(overlay.pixels.buffer, engine.menu.api.memory.buffer);
  const { memory } = engine.menu.api;
  memory.grow(16);
  engine.load(1, SAMPLE_LIBRARY.tracks[0].id);
  engine.step(1500);
  assert.deepEqual(overlay.pixels, before);
  assert.deepEqual(engine.screenState().overlay.pixels.length, before.length, "and the C view is still readable");
});

test("C07: the frame key changes only when the picture would", async () => {
  const engine = await boot("wave = on\n");
  engine.player("play", 0);
  engine.step(3000);
  const at = engine.screenKey();
  assert.equal(engine.screenKey(), at);
  engine.step(15);
  const still = engine.screenKey();
  engine.step(15);
  assert.equal(engine.screenKey(), still, "both decks paused: nothing to draw");
  turn(engine, 1);
  assert.notEqual(engine.screenKey(), still, "the zoom changed");
  const zoomed = engine.screenKey();
  openMenu(engine);
  assert.notEqual(engine.screenKey(), zoomed);
  engine.player("play", 0); const playing = engine.screenKey(); engine.step(15);
  assert.notEqual(engine.screenKey(), playing);
});

test("STOCK runs no mods, keeps the decks where they are, and MODS comes back with the config", async () => {
  const engine = await boot("wave = on\nkeys = camelot\n");
  engine.step(1000);
  assert.equal(engine.screenState().decks[0].key, "5A");
  const at = engine.decks[0].positionMs;
  engine.setMode("stock");
  engine.seen.length = 0;
  assert.equal(engine.snapshot().mode, "stock");
  assert.ok(Object.values(engine.snapshot().modules).every((on) => !on));
  assert.equal(engine.decks[0].positionMs, at, "decks keep playing from the same place");
  assert.equal(engine.screenState().waveform, -1, "stock waveform");
  assert.equal(engine.screenState().decks[0].key, SAMPLE_LIBRARY.tracks[2].exportedKey, "stock key notation");
  openMenu(engine);
  engine.step(1000);
  assert.equal(engine.snapshot().overlay, "none", "no MODS menu in STOCK");
  assert.equal(engine.screenState().overlay, null);
  assert.deepEqual(logged(engine), [], "and no RRMODS log");
  engine.setMode("mods");
  assert.equal(engine.snapshot().modules.wave, 1);
  openMenu(engine);
  assert.equal(engine.snapshot().overlay, "menu");
});

test("a press that changes nothing on screen explains itself", async () => {
  const engine = await boot();
  press(engine, KEY.MENU);
  assert.match(explained(engine).join(), /Hold SHIFT and press MENU/);
  engine.seen.length = 0;
  openMenu(engine);
  assert.deepEqual(explained(engine), [], "SHIFT + MENU opens the menu, no explanation needed");
  press(engine, KEY.BACK);
  engine.setMode("stock");
  engine.seen.length = 0;
  for (const id of [KEY.MENU, KEY.BACK, KEY.SOURCE_FIRST + 2, KEY.USB_STOP, KEY.BROWSE]) press(engine, id);
  assert.equal(explained(engine).length, 5);
  assert.doesNotMatch(explained(engine).join(" "), /MODS|RRMODS/, "STOCK knows no mods");
});

test("SEARCH scans while held", async () => {
  const engine = await boot();
  const deck = engine.decks[1];
  const at = deck.positionMs;
  engine.player("search", 1, 1); engine.step(500); engine.player("search", 1, 0);
  assert.ok(Math.abs(deck.positionMs - at - 4000) < 1, "8x for 0.5 s");
});

test("the release RRMODS.txt gives the same first values as on a stick", async () => {
  const engine = await boot("", { config: RELEASE });
  engine.step(500);
  const { modules, settings } = engine.snapshot();
  assert.deepEqual([modules.slip, modules.slipprobe, modules.parameter, modules.colorfx], [1, 0, 1, 1]);
  assert.deepEqual([settings.colorFxOn, settings.colorFxBank, settings.playheadLeft, settings.keyNotation], [true, 0, true, 0]);
  assert.equal(engine.screenState().playheadLeft, true);
});

test("menu edits reach the screen: each Keys choice changes both decks' keys (keys.c conversion)", async () => {
  const engine = await boot();
  openMenu(engine);
  menuRow(engine, "Keys");
  const seen = {};
  for (let i = 0; i < 4; i += 1) {
    engine.step(100);
    seen[engine.snapshot().menu.value] = engine.screenState().decks.map((deck) => deck.key).join(" ");
    press(engine, KEY.KNOB);
    assert.equal(engine.snapshot().menu.editing, true, "PUSH edits the row");
    turn(engine, 1); press(engine, KEY.KNOB);
  }
  assert.deepEqual(seen, { "AS EXPORTED": "Cm Gbm", CAMELOT: "5A 11A", CLASSIC: "Cm F#m", "OPEN KEY": "10m 4m" });
});

test("boot log: rrmods_log.txt lines from rrm_core.c, one MODULE line each in its order, then CORE_READY", async () => {
  const menu = await createMenu(bundled);
  menu.start({ config: "splash = off\ncolorfx = off\nwave = on\nslipprobe = off\n" });
  const lines = menu.drainLog();
  assert.ok(lines.every((line) => /^1 tid=1 /.test(line)), "virtual ms and tid=1");
  const messages = lines.map((line) => line.slice("1 tid=1 ".length));
  assert.match(messages[0], /^rrmods v\d+\.\d+\.\d+ \(studio\) loaded pid=1 is_msg_thread=0$/);
  const states = menu.moduleStates();
  assert.deepEqual([states.wave, states.colorfx, states.slipprobe], [1, 2, 0]);
  assert.deepEqual(messages.filter((line) => /^MODULE /.test(line)), menu.modules.map((name) => `MODULE ${name} ${["OFF", "ON", "READY"][states[name]]}`));
  assert.equal(messages.at(-1), "CORE_READY");
});

test("stock rotary selector: turning zooms both waveforms in MODS and STOCK, not while the MODS menu has it", async () => {
  const engine = await boot();
  assert.equal(engine.zoom, 2);
  turn(engine, 1);
  assert.equal(engine.screenState().zoom, 1, "clockwise zooms in");
  turn(engine, -1); turn(engine, -1); turn(engine, -1);
  assert.equal(engine.zoom, 8, "powers of two");
  turn(engine, -5);
  assert.equal(engine.zoom, 16, "never past 16 entries per column");
  openMenu(engine);
  const label = engine.snapshot().menu.label;
  turn(engine, 1);
  assert.equal(engine.zoom, 16, "the open MODS menu takes the turn");
  assert.notEqual(engine.snapshot().menu.label, label);
  press(engine, KEY.BACK);
  engine.setMode("stock");
  turn(engine, 1);
  assert.equal(engine.zoom, 8, "STOCK zooms too");
});

test("stock rotary selector: holding it 1 s switches ZOOM and GRID ADJUST; grid adjust says it is not simulated", async () => {
  const engine = await boot();
  engine.key(KEY.KNOB, 0, OP.DOWN); engine.step(900);
  assert.equal(engine.snapshot().knobMode, "zoom");
  engine.step(150); engine.key(KEY.KNOB, 0, OP.UP);
  assert.equal(engine.snapshot().knobMode, "grid");
  assert.equal(engine.screenState().knobMode, "grid");
  engine.seen.length = 0;
  engine.key(KEY.KNOB, 0, OP.TURN, 1);
  assert.equal(engine.zoom, 2, "GRID ADJUST does not zoom");
  assert.match(explained(engine).join(), /not simulated/);
  press(engine, KEY.KNOB, 0, 1050);
  assert.equal(engine.knobMode, "zoom");
});

test("layout: the player takes the room, Hints and the log give way, the user's choice stands", () => {
  const logHeights = { folded: 33, open: 161 };
  const plan = (width, height, extra = {}) => planLayout({ viewW: width + 32, width, height, logHeights, ...extra });
  /* 1440 x 900 window: beside, Hints would cost the player width, so they stay closed until asked for */
  const wide = plan(1408, 712);
  assert.equal(wide.hints, "closed");
  assert.equal(plan(1408, 712, { hints: true }).hints, "beside", "opened, Hints sit beside while the player stays usable");
  assert.equal(plan(968, 712, { hints: true }).hints, "below", "else below it, never over the controls");
  assert.equal(plan(1408, 712, { hints: false }).hints, "closed");
  /* a short window: the player is height-bound, so Hints sit beside for free */
  assert.equal(plan(1248, 540, { hints: true }).hints, "beside");
  /* the log folds by itself when open would shrink the player, but an explicit choice wins */
  assert.equal(wide.logOpen, false);
  assert.equal(plan(1408, 712, { log: "open" }).logOpen, true);
  assert.equal(plan(2528, 2000).logOpen, true);
  assert.ok(wide.scale > 0.85 && !wide.narrow, `scale ${wide.scale}`);
  /* phones stack: Hints below, the log open unless the user folded it */
  const phone = planLayout({ viewW: 390, width: 374, height: 600, hints: true, logHeights });
  assert.deepEqual([phone.narrow, phone.hints, phone.logOpen], [true, "below", true]);
  /* Big screen is its own design size */
  const big = plan(1408, 712, { layout: "big" });
  assert.equal(big.scale, Math.min(1408 / DESIGNS.big.w, (712 - 43) / DESIGNS.big.h));
});

/* MODS menu > Info, stepped until menu.c has refreshed it from /proc (every 1000 ms). */
const openInfo = (engine) => {
  openMenu(engine);
  menuRow(engine, "Info");
  press(engine, KEY.KNOB);
  engine.step(2100);
  return engine.snapshot().menu.info;
};

test("Info: menu.c formats CPU, load and RAM from the host's sample /proc files", async () => {
  const engine = await boot();
  const info = openInfo(engine);
  assert.equal(engine.snapshot().menu.page, "info");
  assert.match(info[2], /^Player CPU 9[45]%  \(2 cores\)$/, "utime + stime advance at the sample rate; 2 cores (rrm_cpu.c)");
  assert.equal(info[3], "Load 1.00 1.00 1.00");
  assert.equal(info[4], "RAM 300 MB free+cache (200 free)");
  assert.deepEqual(engine.snapshot().stats, SAMPLE_STATS);
});

test("Info: Developer tools' sample values reach menu.c and stay across a reboot", async () => {
  const engine = await boot();
  engine.setStats({ cpu: 180, load: 12.5, freeMB: 1, cacheMB: 99999 });
  const info = openInfo(engine);
  assert.match(info[2], /^Player CPU 1(79|80)%/);
  assert.deepEqual(info.slice(3, 5), ["Load 12.50 12.50 12.50", "RAM 100000 MB free+cache (1 free)"]);
  engine.reset();
  assert.equal(openInfo(engine)[3], "Load 12.50 12.50 12.50");
});

test("the live panel reads the running Beat FX and the actual C Color FX bank", async () => {
  const engine = await boot("rrfx = on\nrrfx_select = spiral\ncolorfx = stock\ncolorfx_bank2 = space dubecho\nparameter = on\n");
  engine.step(1500);
  const view = () => effectStatus(engine.snapshot());
  assert.equal(view().beat.name, "Spiral");
  assert.equal(view().beat.on, false);
  assert.equal(view().beat.value, 50);
  engine.player("fx-on", 0);
  engine.key(KEY.LEVEL_DEPTH, 0, OP.ABSOLUTE, 768);
  engine.step(100);
  assert.equal(view().beat.on, true);
  assert.equal(view().beat.value, 75);
  engine.menu.set("colorFxBank", 1);
  engine.step(300);
  press(engine, KEY.COLOR_ECHO, 1);
  engine.step(300);
  assert.equal(view().color.name, "Space");
  assert.match(view().color.detail, /Bank 2/);
  assert.equal(view().color.on, true);
  engine.setMode("stock");
  assert.equal(view().beat.value, 75, "software mode changes retain the physical depth knob position");
});
