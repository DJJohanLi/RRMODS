/* Install: plans, ZIP verification and USB writes against an in-memory filesystem.
 * The flows use made-up release ZIPs, so a new RRMODS release changes nothing here. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { describeOperation, planInstall as makePlan, validatePlan } from "../js/install-plan.js";
import { InstallWriteError, confirmInstall, inspectUsbRoot } from "../js/install-usb.js";
import { ReleaseMismatchError, verifyReleaseZip } from "../js/release-verify.js";
import { getLoaderReport } from "../js/config.js";
import { installProblem } from "../js/config-install.js";
import { DEFAULT_ENTRIES, mergeCatalog, parseManifest, releasePolicy } from "../js/releases.js";
import { makeZip, releaseFiles, sha256 } from "./fixtures/make-zip.js";

const RELEASE_TEXT = fs.readFileSync(new URL("../../source/config/RRMODS.txt", import.meta.url), "utf8");
const NOW = new Date("2026-12-15T00:00:00Z");
const SAVED = mergeCatalog(null, parseManifest(JSON.parse(fs.readFileSync(new URL("../js/releases.json", import.meta.url), "utf8"))));
/** A made-up release: its ZIP and what Studio would know about it. */
const madeUp = (version, files = releaseFiles()) => {
  const zip = makeZip(files);
  return { zip, policy: { version, tag: `v${version}`, sha256: sha256(zip), bytes: zip.length, zipName: `RRMODS-v${version}.zip`, entries: DEFAULT_ENTRIES } };
};
const NEW = madeUp("1.1.0");
const OLD = madeUp("1.0.0", releaseFiles({ LICENSE: "older licence" }));
const release = await verifyReleaseZip(NEW.zip, { release: NEW.policy });
const planInstall = (options) => makePlan({ version: "1.1.0", now: NOW, ...options });

/**
 * A FileSystemDirectoryHandle stand-in. failOn(path) makes that write throw;
 * corrupt(path) stores different bytes than were written; unplugged() makes
 * every access reject, as a stick pulled out does.
 */
function memoryDirectory(entries = {}, options = {}, path = "") {
  const { failOn = () => false, corrupt = () => false, unplugged = () => false, writes = [] } = options;
  const files = new Map(Object.entries(entries).map(([name, text]) => [name, new TextEncoder().encode(text)]));
  const directories = new Map();
  return {
    files,
    async getFileHandle(name, { create }) {
      if (unplugged()) throw new DOMException("The device is gone.", "NotReadableError");
      if (!files.has(name)) {
        if (!create) throw new DOMException(name, "NotFoundError");
        files.set(name, new Uint8Array());
      }
      return {
        async getFile() { return new File([files.get(name)], name, { lastModified: 1 }); },
        async createWritable() {
          let pending;
          return {
            async write(content) {
              if (failOn(`${path}${name}`)) throw new Error(`simulated write failure: ${path}${name}`);
              pending = new Uint8Array(content);
            },
            async close() {
              if (corrupt(`${path}${name}`)) pending = pending.map((byte) => byte ^ 1);
              files.set(name, pending);
              writes.push(`${path}${name}`);
            },
            async abort() {},
          };
        },
      };
    },
    async getDirectoryHandle(name, { create }) {
      if (!directories.has(name)) {
        if (!create) throw new DOMException(name, "NotFoundError");
        directories.set(name, memoryDirectory({}, options, `${path}${name}/`));
      }
      return directories.get(name);
    },
  };
}

async function install(root, plan, confirm = () => true, options = {}) {
  const inspection = await inspectUsbRoot(root);
  return confirmInstall(root, plan, {
    confirm, fullUsbBackup: true, releaseFiles: release.files, releaseIntegrity: release.sha256,
    inspection, inspectionToken: inspection.token, ...options,
  });
}

const existingBoth = { "autoexec.bin": true, "RRMODS.txt": true };

test("install plans are allowlisted and backups precede replacement", () => {
  const plan = planInstall({ existing: existingBoth, configText: "rrfx = on\n" });
  assert.equal(validatePlan(plan).valid, true);
  assert.deepEqual(plan.operations.map((op) => op.op), ["create", "backup", "backup", "write", "write"]);
  assert.equal(plan.operations[0].path, "RRMODS_BACKUP/20261215T000000Z");
  const removal = planInstall({ existing: existingBoth, remove: true });
  assert.equal(validatePlan(removal).valid, true);
  assert.equal(removal.operations.filter((op) => op.op === "delete").length, 2);
  assert.equal(validatePlan({ ...plan, operations: [...plan.operations, { op: "delete", path: "Contents/music.mp3" }] }).valid, false);
  const [directory, firstBackup, secondBackup, firstWrite, secondWrite] = plan.operations;
  assert.equal(validatePlan({ ...plan, operations: [directory, firstBackup, firstWrite, secondBackup, secondWrite] }).valid, false);
});

