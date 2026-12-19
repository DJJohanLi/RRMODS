/* The simulator follows the source: made-up modules, a setting and a menu row,
 * added to a temporary copy of the repository with no edit under studio/,
 * build, boot and show. Skips without the WebAssembly toolchain. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { copySite } from "./fixtures/site-copy.mjs";
import { boot, press, openMenu, menuRow, turn, logged, explained, buildMenu, KEY } from "./fixtures/sim.mjs";
import { otherModules, unknownRowHelp } from "../sim/module-notes.js";
import { loaderSettings } from "../js/config-io.js";

/* glow: an ordinary module with a setting, a thread, a key hook and a MODS menu row. */
const GLOW = `#include "../../core/rrm.h"
#include "../../platform/input.h"
#include "glow.h"
#include "../../lamp/lamp.h"
#include <pthread.h>
static int g_on, g_level = 3, g_beats;
static int glow_key(unsigned id, unsigned ch, unsigned op, const uint8_t *key)
{
    (void)key;
    if (id == RRP_KEY_INFO && op == RRP_OP_DOWN) rrm_log("GLOW key deck %u", ch);
    return 0;
}
static void *glow_thread(void *arg)
{
    (void)arg;
    for (;;) {
        usleep(100000);
        g_beats++;
        if (g_beats == 10) rrm_log("GLOW ten beats");
    }
    return NULL;
}
static int glow_init(void)
{
    char text[16];
    if (rrm_cfg("glow_level", text, sizeof text)) g_level = atoi(text);
    if (rrm_onkey_install() != 0) return -1;
    rrm_onkey_subscribe(glow_key);
    pthread_t t;
    pthread_create(&t, NULL, glow_thread, NULL);
    g_on = 1;
    rrm_log("GLOW ready level %d", g_level);
    rrm_log("GLOW lamp %d", rrm_lamp(g_level));
    return 0;
}
static void glow_poll(void) { static int said; if (!said++) rrm_log("GLOW poll"); }
int rrm_glow_info(int *level) { *level = g_level; return g_on ? 0 : -1; }
int rrm_glow_set(int level) { if (!g_on) return -1; g_level = level; rrm_log("GLOW level -> %d", level); return 0; }
const rrm_module rrm_mod_glow = { "glow", 0, glow_init, glow_poll, 0 };
`;
/* arctic: needs a header no browser has. quake: fails a stock check. jolt: calls an unknown player function on a key.
 * drift: written in another way, and Studio's glue for it no longer fits. mire: waits for ever for another thread. ghost: listed, but nowhere defined. */
const ARCTIC = '#include "../../core/rrm.h"\n#include <alsa/asoundlib.h>\nstatic int start(void) { return snd_pcm_open(0); }\nconst rrm_module rrm_mod_arctic = { "arctic", 1, start, NULL, 0 };\n';
const QUAKE = '#include "../../core/rrm.h"\nstatic int start(void) { if (*(volatile uint32_t *)0x00223344u != 0xe92d4ff0u) { rrm_log("QUAKE refused: not stock"); return -1; } return 0; }\nconst rrm_module rrm_mod_quake = { "quake", 0, start, NULL, 0 };\n';
const JOLT = '#include "../../core/rrm.h"\n#define A_JOLT 0x00123450u\ntypedef int (*jolt_fn)(int);\nstatic int key(unsigned id, unsigned ch, unsigned op, const uint8_t *k) { (void)ch; (void)k; return id == 0x4310 && op == 0 ? CALL(jolt_fn, A_JOLT)(1) : 0; }\nstatic int start(void) { if (rrm_onkey_install()) return -1; rrm_onkey_subscribe(key); rrm_log("JOLT ready"); return 0; }\nconst rrm_module rrm_mod_jolt = { "jolt", 0, start, NULL, 0 };\n';
const DRIFT = '#include "../../core/rrm.h"\nstatic int start(void) { return 0; }\nconst rrm_module rrm_mod_drift = { .name = "drift", .def_on = 1, .init = start };\n';
const MIRE = '#include "../../core/rrm.h"\n#include <unistd.h>\nstatic volatile int ready;\nstatic int start(void) { while (!ready) usleep(1000); return 0; }\nconst rrm_module rrm_mod_mire = { "mire", 0, start, NULL, 0 };\n';

