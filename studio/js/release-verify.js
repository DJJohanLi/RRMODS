/*
 * RRMODS Studio: verify a release ZIP against one chosen release.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 * Checks the published SHA-256 and size, then that release's exact file list,
 * safe paths and per-entry CRC-32. Files objects it returns are bound to the
 * version and SHA-256 they were verified against; install-usb.js writes only
 * bytes that carry that proof. Pure; works in browsers and Node.
 */
import { DEFAULT_ENTRIES, REQUIRED_ENTRIES, SUPPORTED_FIRMWARE, firmwareFromConfig, supportedFirmware, validReleaseEntries, versionOf } from "./releases.js";
import { MAX_ZIP, extractEntry, normalizeEntry, readEntries, toBytes } from "./zip.js";

export const SHA256_HEX = /^[0-9a-f]{64}$/;
/** Files objects returned by verifyReleaseZip, bound to the version and SHA-256 they were verified against. */
const verifiedReleases = new WeakMap();

/** Return independent copies of the verified root files. Modified inputs lose their proof. */
export function verificationOf(files) {
  const proof = files && verifiedReleases.get(files);
  if (!proof || REQUIRED_ENTRIES.some((name) => {
    const original = proof.files[name], value = files[name];
    return !(value instanceof Uint8Array) || original.length !== value.length || original.some((byte, i) => byte !== value[i]);
  })) return undefined;
  return { version: proof.version, sha256: proof.sha256, files: Object.fromEntries(REQUIRED_ENTRIES.map((name) => [name, proof.files[name].slice()])) };
}

async function sha256Hex(data) {
  if (!globalThis.crypto?.subtle) {
    throw new Error("SHA-256 verification requires Web Crypto; use a secure browser context. CRC checks alone are not release verification.");
  }
  const digest = await globalThis.crypto.subtle.digest("SHA-256", data);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("");
}

/** Thrown when a ZIP's SHA-256 or size is not the chosen release's. sha256 lets the UI name the release it is. */
export class ReleaseMismatchError extends Error {
  constructor(message, sha256) {
    super(message);
    this.name = "ReleaseMismatchError";
    this.sha256 = sha256;
  }
}

/**
 * Verify a ZIP against one release: its published SHA-256 and size, then that
 * release's exact file list (optionally inside its one folder), safe paths and
 * per-entry CRCs. release is releasePolicy(record) from releases.js.
 */
export async function verifyReleaseZip(input, { release } = {}) {
  if (!versionOf(release?.version)) throw new Error("Choose an RRMODS version to verify against.");
  const allowed = release.entries ?? DEFAULT_ENTRIES;
  if (!validReleaseEntries(allowed)) {
    throw new Error(`The file list for RRMODS ${release.version} is not valid.`);
  }
  const zipName = release.zipName ?? `RRMODS-v${release.version}.zip`;
  const bytes = toBytes(input);
  if (bytes.length > MAX_ZIP) throw new Error(`ZIP is too large (limit ${MAX_ZIP} bytes).`);
  const data = new Uint8Array(bytes);
  if (!SHA256_HEX.test(release.sha256 ?? "")) throw new Error(`No SHA-256 is published for RRMODS ${release.version}, so Studio cannot verify it.`);
  const sha256 = await sha256Hex(data);
  if (sha256 !== release.sha256 || (release.bytes != null && data.length !== release.bytes)) {
    throw new ReleaseMismatchError(`This ZIP is not ${zipName} as published (size/SHA-256 mismatch).`, sha256);
  }
  if (release.firmware && !supportedFirmware(release.firmware)) throw new Error(`Studio supports XDJ-RR firmware ${SUPPORTED_FIRMWARE} only.`);
  const folder = `${release.folder ?? `RRMODS-v${release.version}`}/`;
  const zip = readEntries(data);
  const selected = new Map();
  for (const entry of zip.entries) {
    const name = normalizeEntry(entry.name);
    if (!name || `${name}/` === folder) continue;
    if (name.startsWith("/") || name.split("/").includes("..") || name.includes("\0")) throw new Error(`Unsafe ZIP path: ${entry.name}`);
    const path = name.startsWith(folder) ? name.slice(folder.length) : name;
    if (!allowed.includes(path)) throw new Error(`Unexpected file in the RRMODS ${release.version} ZIP: ${name}`);
    if (selected.has(path)) throw new Error(`Duplicate release file: ${path}`);
    selected.set(path, entry);
  }
  for (const name of allowed) if (!selected.has(name)) throw new Error(`The RRMODS ${release.version} ZIP is missing ${name}.`);
  const totalSize = [...selected.values()].reduce((total, entry) => total + entry.size, 0);
  if (totalSize > 32 * 1024 * 1024) throw new Error("The release ZIP expands to more than 32 MiB.");
  const files = Object.create(null);
  for (const name of allowed) files[name] = await extractEntry(zip, selected.get(name));
  const firmware = firmwareFromConfig(new TextDecoder().decode(files["RRMODS.txt"]));
  if (!supportedFirmware(firmware)) throw new Error(`The verified ZIP's RRMODS.txt must state XDJ-RR firmware ${SUPPORTED_FIRMWARE} only.`);
  verifiedReleases.set(files, {
    version: release.version, sha256,
    files: Object.fromEntries(REQUIRED_ENTRIES.map((name) => [name, new Uint8Array(files[name])])),
  });
  return { version: release.version, files, sha256 };
}
