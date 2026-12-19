/*
 * RRMODS Studio: inspecting and writing a USB root with the File System Access API.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 * Reads only the two root names RRMODS uses and never enumerates the stick.
 * A write needs a valid plan (install-plan.js), a full-USB-backup
 * acknowledgement, a fresh inspection bound to the same root, SHA-256-verified
 * release bytes (release-verify.js) and an explicit confirm(manifest). Every
 * backup is read back before the root changes; every change is read back after.
 * The settings file is checked again right before the first write, and any
 * failure after it, also in the read-back itself, carries recovery steps.
 * Works in browsers and in Node against an in-memory filesystem (tests).
 */
import { installProblem } from "./config-install.js";
import { ROOT_FILES, describeOperation, describeRecovery, validatePlan } from "./install-plan.js";
import { SHA256_HEX, verificationOf } from "./release-verify.js";
import { toBytes } from "./zip.js";

const UNKNOWN = "unknown";
const inspectionBindings = new WeakMap();
const equalBytes = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);

function createInspectionToken() {
  if (globalThis.crypto?.randomUUID) return globalThis.crypto.randomUUID();
  throw new Error("A fresh inspection token requires crypto.randomUUID().");
}

/** Read only the two names RRMODS consumes; never enumerate the USB root. */
export async function inspectUsbRoot(handle) {
  if (typeof handle?.getFileHandle !== "function") throw new TypeError("A FileSystemDirectoryHandle is required.");
  const files = {};
  const errors = [];
  for (const name of ROOT_FILES) {
    try {
      const file = await (await handle.getFileHandle(name, { create: false })).getFile();
      files[name] = { exists: true, size: file.size, lastModified: file.lastModified };
    } catch (error) {
      if (error?.name === "NotFoundError") {
        files[name] = { exists: false };
      } else {
        files[name] = { exists: UNKNOWN, error: error?.message || String(error) };
        errors.push({ name, message: files[name].error });
      }
    }
  }
  const token = createInspectionToken();
  inspectionBindings.set(handle, { token, files: structuredClone(files) });
  return { files, errors, readOnly: true, token };
}

/** Thrown when an install stops after it started changing the stick. */
export class InstallWriteError extends Error {
  constructor(cause, recovery) {
    super(`Install stopped: ${cause?.message || cause}`, { cause });
    this.name = "InstallWriteError";
    this.recovery = recovery;
  }
}

async function readKnown(root, name) {
  const handle = await root.getFileHandle(name, { create: false });
  return new Uint8Array(await (await handle.getFile()).arrayBuffer());
}

async function writeKnown(root, name, content) {
  const handle = await root.getFileHandle(name, { create: true });
  const stream = await handle.createWritable({ keepExistingData: false });
  try {
    await stream.write(content);
    await stream.close();
  } catch (error) {
    await stream.abort?.().catch(() => {});
    throw error;
  }
}

async function directory(root, path, create) {
  let at = root;
  for (const part of path.split("/")) at = await at.getDirectoryHandle(part, { create });
  return at;
}

async function createBackupDirectory(root, path) {
  try {
    await directory(root, path, false);
  } catch (error) {
    if (error?.name !== "NotFoundError") throw error;
    return directory(root, path, true);
  }
  throw new Error(`Backup directory already exists: ${path}. Inspect again and create a fresh plan.`);
}

async function removeKnown(root, name) {
  if (typeof root.removeEntry !== "function") throw new Error("Safe file deletion is unavailable in this browser.");
  await root.removeEntry(name, { recursive: false });
}

const sameFile = (a, b) => a && b && a.exists === b.exists && a.size === b.size && a.lastModified === b.lastModified;

function checkPreconditions(root, plan, { releaseFiles, releaseIntegrity, fullUsbBackup, inspection, inspectionToken, confirm }) {
  const validation = validatePlan(plan);
  if (!validation.valid) throw new Error(`Invalid install plan: ${validation.errors.join(" ")}`);
  if (fullUsbBackup !== true) throw new Error("Confirm that the entire USB stick has been backed up before any write.");
  if (!inspection || !inspectionToken || inspectionToken !== inspection.token) {
    throw new Error("Inspect the intended USB root afresh and pass its matching inspectionToken.");
  }
  if (inspection.errors?.length || ROOT_FILES.some((name) => typeof inspection.files?.[name]?.exists !== "boolean")) {
    throw new Error("Fresh inspection was incomplete; stop and inspect the target again.");
  }
  if (!releaseFiles?.["autoexec.bin"] || !releaseFiles["RRMODS.txt"]) throw new Error("Verified release bytes are required before installation.");
  const proof = verificationOf(releaseFiles);
  if (!proof || !SHA256_HEX.test(releaseIntegrity ?? "") || releaseIntegrity !== proof.sha256) {
    throw new Error("Pass releaseFiles and releaseIntegrity from a SHA-256-verified release ZIP.");
  }
  if (proof.version !== plan.version) throw new Error(`The plan is for RRMODS ${plan.version}, but the verified ZIP is ${proof.version}.`);
  if (typeof confirm !== "function") throw new Error("An explicit confirm(manifest) callback is required.");
  const binding = inspectionBindings.get(root);
  if (binding?.token !== inspectionToken) throw new Error("The inspection token belongs to a different USB root or is no longer fresh.");
  for (const name of ROOT_FILES) {
    const seen = inspection.files[name];
    if (!sameFile(seen, binding.files[name])) throw new Error("Inspection contents do not match its bound USB root.");
    const backup = plan.operations.some((op) => op.op === "backup" && op.source === name);
    if (seen.exists && !backup) throw new Error(`Plan must back up existing ${name}.`);
    if (!seen.exists && backup) throw new Error(`Plan unexpectedly backs up missing ${name}.`);
    const target = plan.operations.find((op) => op.path === name && op.op === "delete");
    if (target && typeof root.removeEntry !== "function") throw new Error("Safe deletion is unavailable; nothing will be written.");
  }
  if (plan.preserveConfig && plan.operations.some((op) => op.op === "delete")) throw new Error("A removal plan cannot preserve configuration.");
  return { binding, releaseFiles: proof.files };
}

