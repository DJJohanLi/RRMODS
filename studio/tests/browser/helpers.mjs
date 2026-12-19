/*
 * RRMODS Studio browser check: helpers the step files share. A step file
 * exports `title` and a default async function(ctx); ctx is
 * { browser, page, base } and page is the one 1280 x 800 page the steps share,
 * so a step may rely on the state of the steps it names in NEEDS
 * (tests/browser-check.mjs). Open other pages with browser.newPage or
 * phonePage: the runner watches them for errors. A step cannot skip.
 */
import fs from "node:fs";

/** Page -> patterns of errors a step causes on purpose. The runner reads it. */
export const allowedErrors = new WeakMap();
export const allowErrors = (page, ...patterns) => allowedErrors.set(page, [...(allowedErrors.get(page) ?? []), ...patterns]);

/** Answer GitHub's release API on a page from the fixture. */
export const mockReleases = (page) => page.route("https://api.github.com/**",
  (route) => route.fulfill({ status: 200, contentType: "application/json", body: fixture("github-releases.json") }));

/** The simulator, as the page exposes it on window.rrmodsSimulator. */
export function sim(page) {
  const snap = () => page.evaluate(() => window.rrmodsSimulator.snapshot());
  const until = (test, arg) => page.waitForFunction(test, arg);
  const control = (name) => page.locator(`[data-control~="${name}"]`).first();
  const encoder = page.locator(".hw-encoder");
  /** Turn the rotary selector one detent per time, with the scroll wheel. */
  const scroll = async (times) => { for (let i = 0; i < times; i += 1) { await encoder.hover(); await page.mouse.wheel(0, 100); } };
  return { snap, until, control, scroll };
}

/** A file in tests/fixtures/. */
export const fixture = (name) => fs.readFileSync(new URL(`../fixtures/${name}`, import.meta.url));

/** A file at the repository root, such as a release ZIP. */
export const repoFile = (name) => fs.readFileSync(new URL(`../../../${name}`, import.meta.url));

/** A phone-sized page (390 x 844, touch). Close it at the end of the step. */
export async function phonePage(browser) {
  const page = await browser.newPage({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true });
  page.setDefaultTimeout(10000);
  return page;
}

/** True when the document is no wider than the window: no sideways scrolling. */
export const fitsWidth = (page) => page.evaluate(() => document.documentElement.scrollWidth <= innerWidth);
