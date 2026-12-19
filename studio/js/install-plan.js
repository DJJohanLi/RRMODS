/*
 * RRMODS Studio: the install plan. Which operations an install may perform on
 * a USB root, the checks an untrusted plan must pass, and the plain sentences
 * the user confirms and the recovery steps after a stopped install.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 * Only root autoexec.bin and RRMODS.txt, plus named backups, are ever targets.
 * Pure; works in browsers and Node.
 */
import { getLoaderReport } from "./config.js";
import { installProblem } from "./config-install.js";
import { versionOf } from "./releases.js";

export const ROOT_FILES = Object.freeze(["autoexec.bin", "RRMODS.txt"]);
const BACKUP_DIR = /^RRMODS_BACKUP\/\d{8}T\d{6}Z$/;

const timestamp = (now) => (now instanceof Date ? now : new Date(now ?? Date.now()))
  .toISOString().replace(/[-:]/g, "").replace(/\.\d{3}Z$/, "Z");

/**
 * Plan only explicit operations. existing maps root names to a truthy value
 * when the file exists. configText: a custom RRMODS.txt, null to keep the
 * existing one, or undefined for the release copy. A custom config with any
 * installProblem is refused. version: the verified release's version.
 */
export function planInstall({ existing = {}, configText, preserveConfig = false, remove = false, now = new Date(), version } = {}) {
  if (!versionOf(version)) throw new Error(`Not an RRMODS version: ${version}`);
  if (configText != null && typeof configText !== "string") throw new TypeError("configText must be a string when supplied.");
  if (typeof configText === "string") {
    const reason = installProblem(configText);
    if (reason) throw new Error(reason);
  }
  for (const name of Object.keys(existing)) {
    if (!ROOT_FILES.includes(name)) throw new Error(`Unknown install target in existing: ${name}`);
  }
  if (remove !== false && remove !== true && !Array.isArray(remove)) {
    throw new TypeError("remove must be false, true, or an array of known file names.");
  }
  if (Array.isArray(remove) && new Set(remove).size !== remove.length) throw new Error("Duplicate remove entries are not allowed.");
  const has = (name) => existing[name] != null && existing[name] !== false;
  const backupDir = `RRMODS_BACKUP/${timestamp(now)}`;
  const operations = ROOT_FILES.filter(has).map((name) => ({ op: "backup", path: `${backupDir}/${name}`, source: name }));
  if (operations.length) operations.unshift({ op: "create", path: backupDir, kind: "directory" });
  const removing = remove === true || (Array.isArray(remove) && remove.length > 0);
  const preserve = preserveConfig || configText === null;
  if (preserve && !has("RRMODS.txt")) throw new Error("Cannot keep a missing RRMODS.txt.");
  const toDelete = new Set(remove === true ? ROOT_FILES : Array.isArray(remove) ? remove : []);
  for (const name of toDelete) if (!ROOT_FILES.includes(name)) throw new Error(`Refusing to delete ${name}.`);
  for (const name of ROOT_FILES) {
    const write = !removing && (name === "autoexec.bin" || !preserve);
    if (toDelete.has(name)) operations.push({ op: "delete", path: name });
    else if (write) operations.push({ op: "write", path: name, source: "release", ...(name === "RRMODS.txt" ? { text: configText ?? null } : {}) });
    else operations.push({ op: "noop", path: name, reason: preserve && name === "RRMODS.txt" ? "keep existing configuration" : "unchanged" });
  }
  return {
    version: versionOf(version),
    preserveConfig: preserve,
    backupDir: operations[0]?.op === "create" ? backupDir : null,
    operations,
  };
}

