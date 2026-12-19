/*
 * Browser check: Configure's "Install with these settings". Install chooses
 * Configure's file, says so, refuses an unsafe one with the reason, follows
 * later edits (dropping an older verification) and plans RRMODS.txt with the
 * custom text. The USB folder is an empty in-memory stand-in and the review is
 * cancelled, so nothing is written. Runs after the install step, whose GitHub
 * fixture route and chosen ZIP it reuses.
 */
import assert from "node:assert/strict";
import { repoFile } from "./helpers.mjs";

export const title = "configure to install (Install with these settings, live edits, unsafe file, plan)";

const source = (page) => page.locator(".config-source");

async function installFromConfigure(page) {
  await page.locator('#primary-nav [data-route="configure"]').click();
  await page.locator("details.rrm-cp-panel").evaluate((details) => { details.open = true; });
  await page.getByRole("button", { name: "Install with these settings →" }).click();
  assert.equal(new URL(page.url()).hash, "#install");
  assert.equal(await page.getByLabel("Use the configuration from Configure").isChecked(), true);
}

export default async function configureInstall({ page }) {
  const configure = page.locator(".rrm-config-panel");

  // The configure step left an imported file that switches no module: Install shows why it cannot be used.
  await installFromConfigure(page);
  await source(page).getByText(/Using your settings from Configure \(\d+ changes?\)/).waitFor();
  await source(page).getByText(/cannot go on a stick\. This RRMODS\.txt does not switch any module/).waitFor();

  // Back to the release settings plus one change.
  await page.locator('#primary-nav [data-route="configure"]').click();
  await page.getByRole("button", { name: "Reset to release" }).click();
  await page.getByRole("button", { name: "Confirm" }).click();
  await configure.locator(".rrm-cp-summary").getByText("No changes from the release file.").waitFor();
  await page.getByRole("switch", { name: "3-band waveforms" }).click();
  await installFromConfigure(page);
  await source(page).getByText("Using your settings from Configure (1 change).").waitFor();
  assert.equal(await source(page).getByRole("alert").count(), 0);
  const zipInput = page.getByLabel("Release ZIP", { exact: true });
  await zipInput.setInputFiles({ name: "RRMODS-v1.1.0.zip", mimeType: "application/zip", buffer: repoFile("RRMODS-v1.1.0.zip") });
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/Verified RRMODS 1\.1\.0 SHA-256\. Ready to copy your settings/).waitFor();

  // A later edit in Configure reaches Install and drops the older verification.
  await page.locator('#primary-nav [data-route="configure"]').click();
  await page.locator('.rrm-cp-field[data-key="splash"] [role="switch"]').click();
  await page.locator('#primary-nav [data-route="install"]').click();
  await source(page).getByText("Using your settings from Configure (2 changes).").waitFor();
  assert.equal(await page.getByText(/Ready to copy your settings/).count(), 0, "the older verification is gone");
  await page.locator("details.panel", { hasText: "Optional: let Studio copy the files" }).evaluate((details) => { details.open = true; });
  const choose = page.getByRole("button", { name: "Choose USB and review changes" });
  assert.equal(await choose.isDisabled(), true);

  // Verify again and plan against an empty stand-in folder: RRMODS.txt is written from Configure's text.
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/Ready to copy your settings/).waitFor();
  await page.evaluate(() => {
    const missing = async () => { throw new DOMException("Not on this stick", "NotFoundError"); };
    window.showDirectoryPicker = async () => ({ kind: "directory", name: "USB", getFileHandle: missing, getDirectoryHandle: missing });
  });
  await page.getByLabel(/I have backed up the entire USB stick/).check();
  await choose.click();
  const manifest = page.locator("[data-rrmods-install] .notice.warning ol");
  await manifest.getByText(/^Create RRMODS\.txt with your settings \(\d+ setting lines\)\.$/).waitFor();
  // B03: an edit while the review is open takes the question away, so old settings cannot be confirmed.
  await page.locator('#primary-nav [data-route="configure"]').click();
  await page.locator('.rrm-cp-field[data-key="splash"] [role="switch"]').click();
  await page.locator('#primary-nav [data-route="install"]').click();
  await page.getByText(/this review was closed\. Nothing was changed on the stick/).waitFor();
  assert.equal(await manifest.count(), 0);
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/Ready to copy your settings/).waitFor();
  await choose.click();
  await manifest.getByText(/^Create RRMODS\.txt with your settings/).waitFor();
  assert.doesNotMatch(await manifest.textContent(), /release settings/);
  await page.getByRole("button", { name: "Cancel" }).click();
  await page.getByText("Cancelled. Nothing was changed.").waitFor();

  // One click goes back to the release's own RRMODS.txt.
  await source(page).getByRole("button", { name: "Use the release's own RRMODS.txt" }).click();
  assert.equal(await page.getByLabel("Use the configuration from Configure").isChecked(), false);
  assert.equal(await source(page).isHidden(), true);
}
