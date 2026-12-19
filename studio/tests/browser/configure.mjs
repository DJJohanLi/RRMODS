/*
 * Browser check: Configure. Short top level, keyboard switches, Details,
 * Review, Find, Color FX bank editing, import and unknown keys.
 */
import assert from "node:assert/strict";

export const title = "configure (switches, Details, Review, Find, banks, import)";

export default async function configure({ page }) {
  await page.locator('#primary-nav [data-route="configure"]').click();
  await page.locator(".rrm-config-panel").waitFor();
  assert.equal(await page.locator(".rrm-config-panel").isVisible(), true);
  // Short top level: diagnostics stay collapsed under Advanced.
  const summary = page.locator(".rrm-cp-summary");
  assert.equal(await page.locator("details.rrm-cp-panel").evaluate((node) => node.open), true);
  await page.waitForFunction(() => document.querySelector('#rrmods-release-version option[value="v1.0.0"]')?.disabled);
  await summary.getByText("No changes from the release file.").waitFor();
  assert.equal(await page.locator("details.is-advanced").evaluate((details) => details.open), false);
  assert.equal(await page.getByRole("switch", { name: "CPU logging" }).isVisible(), false);
  // A switch works from the keyboard and marks only its own row as changed, in plain words.
  const waveSwitch = page.getByRole("switch", { name: "3-band waveforms" });
  await waveSwitch.focus();
  await page.keyboard.press("Space");
  assert.equal(await waveSwitch.getAttribute("aria-checked"), "false");
  await summary.getByText("1 change from the release file.").waitFor();
  assert.equal(await page.locator(".rrm-cp-field.is-changed").count(), 1);
  assert.match(await page.locator('.rrm-cp-field[data-key="wave"] .rrm-cp-timing').textContent(), /^Applies the next time/);
  assert.doesNotMatch(await page.locator(".rrm-cp-groups").innerText(), /restart/i);
  // Details: closed by default; opens inline from the keyboard with the line, default and a manual link.
  assert.equal(await page.locator(".rrm-cp-details:visible").count(), 0);
  const waveDetails = page.getByRole("button", { name: "Details about 3-band waveforms" });
  await waveDetails.focus();
  await page.keyboard.press("Enter");
  assert.equal(await waveDetails.getAttribute("aria-expanded"), "true");
  const wavePanel = page.locator("#rrm-cp-wave-details");
  await wavePanel.getByText("Read more in the manual", { exact: false }).waitFor();
  const waveText = await wavePanel.innerText();
  assert.match(waveText, /wave = off/);
  assert.match(waveText, /MODS menu > Waveform/);
  assert.match(waveText, /The player uses "off"/);
  assert.equal(await wavePanel.getByRole("link").getAttribute("data-route"), "learn/manual/3-band-waveforms");
  await page.keyboard.press("Enter");
  assert.equal(await waveDetails.getAttribute("aria-expanded"), "false");
  assert.equal(await wavePanel.isHidden(), true);
  await summary.getByRole("button", { name: "Review" }).click();
  await page.locator(".rrm-cp-changes").getByText(/3-band waveforms · on → off/).waitFor();
  await page.getByText("Review changes and raw text", { exact: true }).click();
  // Find a setting opens the "More options" that holds it, and closes it again when cleared.
  const find = page.getByRole("searchbox", { name: "Find a setting" });
  await find.fill("opacity");
  assert.deepEqual(await page.locator(".rrm-cp-field:visible").evaluateAll((rows) => rows.map((row) => row.dataset.key)), ["menu_alpha"]);
  await find.fill("");
  assert.equal(await page.locator('[data-group="browser"] details.rrm-cp-more').evaluate((details) => details.open), false);
  // Color FX banks are one line each; Edit opens the per-button editor.
  const bank2 = page.locator('.rrm-cp-bank-line[data-key="colorfx_bank2"]');
  assert.equal(await bank2.locator(".rrm-cp-bank-summary").textContent(), "Filter echo, Pitch+, Noise+, Gate comp");
  assert.equal(await page.locator('.rrm-cp-bank-line[data-key="colorfx"] .rrm-cp-bank-summary').textContent(), "Stock");
  await bank2.locator("summary").click();
  await page.getByRole("combobox", { name: "Bank 2, Dub echo button" }).selectOption("crush");
  assert.equal(await bank2.locator(".rrm-cp-bank-summary").textContent(), "Crush, Pitch+, Noise+, Gate comp");
  await summary.getByText("2 changes from the release file.").waitFor();
  await page.getByLabel("Import RRMODS.txt").setInputFiles({
    name: "RRMODS.txt", mimeType: "text/plain", buffer: Buffer.from("# personal\nmenu_alpha = 123\nfuture_key = keep\n"),
  });
  await page.getByText(/Imported locally/).waitFor();
  await page.getByText("Review changes and raw text", { exact: true }).click();
  await page.waitForFunction(() => document.querySelector('[aria-label="Raw RRMODS.txt preview"]').value.includes("future_key"));
  assert.match(await page.getByRole("textbox", { name: "Raw RRMODS.txt preview" }).inputValue(), /# personal[\s\S]*future_key = keep/);
  // A key Studio does not know still gets a row, and stays in the file.
  assert.equal(await page.locator('.rrm-cp-field.is-unknown[data-key="future_key"]').count(), 1);
}
