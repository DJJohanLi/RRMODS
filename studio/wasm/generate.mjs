/* Build-time half of the simulator (run by build-menu.sh): reads RRMODS'
 * module list, settings and source, and writes the C files that let the
 * production code run on Studio's simulated player (player.h). Nothing here
 * names a feature, so a new module, setting or menu row needs no edit:
 *   - every module in source/src/core/modules.c is listed, in its order, with
 *     its own name, def_on and dynamic flag, its live() if it has one, and its
 *     text from RRMODS.txt;
 *   - each module's C file is adapted (below) and offered to the compiler;
 *   - a module that does not compile, or whose init finds something the
 *     simulated player lacks, still starts as "ON" and is marked "not simulated";
 *   - every function in the headers gets a weak stand-in, used only when the
 *     real one is not built, so the menu links whatever it calls;
 *   - glue/<file>.c reads a file's own variables. If they changed and it no longer
 *     compiles, the file is built without it, and its exports answer 0 or "".
 * The only changes to the C text: calls through a fixed player address go to
 * the simulated player, and a thread's endless loop runs one pass per wake-up.
 * Usage: node generate.mjs <output directory>
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const SOURCE = path.join(HERE, "../../source");
const SRC = path.join(SOURCE, "src");
const OUT = process.argv[2];

/* Modules Studio does not try to run, and why. Their settings, boot line and
 * state are still shown. Everything else, new modules included, is tried. */
const SKIP = {
  flac: "Studio plays no audio files",
  prof: "Studio has no player to measure",
  pmwatch: "Studio has no power manager to watch",
  observe: "Studio has no display hardware to watch",
  ledtest: "Studio has no panel LEDs to test",
  stemprobe: "Studio plays no stems",
};
/* Modules whose device half is a file of Studio's own (stems: no sound). */
const HOSTED = { stems: "stems_host.c" };
/* C files Studio answers for itself: host.c, player.c, screen_host.c,
 * library_host.c, stems_host.c. Every other file is built as it is. */
const REPLACED = [
  "core/modules.c", "core/rrm_hook.c", "core/rrm_cpu.c",
  "platform/stockui.c", "platform/media.c", "platform/peek.c",
  "mods/stems/stembank.c", "mods/stems/stemcache.c", "mods/stems/stemmix.c", "mods/stems/stemsrc.c", "mods/stems/stemsync.c",
  "mods/stems/stems.c",
];

/* Not part of the library: the loader runs on its own, abi/ is addresses only.
 * Every other folder of source/src is built, also one added later. */
const NOT_PLAYER_CODE = /^(abi|loader)\//;

const read = (file) => fs.readFileSync(file, "utf8");
const quote = (text) => `"${String(text).replace(/\\/g, "\\\\").replace(/"/g, '\\"').replace(/[^\x20-\x7e]/g, "")}"`;
const listFiles = (dir, suffix) => fs.readdirSync(dir, { recursive: true }).map(String).filter((file) => file.endsWith(suffix)).sort();

