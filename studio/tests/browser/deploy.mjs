/*
 * Browser check: the site as a static host would publish it. Serves a copy of
 * a clean checkout below a subpath, as GitHub Pages does, with no network, and
 * opens every section. The runner fails it on any missing file, page error or
 * request to another host.
 */
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { REPO_ROOT, startStaticServer } from "../static-server.mjs";
import { allowErrors } from "./helpers.mjs";

export const title = "deploy (packaged site, two builds under a subpath, no network)";

export default async function deploy({ browser }) {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "rrmods-studio-site-"));
  let server;
  try {
    const packageSite = (...args) => execFileSync(process.execPath, [path.join(REPO_ROOT, "studio/tools/pack-site.mjs"), "--source", REPO_ROOT, "--out", root, ...args]);
    packageSite("--label", "Release test");
    packageSite("--preview", "test", "--label", "Preview test");
    for (const base of [root, path.join(root, "previews/test")]) {
      const archive = path.join(base, "studio/source.tar.gz");
      const entries = execFileSync("tar", ["-tzf", archive], { encoding: "utf8" }).split("\n");
      for (const name of ["studio/wasm/build-menu.sh", "studio/wasm/player.c", "studio/wasm/include/pthread.h", "source/third_party/xz/upstream/ui/pixel_font.h", "source/config/RRMODS.txt", "LICENSE"]) assert.ok(entries.includes(name), `source archive contains ${name}`);
      assert.ok(!entries.some((entry) => /(?:^|\/)\.build\/|\.key$|\.UPD$|\.wasm$|source\/work\//.test(entry)), "source archive excludes private and generated material");
      assert.deepEqual(execFileSync("tar", ["-xOf", archive, "studio/wasm/player.c"]), fs.readFileSync(path.join(REPO_ROOT, "studio/wasm/player.c")));
    }
    server = await startStaticServer({ root, base: "/RRMODS/" });
    const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
    page.setDefaultTimeout(20000);
    const missing = [];
    page.on("response", (response) => { if (response.status() >= 400) missing.push(response.url()); });
    // Offline, Install falls back to the saved release list.
    allowErrors(page, /ERR_INTERNET_DISCONNECTED|api\.github\.com/);
    await page.route("https://api.github.com/**", (route) => route.abort("internetdisconnected"));
    const ready = {
      discover: () => page.locator(".feature-more").waitFor(),
      learn: () => page.locator("#feature-directory-root .feature-group").first().waitFor(),
      "learn/manual": () => page.locator("#manual-root h2").first().waitFor(),
      simulate: () => page.waitForFunction(() => window.rrmodsSimulator?.engine),
      configure: () => page.locator(".rrm-cp-summary").getByText("No changes from the release file.").waitFor(),
      install: () => page.getByText(/Showing the release list saved with Studio/).waitFor(),
      diagnose: () => page.locator("[data-rrmods-diagnostics]").waitFor(),
    };
    for (const [route, wait] of Object.entries(ready)) {
      await page.goto("about:blank");
      await page.goto(`${server.url}#${route}`, { waitUntil: "load" });
      await wait();
      assert.deepEqual(await page.evaluate(() => [...document.images].filter((image) => image.complete && image.currentSrc && !image.naturalWidth).map((image) => image.src)), [], `${route}: images load`);
    }
    await page.goto(`${server.url}#simulate`);
    const picker = page.getByRole("combobox", { name: "RRMODS version" });
    await picker.locator("option[value^=http]").last().waitFor({ state: "attached" });
    const preview = await picker.locator("option[value^=http]").last().getAttribute("value");
    await picker.selectOption(preview);
    await page.waitForURL("**/previews/test/studio/#emulate");
    await ready.simulate();
    await picker.locator("option[value^=http]").last().waitFor({ state: "attached" });
    const release = await picker.locator("option[value^=http]").last().getAttribute("value");
    await picker.selectOption(release);
    await page.waitForURL(`${server.url}#emulate`);
    await ready.simulate();
    await page.getByRole("link", { name: "Licences and notices" }).click();
    const source = page.getByRole("link", { name: "Download matching source" });
    await source.waitFor();
    assert.equal((await page.request.get(new URL(await source.getAttribute("href"), page.url()).href)).ok(), true);
    await page.keyboard.press("Escape");
    await page.waitForLoadState("networkidle");
    assert.deepEqual(missing, [], "every file the site asks for is in the checkout");
    await page.close();
  } finally {
    await server?.close();
    fs.rmSync(root, { recursive: true, force: true });
  }
}