test("bug 4: a configuration that is empty or switches no module is never planned", () => {
  for (const text of ["", "\n", "# comments only\n", "menu_alpha = 123\nfuture_key = keep\n"]) {
    assert.throws(() => planInstall({ existing: {}, configText: text }), /Studio will not write|does not switch any module/);
  }
  assert.equal(validatePlan(planInstall({ existing: {}, configText: RELEASE_TEXT })).valid, true);
});

test("install verifies a lone existing config backup before writing the root", async () => {
  const writes = [];
  const plan = planInstall({ existing: { "RRMODS.txt": true }, preserveConfig: true });
  const root = memoryDirectory({ "RRMODS.txt": "# keep my setup\nrrfx = on\n" }, { writes });
  assert.equal((await install(root, plan)).ok, true);
  assert.deepEqual(writes, [`${plan.backupDir}/RRMODS.txt`, "autoexec.bin"]);
  const archive = await (await root.getDirectoryHandle("RRMODS_BACKUP", { create: false }))
    .getDirectoryHandle(plan.backupDir.split("/")[1], { create: false });
  assert.equal(await (await (await archive.getFileHandle("RRMODS.txt", { create: false })).getFile()).text(), "# keep my setup\nrrfx = on\n");

  const failing = memoryDirectory({ "RRMODS.txt": "# keep my setup\nrrfx = on\n" }, { failOn: (path) => path.startsWith("RRMODS_BACKUP/") });
  const error = await install(failing, plan).catch((caught) => caught);
  assert.ok(error instanceof InstallWriteError);
  assert.match(error.message, /simulated write failure/);
  assert.deepEqual(error.recovery.changed, []);
  assert.ok(error.recovery.steps.some((step) => /No files at the top level/.test(step)));
  assert.equal((await inspectUsbRoot(failing)).files["autoexec.bin"].exists, false);
});

test("bug 4: a write that fails part way lists changed files, backups and recovery steps", async () => {
  const plan = planInstall({ existing: existingBoth, configText: RELEASE_TEXT });
  const root = memoryDirectory({ "autoexec.bin": "old binary", "RRMODS.txt": "old settings" }, { failOn: (path) => path === "RRMODS.txt" });
  const error = await install(root, plan).catch((caught) => caught);
  assert.ok(error instanceof InstallWriteError, "a partial install never reports success");
  assert.deepEqual(error.recovery.changed, ["autoexec.bin"]);
  assert.deepEqual(error.recovery.uncertain, ["RRMODS.txt"]);
  assert.deepEqual(error.recovery.backups, [`${plan.backupDir}/autoexec.bin`, `${plan.backupDir}/RRMODS.txt`]);
  assert.ok(error.recovery.steps.some((step) => step.includes(`from ${plan.backupDir} back to the top level`)));
  assert.equal(new TextDecoder().decode(root.files.get("RRMODS.txt")), "old settings");

  const fresh = memoryDirectory({}, { failOn: (path) => path === "RRMODS.txt" });
  const created = await install(fresh, planInstall({ existing: {} })).catch((caught) => caught);
  assert.ok(created.recovery.steps.some((step) => /did not exist before\. Delete them/.test(step)));
});

test("bug 4: a failed read-back returns ok: false with recovery, not success", async () => {
  const plan = planInstall({ existing: existingBoth });
  const root = memoryDirectory({ "autoexec.bin": "old", "RRMODS.txt": "old" }, { corrupt: (path) => path === "autoexec.bin" });
  const result = await install(root, plan);
  assert.equal(result.ok, false);
  assert.match(result.errors.join(" "), /autoexec\.bin does not match/);
  assert.deepEqual(result.recovery.changed, ["autoexec.bin", "RRMODS.txt"]);
});

