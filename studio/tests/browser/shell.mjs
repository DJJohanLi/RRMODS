/* Browser check: the shell loads on Discover with its artwork. */
import assert from "node:assert/strict";

export const title = "shell (Discover, title, artwork)";

export default async function shell({ page, base }) {
  await page.goto(`${base}#discover`, { waitUntil: "networkidle" });
  assert.match(await page.title(), /Discover/);
  assert.equal(await page.locator('[data-view="discover"]').isVisible(), true);
  await page.waitForFunction(() => document.querySelector(".hero-device img").naturalWidth > 0);
}