const expectedContent = (op, releaseFiles) => (op.path === "RRMODS.txt" && op.text != null ? toBytes(op.text) : releaseFiles[op.path]);

/** One operation's read-back: "" when the stick holds what the plan says, else what is wrong. */
async function readBack(root, op, inspection, releaseFiles) {
  if (op.op === "delete") {
    try {
      await readKnown(root, op.path);
    } catch (error) {
      if (error?.name === "NotFoundError") return "";
      throw error;
    }
    return `${op.path} still exists after deletion.`;
  }
  if (op.op === "write") {
    return equalBytes(await readKnown(root, op.path), expectedContent(op, releaseFiles)) ? "" : `${op.path} does not match the requested content.`;
  }
  const before = inspection.files[op.path];
  if (op.op !== "noop" || !before.exists) return "";
  const file = await (await root.getFileHandle(op.path, { create: false })).getFile();
  return file.size === before.size && file.lastModified === before.lastModified ? "" : `${op.path} changed during installation.`;
}

/** Read every root file back. Returns { errors, unverified } and never throws: the stick has already changed. */
async function verifyAfterWrite(root, plan, inspection, releaseFiles) {
  const errors = [];
  const unverified = [];
  for (const op of plan.operations) {
    let problem;
    try {
      problem = await readBack(root, op, inspection, releaseFiles);
    } catch (error) {
      problem = `${op.path} could not be read back: ${error?.message || error}`;
    }
    if (problem) {
      errors.push(problem);
      unverified.push(op.path);
    }
  }
  return { errors, unverified };
}

/**
 * Execute only after explicit confirmation, a full-USB-backup acknowledgement,
 * a fresh inspection of the same root and pinned release verification.
 * recheck(), when given, runs after the user confirms, right before the first
 * write: it returns why the plan is out of date, or "".
 * Every backup is read back before the root changes; every change is read
 * back afterwards. A failure part way throws InstallWriteError with recovery
 * steps; a failed read-back returns ok: false with the same recovery shape.
 */
export async function confirmInstall(root, requested, options = {}) {
  const plan = structuredClone(requested); // what was confirmed is what is written, whatever the caller's object does meanwhile
  const { binding, releaseFiles } = checkPreconditions(root, plan, options);
  const { confirm, recheck, inspection, inspectionToken } = options;
  const manifest = {
    version: plan.version, backupDir: plan.backupDir, inspectionToken, fullUsbBackup: true,
    operations: plan.operations.map((op) => ({ ...op, description: describeOperation(op, plan) })),
  };
  if (await confirm(manifest) !== true) return { confirmed: false, ok: false, operations: [] };
  if (inspectionBindings.get(root) !== binding) throw new Error("The USB inspection expired; inspect and plan again before writing.");
  inspectionBindings.delete(root);
  const fresh = await inspectUsbRoot(root);
  inspectionBindings.delete(root);
  if (fresh.errors.length) throw new Error("The USB root could not be inspected again; no changes were made.");
  for (const name of ROOT_FILES) {
    if (!sameFile(fresh.files[name], inspection.files[name])) throw new Error(`${name} changed; inspect and plan again before writing.`);
  }
  const configWrite = plan.operations.find((op) => op.op === "write" && op.path === "RRMODS.txt");
  const text = configWrite ? new TextDecoder().decode(expectedContent(configWrite, releaseFiles))
    : plan.preserveConfig ? new TextDecoder().decode(await readKnown(root, "RRMODS.txt")) : null;
  const stale = (text == null ? "" : installProblem(text)) || await recheck?.();
  if (stale) throw new Error(`${stale} No changes were made.`);
  const completed = [];
  let backupDirectory;
  for (const op of plan.operations) {
    try {
      if (op.op === "create") backupDirectory = await createBackupDirectory(root, op.path);
      if (op.op === "backup") {
        const source = await readKnown(root, op.source);
        await writeKnown(backupDirectory, op.source, source);
        if (!equalBytes(source, await readKnown(backupDirectory, op.source))) throw new Error(`Backup check failed: ${op.path}`);
      }
      if (op.op === "write") await writeKnown(root, op.path, expectedContent(op, releaseFiles));
      if (op.op === "delete") await removeKnown(root, op.path);
    } catch (error) {
      throw new InstallWriteError(error, describeRecovery(plan, completed, op));
    }
    completed.push(op);
  }
  const { errors, unverified } = await verifyAfterWrite(root, plan, inspection, releaseFiles);
  const ok = errors.length === 0;
  return { confirmed: true, ok, operations: completed, errors, recovery: ok ? null : describeRecovery(plan, completed, null, unverified) };
}