test("install blocks a value the loader would change, including spaced rrfx_select", () => {
  const spaced = "rrfx = on\nrrfx_select = live mode\n";
  assert.match(installProblem(spaced), /loader removes every space/);
  assert.match(installProblem("rrfx = on\nrrfx_select = live-mode\n"), /loader removes unsupported characters.*live-mode.*livemode/);
  assert.match(installProblem("rrfx = on\nrrfx_select = livemode\n"), /received "livemode"/);
  assert.match(installProblem("rrfx = on\nrrfx_select = spiral\n"), /^$/);
  assert.match(installProblem("rrfx = on\nmenu_alpha = 300\n"), /Expected 0-255/);
  assert.match(installProblem("rrfx = on\nstemprobe = on\nstems = on\n"), /conflict|cannot run/);
  assert.match(installProblem("rrfx = on\nrrfx_select = spiral\n"), /^$/);
  assert.throws(() => planInstall({ existing: {}, configText: "rrfx = on\nrrfx_select = live-mode\n" }), /live-mode.*livemode/);
  assert.match(installProblem("menu = on\nfuture_label = live-mode\n"), /future_label:.*would change/);
  assert.match(installProblem("menu = on\nfuture_label = live mode\n"), /^$/);
});

test("bug 4: the user confirms an exact, plain manifest; declining writes nothing", async () => {
  const writes = [];
  const plan = planInstall({ existing: { "RRMODS.txt": true }, configText: RELEASE_TEXT });
  const root = memoryDirectory({ "RRMODS.txt": "old" }, { writes });
  let manifest;
  const result = await install(root, plan, (seen) => { manifest = seen; return false; });
  assert.equal(result.confirmed, false);
  assert.deepEqual(writes, []);
  assert.deepEqual(manifest.operations.map((op) => op.description), [
    `Create the backup folder ${plan.backupDir}.`,
    `Copy RRMODS.txt to ${plan.backupDir}/RRMODS.txt and check the copy.`,
    "Create autoexec.bin with the verified RRMODS 1.1.0 copy.",
    `Replace RRMODS.txt with your settings (${getLoaderReport(RELEASE_TEXT).lineCount} setting lines).`,
  ]);
  assert.equal(describeOperation({ op: "noop", path: "RRMODS.txt", reason: "keep existing configuration" }, plan),
    "Leave RRMODS.txt as it is (keep your settings).");
});

test("every saved release whose ZIP is in the repository verifies, and its settings may go on a stick", async () => {
  const stored = SAVED.map((record) => ({ record, file: new URL(`../../${record.zip?.name}`, import.meta.url) })).filter(({ file }) => fs.existsSync(file));
  assert.ok(stored.length, "no release ZIP of js/releases.json is in the repository root, so no real ZIP is checked. Add one, or run npm run releases.");
  for (const { record, file } of stored) {
    const real = await verifyReleaseZip(fs.readFileSync(file), { release: releasePolicy(record) });
    assert.equal(real.version, record.version);
    assert.ok(real.files["autoexec.bin"].length > 0);
    const settings = new TextDecoder().decode(real.files["RRMODS.txt"]);
    assert.ok(settings.includes(`RRMODS v${record.version} settings`));
    assert.equal(installProblem(settings), "", `${record.tag}: its own RRMODS.txt passes the install check`);
  }
});

test("a ZIP is refused when its SHA-256 is not the chosen release's", async () => {
  const error = await verifyReleaseZip(OLD.zip, { release: NEW.policy }).catch((caught) => caught);
  assert.ok(error instanceof ReleaseMismatchError);
  assert.match(error.message, /not RRMODS-v1\.1\.0\.zip as published/);
  assert.equal(error.sha256, OLD.policy.sha256, "the mismatch carries the real digest so the UI can name the release");
  const tampered = new Uint8Array(NEW.zip);
  tampered[100] ^= 1;
  await assert.rejects(verifyReleaseZip(tampered, { release: NEW.policy }), ReleaseMismatchError);
  await assert.rejects(verifyReleaseZip(NEW.zip, { release: { ...NEW.policy, sha256: null } }), /No SHA-256 is published/);
  await assert.rejects(verifyReleaseZip(NEW.zip, { release: { ...NEW.policy, bytes: 1 } }), ReleaseMismatchError);
});

