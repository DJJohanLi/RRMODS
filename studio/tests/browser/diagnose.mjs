/* Browser check: Diagnose reads a loader log and a core log chosen as files, says
 * when they are from different starts, and never keeps a result next to new files. */
import assert from "node:assert/strict";

export const title = "diagnose (log files from a player)";

const LOG = ["RRMODS=1.1.0 BUILD=v1.1.0", "UPTIME=412.08", "SETTING wave = on", "RBP_IDENTITY=OK", "RBP_PID=812", "RBP_INJECT=attaching pid=812",
  "RESULT=INJECT_OK handle=00a1b2c3", "INJECTOR_RC=0", "CORE=NOT_CONFIRMED_SEE_rrmods_log", "RESULT=LOADED", ""].join("\n");
const core = (ms) => `${ms} tid=812 rrmods v1.1.0 (v1.1.0) loaded pid=812 is_msg_thread=0\n${ms + 1} tid=812 MODULE wave ON\n${ms + 9} tid=812 CORE_READY\n`;

export default async function diagnose({ page }) {
  await page.locator('#primary-nav [data-route="diagnose"]').click();
  await page.locator("[data-rrmods-diagnostics]").waitFor();
  assert.equal(await page.locator("[data-rrmods-diagnostics]").isVisible(), true);
  const inputs = page.locator('[data-rrmods-diagnostics] input[type="file"]');
  await inputs.first().setInputFiles({ name: "log.txt", mimeType: "text/plain", buffer: Buffer.from(LOG) });
  await inputs.nth(1).setInputFiles({ name: "rrmods_log.txt", mimeType: "text/plain", buffer: Buffer.from(core(414200)) });
  await page.getByRole("button", { name: "Analyze logs" }).click();
  await page.waitForFunction(() => document.querySelector("[data-rrmods-summary]")?.textContent.includes("CORE_READY: found"));
  assert.match(await page.locator("[data-rrmods-summary]").textContent(), /CORE_READY: found/);
  assert.equal(await page.locator("[data-rrmods-summary]").getAttribute("data-origin"), "player");
  const summary = page.locator("[data-rrmods-summary]");
  assert.equal(await summary.getAttribute("data-severity"), "ok");
  assert.match(await summary.textContent(), /Settings the player received \(1 lines?\)/);
  // A core log from an earlier start: the old result goes at once, and it does not confirm this attempt.
  await inputs.nth(1).setInputFiles({ name: "rrmods_log.txt", mimeType: "text/plain", buffer: Buffer.from(core(90000)) });
  assert.equal(await summary.isHidden(), true);
  await page.getByRole("button", { name: "Analyze logs" }).click();
  await summary.getByText("Core startup not confirmed", { exact: true }).waitFor();
  await summary.getByText(/These two files are not from the same attempt/).waitFor();
  assert.equal(await summary.getAttribute("data-severity"), "error");
}
