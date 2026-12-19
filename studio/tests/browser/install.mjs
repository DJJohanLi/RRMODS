/*
 * Browser check: Install. The version list comes from a GitHub API fixture,
 * never the live network. ZIP verification against the chosen version, and
 * the saved-list fallback on a rate-limited phone.
 */
import assert from "node:assert/strict";
import { allowErrors, fitsWidth, mockReleases, phonePage, repoFile } from "./helpers.mjs";

export const title = "install (version list, ZIP verification, rate-limited phone)";

export default async function install({ browser, page, base }) {
  const state = (expression, arg) => page.waitForFunction(expression, arg);
  await mockReleases(page);
  await page.locator('#primary-nav [data-route="install"]').click();
  await page.locator("[data-rrmods-install], #install-root > *").first().waitFor();
  assert.equal(await page.locator("#install-root").isVisible(), true);
  const version = page.getByLabel("RRMODS version");
  await state(() => document.querySelector("#rrmods-release-version:not([disabled])"));
  await page.getByText("Release list from GitHub.").waitFor();
  assert.equal(await version.inputValue(), "v1.1.0", "the newest stable release is the default, not the newer pre-release");
  assert.match(await page.locator("#rrmods-release-version option").first().textContent(), /v1\.2\.0-beta\.1 .*pre-release/);
  assert.match(await page.locator(".release-source").textContent(), /from GitHub/);
  assert.match(await page.locator(".release-headline").textContent(), /You are installing RRMODS 1\.1\.0/);
  assert.match(await page.locator(".release-firmware").textContent(), /XDJ-RR 1\.08, as stated in the RRMODS\.txt/);
  assert.equal(await page.locator(".release-settings-note").count(), 0);
  assert.equal(await page.getByRole("link", { name: /XDJ-RR firmware 1\.08 on AlphaTheta support/ }).getAttribute("href"),
    "https://support.alphatheta.com/en-US/articles/4405088896665?product=4416572577305");
  assert.match(await page.locator(".release-firmware-check").textContent(), /hold MENU \(UTILITY\) for over a second/);
  assert.equal(await page.locator(".release-firmware-file").textContent(), "Firmware 1.08 (13 May 2025): XDJ-RR_v108.zip, which contains XDJRR.UPD.");
  assert.equal(await page.locator(".release-notes").evaluate((node) => node.open), false, "release notes start collapsed");
  assert.equal(await page.getByRole("link", { name: "Download RRMODS-v1.1.0.zip" }).getAttribute("href"),
    "https://github.com/DJJohanLi/RRMODS/releases/download/v1.1.0/RRMODS-v1.1.0.zip");
  // A release without source is available here and disabled in Configure/Emulator.
  await version.selectOption("v1.0.0");
  await page.locator('#primary-nav [data-route="configure"]').click();
  assert.equal(await version.inputValue(), "v1.1.0");
  assert.equal(await version.locator('option[value="v1.0.0"]').isDisabled(), true);
  await page.locator('#primary-nav [data-route="install"]').click();
  assert.equal(await version.inputValue(), "v1.0.0");
  await version.selectOption("v1.1.0");
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/Verified RRMODS 1.1.0 SHA-256/).waitFor();
  const downloading = page.waitForEvent("download");
  await page.getByRole("button", { name: "Download RRMODS.txt" }).click();
  assert.equal((await downloading).suggestedFilename(), "RRMODS.txt");
  await page.getByLabel("Use the configuration from Configure").check();
  const archive = repoFile("RRMODS-v1.1.0.zip");
  const oldArchive = repoFile("RRMODS-v1.0.0.zip");
  const zipInput = page.getByLabel("Release ZIP", { exact: true });
  // An older version: Configure's settings note shows, and the 1.1.0 ZIP is named for what it is.
  await version.selectOption("v1.0.0");
  assert.match(await page.locator(".release-settings-note").textContent(), /for RRMODS 1\.1\.0\. RRMODS 1\.0\.0 may ignore some of them/);
  for (const tag of ["v1.2.0-beta.1", "v1.0.0"]) {
    await version.selectOption(tag);
    assert.doesNotMatch(await page.locator("#install-root").textContent(), /\bnull\b|\bundefined\b/, `no stray null text for ${tag}`);
  }
  await zipInput.setInputFiles({ name: "RRMODS-v1.1.0.zip", mimeType: "application/zip", buffer: archive });
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/This ZIP is RRMODS 1\.1\.0, not 1\.0\.0/).waitFor();
  await zipInput.setInputFiles({ name: "RRMODS-v1.0.0.zip", mimeType: "application/zip", buffer: oldArchive });
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/Verified RRMODS 1\.0\.0 SHA-256/).waitFor();
  // Changing the version clears the verification.
  await version.selectOption("v1.1.0");
  assert.equal(await page.getByText(/Verified RRMODS 1\.0\.0/).count(), 0);
  await zipInput.setInputFiles({ name: "RRMODS-v1.1.0.zip", mimeType: "application/zip", buffer: archive });
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/Verified RRMODS 1.1.0 SHA-256/).waitFor();
  assert.equal(await page.locator("[data-rrmods-install] pre").textContent(), "USB root/\n├── autoexec.bin\n└── RRMODS.txt");
  await page.locator(".release-notes > summary").click();
  assert.match(await page.locator(".release-notes-text").textContent(), /Stems \(OverCue banks\)/);
  assert.doesNotMatch(await page.locator("#install-root").textContent(), /\bnull\b|\bundefined\b/, "no stray null text for v1.1.0");

  // Rate-limited GitHub: the saved list still offers verified releases, and Install fits a phone.
  const limited = await phonePage(browser);
  allowErrors(limited, /status of 403 .*api\.github\.com/);
  await limited.route("https://api.github.com/**", (route) => route.fulfill({
    status: 403, contentType: "application/json", body: '{"message":"API rate limit exceeded"}',
    // As GitHub sends them, so the page can read the limit header across origins.
    headers: { "access-control-allow-origin": "*", "access-control-expose-headers": "X-RateLimit-Remaining", "x-ratelimit-remaining": "0" },
  }));
  await limited.goto(`${base}#install`, { waitUntil: "domcontentloaded" });
  await limited.getByText(/hourly request limit was reached\. Showing the release list saved with Studio/).waitFor();
  assert.equal(await limited.getByLabel("RRMODS version").inputValue(), "v1.1.0");
  await limited.locator(".release-notes > summary").click();
  assert.doesNotMatch(await limited.locator("#install-root").textContent(), /\bnull\b|\bundefined\b/, "no stray null text offline");
  assert.ok(await fitsWidth(limited), "Install fits 390 px");
  await limited.close();
}