test("the allow-list is per version: extra or missing files are refused unless that release lists them", async () => {
  const extra = makeZip(releaseFiles({ "CHANGELOG.md": "changes" }));
  const base = { version: "1.2.0", tag: "v1.2.0", sha256: sha256(extra), bytes: extra.length, zipName: "RRMODS-v1.2.0.zip" };
  await assert.rejects(verifyReleaseZip(extra, { release: { ...base, entries: DEFAULT_ENTRIES } }), /Unexpected file in the RRMODS 1\.2\.0 ZIP: CHANGELOG\.md/);
  const listed = await verifyReleaseZip(extra, { release: { ...base, entries: [...DEFAULT_ENTRIES, "CHANGELOG.md"] } });
  assert.equal(new TextDecoder().decode(listed.files["CHANGELOG.md"]), "changes");

  const short = makeZip({ "autoexec.bin": "binary", "RRMODS.txt": "# firmware 1.08\nrrfx = on\n" });
  const shortBase = { ...base, sha256: sha256(short), bytes: short.length };
  await assert.rejects(verifyReleaseZip(short, { release: { ...shortBase, entries: DEFAULT_ENTRIES } }), /missing README\.md/);
  assert.equal((await verifyReleaseZip(short, { release: { ...shortBase, entries: ["autoexec.bin", "RRMODS.txt"] } })).sha256, shortBase.sha256);
  await assert.rejects(verifyReleaseZip(short, { release: { ...shortBase, entries: ["RRMODS.txt"] } }), /file list .* is not valid/);

  const foldered = makeZip(Object.fromEntries(Object.entries(releaseFiles()).map(([name, text]) => [`RRMODS-v1.2.0/${name}`, text])));
  const inFolder = { ...base, sha256: sha256(foldered), bytes: foldered.length, entries: DEFAULT_ENTRIES };
  assert.equal((await verifyReleaseZip(foldered, { release: inFolder })).sha256, inFolder.sha256, "the release's own folder is accepted");
  await assert.rejects(verifyReleaseZip(foldered, { release: { ...inFolder, folder: "other" } }), /Unexpected file/);

  const corrupt = makeZip(releaseFiles());
  corrupt[30 + "autoexec.bin".length] ^= 1; // first byte of autoexec.bin's data, after its local header and name
  await assert.rejects(verifyReleaseZip(corrupt, { release: { ...base, sha256: sha256(corrupt), bytes: corrupt.length, entries: DEFAULT_ENTRIES } }),
    /integrity check failed: autoexec\.bin/);
});

test("installing needs files verified for the planned version; a copied digest string is not enough", async () => {
  const root = () => memoryDirectory({});
  const old = await verifyReleaseZip(OLD.zip, { release: OLD.policy });
  const oldPlan = planInstall({ existing: {}, version: "1.0.0" });
  assert.equal(oldPlan.version, "1.0.0");
  assert.equal(validatePlan(oldPlan).valid, true);
  const run = async (dir, plan, files, integrity) => {
    const inspection = await inspectUsbRoot(dir);
    return confirmInstall(dir, plan, {
      confirm: () => true, fullUsbBackup: true, releaseFiles: files, releaseIntegrity: integrity, inspection, inspectionToken: inspection.token,
    });
  };
  await assert.rejects(run(root(), oldPlan, release.files, release.sha256), /plan is for RRMODS 1\.0\.0, but the verified ZIP is 1\.1\.0/);
  await assert.rejects(run(root(), oldPlan, { ...old.files }, old.sha256), /SHA-256-verified release ZIP/);
  await assert.rejects(run(root(), oldPlan, old.files, release.sha256), /SHA-256-verified release ZIP/);
  const dir = root();
  let manifest;
  const inspection = await inspectUsbRoot(dir);
  const result = await confirmInstall(dir, oldPlan, {
    confirm: (seen) => { manifest = seen; return true; }, fullUsbBackup: true, releaseFiles: old.files, releaseIntegrity: old.sha256,
    inspection, inspectionToken: inspection.token,
  });
  assert.equal(result.ok, true);
  assert.equal(manifest.version, "1.0.0");
  assert.ok(manifest.operations.some((op) => op.description === "Create autoexec.bin with the verified RRMODS 1.0.0 copy."));
  assert.equal(validatePlan({ ...oldPlan, version: "latest" }).valid, false);
});

test("B01, B03: settings the player would not get stop the install, at planning and right before the write", async () => {
  const pad = (count) => Array.from({ length: count }, (_, i) => `# c\nx${i} = keep`).join("\n");
  for (const [text, reason] of [
    ["rrfx = on\nmenu_alpha = 999\n", /Expected 0-255/],
    [`rrfx = on\n${pad(39)}\nstems = on\n`, /stems: this setting would be lost.*40 setting lines/],
    [`rrfx = on\nnote = ${"y".repeat(2040)}\nmenu = off\n`, /menu.*2047 bytes/],
    ["rrfx = on\nRRFX_SELECT = spiral\n", /rrfx_select.*drops some characters/],
  ]) {
    assert.throws(() => planInstall({ existing: {}, configText: text }), reason);
    // A plan made some other way meets the same check after the user confirms, before anything is written.
    const writes = [];
    const changed = planInstall({ existing: {}, configText: "rrfx = on\n" });
    changed.operations.find((op) => op.path === "RRMODS.txt").text = text;
    await assert.rejects(install(memoryDirectory({}, { writes }), changed), reason);
    assert.deepEqual(writes, []);
  }
  // Unfamiliar keys are permitted when their effective values are preserved.
  assert.equal(installProblem("looper = on\nlooper_size = 4 beats\n"), "");
  assert.match(installProblem("rrfx = on\nnote = a/b\n"), /note:.*would change/);
});

