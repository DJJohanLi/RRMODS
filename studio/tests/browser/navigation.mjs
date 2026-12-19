/*
 * Browser check: moving around without a mouse. The skip link keeps the section
 * on screen, navigation moves focus to what it shows, Escape closes the phone
 * menu, every section has the footer, and saved preferences can be cleared.
 */
import assert from "node:assert/strict";
import { phonePage } from "./helpers.mjs";

export const title = "navigation (skip link, focus, Escape, footer, clear preferences)";

const focused = (page) => page.evaluate(() => {
  const node = document.activeElement;
  return node.id || node.className || node.tagName;
});

export default async function navigation({ browser, base }) {
  const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  page.setDefaultTimeout(10000);
  await page.goto(`${base}#diagnose`, { waitUntil: "networkidle" });
  assert.equal(await focused(page), "BODY", "the first load does not move focus");
  // The skip link goes to the content of the section on screen, not to Discover.
  await page.keyboard.press("Tab");
  await page.keyboard.press("Enter");
  assert.equal(await focused(page), "main");
  assert.equal(new URL(page.url()).hash, "#diagnose");
  assert.equal(await page.locator('[data-view="diagnose"]').isVisible(), true);
  // Navigation moves focus to the new section's title, a deep link to its target, Back too.
  const go = (route) => page.locator(`#primary-nav [data-route="${route}"]`).press("Enter");
  await go("learn");
  assert.equal(await focused(page), "learn-title");
  await page.getByRole("link", { name: "read the RRMODS manual" }).press("Enter");
  assert.equal(await focused(page), "manual-root");
  await page.locator("#manual-root h2").first().waitFor();
  await page.goBack();
  assert.equal(await focused(page), "learn-title");
  // The simulator gets focus itself: its keyboard shortcuts only work inside it.
  await go("simulate");
  await page.waitForFunction(() => window.rrmodsSimulator?.engine);
  assert.equal(await page.evaluate(() => document.activeElement === window.rrmodsSimulator.root), true);
  await page.keyboard.down("Shift");
  await page.keyboard.press("m");
  await page.keyboard.up("Shift");
  await page.waitForFunction(() => window.rrmodsSimulator.snapshot().overlay === "menu");
  // Every section shows the notices and what is stored.
  const footer = page.locator(".site-footer");
  for (const route of ["discover", "learn", "simulate", "configure", "install", "diagnose"]) {
    if (route === "install") await page.route("https://api.github.com/**", (handler) => handler.fulfill({ status: 200, contentType: "application/json", body: "[]" }));
    await go(route);
    assert.equal(await footer.isVisible(), true, `${route} has the footer`);
  }
  const notices = await page.request.get(new URL(await footer.getByRole("link", { name: "Licences and notices" }).getAttribute("href"), base).href);
  assert.match(await notices.text(), /MIT License/);
  await footer.getByRole("link", { name: "Licences and notices" }).click();
  const licenceDialog = page.getByRole("dialog", { name: "Licences and notices" });
  await licenceDialog.getByText(/MIT License/).waitFor();
  await page.keyboard.press("Escape");
  assert.equal(await licenceDialog.count(), 0);
  await page.evaluate(() => { localStorage.setItem("rrmods-studio-hints", "off"); localStorage.setItem("unrelated", "keep"); });
  await footer.getByRole("button", { name: "Clear saved preferences" }).click();
  await footer.getByText(/^Cleared\./).waitFor();
  assert.deepEqual(await page.evaluate(() => Object.keys(localStorage)), ["unrelated"]);
  await page.close();

  const phone = await phonePage(browser);
  await phone.goto(`${base}#discover`, { waitUntil: "domcontentloaded" });
  const toggle = phone.locator(".nav-toggle");
  await toggle.click();
  await phone.locator("#primary-nav").getByRole("link", { name: "Install" }).focus();
  await phone.keyboard.press("Escape");
  assert.equal(await phone.locator("#primary-nav").isVisible(), false);
  assert.equal(await toggle.evaluate((node) => node === document.activeElement), true, "focus returns to the menu button");
  await phone.close();
}
