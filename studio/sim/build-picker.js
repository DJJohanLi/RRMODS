/* The static build catalogue links complete snapshots, so the simulator,
 * manual, defaults and configuration always come from the selected source.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
const CATALOG = new URL("../builds.json", import.meta.url);

export async function buildChoices(page, development = null, load = globalThis.fetch) {
  const local = development !== null;
  const base = new URL("./", page);
  const current = new URL(page);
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
    url.hash = current.hash || "#simulate";
    choices.push({ label: entry.label, url: url.href, version: entry.version, selected: false });
  }
  return choices;
}