/* ------------------------------ the modules ------------------------------- */
function findModules() {
  const files = listFiles(path.join(SRC, "mods"), ".c");
  const defined = {};
  for (const file of files) {
    const text = read(path.join(SRC, "mods", file));
    /* { "name", def_on, init, poll, dynamic }, or with .name = ... */
    for (const [, variable, body] of text.matchAll(/const\s+rrm_module\s+rrm_mod_(\w+)\s*=\s*\{([^}]*)\}/g)) {
      const parts = body.split(",").map((part) => part.trim());
      const field = (name, at) => new RegExp(`\\.${name}\\s*=\\s*([^,]+)`).exec(body)?.[1].trim() ?? (parts[at]?.startsWith(".") ? "0" : parts[at] ?? "0");
      defined[variable] = { variable, name: /"([^"]+)"/.exec(body)?.[1] ?? variable, defOn: Number(field("def_on", 1)) || 0, dynamic: Number(field("dynamic", 4)) || 0, live: !/^(0|NULL)$/.test(field("live", 5)), file: path.join("mods", file) };
    }
  }
  const registry = read(path.join(SRC, "core/modules.c"));
  const order = [...registry.matchAll(/&rrm_mod_(\w+)/g)].map(([, variable]) => variable);
  return order.map((variable) => {
    if (!defined[variable]) console.error(`Not simulated: modules.c lists rrm_mod_${variable}, but no file in source/src/mods defines it.`);
    const note = new RegExp(`rrm_module\\s+rrm_mod_${variable}\\s*;\\s*/\\*\\s*(?:src/\\S+:\\s*)?(.*?)\\s*\\*/`).exec(registry);
    return { variable, name: variable, defOn: 0, dynamic: 0, file: "", ...defined[variable], note: note ? note[1].replace(/\s*\(d\d+[^)]*\)/, "") : "" };
  });
}

