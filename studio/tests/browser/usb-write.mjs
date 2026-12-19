/*
 * Browser check: Install writes through real browser file handles. The folder
 * is the page's private file system (OPFS), which Chrome serves with the same
 * handle API as a USB stick. It is not FAT32 and cannot be unplugged, so this
 * does not replace a test on a real stick.
 */
import assert from "node:assert/strict";
import { mockReleases, repoFile } from "./helpers.mjs";

export const title = "usb write (real file handles: backup, write, read-back, settings kept)";

const OLD_SETTINGS = "rrfx = on\nmenu = off\n";

export default async function usbWrite({ browser, base }) {
  const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  page.setDefaultTimeout(10000);
  await mockReleases(page);
  await page.goto(`${base}#install`, { waitUntil: "domcontentloaded" });
  await page.waitForFunction(() => document.querySelector("#rrmods-release-version:not([disabled])"));
  await page.evaluate(async (settings) => {
    const root = await navigator.storage.getDirectory();
    const write = async (folder, name, text) => {
      const stream = await (await folder.getFileHandle(name, { create: true })).createWritable();
      await stream.write(text);
      await stream.close();
    };
    await write(root, "autoexec.bin", "an older release");
    await write(root, "RRMODS.txt", settings);
    await write(await root.getDirectoryHandle("Contents", { create: true }), "track.mp3", "music");
    window.showDirectoryPicker = async () => root;
  }, OLD_SETTINGS);
  const listing = () => page.evaluate(async () => {
    const out = {};
    const walk = async (folder, prefix) => {
      for await (const [name, handle] of folder.entries()) {
        if (handle.kind === "directory") await walk(handle, `${prefix}${name}/`);
        else {
          const bytes = new Uint8Array(await (await handle.getFile()).arrayBuffer());
          out[`${prefix}${name}`] = bytes.length > 200 ? bytes.length : new TextDecoder().decode(bytes);
        }
      }
    };
    await walk(await navigator.storage.getDirectory(), "");
    return out;
  });

  const version = await page.locator("#rrmods-release-version").inputValue();
  const zip = `RRMODS-${version}.zip`;
  await page.getByLabel("Release ZIP", { exact: true }).setInputFiles({ name: zip, mimeType: "application/zip", buffer: repoFile(zip) });
  await page.getByRole("button", { name: "Verify release" }).click();
  await page.getByText(/If the stick already has an RRMODS\.txt, Studio keeps that one/).waitFor();
  await page.locator("details.panel", { hasText: "Optional: let Studio copy the files" }).evaluate((details) => { details.open = true; });
  await page.getByLabel(/I have backed up the entire USB stick/).check();
  const before = await listing();
  await page.getByRole("button", { name: "Choose USB and review changes" }).click();
  const write = page.getByRole("button", { name: "Write these changes" });
  await write.waitFor();
  const preview = page.getByText("Settings the player will read", { exact: true });
  await preview.click();
  await page.getByText("Existing RRMODS.txt on this stick", { exact: true }).waitFor();
  await page.getByText("Destination folder:", { exact: false }).waitFor();
  assert.deepEqual(await listing(), before, "nothing is written before the confirmation");
  await page.getByRole("button", { name: "Cancel" }).click();
  const keep = page.getByLabel(/Keep existing RRMODS\.txt/);
  await keep.uncheck();
  await page.getByRole("button", { name: "Choose USB and review changes" }).click();
  await page.getByText(/Replace RRMODS\.txt with the RRMODS .* release settings/).waitFor();
  await preview.click();
  await page.getByText("Settings included in the verified release", { exact: true }).waitFor();
  await page.getByRole("button", { name: "Cancel" }).click();
  assert.deepEqual(await listing(), before, "either review can be cancelled without writing");
  await keep.check();
  await page.getByRole("button", { name: "Choose USB and review changes" }).click();
  await write.waitFor();
  await write.click();
  await page.getByText(/files written and read back/).waitFor();

  const after = await listing();
  const backup = Object.keys(after).find((name) => /^RRMODS_BACKUP\/\d{8}T\d{6}Z\/autoexec\.bin$/.test(name));
  assert.equal(after[backup], "an older release");
  assert.equal(after[backup.replace("autoexec.bin", "RRMODS.txt")], OLD_SETTINGS);
  assert.ok(after["autoexec.bin"] > 100_000, "autoexec.bin is the release's");
  assert.equal(after["RRMODS.txt"], OLD_SETTINGS, "existing settings are kept, as the manifest says");
  assert.equal(after["Contents/track.mp3"], "music");
  assert.equal(Object.keys(after).length, 5, "and nothing else changed");
  await page.close();
}
