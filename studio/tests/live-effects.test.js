import test from "node:test";
import assert from "node:assert/strict";
import { boot, press, KEY, OP } from "./fixtures/sim.mjs";
import { effectStatus } from "../sim/live-effects.js";
import { buildChoices } from "../sim/build-picker.js";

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

test("build choices use complete same-origin snapshots and local bundled mode", async () => {
  const page = new URL("https://example.com/RRMODS/studio/#simulate/keys");
  const load = async () => ({ ok: true, json: async () => ({ current: { label: "Release" }, builds: [
    { label: "Preview", href: "../previews/one/studio/" },
    { label: "Cross-origin", href: "https://elsewhere.test/studio/" },
  ] }) });
  const hosted = await buildChoices(page, null, load);
  assert.deepEqual(hosted.map((item) => item.label), ["Release", "Preview"]);
  assert.equal(hosted[1].url, "https://example.com/RRMODS/previews/one/studio/#simulate/keys");
  const local = await buildChoices(page, "true", load);
  assert.equal(local[0].selected, true);
  assert.match(local[1].url, /\?build=bundled#simulate\/keys$/);
});
