/* CDJ View (source/src/mods/cdjview) in Studio: RRMODS' own module, thread and
 * fb1 ownership on the simulated player. What the picture must look like for a
 * given state is source/tests/cdjview_test.c's job; here it has to appear, move,
 * follow the decks, and make way. Skipped for a version of RRMODS whose source
 * does not have the module.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import test from "node:test";
import assert from "node:assert/strict";
import { boot, bundled, hasModule, RELEASE, press, withShift, openMenu, logged, KEY, OP } from "./fixtures/sim.mjs";
import { createMenu } from "../sim/menu-host.js";

const skip = hasModule("cdjview") ? false : "this version of RRMODS has no cdjview module";

const FULL = { x: 0, y: 0, w: 800, h: 480, alpha: 255 };
/* Parts of the picture (cdjview_draw.c, make_layout): both panes' waveforms, and deck 1's. */
const LANES = { x: 0, y: 46, w: 800, h: 245 };
const HEAD1 = { x: 46, y: 2, w: 350, h: 40 };
const OVER1 = { x: 4, y: 388, w: 324, h: 66 };
const MENU = { x: 200, y: 82, w: 400, h: 316 };            /* menu.c MX, MY, MW, MH */

const config = (cdjview, more = "") => `${RELEASE.replace("cdjview = off", `cdjview = ${cdjview}`).replace("splash = on", "splash = off")}\n${more}`;
const start = async (cdjview, more) => { const engine = await boot("", { config: config(cdjview, more) }); engine.step(1500); return engine; };
const view = (engine) => engine.screenState().overlay;
const where = ({ x, y, w, h, alpha }) => ({ x, y, w, h, alpha });
const shown = (engine) => { const now = view(engine); return Boolean(now) && now.name === "cdjview"; };
/* The pixels of a part of the screen that differ between two pictures. */
const differ = (a, b, { x, y, w, h }) => {
  let n = 0;
  for (let row = y; row < y + h; row += 1) for (let column = x; column < x + w; column += 1) n += a.pixels[row * 800 + column] !== b.pixels[row * 800 + column];
  return n;
};
/* RRMODS.txt changes while RRMODS runs: the loader rewrites the file, the core reads it every 250 ms. */
const setting = (engine, text) => { engine.menu._write(engine.menu.api.studio_config(), text, engine.menu.api.studio_config_size()); engine.step(600); };
const live = (cdjview) => `wave = on\nbrowse = on\nmenu = on\nslip = on\njump = on\nsplash = off\ncdjview = ${cdjview}\n`;
const pause = (engine) => { for (const deck of [0, 1]) if (engine.decks[deck].playing) engine.player("play", deck); engine.step(500); };

test("the cdjview module is in menu.wasm exactly when it is in the source", async () => {
  assert.equal((await createMenu(bundled)).modules.includes("cdjview"), !skip);
});

test("CDJ View is off unless asked for, and then leaves no trace", { skip }, async () => {
  const engine = await start("off");
  assert.equal(view(engine), null);
  assert.deepEqual(logged(engine).filter((line) => /cdjview/i.test(line)), ["MODULE cdjview READY"]);
});

for (const mode of ["both", "single"]) {
  test(`cdjview = ${mode}: it takes the whole screen and moves about 20 times a second`, { skip }, async () => {
    const engine = await start(mode);
    assert.deepEqual(where(view(engine)), FULL);
    assert.equal(view(engine).name, "cdjview");
    let last = view(engine), frames = 0;
    for (let ms = 0; ms < 3000; ms += 15) {
      engine.step(15);
      const now = view(engine);
      if (differ(last, now, LANES)) frames += 1;
      last = now;
    }
    assert.ok(frames >= 55 && frames <= 61, `${frames} pictures in 3 s`);
  });
}

test("a paused deck stands still; a jump and a load show at once", { skip }, async () => {
  const engine = await start("both");
  pause(engine);
  const still = view(engine);
  engine.step(2000);
  assert.equal(differ(still, view(engine), FULL), 0);
  engine.menu.player.setPosition(0, 120000);
  engine.step(75);
  const jumped = view(engine);
  assert.ok(differ(still, jumped, LANES) > 5000, "both panes show deck 1");
  assert.ok(differ(still, jumped, OVER1) > 50, "the position line moved");
  assert.equal(differ(still, jumped, HEAD1), 0);
  engine.load(0, 101);
  engine.step(1000);
  assert.ok(differ(jumped, view(engine), HEAD1) > 200, "another title");
});

