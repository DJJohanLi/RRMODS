/*
 * RRMODS Studio: the list of RRMODS releases Install can verify.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * Releases come live from the GitHub Releases API, which publishes a SHA-256
 * digest for every asset. When GitHub cannot be reached, Studio uses
 * js/releases.json, which tools/update-releases.mjs (npm run releases) builds
 * from the same API and the release ZIPs. Nothing here is edited by hand when a
 * release ships. Pure functions; works in browsers and Node.
 *
 * A release's ZIP must be named for its tag and come from the RRMODS release
 * page on github.com. Trust rests on HTTPS to GitHub and the SHA-256 it
 * publishes (checked against the saved list where both exist). RRMODS releases
 * are not signed, so this cannot prove who built a ZIP.
 */

export const UPSTREAM = "DJJohanLi/RRMODS";
export const RELEASES_API = `https://api.github.com/repos/${UPSTREAM}/releases?per_page=30`;
const REPO_URL = `https://github.com/${UPSTREAM}`;
export const SUPPORTED_FIRMWARE = "1.08";
/** AlphaTheta's XDJ-RR firmware 1.08 download, as its support page lists it. Edit here only. */
export const FIRMWARE_DOWNLOAD = Object.freeze({
  version: SUPPORTED_FIRMWARE,
  released: "13 May 2025",
  url: "https://support.alphatheta.com/en-US/articles/4405088896665?product=4416572577305",
  zip: "XDJ-RR_v108.zip", zipBytes: 50890919,
  file: "XDJRR.UPD", fileBytes: 50890767,
});
/** The files every release so far has shipped. Used when the saved list does not know a release. */
export const DEFAULT_ENTRIES = Object.freeze(["autoexec.bin", "RRMODS.txt", "README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"]);
export const REQUIRED_ENTRIES = Object.freeze(["autoexec.bin", "RRMODS.txt"]);

const VERSION = /^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?$/;
const SHA256 = /^[0-9a-f]{64}$/;
const SIMPLE_NAME = /^[A-Za-z0-9._-]+$/;

/** "v1.1.0" → "1.1.0"; null for a tag that is not a version. */
export function versionOf(tag) {
  const match = VERSION.exec(String(tag ?? "").trim());
  return match ? match[0].replace(/^v/, "") : null;
}

/** Semantic-version order. A pre-release sorts before its release. */
export function compareVersions(a, b) {
  const pa = VERSION.exec(a), pb = VERSION.exec(b);
  if (!pa || !pb) return String(a).localeCompare(String(b));
  for (let i = 1; i <= 3; i++) if (+pa[i] !== +pb[i]) return +pa[i] - +pb[i];
  if (!pa[4] !== !pb[4]) return pa[4] ? -1 : 1;
  return String(pa[4] ?? "").localeCompare(String(pb[4] ?? ""), "en", { numeric: true });
}

