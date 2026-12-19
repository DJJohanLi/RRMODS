/* The C build from this checkout: the bundled menu.wasm is up to date, and the
 * production MODS browser (source/src/mods/browse) sorts, opens and loads a
 * library other than Studio's own. Builds wasm/ to a temporary file. Skips when
 * Clang with wasm32 or wasm-ld / rust-lld is missing. Does not invoke RRMODS
 * test/debug/build scripts.
 */
import test from "node:test";
import assert from "node:assert/strict";
import { createMenu, logMessage } from "../sim/menu-host.js";
import { SAMPLE_LIBRARY } from "../sim/library.js";
import { buildMenu, bundled, RELEASE, KEY, OP } from "./fixtures/sim.mjs";
import { loaderSettings } from "../js/config-io.js";

const built = await buildMenu();
const skip = built.skip ?? false;

async function session(library = SAMPLE_LIBRARY, config = "splash = off\nbrowse = on\nbrowser = mods\nstems = on\n") {
  const menu = await createMenu(built.module);
  const loads = [];
  menu.player = { loaded: (deck, id) => loads.push([deck, id]), beatJump: () => false, setPosition() {} };
  menu.start({ config, library });
  const lines = [];
  let now = 0;
  const tick = (ms) => { for (const end = now + ms; now < end;) { now += 15; menu.tick(now); } lines.push(...menu.drainLog().map(logMessage)); };
  tick(1500);
  const press = (id, channel = 0) => { menu.key(id, channel, OP.DOWN); menu.key(id, channel, OP.UP); tick(45); };
  const turn = (detents) => { menu.key(KEY.KNOB, 0, OP.TURN, detents); tick(45); };
  const picture = () => menu.view()?.pixels.join();
  return { menu, loads, lines, tick, press, turn, picture };
}

test("the bundled menu.wasm is the C in this checkout", { skip }, async () => {
  // The simulated heap moves between linker builds. Preserve all event names,
  // times, stock-address checks and payloads, except these simulated pointers.
  const normalizeLog = (line) => line
    .replace(/(MasterInnards=)0x[0-9a-f]+/i, "$1<address>")
    .replace(/(CFX_ENGINE entry \d+: )0x[0-9a-f]+/i, "$1<address>");
  const describe = async (module) => {
    const menu = await createMenu(module);
    menu.start({ config: loaderSettings(RELEASE), library: SAMPLE_LIBRARY });
    for (let now = 15; now < 3000; now += 15) menu.tick(now);
    return { modules: menu.modules, about: menu.about, settings: menu.settingNames, rows: [0, 2, 3].map((page) => menu.menuRows(page)), brake: menu.brakeSteps, effects: menu.rrfxNames, log: menu.drainLog().map(normalizeLog) };
  };
  assert.deepEqual(await describe(bundled), await describe(built.module), "menu.wasm is older than the C source: run `sh wasm/build-menu.sh` in studio/ and keep the new wasm/menu.wasm with the change");
  assert.equal(built.messages.trim(), "", "a file of RRMODS does not build for Studio: its module shows as not simulated (wasm/generate.mjs, wasm/include)");
});

test("the browser opens as an opaque view and navigates", { skip }, async () => {
  const { menu, press, turn, picture, lines } = await session();
  press(KEY.BROWSE);
  const { name, x, y, w, alpha } = menu.view();
  assert.deepEqual([name, x, y, w, alpha], ["browser", 0, 0, 800, 255]);
  const seen = new Set([picture()]);
  press(KEY.KNOB); seen.add(picture());          /* USB1 -> categories */
  press(KEY.KNOB); seen.add(picture());          /* TRACK */
  turn(1); seen.add(picture());
  turn(-1); assert.ok(seen.has(picture()), "turning back redraws the same picture");
  assert.equal(seen.size, 4);
  assert.ok(lines.includes("BRW_OPEN level 0, 2 items, cursor 0"));
  assert.ok(lines.includes("BRW_VIEW level=3 src=2 cat=0 n=10 cur=0 'Afterimage'"), "TRACK is in title order");
  press(KEY.BACK); press(KEY.BACK); press(KEY.BACK);
  assert.equal(menu.state().open, false, "BACK at the source level closes the browser");
});

test("LOAD tells JavaScript the deck and track, then confirms; a playing deck keeps its track", { skip }, async () => {
  const { menu, loads, lines, press, turn, tick } = await session();
  press(KEY.BROWSE); press(KEY.KNOB); press(KEY.KNOB);
  turn(2);                                        /* Afterimage, Blue Hour, Copper Sky (id 102) */
  press(KEY.LOAD, 1);
  tick(600);
  assert.deepEqual(loads, [[0, 102]]);
  assert.ok(lines.some((line) => line.startsWith("BRW_LOAD deck=1 confirmed: load record shows USB1 id 102 (state 18)")));
  menu.deck(1, { playing: true, ms: 0, totalMs: 60000, bpm: 120, loop: false, padMode: 0, jumpPage: 0, loopPage: 0, slipping: false });
  press(KEY.LOAD, 2);
  tick(1200);
  assert.equal(loads.length, 1);
  assert.ok(lines.some((line) => line.startsWith("BRW_LOAD deck=2 NOT loaded:")));
});

test("folded title order, folders, and a key notation change", { skip }, async () => {
  const { menu, loads, lines, press, turn, tick, picture } = await session({
    sources: [{ source: 2 }],
    playlists: [{ name: "Sets", playlists: ["Opening"] }, "Loose"],
    tracks: [
      { id: 7, source: 2, title: "Zebra", artist: "B", bpm: 120, exportedKey: "Abm", seconds: 60, playlist: "Opening" },
      { id: 5, source: 2, title: "apple", artist: "A", bpm: 121, exportedKey: "8A", seconds: 61, playlist: "Loose" },
      { id: 9, source: 2, title: "Élan", artist: "A", bpm: 122, exportedKey: "C", seconds: 62, playlist: "Opening" },
      { id: 3, source: 2, title: "beta", artist: "", bpm: 123, exportedKey: "x", seconds: 63 },
    ],
  });
  press(KEY.BROWSE);                              /* one stick: straight to the categories */
  assert.ok(lines.includes("BRW_OPEN level 1, 3 items, cursor 0"));
  press(KEY.KNOB);
  for (let i = 0; i < 4; i += 1) { press(KEY.LOAD, 1 + (i & 1)); tick(600); turn(1); }
  assert.deepEqual(loads.map(([, id]) => id), [5, 3, 7, 9], "apple, beta, Zebra, Elan");
  const before = picture();
  menu.set("keyNotation", 2);
  tick(45);
  assert.notEqual(picture(), before, "the KEY column redraws in the new notation");
  press(KEY.BACK); turn(1); press(KEY.KNOB);
  assert.ok(lines.includes("BRW_VIEW level=2 src=2 cat=1 n=2 cur=0 'Sets'"), "folders and playlists by sort order");
  press(KEY.KNOB);
  assert.ok(lines.includes("BRW_VIEW level=2 src=2 cat=1 n=1 cur=0 'Opening'"));
});