/* The text without the list of values a setting takes ("on / off / ..."), ending in a full stop. */
const asSentence = (text) => {
  const said = (text[0] ?? "").toUpperCase() + text.slice(1).replace(/\s*(?:\w+ = )?on \/ off(?: \/ [a-z]+)*(?:; \w+ = \w+ \/ \w+)*/g, "").trim();
  return said && !/[.!?]$/.test(said) ? `${said}.` : said;
};
/** What RRMODS.txt says about a setting: the comment block above its line. */
function aboutSettings() {
  const about = {};
  let comment = [];
  for (const line of read(path.join(SOURCE, "config/RRMODS.txt")).split(/\r?\n/)) {
    const note = /^#\s?(.*)$/.exec(line);
    const setting = /^#?\s*([a-z0-9_]+)\s*=\s*\S/i.exec(line);
    if (setting && comment.length) about[setting[1].toLowerCase()] ??= comment.join(" ");
    if (note && !/^-{3}/.test(note[1]) && !(setting && line.startsWith("#"))) comment.push(note[1].trim());
    else if (!line.trim() || /^#\s?-{3}/.test(line)) comment = [];
  }
  return about;
}

/* ------------------------- adapting one C file ---------------------------- */
const DECLARATION = /^(\s*)((?:unsigned|signed|long|int|short|char|float|double|size_t|uint\d+_t|int\d+_t|\s)+?)\s+([^;]+);(.*)$/;

/* "int a = 1, b;" -> "static int a, b; if (!sim_begun) { a = 1; }", for each declaration on a line. */
function keepLocals(line) {
  const match = DECLARATION.exec(line);
  if (!match) return line;
  const parts = match[3].split(/,(?![^(]*\))/).map((part) => /^\s*(\w+)\s*(?:=\s*([\s\S]+))?$/.exec(part));
  if (parts.some((part) => !part)) return line;
  const set = parts.filter((part) => part[2]).map((part) => `${part[1]} = ${part[2].trim()};`).join(" ");
  return `${match[1]}static ${match[2].trim()} ${parts.map((part) => part[1]).join(", ")};${set ? ` if (!sim_begun) { ${set} }` : ""}${keepLocals(match[4])}`;
}

/* A thread function: `static void *name(void *arg) { ... for (;;) { ... usleep(x) ... } }`.
 * Each wake-up calls it again from the top, so what comes before the loop runs
 * once, its variables are kept (static), and usleep ends the pass. */
function stepThreads(text) {
  const threads = [];
  const lines = text.split("\n");
  for (let i = 0; i < lines.length; i += 1) {
    const head = /^static\s+void\s*\*\s*(\w+)\s*\(\s*void\s*\*\s*\w+\s*\)\s*$/.exec(lines[i]);
    if (!head || lines[i + 1] !== "{") continue;
    let end = i + 2;
    while (end < lines.length && lines[end] !== "}") end += 1;
    let loop = i + 2;
    while (loop < end && !/^\s*for\s*\(\s*;\s*;\s*\)\s*\{\s*$/.test(lines[loop])) loop += 1;
    const body = lines.slice(loop + 1, end);
    const at = body.findIndex((line) => /\busleep\s*\(/.test(line));
    if (loop === end || at < 0 || body.filter((line) => /\busleep\s*\(/.test(line)).length !== 1) continue;
    const sleepsFirst = !body.slice(0, at).some((line) => line.includes("{"));
    const declared = [], once = [];
    for (let k = i + 2, depth = 0; k < loop; k += 1) {
      const line = lines[k].replace(/\/\*.*?\*\//g, "");
      const kept = depth ? lines[k] : keepLocals(line);
      if (!depth && (kept !== line || !line.includes("("))) declared.push(kept); else once.push(line);
      depth += line.split("{").length - line.split("}").length;
    }
    declared.push("if (!sim_begun) {", ...once, "}");
    lines.splice(i + 2, loop - i - 2, declared.join(" "), ...Array(loop - i - 3 < 0 ? 0 : loop - i - 3).fill(""));
    if (loop === i + 2) { loop += 1; end += 1; }
    lines[i + 1] = "{ static int sim_begun;";
    lines[loop] = lines[loop].replace(/for/, "sim_begun = 1; for");
    lines[loop + 1 + at] = lines[loop + 1 + at].replace(/\busleep\s*\(/, `SIM_SLEEP_${sleepsFirst ? "FIRST" : "LAST"}(`);
    threads.push(head[1]);
    i = end;
  }
  return { text: lines.join("\n"), threads };
}

function adapt(file) {
  const { text, threads } = stepThreads(read(path.join(SRC, file)));
  const started = [...text.matchAll(/pthread_create\s*\([^,]+,[^,]+,\s*(\w+)\s*,/g)].map(([, name]) => name);
  return {
    started: [...new Set(started)].map((name) => `SIM_STEPS_${name} = ${threads.includes(name) ? 1 : 0}`),
    /* ((type)(uintptr_t)ADDRESS)(...): a call without the CALL macro */
    text: text.replace(/\(uintptr_t\)\s*([A-Z][A-Z0-9_]*)\)\(/g, "sim_fn($1))(")
      /* static type name = (type)(uintptr_t)ADDRESS; -- a stock function kept by name */
      .replace(/^static\s+(\w+)\s+(\w+)\s*=\s*\(\1\)\(uintptr_t\)\s*(\w+)\s*;/gm, "#define $2 (($1)sim_fn($3))"),
  };
}

function writeUnit(name, file) {
  const { text, started } = adapt(file);
  const base = path.basename(file, ".c");
  const glue = path.join(HERE, "glue", `${base}.c`);
  fs.writeFileSync(path.join(OUT, `${name}.c`), [
    `/* Written by generate.mjs from source/src/${file}. */`,
    `#include "player.h"`,
    started.length ? `enum { ${started.join(", ")} };      /* can this thread run one pass at a time? */` : "",
    `#line 1 ${quote(path.join(SRC, file))}`,
    text,
    fs.existsSync(glue) ? `#ifndef STUDIO_NO_GLUE\n#include ${quote(glue)}\n#endif` : "",
    "",
  ].join("\n"));
}

/* ------------------------------- stand-ins -------------------------------- */
/* A weak definition for every function the headers declare. Where a header has
 * one `int rrm_x_info(int *)` and one `int rrm_x_set(int)`, they keep a value,
 * so a simple switch of a module Studio cannot run still works in the menu. */
function standIns(modules) {
  const seen = new Set();
  const units = [];
  for (const file of listFiles(SRC, ".h").filter((name) => !name.startsWith("abi"))) {
    const text = read(path.join(SRC, file)).replace(/\/\*[\s\S]*?\*\//g, "").replace(/\/\/.*$/gm, "");
    const owner = modules.find((module) => path.dirname(module.file) === path.dirname(file));
    const prototypes = [...text.matchAll(/^(?!\s*(?:static|typedef|extern|return|#))([A-Za-z_][\w\s]*?[\s*]+)(\w+)\s*\(([^;{}]*?)\)\s*(?:__attribute__\s*\(\(.*?\)\)\s*)?;/gm)]
      .map(([, type, name, args]) => ({ type: type.trim(), name, args: args.trim() }))
      .filter((item) => !seen.has(item.name) && !item.args.includes("..."));
    if (!prototypes.length) continue;
    const info = prototypes.filter((item) => /_info$/.test(item.name) && /^int\s*\*\s*\w*$/.test(item.args));
    const set = prototypes.filter((item) => /_set(_\w+)?$/.test(item.name) && /^int(\s+\w+)?$/.test(item.args));
    const kept = owner && info.length === 1 && set.length === 1 ? { name: owner.name, info: info[0].name, set: set[0].name } : null;
    const out = [`#include "player.h"`, `#include ${quote(path.join(SRC, file))}`];
    if (kept) out.push("static int kept;");
    for (const item of prototypes) {
      seen.add(item.name);
      out.push(`__attribute__((weak)) ${item.type} ${item.name}(${parameters(item.args)}) { ${standInBody(item, kept)} }`);
    }
    units.push({ unit: `stand_in_${units.length}`, file, text: `${out.join("\n")}\n` });
  }
  return units;
}

/** The same for what glue/*.c defines, for a file built without its glue. */
function glueStandIns() {
  const dir = path.join(HERE, "glue");
  const out = [`#include "player.h"`];
  for (const file of listFiles(dir, ".c")) {
    for (const [, exported = "", type, name, args] of read(path.join(dir, file)).matchAll(/^(EXPORT\(\w+\)\s*)?(?!static\b)((?:const\s+)?\w+[\s*]+)(\w+)\s*\(([^;{}()]*)\)\s*\{/gm)) {
      if (out.some((line) => line.includes(` ${name}(`) || line.includes(`*${name}(`))) continue;      /* one version of it per #ifdef */
      out.push(`__attribute__((weak)) ${exported}${type.trim()} ${name}(${parameters(args.trim())}) { ${/\*\s*$/.test(type) ? 'return "";' : /^void\s*$/.test(type) ? "" : "return 0;"} }`);
    }
  }
  return { unit: "stand_in_glue", file: "", text: `${out.join("\n")}\n` };
}

/** A prototype's arguments with names of our own: a0, a1, ... */
function parameters(args) {
  if (args === "void" || !args) return "void";
  return args.split(/,(?![^(]*\))/).map((part, index) => {
    const text = part.trim();
    if (/\(\s*\*\s*\w*\s*\)/.test(text)) return text.replace(/\(\s*\*\s*\w*\s*\)/, `(*a${index})`);
    const array = /^(.*?)(\w+)((?:\[[^\]]*\])+)$/.exec(text);
    if (array) return `${array[1]}a${index}${array[3]}`;
    const named = /^(.*[\s*])(\w+)$/.exec(text);
    const bare = !named || /^(int|long|unsigned|char|float|double|short|size_t|\w+_t)$/.test(named[2]);
    return bare ? `${text} a${index}` : `${named[1]}a${index}`;
  }).join(", ");
}

function standInBody({ type, name }, kept) {
  if (kept?.info === name) return `*a0 = kept; return sim_module_on(${quote(kept.name)}) ? 0 : -1;`;
  if (kept?.set === name) return `if (!sim_module_on(${quote(kept.name)})) return -1; kept = a0; rrm_log("STUDIO %s is now %d (kept only: Studio does not simulate it)", ${quote(kept.name)}, a0); return 0;`;
  if (type === "void") return "";
  if (/char\s*\*$/.test(type)) return 'return "?";';
  if (/\*$/.test(type)) return "return 0;";
  if (/^(int|long)$/.test(type)) return /_(info|set\w*|init|install|action)$|_hook/.test(name) ? "return -1;" : "return 0;";
  if (/^(unsigned( int| long)?|float|double|u?int\d+_t|size_t)$/.test(type)) return "return 0;";
  return `return (${type}){ 0 };`;
}

/* A module that can be switched while it runs (rrm_module.live). For one whose
 * device half is Studio's own, that file has sim_<module>_live(int on). */
function liveEntry(module, index) {
  if (!module.live) return [];
  const hosted = HOSTED[module.variable] && `sim_${module.variable}_live`;
  return [...(hosted ? [`void ${hosted}(int on) __attribute__((weak));`] : []),
    `static void live_${index}(int on) { const rrm_module *m = REAL_${index}; sim_module_live(${index}, ${hosted || "m ? m->live : 0"}, on); }`];
}

/* ------------------------------- write it all ------------------------------ */
const modules = findModules();
const about = aboutSettings();
const skipped = modules.filter((module) => SKIP[module.variable]).map((module) => module.file);
const units = listFiles(SRC, ".c")
  .filter((file) => !NOT_PLAYER_CODE.test(file) && !REPLACED.includes(file) && !skipped.includes(file))
  .map((file) => ({ file, unit: file.replace(/\W/g, "_"), required: file === "core/rrm_core.c" }));
for (const { file, unit } of units) writeUnit(unit, file);
const unitOf = (module) => units.find((item) => item.file === module.file)?.unit;
/* registry.c is compiled last: -DRUN_<unit> for each module file that compiled. */
fs.writeFileSync(path.join(OUT, "registry.c"), [
  "/* Written by generate.mjs from source/src/core/modules.c: the modules, in order. */",
  '#include "player.h"',
  ...modules.map((module) => `extern const rrm_module rrm_mod_${module.variable} __attribute__((weak));`),
  ...modules.flatMap((module, index) => {
    const guard = HOSTED[module.variable] ? "1" : SKIP[module.variable] ? "0" : `defined(RUN_${unitOf(module)})`;
    return [`#if ${guard}`, `#define REAL_${index} &rrm_mod_${module.variable}`, "#else", `#define REAL_${index} 0`, "#endif",
      `static int init_${index}(void) { return sim_module_init(${index}); }`, `static void poll_${index}(void) { sim_module_poll(${index}); }`, ...liveEntry(module, index)];
  }),
  "const sim_module SIM_MODULES[] = {",
  ...modules.map((module, index) => `    { ${quote(module.name)}, REAL_${index}, ${quote(SKIP[module.variable] || "")}, ${quote(asSentence(about[module.name] || module.note))} },`),
  "};",
  ...modules.map((module, index) => `static const rrm_module entry_${index} = { ${quote(module.name)}, ${module.defOn}, init_${index}, poll_${index}, ${module.dynamic}${module.live ? `, live_${index}` : ""} };`),
  "const rrm_module *const rrm_modules[] = {",
  ...modules.map((_, index) => `    &entry_${index},`),
  "    0",
  "};",
  `const int SIM_N_MODULES = ${modules.length};`,
  "",
].join("\n"));
const standInUnits = [...standIns(modules), glueStandIns()];
for (const { unit, text } of standInUnits) fs.writeFileSync(path.join(OUT, `${unit}.c`), text);
/* For build-menu.sh, a line each: unit, whether the build needs it, source folder. */
fs.writeFileSync(path.join(OUT, "units.txt"), [
  ...units.map(({ file, unit, required }) => `${unit} ${required ? "required" : "optional"} ${path.dirname(path.join(SRC, file))}`),
  ...standInUnits.map(({ unit, file }) => `${unit} optional ${path.dirname(path.join(SRC, file))}`),
  "",
].join("\n"));
