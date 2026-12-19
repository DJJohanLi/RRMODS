/* Test helper: the simulator without a page. Boots the bundled menu.wasm
 * (RRMODS' own C code) under StudioEngine on the virtual clock. */
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { REPO_ROOT } from "../static-server.mjs";
import { compileMenu, createMenu, logMessage } from "../../sim/menu-host.js";
import { StudioEngine, KEY, OP } from "../../sim/engine.js";

export const RELEASE = fs.readFileSync(new URL("../../../source/config/RRMODS.txt", import.meta.url), "utf8");
export const bundled = await compileMenu(fs.readFileSync(new URL("../../wasm/menu.wasm", import.meta.url)));
/** The C source, by path under source/src. */
export const source = (path) => fs.readFileSync(new URL(`../../../source/src/${path}`, import.meta.url), "utf8");
/** Is this module in the source? From modules.c, never from menu.wasm: a build that lost it must fail its tests, not skip them. */
export const hasModule = (name) => new RegExp(`&rrm_mod_${name}\\b`).test(source("core/modules.c"));
/** Does the source's MODS menu have the Settings page (look.h PG_SET)? */
export const hasSettingsPage = () => fs.readdirSync(new URL("../../../source/src/mods/menu/", import.meta.url)).some((name) => /\bPG_SET\b/.test(source(`mods/menu/${name}`)));

/** A booted engine. config: extra lines after "splash = off"; or { config } for the whole file. engine.seen: every event. */
export async function boot(lines = "", { config = `splash = off\n${lines}`, module = bundled, ...reset } = {}) {
  const engine = new StudioEngine(await createMenu(module));
  engine.seen = [];
  engine.on((event) => engine.seen.push(event));
  return engine.reset({ config, ...reset });
}

export const press = (engine, id, channel = 0, ms = 30) => { engine.key(id, channel, OP.DOWN); engine.step(ms); engine.key(id, channel, OP.UP); engine.step(15); };
export const shift = (engine, on, channel = 1) => engine.key(KEY.SHIFT, channel, on ? OP.DOWN : OP.UP);
export const withShift = (engine, run, channel = 1) => { shift(engine, true, channel); run(); shift(engine, false, channel); engine.step(15); };
export const openMenu = (engine) => withShift(engine, () => press(engine, KEY.MENU));
export const turn = (engine, detents) => { engine.key(KEY.KNOB, 0, OP.TURN, detents); engine.step(30); };
export const menuRow = (engine, label) => {
  for (let i = 0; i < 30 && engine.snapshot().menu.label !== label; i += 1) turn(engine, 1);
  return engine.snapshot().menu.label === label;
};
/** RRMODS' log so far, without the "<ms> tid=1" prefix. */
export const logged = (engine) => engine.seen.filter((event) => event.type === "log").map((event) => logMessage(event.line));
export const explained = (engine) => engine.seen.filter((event) => event.type === "explain").map((event) => event.text);
export { KEY, OP };

/**
 * Build menu.wasm from a checkout to a temporary file, never over its own
 * wasm/menu.wasm. { module, messages }, or { skip } without a wasm32 Clang and
 * wasm-ld or rust-lld.
 */
export async function buildMenu(root = REPO_ROOT) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), "rrmods-menu-"));
  try {
    const output = path.join(dir, "menu.wasm");
    const run = spawnSync("sh", [path.join(root, "studio/wasm/build-menu.sh")], { env: { ...process.env, STUDIO_WASM_OUTPUT: output }, encoding: "utf8" });
    if (run.status !== 0 && /Studio needs/.test(run.stderr ?? "")) return { skip: `WebAssembly toolchain unavailable: ${run.stderr.trim()}` };
    if (run.status !== 0) throw new Error(`The menu.wasm build failed:\n${run.stderr}`);
    return { module: await compileMenu(fs.readFileSync(output)), messages: run.stderr };
  } finally { fs.rmSync(dir, { recursive: true, force: true }); }
}