function addMadeUpModules(root) {
  const edit = (name, change) => {
    const file = path.join(root, "source", name);
    const before = fs.readFileSync(file, "utf8");
    const after = change(before);
    assert.notEqual(after, before, `${name} has changed shape: adjust tests/sim-build.test.js`);
    fs.writeFileSync(file, after);
  };
  const add = (name, text) => { const file = path.join(root, "source/src/mods", name); fs.mkdirSync(path.dirname(file), { recursive: true }); fs.writeFileSync(file, text); };
  fs.writeFileSync(path.join(root, "studio/wasm/glue/drift.c"), "EXPORT(studio_drift) int studio_drift(void) { return g_renamed; }\nEXPORT(studio_drift_text) const char *studio_drift_text(void) { return g_text; }\n");
  add("glow/glow.c", GLOW);
  add("glow/glow.h", "#ifndef GLOW_H\n#define GLOW_H\nint rrm_glow_info(int *level);\nint rrm_glow_set(int level);\n#endif\n");
  add("arctic/arctic.c", ARCTIC); add("quake/quake.c", QUAKE); add("jolt/jolt.c", JOLT); add("drift/drift.c", DRIFT); add("mire/mire.c", MIRE);
  /* shared code in a folder of source/src that Studio has never heard of */
  add("../lamp/lamp.c", '#include "lamp.h"\nint rrm_lamp(int level) { return level * 6; }\n');
  add("../lamp/lamp.h", "#ifndef LAMP_H\n#define LAMP_H\nint rrm_lamp(int level);\n#endif\n");
  const names = ["glow", "arctic", "quake", "jolt", "drift", "mire", "ghost"];
  edit("src/core/modules.c", (text) => text
    .replace(/^extern const rrm_module/m, `${names.map((name) => `extern const rrm_module rrm_mod_${name};   /* src/mods/${name}: the ${name} experiment (d99) */`).join("\n")}\nextern const rrm_module`)
    .replace(/&rrm_mod_rrfx,/, `&rrm_mod_rrfx, ${names.map((name) => `&rrm_mod_${name}`).join(", ")},`));
  /* a new row, in whichever files of the menu keep its list, its label and its value (a value per look) */
  const menu = path.join(root, "source/src/mods/menu");
  let values = 0;
  for (const name of fs.readdirSync(menu).filter((file) => /\.[ch]$/.test(file))) {
    const before = fs.readFileSync(path.join(menu, name), "utf8");
    let after = before.replace("IT_INFO,", "IT_GLOW, IT_INFO,").replace('"Info", "', '"Glow level", "Info", "');
    /* the switch that writes a row's value: the first IT_RRFX case followed by a snprintf into v */
    const valued = after.replace(/case IT_RRFX:(?=(?:(?!case IT_)[\s\S])*?snprintf\(v,)/, "case IT_GLOW: { int level; if (rrm_glow_info(&level) == 0) snprintf(v, n, \"%d\", level); break; }\n    case IT_RRFX:");
    if (valued !== after) { values += 1; after = valued.replace(/^#include "/m, '#include "../glow/glow.h"\n#include "'); }
    if (after !== before) fs.writeFileSync(path.join(menu, name), after);
  }
  assert.ok(values > 0, "source/src/mods/menu has changed shape: adjust tests/sim-build.test.js");
  edit("config/RRMODS.txt", (text) => `${text.trimEnd()}\n\n# Pads glow with the beat (experimental). on / off\nglow = on\n# How bright, 0-9\nglow_level = 7\n`);
}

const site = copySite();
let built;
try {
  addMadeUpModules(site.root);
  built = await buildMenu(site.root);
  built.config = fs.readFileSync(path.join(site.root, "source/config/RRMODS.txt"), "utf8");
} finally { site.remove(); }
const skip = built.skip ?? false;
const run = (lines = "") => boot("", { config: `${built.config}splash = off\n${lines}`, module: built.module });

test("a new module runs its own code: init, setting, thread, poll, key hook, and its text from RRMODS.txt", { skip }, async () => {
  const engine = await run();
  engine.step(2000);
  press(engine, KEY.INFO);
  const log = logged(engine);
  for (const line of ["GLOW ready level 7", "GLOW lamp 42", "MODULE glow ON", "GLOW poll", "GLOW ten beats", "GLOW key deck 0"]) assert.ok(log.includes(line), line);
  const { modules, moduleStates, notSimulated } = engine.snapshot();
  assert.deepEqual([modules.glow, moduleStates.glow], [1, 1]);
  assert.ok(!notSimulated.includes("glow"));
  assert.deepEqual(engine.menu.about.glow, { text: "Pads glow with the beat (experimental).", default: 0 });
  const other = otherModules(modules, engine.menu.about, notSimulated).find((item) => item.name === "glow");
  assert.equal(other.text, "Pads glow with the beat (experimental). Its code runs here, but Studio has no demo for it yet.");
});

test("a file whose glue no longer fits is built without it: it runs, the build says so, and the exports answer nothing", { skip }, async () => {
  assert.match(built.messages, /Built without Studio's glue for it: mods_drift_drift_c .*g_renamed/);
  const engine = await run();
  assert.ok(!engine.snapshot().notSimulated.includes("drift"));
  const { menu } = engine;
  assert.deepEqual([menu.api.studio_drift(), menu._string(menu.api.studio_drift_text())], [0, ""]);
});

test("a new module can be off or left out: OFF in the log and not listed", { skip }, async () => {
  const engine = await run("glow = off\n");
  engine.step(500);
  assert.equal(engine.snapshot().moduleStates.glow, 0);
  assert.ok(logged(engine).includes("MODULE glow OFF"));
  assert.ok(!otherModules(engine.snapshot().modules, engine.menu.about).some((item) => item.name === "glow"));
});

test("a new menu row shows, with its value and help from RRMODS.txt", { skip }, async () => {
  const engine = await run();
  openMenu(engine);
  assert.ok(menuRow(engine, "Glow level"));
  assert.equal(engine.snapshot().menu.value, "7");
  assert.equal(unknownRowHelp("Glow level", engine.menu.about), "Pads glow with the beat (experimental). Studio has no help for this row yet.");
  assert.ok(engine.screenState().overlay.pixels.length > 0);
  turn(engine, 1);
  assert.equal(engine.snapshot().menu.label, "Info", "the rows after it still work");
});

test("code Studio cannot run never stops the others: it shows as ON and not simulated, and says why", { skip }, async () => {
  assert.match(built.messages, /Not built for Studio, so not simulated: .*arctic.*asoundlib/);
  const engine = await run("quake = on\njolt = on\n");
  engine.step(500);
  assert.deepEqual(engine.snapshot().notSimulated.sort(), ["arctic", "flac", "quake"]);
  assert.deepEqual(["arctic", "drift", "quake", "jolt"].map((name) => engine.snapshot().moduleStates[name]), [1, 1, 1, 1]);
  const log = logged(engine);
  assert.ok(log.includes("MODULE arctic ON") && log.includes("QUAKE refused: not stock") && log.includes("JOLT ready"));
  assert.ok(log.some((line) => /^STUDIO quake is not simulated/.test(line)));
  assert.equal(otherModules(engine.snapshot().modules, engine.menu.about, ["arctic"]).find((item) => item.name === "arctic").text, "The arctic experiment. Studio does not simulate this yet.");
  /* LOAD reaches jolt's bad call: RRMODS starts again without it, the decks play on */
  const at = engine.decks[0].positionMs;
  press(engine, KEY.LOAD, 1);
  engine.step(500);
  assert.equal(engine.mode, "mods");
  assert.ok(engine.snapshot().notSimulated.includes("jolt") && engine.decks[0].positionMs > at);
  assert.match(explained(engine).join(" "), /jolt: Studio does not simulate this yet/);
  openMenu(engine);
  assert.equal(engine.snapshot().overlay, "menu");
});

test("the release settings still fit what the core reads", { skip }, () => {
  assert.ok(loaderSettings(built.config).length < 2047);
});

test("a module that waits for ever is left out, and the rest start", { skip, timeout: 60000 }, async () => {
  const engine = await run("mire = on\n");
  engine.step(500);
  assert.equal(engine.mode, "mods");
  assert.ok(engine.snapshot().notSimulated.includes("mire"));
  assert.ok(logged(engine).includes("GLOW ready level 7"));
});