test("CDJ View follows the setting live: both, single, off", { skip }, async () => {
  const engine = await boot("", { config: live("off") });
  engine.step(1000);
  assert.equal(view(engine), null);
  setting(engine, live("both"));
  assert.ok(shown(engine));
  pause(engine);
  const both = view(engine);
  setting(engine, live("single"));
  assert.ok(differ(both, view(engine), LANES) > 10000, "another layout");
  setting(engine, live("both"));
  assert.equal(differ(both, view(engine), FULL), 0, "and back, exactly");
  setting(engine, live("off"));
  assert.equal(view(engine), null);
  assert.ok(logged(engine).includes("CDJVIEW_OFF"), "its memory is given back");
});

test("it makes way for the player's own screens and returns", { skip }, async () => {
  const engine = await start("both");
  for (const [name, open, close] of [
    ["BROWSE", () => press(engine, KEY.BROWSE), () => press(engine, KEY.BROWSE)],
    ["TAG LIST", () => press(engine, KEY.TAG_LIST), () => press(engine, KEY.TAG_LIST)],
    ["INFO", () => press(engine, KEY.INFO), () => press(engine, KEY.BACK)],
    ["UTILITY", () => press(engine, KEY.MENU, 0, 600), () => press(engine, KEY.MENU)],
  ]) {
    open(); engine.step(400);
    assert.equal(engine.screenState().stockScreen, name);
    assert.equal(view(engine), null, `${name}: the stock screen is free`);
    close(); engine.step(400);
    assert.equal(engine.screenState().stockScreen, "play");
    assert.ok(shown(engine), `back after ${name}`);
  }
});

test("the MODS menu opens over it, see-through, while the decks go on; closing leaves nothing behind", { skip }, async () => {
  const engine = await start("both");
  openMenu(engine);
  assert.equal(engine.snapshot().overlay, "menu");
  const open = view(engine);
  assert.deepEqual(where(open), FULL, "one picture: the menu is painted into it");
  engine.step(200);
  assert.ok(differ(open, view(engine), { ...LANES, w: MENU.x }) > 1000, "deck 1 still scrolls beside the menu");
  pause(engine);
  engine.step(200);
  const under = view(engine);
  press(engine, KEY.BACK);
  engine.step(100);
  assert.equal(engine.snapshot().overlay, "cdjview");
  const clean = view(engine);
  assert.ok(differ(under, clean, MENU) > 20000);
  assert.equal(differ(under, clean, FULL), differ(under, clean, MENU), "nothing outside the menu's rectangle changed");
  openMenu(engine); press(engine, KEY.BACK); engine.step(100);
  assert.equal(differ(clean, view(engine), FULL), 0);
});

test("readouts show over it, and the MODS browser takes the plane while it is open", { skip }, async () => {
  const engine = await start("both", "browser = mods\n");
  pause(engine);
  const clean = view(engine);
  for (let page = 0; page < 3; page += 1) press(engine, KEY.BEAT_JUMP, 1);
  engine.step(60);
  assert.equal(engine.snapshot().overlay, "readout");
  assert.ok(differ(clean, view(engine), { x: 695, y: 208, w: 104, h: 28 }) > 500);
  engine.step(1700);
  assert.equal(differ(clean, view(engine), FULL), 0);
  press(engine, KEY.BROWSE);
  engine.step(100);
  assert.deepEqual(where(view(engine)), { x: 0, y: 0, w: 800, h: 310, alpha: 255 }, "over the stock deck strip, as without CDJ View");
  engine.step(1000);
  press(engine, KEY.BACK);
  engine.step(400);
  assert.equal(differ(clean, view(engine), FULL), 0);
});

test("it stays off without the 3-band waveforms, and says why", { skip }, async () => {
  const engine = await boot("menu = on\ncdjview = both\n");
  engine.step(1000);
  assert.equal(view(engine), null);
  assert.ok(logged(engine).includes("CDJVIEW_REFUSED it needs wave = on"));
});

test("with both decks empty nothing says the PLAY screen is up, so the stock screen stays", { skip }, async () => {
  const engine = await start("both");
  assert.ok(shown(engine));
  for (const deck of [0, 1]) { engine.menu.loadDeck(deck, null); engine.menu.loadWave(deck, null); }
  for (const deck of engine.decks) { deck.track = null; deck.playing = false; deck.analysis = null; }
  engine.step(1000);
  assert.equal(view(engine), null);
  assert.ok(logged(engine).some((line) => line.startsWith("CDJVIEW_HIDDEN the PLAY screen is not being drawn")));
});
