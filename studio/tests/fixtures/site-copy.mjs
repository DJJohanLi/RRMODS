/*
 * Test helper: a temporary copy of the files a clean checkout would hold (what
 * Git tracks or would add), and a made-up RRMODS feature to put into it. The
 * repository itself is only read.
 */
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { REPO_ROOT } from "../static-server.mjs";

/** Repository files as a clean checkout has them: ignored build output and local tools are left out. */
export function checkoutFiles() {
  const list = execFileSync("git", ["ls-files", "-z", "--cached", "--others", "--exclude-standard"], { cwd: REPO_ROOT, encoding: "utf8", maxBuffer: 1 << 26 });
  return [...new Set(list.split("\0"))].filter((name) => name && fs.statSync(path.join(REPO_ROOT, name), { throwIfNoEntry: false })?.isFile());
}

/** Copy the checkout to a new temporary folder. Returns { root, remove() }. */
export function copySite() {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "rrmods-studio-"));
  for (const name of checkoutFiles()) {
    const target = path.join(root, name);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.copyFileSync(path.join(REPO_ROOT, name), target);
  }
  return { root, remove: () => fs.rmSync(root, { recursive: true, force: true }) };
}

const LOOPER_C = `#include "rrm.h"
static int start(void) {
    const char *size = rrm_cfg("looper_size");
    int mix = num("looper_mix", 40, 0, 100);
    int on = rrm_cfg_on("looper_debug", 0);   /* bench: log every loop */
    return rrm_cfg_on("looper", 1);
}
const rrm_module rrm_mod_looper = { "looper", 1, start, 0, 0 };
`;
const HIDDEN_C = `#include "rrm.h"
const rrm_module rrm_mod_phaser = { "phaser", 0, start, 0, 0 };
`;

/**
 * Add a made-up release to a copy: a module with settings in RRMODS.txt, an
 * experimental module that is only in the C source, a README section, a
 * feature-table row and a RESULT. Nothing under studio/ changes.
 */
export function addMadeUpFeature(root) {
  const edit = (name, change) => {
    const file = path.join(root, name);
    const before = fs.readFileSync(file, "utf8");
    const after = change(before);
    if (after === before) throw new Error(`addMadeUpFeature: ${name} has changed shape; adjust tests/fixtures/site-copy.mjs`);
    fs.writeFileSync(file, after);
  };
  const add = (name, text) => {
    fs.mkdirSync(path.dirname(path.join(root, name)), { recursive: true });
    fs.writeFileSync(path.join(root, name), text);
  };
  add("source/src/mods/looper/looper.c", LOOPER_C);
  add("source/src/mods/phaser/phaser.c", HIDDEN_C);
  edit("source/build.sh", (text) => text.replace(/^SRCS="/m, 'SRCS="src/mods/looper/looper.c src/mods/phaser/phaser.c '));
  edit("source/src/core/modules.c", (text) => text.replace(/^extern const rrm_module/m,
    "extern const rrm_module rrm_mod_phaser;    /* src/mods/phaser: a phaser on the mic */\nextern const rrm_module"));
  edit("source/config/RRMODS.txt", (text) => `${text.trimEnd()}

# --- Looper ---
# Loop roll: hold a pad to repeat the last beats. on / off
looper = on
# Loop length: short / medium / long
looper_size = medium
# How much of the loop you hear, 0-100
looper_mix = 40
`);
  edit("README.md", (text) => text
    .replace(/^## Settings/m, "### Loop roll\n\nHold a pad to repeat the last beats. Let go to carry on.\n\n## Settings")
    .replace(/^\| \*\*/m, "| **Loop roll** | SHIFT + hold a pad |\n| **")
    .replace(/^\|\s*RESULT\s*\|.*\n\|[-| :]+\|\n/m, (head) => `${head}| \`LOOPER_WAIT\` | The looper waits for a beat. |\n`));
}