test("B03: what was verified is what is written: a late change cancels, and the plan cannot move under the review", async () => {
  const writes = [];
  const ready = planInstall({ existing: {}, configText: "rrfx = on\n" });
  await assert.rejects(install(memoryDirectory({}, { writes }), ready, () => true, { recheck: async () => "Your settings changed in Configure." }),
    /Your settings changed in Configure\. No changes were made\./);
  assert.deepEqual(writes, []);
  const root = memoryDirectory({}, { writes });
  const result = await install(root, ready, () => { ready.operations.at(-1).text = "menu = off\n"; return true; });
  assert.equal(result.ok, true);
  assert.equal(new TextDecoder().decode(root.files.get("RRMODS.txt")), "rrfx = on\n");
});

test("B02: a stick pulled out before the read-back still gets recovery steps, for kept files too", async () => {
  for (const preserveConfig of [false, true]) {
    const writes = [];
    const root = memoryDirectory({ "autoexec.bin": "old", "RRMODS.txt": "rrfx = on\n" }, { writes, unplugged: () => writes.at(-1) === (preserveConfig ? "autoexec.bin" : "RRMODS.txt") });
    const result = await install(root, planInstall({ existing: existingBoth, preserveConfig }));
    assert.equal(result.ok, false);
    assert.match(result.errors.join(" "), /autoexec\.bin could not be read back/);
    assert.deepEqual(result.recovery.uncertain, ["autoexec.bin", "RRMODS.txt"]);
    assert.equal(result.recovery.backups.length, 2);
    assert.ok(result.recovery.steps.some((step) => /back to the top level/.test(step)));
  }
});


test("verified release files cannot be changed after verification or during confirmation", async () => {
  const altered = await verifyReleaseZip(NEW.zip, { release: NEW.policy });
  altered.files["autoexec.bin"][0] ^= 1;
  const badRoot = memoryDirectory();
  const badInspection = await inspectUsbRoot(badRoot);
  await assert.rejects(confirmInstall(badRoot, planInstall({ existing: {} }), {
    releaseFiles: altered.files, releaseIntegrity: altered.sha256, fullUsbBackup: true,
    inspection: badInspection, inspectionToken: badInspection.token, confirm: () => true,
  }), /SHA-256-verified/);
  assert.equal(badRoot.files.size, 0);

  const good = await verifyReleaseZip(NEW.zip, { release: NEW.policy });
  const root = memoryDirectory();
  const inspection = await inspectUsbRoot(root);
  const result = await confirmInstall(root, planInstall({ existing: {} }), {
    releaseFiles: good.files, releaseIntegrity: good.sha256, fullUsbBackup: true,
    inspection, inspectionToken: inspection.token,
    confirm: () => { good.files["autoexec.bin"][0] ^= 1; return true; },
  });
  assert.equal(result.ok, true);
  assert.equal(new TextDecoder().decode(root.files.get("autoexec.bin")), "binary");
});

test("even digest-verified ZIPs must explicitly support firmware 1.08", async () => {
  for (const header of ["# firmware 1.10", "# firmware 1.08 or firmware 1.10", "# no firmware stated"]) {
    const { zip, policy } = madeUp("2.0.0", releaseFiles({ "RRMODS.txt": `${header}\nrrfx = on\n` }));
    await assert.rejects(verifyReleaseZip(zip, { release: policy }), /must state XDJ-RR firmware 1\.08 only/);
  }
  await assert.rejects(verifyReleaseZip(NEW.zip, { release: { ...NEW.policy, firmware: { min: "1.10", max: "1.10" } } }), /supports XDJ-RR firmware 1\.08 only/);
});


test("invalid settings already on a USB must be replaced before installation", async () => {
  const writes = [];
  const root = memoryDirectory({ "RRMODS.txt": "# no module settings\n" }, { writes });
  const plan = planInstall({ existing: { "RRMODS.txt": true }, preserveConfig: true });
  await assert.rejects(install(root, plan), /does not switch any module|Studio will not write/);
  assert.deepEqual(writes, []);
});
