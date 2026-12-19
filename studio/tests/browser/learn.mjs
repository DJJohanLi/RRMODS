/*
 * Browser check: Learn. Leaving Simulate pauses its clock; the feature search
 * finds a README card, and its lesson follows the production menu state.
 */
import assert from "node:assert/strict";
import { sim } from "./helpers.mjs";

export const title = "learn (directory search, paused clock, browser lesson)";

export default async function learn({ page }) {
  const { snap, control, scroll } = sim(page);

  // Pausing Simulate (another route) stops the clock.
  await page.locator('#primary-nav [data-route="learn"]').click();
  await page.getByText("RRMODS control chart", { exact: true }).click();
  await page.waitForFunction(() => document.querySelector(".guide-illustration img").naturalWidth > 0);
  const pausedTime = (await snap()).time;
  await page.getByRole("searchbox", { name: "Find a feature" }).fill("MODS browser");
  const tutorial = page.locator('#feature-directory-root [data-feature-id="browser"]').getByRole("link", { name: "Try it →" });
  await tutorial.waitFor();
  await page.waitForTimeout(150);
  assert.equal((await snap()).time, pausedTime);

  // A lesson follows the production menu state.
  await tutorial.click();
  const lesson = page.locator('[data-lesson="browser"]');
  assert.match(await lesson.textContent(), /1 of 6/);
  await lesson.getByRole("button", { name: "Hint" }).click();
  await lesson.getByText(/switch on HOLD/).waitFor();
  await control("menu").focus();
  await page.keyboard.down("Shift");
  await page.keyboard.press("m");
  await page.keyboard.up("Shift");
  await lesson.getByText(/Turn the rotary selector to Browser/).waitFor();
  for (let i = 0; i < 20 && (await snap()).menu.label !== "Browser"; i += 1) await scroll(1);
  await lesson.getByText(/Push to set Browser to MODS/).waitFor();
  await control("knob").click();
  await lesson.getByText(/Press BACK to return/).waitFor();
  await control("back").click();
  await lesson.getByText(/Press BROWSE/).waitFor();
  await control("browse").click();
  await lesson.getByText(/LOAD 2/).waitFor();
  assert.equal((await snap()).overlay, "browser");
  await lesson.getByRole("button", { name: "Exit lesson" }).click();
}
