/*
 * Browser check: a made-up RRMODS feature, added to a temporary copy of the
 * repository, shows up in Configure, Learn, Discover and Diagnose with no edit
 * under studio/ (tests/fixtures/site-copy.mjs, addMadeUpFeature).
 */
import assert from "node:assert/strict";
import { addMadeUpFeature, copySite } from "../fixtures/site-copy.mjs";
import { startStaticServer } from "../static-server.mjs";

export const title = "self-update (a new module, setting and README section need no Studio edit)";

export default async function selfUpdate({ browser }) {
  const site = copySite();
  let server;
  try {
    addMadeUpFeature(site.root);
    server = await startStaticServer({ root: site.root });
    const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
    page.setDefaultTimeout(10000);
    await page.goto(`${server.url}#configure`, { waitUntil: "domcontentloaded" });
    // The new "Looper" section of RRMODS.txt is a group of its own, with a switch, a choice and a number.
    const group = page.locator(".rrm-cp-group", { has: page.getByRole("heading", { name: "Looper", exact: true }) });
    await group.waitFor();
    const size = group.getByRole("combobox", { name: "Loop length" });
    assert.deepEqual(await size.locator("option").allTextContents(), ["short", "medium", "long"]);
    await size.selectOption("long");
    await group.getByRole("spinbutton", { name: "How much of the loop you hear" }).waitFor();
    await group.getByRole("switch", { name: "Loop roll" }).click();
    // The experimental module is only in the C source: off, under Advanced, and not in the file until it is switched on.
    const phaser = page.locator('.is-advanced .rrm-cp-field[data-key="phaser"]');
    await phaser.waitFor({ state: "attached" });
    await page.locator("details.is-advanced > summary").click();
    await phaser.getByText(/may be experimental/).waitFor();
    assert.equal(await phaser.getByRole("switch").getAttribute("aria-checked"), "false");
    await phaser.getByRole("switch").click();
    assert.equal(await page.locator("details.rrm-cp-panel").evaluate((node) => node.open), true);
    await page.waitForFunction(() => document.querySelector('[aria-label="Raw RRMODS.txt preview"]').value.includes("phaser = on"));
    const raw = await page.getByRole("textbox", { name: "Raw RRMODS.txt preview" }).inputValue();
    assert.match(raw, /\nlooper = off\n/);
    assert.match(raw, /\nlooper_size = long\n/);
    assert.match(raw, /\nphaser = on\n/);
    if (process.env.STUDIO_SCREENSHOT) await page.screenshot({ path: process.env.STUDIO_SCREENSHOT.replace(/\.png$/, "-self-update.png"), fullPage: true });

    await page.locator('#primary-nav [data-route="learn"]').click();
    const card = page.locator('#feature-directory-root [data-feature-id="loop-roll"]');
    await card.getByText("Hold a pad to repeat the last beats. Let go to carry on.").waitFor();
    await card.getByRole("link", { name: "Read in the manual" }).click();
    await page.locator('#manual-root [data-heading-id="loop-roll"]').waitFor();
    await page.locator('#primary-nav [data-route="discover"]').click();
    await page.locator(".feature-more").getByRole("link", { name: "Loop roll" }).waitFor();

    await page.locator('#primary-nav [data-route="diagnose"]').click();
    await page.getByLabel("rrmods_log.txt").setInputFiles({
      name: "rrmods_log.txt", mimeType: "text/plain",
      buffer: Buffer.from("1000 tid=2 rrmods v9.9.9 (v9.9.9) loaded pid=2 is_msg_thread=0\n1001 tid=2 MODULE looper ON\n1002 tid=2 CORE_READY\n2000 tid=2 LOOPER could not find the beat\n"),
    });
    await page.getByRole("button", { name: "Analyze logs" }).click();
    const summary = page.locator("[data-rrmods-summary]");
    await summary.getByText("looper · ON").waitFor();
    await summary.getByText("Not recognised", { exact: true }).waitFor();
    await page.close();
  } finally {
    await server?.close();
    site.remove();
  }
}
