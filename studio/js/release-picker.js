/*
 * RRMODS Studio: the shared release and source-build picker.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 * Browser only. The list itself comes from releases.js.
 */
import { el, routeHash } from "./dom.js";
import { FIRMWARE_DOWNLOAD, SUPPORTED_FIRMWARE, firmwareNote, loadCatalog, mergeCatalog, parseManifest, pickDefault, settingsNote, settingsVersion } from "./releases.js";
import { releaseConfigText } from "./repo-files.js";

const MANIFEST_URL = new URL("./releases.json", import.meta.url).href;

const CATALOG = new URL("../builds.json", import.meta.url);

export async function buildChoices(page, development = null, load = globalThis.fetch) {
  const local = development !== null;
  const base = new URL("./", page);
  const current = new URL(page);
  if (current.hash) current.hash = routeHash(current.hash.slice(1));
  let catalog;
  try {
    const response = await load(CATALOG, { cache: "no-store" });
    if (response.ok) catalog = await response.json();
  } catch { /* plain static checkouts need no catalogue server */ }
  const choices = [];
  if (local) {
    const live = new URL(base); live.hash = current.hash;
    const bundled = new URL(live); bundled.searchParams.set("build", "bundled");
    choices.push({ label: "Local source · auto-rebuild", url: live.href, selected: development === "true" },
      { label: "Local source · saved WASM", url: bundled.href, selected: development === "false" });
  } else {
    choices.push({ label: catalog?.current?.label || "Saved source build", url: current.href, version: catalog?.current?.version, selected: true });
  }
  for (const entry of Array.isArray(catalog?.builds) ? catalog.builds : []) {
    if (typeof entry?.href !== "string" || typeof entry?.label !== "string" || /^(?:[a-z]+:|\/)/i.test(entry.href)) continue;
    let url;
    try { url = new URL(entry.href, base); } catch { continue; }
    if (url.origin !== current.origin || !url.pathname.endsWith("/studio/") || url.pathname === base.pathname) continue;
    url.hash = current.hash || "#emulate";
    choices.push({ label: entry.label, url: url.href, version: entry.version, selected: false });
  }
  return choices;
}

function formatDate(iso) {
  if (!iso) return null;
  const date = new Date(`${iso}T00:00:00Z`);
  return Number.isNaN(date.getTime()) ? iso : date.toLocaleDateString("en-GB", { day: "numeric", month: "short", year: "numeric", timeZone: "UTC" });
}

const shortSha = (sha) => `${sha.slice(0, 12)}…${sha.slice(-8)}`;

/**
 * Mount the picker. onChange(record) runs whenever the chosen release changes,
 * including the first default. load and loadSettings are injectable for tests.
 */
