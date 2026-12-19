/* Package static Studio snapshots for CI artifacts or Pages. Only public
 * site inputs are copied. A preview is a whole checkout's site, so its WASM,
 * defaults, C descriptions and manual stay together.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { execFileSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { parseArgs } from "node:util";
import { resolvePublicFile, resolveBuildSourceFile } from "./site-files.mjs";
import { settingsVersion } from "../js/releases.js";

const here = fileURLToPath(new URL("../../", import.meta.url));
const { values } = parseArgs({ options: {
  out: { type: "string" }, source: { type: "string" }, label: { type: "string" }, preview: { type: "string" },
} });
if (!values.out) throw new Error("Usage: node studio/tools/pack-site.mjs --out <directory> [--source <checkout>] [--label <name>] [--preview <id>]");
const output = path.resolve(values.out);
const source = path.resolve(values.source || here);
const git = (...args) => execFileSync("git", ["-C", source, ...args], { encoding: "utf8" }).trim();
let revision = null, sourceUrl = null;
try {
  revision = git("rev-parse", "HEAD");
  const remote = /^(?:https:\/\/github\.com\/|git@github\.com:)([\w.-]+)\/([\w.-]+?)(?:\.git)?$/.exec(git("remote", "get-url", "origin"));
  if (remote) sourceUrl = `https://github.com/${remote[1]}/${remote[2]}/tree/${revision}`;
} catch { /* A local checkout may have no committed source or GitHub remote. */ }
const commit = revision?.slice(0, 7) || "uncommitted";
const dirty = Boolean(git("status", "--porcelain", "--", ".", ":(exclude)studio/wasm/menu.wasm"));
const preview = values.preview;
if (preview && !/^[a-zA-Z0-9][a-zA-Z0-9_-]*$/.test(preview)) throw new Error("The preview ID must be a simple directory name");
const relativeRoot = preview ? `previews/${preview}` : "";
const target = path.join(output, relativeRoot);
if (fs.existsSync(target) && fs.readdirSync(target).length) throw new Error(`Output directory already contains files: ${target}`);
if (preview && !fs.existsSync(path.join(output, "studio/builds.json"))) throw new Error("Package the main site before adding a preview");

const files = new Set(git("ls-files", "-z", "--cached", "--others", "--exclude-standard").split("\0"));
for (const name of files) {
  const from = resolvePublicFile(source, name);
  if (!from) continue;
  const to = path.join(target, name);
  fs.mkdirSync(path.dirname(to), { recursive: true });
  fs.copyFileSync(from, to);
}
for (const file of ["README.md", "source/config/RRMODS.txt", "studio/index.html", "studio/wasm/menu.wasm"]) {
  if (!fs.existsSync(path.join(target, file))) throw new Error(`Missing required site file ${file}`);
}
// Archive the actual public build inputs, including a copied Studio preview,
// so the corresponding source remains available even for an uncommitted snapshot.
const sourceArchive = "source.tar.gz";
const sourceFiles = [...files].filter((name) => resolveBuildSourceFile(source, name));
execFileSync("tar", ["-czf", path.join(target, "studio", sourceArchive), "-C", source, "-T", "-"], {
  input: sourceFiles.join("\n") + "\n", env: { ...process.env, COPYFILE_DISABLE: "1" },
});
const version = settingsVersion(fs.readFileSync(path.join(target, "source/config/RRMODS.txt"), "utf8")) || "current";
const label = `${values.label || (preview ? `Preview ${preview}` : `RRMODS ${version}`)} · ${commit}${dirty ? " (working tree)" : ""}`;
const record = { label, commit, version, preview: Boolean(preview), sourceArchive, sourceUrl, dirty };
const write = (relative, object) => fs.writeFileSync(path.join(output, relative, "studio/builds.json"), `${JSON.stringify(object, null, 2)}\n`);
write(relativeRoot, { current: record, builds: [] });
fs.writeFileSync(path.join(output, ".nojekyll"), "");
fs.writeFileSync(path.join(output, "index.html"), '<!doctype html><meta charset="utf-8"><meta http-equiv="refresh" content="0; url=studio/"><title>RRMODS Studio</title><a href="studio/">Open RRMODS Studio</a>\n');

const roots = [""];
const previews = path.join(output, "previews");
if (fs.existsSync(previews)) {
  for (const dir of fs.readdirSync(previews, { withFileTypes: true })) {
    if (dir.isDirectory() && fs.existsSync(path.join(previews, dir.name, "studio/builds.json"))) roots.push(`previews/${dir.name}`);
  }
}
const builds = roots.map((root) => ({ root, ...JSON.parse(fs.readFileSync(path.join(output, root, "studio/builds.json"), "utf8")).current }));
for (const build of builds) {
  const { root, ...current } = build;
  write(root, { current, builds: builds.filter((other) => other.root !== root).map((other) => ({
    label: other.label, version: other.version,
    href: `${path.posix.relative(path.posix.join(root, "studio"), path.posix.join(other.root, "studio"))}/`,
  })) });
}
console.log(`Packaged ${label} in ${target}`);