/** The version the release RRMODS.txt names in its header, which Configure and the simulator start from; null when it names none. */
export function settingsVersion(releaseText) {
  const header = String(releaseText ?? "").split(/\r?\n/).find((line) => line.trim()) ?? "";
  return versionOf(/^#.*?\bv(\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?)\b/.exec(header)?.[1]);
}

/** The only ZIP name and address Studio accepts for a tag. Another asset or host is never used. */
const expectedZip = (tag) => ({ name: `RRMODS-${tag}.zip`, url: `${REPO_URL}/releases/download/${tag}/RRMODS-${tag}.zip` });
const releasePage = (tag) => `${REPO_URL}/releases/tag/${tag}`;

/** Firmware versions a text states, e.g. "(firmware 1.08)". Null when none is stated. */
function firmwareFromText(text) {
  const found = [...String(text ?? "").matchAll(/firmware\s*(?:version\s*|ver\.?\s*|v)?(\d+\.\d{2})\b/gi)].map((m) => m[1]);
  if (!found.length) return null;
  const sorted = [...new Set(found)].sort(compareVersions);
  return { min: sorted[0], max: sorted.at(-1) };
}

/** Firmware stated by the release's own configuration header. */
export function firmwareFromConfig(text) {
  const lines = String(text).split(/\r?\n/);
  const firstSetting = lines.findIndex((line) => line.trim() && !line.trimStart().startsWith("#"));
  return firmwareFromText(lines.slice(0, firstSetting < 0 ? lines.length : firstSetting).join("\n"));
}

export const supportedFirmware = (firmware) => firmware?.min === SUPPORTED_FIRMWARE && firmware?.max === SUPPORTED_FIRMWARE;

/** Release notes as plain text: images, HTML tags and link targets removed. */
export function cleanNotes(markdown) {
  return String(markdown ?? "")
    .replace(/\r\n?/g, "\n")
    .replace(/!\[[^\]]*\]\([^)]*\)/g, "")
    .replace(/<[^>]+>/g, "")
    .replace(/\[([^\]]+)\]\([^)]*\)/g, "$1")
    .replace(/`([^`]*)`/g, "$1")
    .replace(/[ \t]+\n/g, "\n")
    .replace(/\n{3,}/g, "\n\n")
    .trim();
}

const isoDate = (value) => (typeof value === "string" && /^\d{4}-\d{2}-\d{2}/.test(value) ? value.slice(0, 10) : null);
const digestHex = (digest) => {
  const match = /^sha256:([0-9a-fA-F]{64})$/.exec(String(digest ?? ""));
  return match ? match[1].toLowerCase() : null;
};

/** Records from a GitHub /releases response. Drafts and non-version tags are skipped. */
export function parseGithubReleases(json) {
  if (!Array.isArray(json)) throw new Error("GitHub returned an unexpected release list.");
  const records = [];
  for (const item of json) {
    const version = versionOf(item?.tag_name);
    if (!version || item.draft) continue;
    const expected = expectedZip(item.tag_name);
    const asset = (item.assets ?? []).find((a) => a?.name === expected.name && a.browser_download_url === expected.url);
    const notes = cleanNotes(item.body);
    records.push({
      tag: item.tag_name, version, name: item.name || item.tag_name,
      date: isoDate(item.published_at ?? item.created_at), prerelease: Boolean(item.prerelease),
      page: releasePage(item.tag_name), notes,
      zip: asset ? { ...expected, bytes: asset.size ?? null, sha256: digestHex(asset.digest) } : null,
      firmware: firmwareFromText(notes),
    });
  }
  return records;
}

export function validReleaseEntries(entries) {
  return Array.isArray(entries) && entries.length > 0 && entries.every((name) => typeof name === "string" && SIMPLE_NAME.test(name) && name !== "." && name !== "..")
    && new Set(entries).size === entries.length && REQUIRED_ENTRIES.every((name) => entries.includes(name));
}

/** Records from js/releases.json. */
export function parseManifest(json) {
  if (!Array.isArray(json?.releases)) throw new Error("The saved release list is not valid.");
  return json.releases.filter((item) => versionOf(item?.tag)).map((item) => ({
    tag: item.tag, version: versionOf(item.tag), name: item.name || item.tag,
    date: isoDate(item.date), prerelease: Boolean(item.prerelease), page: releasePage(item.tag),
    notes: cleanNotes(item.notes), folder: typeof item.folder === "string" ? item.folder : null,
    zip: item.zip?.name === expectedZip(item.tag).name ? {
      ...expectedZip(item.tag), bytes: Number.isInteger(item.zip.bytes) ? item.zip.bytes : null,
      sha256: SHA256.test(item.zip.sha256 ?? "") ? item.zip.sha256 : null,
    } : null,
    entries: item.entries === undefined ? null : item.entries,
    firmware: item.firmware?.min && item.firmware?.max ? { min: item.firmware.min, max: item.firmware.max, source: item.firmware.source || "Studio's saved release list" } : null,
  }));
}

/** Combine live and saved records. Integrity data must agree wherever both have it. */
export function mergeCatalog(live, saved) {
  const byTag = new Map((saved ?? []).map((record) => [record.tag, record]));
  const base = live ?? saved ?? [];
  const merged = base.map((record) => {
    const a = live ? record : null;
    const m = byTag.get(record.tag) ?? (live ? null : record);
    const problems = [];
    const shaA = a?.zip?.sha256, shaM = m?.zip?.sha256;
    if (shaA && shaM && shaA !== shaM) problems.push("GitHub and Studio's saved list give different SHA-256 values for this ZIP. Studio will not install it.");
    const bytesA = a?.zip?.bytes, bytesM = m?.zip?.bytes;
    if (bytesA != null && bytesM != null && bytesA !== bytesM) problems.push("GitHub and Studio's saved list give different sizes for this ZIP. Studio will not install it.");
    const zip = a?.zip || m?.zip ? {
      ...expectedZip(record.tag),
      bytes: bytesA ?? bytesM ?? null,
      sha256: shaA ?? shaM ?? null,
    } : null;
    if (!zip || (live && !a.zip)) problems.push(`This release has no ${expectedZip(record.tag).name} on the RRMODS release page, so Studio will not install it.`);
    else if (!zip.sha256) problems.push("No SHA-256 is published for this ZIP, so Studio cannot verify it.");
    let entries = DEFAULT_ENTRIES, entriesFrom = "default";
    if (m?.entries != null) {
      if (validReleaseEntries(m.entries)) { entries = Object.freeze([...m.entries]); entriesFrom = "manifest"; }
      else problems.push("Studio's saved file list for this release is not valid.");
    }
    const notes = a?.notes || m?.notes || "";
    const stated = firmwareFromText(notes);
    const firmware = m?.firmware ?? (stated ? { ...stated, source: "the release notes" } : null);
    if (firmware && !supportedFirmware(firmware)) problems.push(`Studio supports XDJ-RR firmware ${SUPPORTED_FIRMWARE} only. This release states another firmware version or range.`);
    if (stated && !supportedFirmware(stated) && supportedFirmware(firmware)) problems.push("The release notes and saved firmware information disagree. Studio will not install it.");
    return {
      tag: record.tag, version: record.version, name: a?.name ?? m?.name ?? record.tag,
      date: a?.date ?? m?.date ?? null, prerelease: Boolean(a ? a.prerelease : m?.prerelease),
      page: releasePage(record.tag),
      notes, zip, entries, entriesFrom, folder: m?.folder ?? `RRMODS-${record.tag}`, firmware,
      shaFrom: shaA && shaM ? "GitHub and Studio's saved list" : shaA ? "GitHub" : shaM ? "Studio's saved list" : null,
      installable: problems.length === 0, problem: problems[0] ?? null,
    };
  });
  return merged.sort((x, y) => compareVersions(y.version, x.version));
}

/** Newest installable stable release, else newest installable, else newest. */
export function pickDefault(releases) {
  return releases.find((r) => r.installable && !r.prerelease) ?? releases.find((r) => r.installable) ?? releases[0] ?? null;
}

/** What verifyReleaseZip needs from a catalog record. */
export function releasePolicy(record) {
  return {
    version: record.version, tag: record.tag, sha256: record.zip?.sha256 ?? null, bytes: record.zip?.bytes ?? null,
    entries: record.entries, folder: record.folder, firmware: record.firmware, zipName: record.zip?.name ?? `RRMODS-${record.tag}.zip`,
  };
}

/** Plain note when Configure's settings (settingsVersion) are for another version; null when they match or that is unknown. */
export function settingsNote(version, target) {
  const order = target ? compareVersions(version, target) : 0;
  if (order === 0) return null;
  return `The settings in Configure and the emulator are for RRMODS ${target}. `
    + (order < 0 ? `RRMODS ${version} may ignore some of them.` : `RRMODS ${version} may have settings Studio does not show yet.`);
}

/** What the release states about firmware. warn is true when it is anything other than 1.08 only. */
export function firmwareNote(record) {
  const fw = record?.firmware;
  if (!fw) return { text: "Firmware: not stated in the release list. Studio will check RRMODS.txt in the verified ZIP before installation.", warn: true };
  const range = fw.min === fw.max ? fw.min : `${fw.min} to ${fw.max}`;
  const only = supportedFirmware(fw);
  return {
    text: `Firmware: XDJ-RR ${range}, as stated in ${fw.source}.${only ? "" : ` This is not the ${SUPPORTED_FIRMWARE} that Studio is built around.`}`,
    warn: !only,
  };
}

function rateLimited(response) {
  return response.status === 429 || (response.status === 403 && response.headers?.get?.("x-ratelimit-remaining") === "0");
}

/**
 * Load the catalog: GitHub first, the saved list as fallback and for per-version
 * file lists. fetchImpl and URLs are injectable so tests never use the network.
 */
export async function loadCatalog({ fetchImpl = globalThis.fetch, apiUrl = RELEASES_API, manifestUrl, timeoutMs = 6000 } = {}) {
  const getJson = async (url, options = {}) => {
    const response = await fetchImpl(url, options);
    if (!response.ok) {
      const error = new Error(rateLimited(response) ? "GitHub's hourly request limit was reached" : `GitHub answered ${response.status}`);
      error.status = response.status;
      throw error;
    }
    return response.json();
  };
  const controller = typeof AbortController === "function" ? new AbortController() : null;
  const timer = controller ? setTimeout(() => controller.abort(), timeoutMs) : null;
  const [liveResult, savedResult] = await Promise.allSettled([
    getJson(apiUrl, { headers: { Accept: "application/vnd.github+json" }, signal: controller?.signal }).then(parseGithubReleases),
    manifestUrl ? getJson(manifestUrl).then(parseManifest) : Promise.reject(new Error("No saved release list.")),
  ]);
  if (timer) clearTimeout(timer);
  const live = liveResult.status === "fulfilled" ? liveResult.value : null;
  const saved = savedResult.status === "fulfilled" ? savedResult.value : null;
  if (live?.length) return { source: "github", releases: mergeCatalog(live, saved), message: "Release list from GitHub." };
  const reason = liveResult.status === "rejected"
    ? (liveResult.reason?.name === "AbortError" ? "GitHub did not answer in time" : liveResult.reason?.status ? liveResult.reason.message : "Studio could not reach GitHub")
    : "GitHub listed no releases";
  if (saved?.length) {
    return { source: "manifest", releases: mergeCatalog(null, saved), message: `${reason}. Showing the release list saved with Studio.` };
  }
  return { source: "none", releases: [], message: `${reason}, and the saved release list did not load.` };
}