export function releasePicker({ onChange, load = () => loadCatalog({ manifestUrl: MANIFEST_URL }), loadSettings = releaseConfigText, allowBuildChange = () => true } = {}) {
  const select = el("select", { id: "rrmods-release-version", "aria-label": "RRMODS version", disabled: true }, el("option", { text: "Loading releases…" }));
  const source = el("p", { class: "release-source", "aria-live": "polite", text: "Checking GitHub for RRMODS releases…" });
  const availabilityText = el("span", { class: "version-tooltip" });
  const availability = el("span", { class: "version-availability", tabIndex: 0, role: "note", hidden: true }, ["ⓘ", availabilityText]);
  const summary = el("div", { class: "release-summary", "aria-live": "polite" });
  let releases = [];
  let current = null;
  let latest = null;
  let target = null; // the version Configure's settings are for
  let mode = "configure";
  let builds = [];
  let liveReady;
  const listeners = new Set(onChange ? [onChange] : []);
  const development = document.querySelector('meta[name="rrmods-studio-live-menu"]')?.content ?? null;

  function optionLabel(record) {
    const parts = [record.tag, mode === "install" ? formatDate(record.date) : null];
    if (mode === "install" && record === latest && !record.prerelease) parts.push("latest");
    if (record.prerelease) parts.push("pre-release");
    if (!record.installable) parts.push("cannot be verified");
    if (record.version === target && mode !== "install") parts.push(builds.find((build) => build.selected)?.label || "source available");
    else if (record.version !== target && !builds.some((build) => build.version === record.version)) parts.push("Install only");
    return parts.filter(Boolean).join(" · ");
  }

  function render(record) {
    if (!record) { summary.replaceChildren(); return; }
    const released = formatDate(record.date);
    const firmware = firmwareNote(record);
    const settings = settingsNote(record.version, target);
    const badges = [
      record === latest && !record.prerelease ? el("span", { class: "release-badge", text: "Latest" }) : null,
      record.prerelease ? el("span", { class: "release-badge is-pre", text: "Pre-release" }) : null,
    ];
    summary.replaceChildren(...[            /* replaceChildren would print a null as "null" */
      el("p", { class: "release-headline" }, [
        el("strong", { text: `You are installing RRMODS ${record.version}` }),
        released ? ` released ${released}.` : ".",
        ...badges,
      ]),
      el("p", { text: "The published release includes its default RRMODS.txt. Configure can customise settings for the active source version. Local and preview source changes require their own device build." }),
      record.prerelease ? el("p", { text: "This is a pre-release. Its author marks it as not final. Test it at home first." }) : null,
      el("p", { class: firmware.warn ? "release-firmware is-warn" : "release-firmware", text: firmware.text }),
      el("p", { class: "release-firmware-check" }, [
        "To check your player, hold MENU (UTILITY) for over a second. The version is at the bottom of the UTILITY screen. "
          + `RRMODS runs only on ${SUPPORTED_FIRMWARE}. On any other version it refuses to run and changes nothing. `,
        el("a", {
          class: "text-link", href: FIRMWARE_DOWNLOAD.url, target: "_blank", rel: "noopener noreferrer",
          text: `XDJ-RR firmware ${FIRMWARE_DOWNLOAD.version} on AlphaTheta support ↗`,
        }),
      ]),
      el("p", {
        class: "release-firmware-file",
        text: `Firmware ${FIRMWARE_DOWNLOAD.version} (${FIRMWARE_DOWNLOAD.released}): ${FIRMWARE_DOWNLOAD.zip}, which contains ${FIRMWARE_DOWNLOAD.file}.`,
      }),
      record.zip?.sha256 ? el("p", { class: "release-sha" }, [
        "SHA-256 ", el("code", { title: record.zip.sha256, text: shortSha(record.zip.sha256) }), `, from ${record.shaFrom}.`,
      ]) : null,
      record.problem ? el("p", { class: "notice error", role: "alert", text: record.problem }) : null,
      settings ? el("p", { class: "notice warning release-settings-note", text: settings }) : null,
      el("details", { class: "release-notes" }, [
        el("summary", { text: `Release notes for ${record.tag}` }),
        el("div", { class: "release-notes-text", text: record.notes || "This release has no notes." }),
        record.page ? el("a", { class: "text-link", href: record.page, target: "_blank", rel: "noopener noreferrer", text: "Open this release on GitHub ↗" }) : null,
      ]),
    ].filter(Boolean));
  }

  function choose(record) {
    const changed = current?.tag !== record?.tag || current?.zip?.sha256 !== record?.zip?.sha256 || current?.installable !== record?.installable;
    current = record;
    render(record);
    renderOptions();
    if (changed) for (const listener of listeners) listener(record);
  }

  function renderOptions() {
    const source = builds.find((build) => build.selected);
    const sourceRelease = releases.find((record) => record.version === target);
    const lacksSource = (record) => record.version !== target && !builds.some((build) => build.version === record.version);
    const missing = releases.filter(lacksSource);
    availability.hidden = missing.length === 0;
    const help = `${missing.map((record) => record.tag).join(", ")} · Source not available in Studio. You can install these releases, but Emulator and Configure need a source build.`;
    availabilityText.textContent = help;
    availability.setAttribute("aria-label", help);
    const options = releases.map((record) => el("option", {
      value: record.tag, text: optionLabel(record),
      disabled: mode !== "install" && lacksSource(record),
      title: lacksSource(record) ? "Source not available in Studio; installation only." : "",
    }));
    if (!sourceRelease && source) options.unshift(el("option", { value: source.url, text: `RRMODS ${target || "source"} · ${source.label}` }));
    for (const build of builds.filter((item) => !item.selected)) {
      options.push(el("option", { value: build.url, text: build.label }));
    }
    select.replaceChildren(...(options.length ? options : [el("option", { text: "No releases available" })]));
    select.disabled = options.length === 0;
    select.value = (mode === "install" ? current?.tag : sourceRelease?.tag) || source?.url || "";
  }

  function switchBuild(build) {
    if (!build || build.selected || !allowBuildChange()) { renderOptions(); return; }
    const next = new URL(build.url);
    next.hash = location.hash;
    location.assign(next.href);
  }

  select.addEventListener("change", () => {
    const record = releases.find((r) => r.tag === select.value);
    if (!record) { switchBuild(builds.find((build) => build.url === select.value)); return; }
    if (mode === "install") choose(record);
    else if (record.version !== target) switchBuild(builds.find((build) => build.version === record.version && !build.selected));
  });

  function applyCatalog(catalog) {
    const previousTag = current?.tag;
    releases = catalog.releases;
    latest = pickDefault(releases);
    source.textContent = catalog.message;
    source.dataset.source = catalog.source;
    choose(releases.find((record) => record.tag === previousTag)
      || releases.find((record) => record.version === target) || latest);
  }

  // A local list makes the source selector available without contacting GitHub.
  // Install refreshes it once per session, including any newly published releases.
  const saved = fetch(MANIFEST_URL).then((response) => {
    if (!response.ok) throw new Error("Saved release list unavailable");
    return response.json();
  }).then(parseManifest).then((records) => ({ source: "manifest", releases: mergeCatalog(null, records), message: "Release list saved with Studio." }),
    () => ({ source: "none", releases: [], message: "Saved release list unavailable." }));
  const ready = Promise.all([saved, Promise.resolve().then(loadSettings).then(settingsVersion, () => null), buildChoices(new URL(location.href), development)]).then(([catalog, version, choices]) => {
    target = version;
    builds = choices;
    applyCatalog(catalog);
  });

  function setMode(next) {
    mode = next;
    const install = mode === "install";
    element.classList.toggle("is-compact", !install);
    summary.hidden = !install;
    source.hidden = !install;
    renderOptions();
    if (install) liveReady ||= ready.then(load).catch((error) => ({ source: "none", releases: [], message: error.message })).then(applyCatalog);
  }

  const element = el("section", { class: "panel release-picker" }, [
    el("div", { class: "release-picker-row" }, [
      el("h2", { class: "release-picker-title" }, el("label", { for: "rrmods-release-version", text: "RRMODS version" })),
      select, availability,
    ]),
    source,
    summary,
  ]);

  return {
    element,
    ready,
    setMode,
    subscribe(listener) { listeners.add(listener); if (current) listener(current); },
    async useSourceRelease() { await ready; const record = releases.find((entry) => entry.version === target); if (record) choose(record); },
    get release() { return current; },
    get sourceVersion() { return target; },
    /** The release whose published SHA-256 is sha, if Studio knows one. */
    findBySha(sha) { return releases.find((r) => r.zip?.sha256 === sha) ?? null; },
  };
}
