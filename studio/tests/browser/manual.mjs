/*
 * Browser check: the feature poster opens in the image viewer, and Learn's
 * manual renders README.md with its contents list and deep links.
 */
import assert from "node:assert/strict";

export const title = "manual (README render, contents, deep link) and poster viewer";

export default async function manual({ page }) {
  const state = (expression, arg) => page.waitForFunction(expression, arg);
  await page.locator('#primary-nav [data-route="discover"]').click();
  await page.getByRole("link", { name: /Feature poster/ }).click();
  await state(() => document.querySelector("dialog.lightbox")?.open && document.querySelector(".lightbox-image").naturalWidth > 0);
  await page.keyboard.press("Escape");
  await state(() => !document.querySelector("dialog.lightbox").open);
  await page.getByRole("link", { name: /Read the manual/ }).click();
  const body = page.locator("#manual-root .manual-body");
  await body.getByRole("heading", { level: 2, name: /Troubleshooting/ }).waitFor();
  assert.equal(await body.locator("table").first().locator("th").first().textContent(), "Feature");
  assert.ok(await body.locator("table").count() >= 5, "the manual's tables render");
  // A contents link lands on its heading, even when README images above it load during the scroll.
  await page.locator(".manual-toc").getByRole("link", { name: "Troubleshooting", exact: true }).click();
  assert.equal(new URL(page.url()).hash, "#learn/manual/troubleshooting");
  await state(() => Math.abs(document.querySelector('[data-heading-id="troubleshooting"]').getBoundingClientRect().top) < 40);
}
