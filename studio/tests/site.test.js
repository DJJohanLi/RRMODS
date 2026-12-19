/* The site as a static host serves it: every file it asks for is in a clean checkout,
 * with that exact spelling, by a relative address, and nothing comes from another host.
 * Also the licence notices and the stored preferences. tests/browser/deploy.mjs opens
 * the same checkout under a subpath. */
import test from "node:test";
import { buildChoices } from "../js/release-picker.js";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import os from "node:os";
import { isPublicSiteFile, resolvePublicFile, resolveBuildSourceFile } from "../tools/site-files.mjs";
import { clearPreferences } from "../js/preferences.js";
import { checkoutFiles } from "./fixtures/site-copy.mjs";
import { REPO_ROOT } from "./static-server.mjs";

const files = new Set(checkoutFiles());
const read = (name) => fs.readFileSync(path.join(REPO_ROOT, name), "utf8").replace(/\r\n/g, "\n");

/** The addresses a page, stylesheet or module asks for while running. */
function references(name, text) {
  const find = (source, ...patterns) => patterns.flatMap((pattern) => [...source.matchAll(pattern)].map((match) => match[1]));
  if (name.endsWith(".html")) return find(text, /\b(?:src|href)="([^"]+)"/g);
  if (name.endsWith(".css")) return find(text, /url\(\s*["']?([^"')]+)/g, /@import\s+["']([^"']+)/g);
  return find(text.replace(/\/\*[^]*?\*\//g, ""), /\bfrom\s+["']([^"']+)["']/g, /\bimport\s+["']([^"']+)["']/g, /\bimport\(\s*["']([^"']+)["']/g,
    /new URL\(\s*["']([^"']+)["']\s*,\s*import\.meta\.url/g);
}

test("D06: from index.html on, every file Studio loads is in a clean checkout, by relative address and exact case", () => {
  const queue = ["studio/index.html"];
  const seen = new Set(queue);
  const problems = [];
  while (queue.length) {
    const name = queue.shift();
    for (const reference of references(name, read(name))) {
      if (reference.startsWith("#") || reference.startsWith("data:")) continue;
      if (/^https?:/.test(reference)) {
        if (!name.endsWith(".html") || !read(name).includes(`<a href="${reference}"`)) problems.push(`${name} loads ${reference} from another host`);
        continue;
      }
      if (reference.startsWith("/")) { problems.push(`${name} uses ${reference}, which breaks below a subpath`); continue; }
      const target = path.posix.normalize(path.posix.join(path.posix.dirname(name), reference.split(/[?#]/)[0]));
      if (target.endsWith("/")) continue;
      if (target.startsWith("..")) problems.push(`${name} reaches outside the repository: ${reference}`);
      else if (!files.has(target)) problems.push(`${name} needs ${target}, which a clean checkout does not have (missing, ignored by Git or spelled differently)`);
      else if (!seen.has(target) && /\.(js|css|html)$/.test(target)) { seen.add(target); queue.push(target); }
    }
  }
  assert.deepEqual(problems, []);
  for (const needed of ["studio/js/app.js", "studio/sim/ui.js", "studio/js/releases.js", "studio/css/base.css"]) assert.ok(seen.has(needed), `the walk reaches ${needed}`);
  for (const data of ["README.md", "source/config/RRMODS.txt", "source/build.sh", "studio/js/releases.json", "studio/wasm/menu.wasm"]) assert.ok(files.has(data), `${data} is in a clean checkout`);
});

test("E04: the notices Studio ships match the repository's, and every section links to them", () => {
  const notices = read("studio/NOTICES.txt");
  const xz = /## XZ Mods[^]*?```\n([^]*?)```/.exec(read("THIRD_PARTY_NOTICES.md"))?.[1].trim();
  assert.ok(xz, "THIRD_PARTY_NOTICES.md has an XZ Mods licence");
  assert.ok(notices.includes(xz), "studio/NOTICES.txt must hold the XZ Mods licence word for word: copy it from THIRD_PARTY_NOTICES.md");
  const html = read("studio/index.html");
  const footer = html.slice(html.indexOf("</main>"));
  assert.match(footer, /<footer class="site-footer">[^]*Not affiliated with or endorsed by[^]*href="\.\/NOTICES\.txt"/, "the footer sits outside the sections, so all of them show it");
});

test("D05: clearing removes Studio's own preferences and nothing else, with or without the simulator", async () => {
  const store = (entries) => {
    const map = new Map(Object.entries(entries));
    return { map, get length() { return map.size; }, key: (index) => [...map.keys()][index] ?? null, removeItem: (key) => map.delete(key) };
  };
  const storage = store({ "rrmods-studio-hints": "on", other: "keep", "rrmods-studio-log": "open", "rrmods-studio-future": "1" });
  assert.equal(clearPreferences({ storage: () => storage }), true);
  assert.deepEqual([...storage.map.keys()], ["other"]);
  assert.equal(clearPreferences({ storage: () => { throw new Error("blocked"); } }), false);
});


test("public server and package allowlist exclude keys, local builds, private docs and symlinks", () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "rrmods-site-security-"));
  try {
    fs.mkdirSync(path.join(root, "studio/js"), { recursive: true });
    fs.writeFileSync(path.join(root, "studio/js/app.js"), "// public");
    fs.writeFileSync(path.join(root, "secret.txt"), "private fixture");
    fs.symlinkSync(path.join(root, "secret.txt"), path.join(root, "studio/js/link.js"));
    fs.symlinkSync(path.join(root, "studio/js"), path.join(root, "studio/sim"));
    assert.ok(resolvePublicFile(root, "studio/js/app.js"));
    for (const name of ["secret.txt", "studio/js/link.js", "studio/sim/app.js", "studio/js/../js/app.js", "source/work/aes256.key", "studio/wasm/.build/menu.wasm", "studio/docs/AUDIT-2026-12-15.md", ".git/config"]) {
      assert.equal(resolvePublicFile(root, name), null, name);
      assert.equal(resolveBuildSourceFile(root, name), null, name);
    }
    assert.ok(isPublicSiteFile("RRMODS-v1.2.0-beta.1.zip"));
    fs.mkdirSync(path.join(root, "studio/wasm"));
    fs.writeFileSync(path.join(root, "studio/wasm/host.c"), "// public source");
    assert.ok(resolveBuildSourceFile(root, "studio/wasm/host.c"));
    assert.equal(resolvePublicFile(root, "studio/wasm/host.c"), null);
  } finally { fs.rmSync(root, { recursive: true, force: true }); }
});

test("build choices use complete same-origin snapshots and local bundled mode", async () => {
  const page = new URL("https://example.com/RRMODS/studio/#simulate/keys");
  const load = async () => ({ ok: true, json: async () => ({ current: { label: "Release" }, builds: [
    { label: "Preview", href: "../previews/one/studio/" },
    { label: "Cross-origin", href: "https://elsewhere.test/studio/" },
  ] }) });
  const hosted = await buildChoices(page, null, load);
  assert.deepEqual(hosted.map((item) => item.label), ["Release", "Preview"]);
  assert.equal(hosted[1].url, "https://example.com/RRMODS/previews/one/studio/#emulate/keys");
  const local = await buildChoices(page, "true", load);
  assert.equal(local[0].selected, true);
  assert.match(local[1].url, /\?build=bundled#emulate\/keys$/);
});