/** Validate an untrusted plan, including every backup destination. */
export function validatePlan(plan) {
  const errors = [];
  if (!Array.isArray(plan?.operations)) return { valid: false, errors: ["Plan must contain an operations array."] };
  if (typeof plan.version !== "string" || versionOf(plan.version) !== plan.version) errors.push("Plan must name one RRMODS version, such as 1.1.0.");
  if (plan.preserveConfig !== undefined && typeof plan.preserveConfig !== "boolean") errors.push("preserveConfig must be boolean.");
  const configOps = plan.operations.filter((op) => op?.path === "RRMODS.txt" && ["write", "noop"].includes(op.op));
  if (plan.preserveConfig === true && (configOps.length !== 1 || configOps[0].op !== "noop")) {
    errors.push("preserveConfig requires an unchanged RRMODS.txt.");
  }
  if (plan.backupDir !== null && !BACKUP_DIR.test(plan.backupDir || "")) errors.push("Invalid plan backup directory.");
  const dirs = new Set();
  const destinations = new Set();
  const changed = new Set();
  let backupCount = 0;
  for (const op of plan.operations) {
    if (!op || !["create", "write", "backup", "delete", "noop"].includes(op.op)) {
      errors.push("Unknown operation.");
      continue;
    }
    const path = op.path;
    if (typeof path !== "string" || path.includes("\\") || path.includes("..") || path.startsWith("/")) errors.push(`Unsafe path: ${path}`);
    const parts = typeof path === "string" ? path.split("/") : [];
    if ((op.op === "create" || op.op === "backup") && changed.size) errors.push("Complete every backup before modifying the USB root.");
    if (op.op === "create") {
      if (op.kind !== "directory" || path !== plan.backupDir || !BACKUP_DIR.test(path)) errors.push(`Invalid backup directory: ${path}`);
      else if (dirs.has(path)) errors.push(`Duplicate directory operation: ${path}`);
      else dirs.add(path);
    } else if (op.op === "backup") {
      backupCount++;
      if (path !== `${plan.backupDir}/${op.source}` || !ROOT_FILES.includes(parts[2]) || op.source !== parts[2]) {
        errors.push(`Invalid backup: ${path}`);
      } else if (!dirs.has(plan.backupDir)) {
        errors.push(`Backup directory must be created first: ${path}`);
      }
    } else if (!ROOT_FILES.includes(path)) {
      errors.push(`Only root autoexec.bin and RRMODS.txt are allowed: ${path}`);
    }
    if (op.op === "delete" && ("recursive" in op || changed.has(path))) {
      errors.push("Deletion must be explicit, non-recursive and cannot follow a write.");
    }
    if (op.op === "write") {
      if (op.source !== "release" || changed.has(path)) errors.push(`Invalid or repeated write: ${path}`);
      if (path === "RRMODS.txt" && op.text !== null && typeof op.text !== "string") {
        errors.push("RRMODS.txt must specify custom text or null for the verified packaged config.");
      }
    }
    if (["write", "backup", "delete"].includes(op.op)) {
      if (destinations.has(path)) errors.push(`Duplicate operation: ${path}`);
      destinations.add(path);
      if (op.op !== "backup") changed.add(path);
    }
    if (op.op === "noop" && changed.has(path)) errors.push(`Noop cannot follow a change: ${path}`);
  }
  if (dirs.size !== (backupCount ? 1 : 0) || (backupCount > 0 && plan.backupDir === null)) {
    errors.push("Backup directory and operations do not agree.");
  }
  for (const name of ROOT_FILES) {
    const states = plan.operations.filter((op) => op?.path === name && ["write", "delete", "noop"].includes(op.op));
    if (states.length !== 1) errors.push(`Exactly one write/delete/noop operation is required for ${name}.`);
  }
  return { valid: errors.length === 0, errors };
}

/** One plain sentence per operation, for the review the user confirms. */
export function describeOperation(op, plan) {
  const backedUp = (name) => plan.operations.some((item) => item.op === "backup" && item.source === name);
  if (op.op === "create") return `Create the backup folder ${op.path}.`;
  if (op.op === "backup") return `Copy ${op.source} to ${op.path} and check the copy.`;
  if (op.op === "delete") return `Delete ${op.path} from the top level of the stick.`;
  if (op.op === "noop") return `Leave ${op.path} as it is${op.reason === "keep existing configuration" ? " (keep your settings)" : ""}.`;
  const verb = backedUp(op.path) ? "Replace" : "Create";
  if (op.path === "autoexec.bin") return `${verb} autoexec.bin with the verified RRMODS ${plan.version} copy.`;
  if (op.text == null) return `${verb} RRMODS.txt with the RRMODS ${plan.version} release settings.`;
  return `${verb} RRMODS.txt with your settings (${getLoaderReport(op.text).lineCount} setting lines).`;
}

/**
 * What changed and how to undo it, after a stopped or unverified install.
 * completed: operations that finished; failed: the one that threw, if any;
 * unverified: root files whose read-back failed or could not be done.
 */
export function describeRecovery(plan, completed, failed = null, unverified = []) {
  const touched = (op) => op && (op.op === "write" || op.op === "delete");
  const changed = completed.filter(touched).map((op) => op.path);
  const uncertain = [...new Set([...(touched(failed) ? [failed.path] : []), ...unverified])];
  const backups = completed.filter((op) => op.op === "backup").map((op) => op.path);
  const backedUp = new Set(completed.filter((op) => op.op === "backup").map((op) => op.source));
  const affected = [...new Set([...changed, ...uncertain])];
  const steps = ["Do not use this stick in the player yet."];
  if (!affected.length) {
    steps.push("No files at the top level of the stick were changed.");
    if (plan.backupDir) steps.push(`You can delete the folder ${plan.backupDir}; it may hold partial copies.`);
  } else {
    const restore = affected.filter((name) => backedUp.has(name));
    const created = affected.filter((name) => !backedUp.has(name));
    if (restore.length) {
      steps.push(`Copy ${restore.join(" and ")} from ${plan.backupDir} back to the top level of the stick, replacing the changed files.`);
    }
    if (created.length) {
      const them = created.length > 1 ? "them" : "it";
      steps.push(`${created.join(" and ")} did not exist before. Delete ${them} from the top level of the stick.`);
    }
    steps.push("If anything else looks wrong, restore your full USB backup.");
  }
  steps.push("Safely eject the stick before unplugging it.");
  return { changed, uncertain, backups, backupDir: plan.backupDir, steps };
}
