/*
 * Browser check: the manual's Contents shows where the reader is. The entry
 * for the section in view carries aria-current="location" (its ## parent is
 * marked too) and stays visible in the sticky list; the address bar follows
 * without a history entry; the end of the page marks the last section; a
 * phone names the section on the collapsed Contents box. Runs after the
 * manual step, on the manual it left open.
 */
import assert from "node:assert/strict";
import { phonePage } from "./helpers.mjs";

export const title = "manual contents (section in view, parent, address bar, end of page, phone label)";

const current = '.manual-toc a[aria-current="location"]';

export default async function manualContents({ browser, page, base }) {
  const entry = (id) => page.locator(`.manual-toc a[data-route="learn/manual/${id}"]`);
  const history = await page.evaluate(() => window.history.length);
  await page.mouse.move(700, 400);
  await page.mouse.wheel(0, 300);   // the reader scrolls, so the address bar may follow
  await page.evaluate(() => document.querySelector('[data-heading-id="stems"]').scrollIntoView({ behavior: "instant" }));
  await page.waitForFunction((selector) => document.querySelector(selector)?.dataset.route === "learn/manual/stems", current);
  assert.equal(await page.locator(current).count(), 1, "one entry is current");
  const parent = await page.locator(".manual-toc a.is-current-parent").getAttribute("data-route");
  assert.equal(parent, await entry("stems").evaluate((link) => link.closest("ol").closest("li").querySelector("a").dataset.route));
  const inside = await entry("stems").evaluate((link) => {
    const box = link.closest(".manual-toc").getBoundingClientRect();
    const item = link.getBoundingClientRect();
    return item.top >= box.top && item.bottom <= box.bottom;
  });
  assert.ok(inside, "the current entry is scrolled into view inside Contents");
  await page.waitForFunction(() => location.hash === "#learn/manual/stems");
  assert.equal(await page.evaluate(() => window.history.length), history, "following the section adds no history");

  // The end of the page: the last section is current even though it cannot reach the top.
  await page.evaluate(() => window.scrollTo({ top: document.documentElement.scrollHeight, behavior: "instant" }));
  const last = await page.locator(".manual-toc a").last().getAttribute("data-route");
  await page.waitForFunction(([selector, route]) => document.querySelector(selector)?.dataset.route === route, [current, last]);

  // A phone names the section on the collapsed Contents box, which stays at the top.
  const phone = await phonePage(browser);
  phone.setDefaultTimeout(30000);
  await phone.goto(`${base}#learn/manual/stems`, { waitUntil: "domcontentloaded" });
  const summary = phone.locator(".manual-toc summary");
  await phone.waitForFunction(() => document.querySelector(".manual-toc summary")?.innerText.includes("· Stems"));
  assert.match(await summary.innerText(), /^Contents · Stems$/i);
  assert.ok(Math.abs(await phone.locator(".manual-toc").evaluate((nav) => nav.getBoundingClientRect().top)) < 2, "Contents stays at the top");
  await phone.close();
}
