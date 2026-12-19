#!/usr/bin/env node
/*
 * RRMODS Studio: `node --check` every .js and .mjs file under studio/, so a
 * new folder is covered without editing package.json. Skips node_modules and
 * build output. Development only; part of `npm run check`.
 */
import fs from "node:fs";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const studio = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const SKIP = new Set(["node_modules", ".build", "build", ".git"]);

function files(dir) {
  return fs.readdirSync(dir, { withFileTypes: true }).flatMap((entry) => {
    if (SKIP.has(entry.name)) return [];
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) return files(full);
    return /\.m?js$/.test(entry.name) ? [full] : [];
  });
}

const found = files(studio).sort();
let failed = 0;
for (const file of found) {
  try {
    execFileSync(process.execPath, ["--check", file], { stdio: ["ignore", "ignore", "pipe"] });
  } catch (error) {
    failed += 1;
    console.error(`${path.relative(studio, file)}:\n${error.stderr}`);
  }
}
console.log(`Syntax: ${found.length - failed} of ${found.length} JavaScript files parse.`);
process.exit(failed ? 1 : 0);
