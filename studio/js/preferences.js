/*
 * RRMODS Studio: "Clear saved preferences" in the footer. Studio keeps only
 * interface choices in localStorage, all under "rrmods-studio-"; settings and
 * logs are never stored. The simulator owns its keys, so it clears them.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
const PREFIX = "rrmods-studio-";

/** Remove every stored preference. Resolves to false when the browser refused. */
export async function clearPreferences({ load = () => import("../sim/ui.js"), storage = () => globalThis.localStorage } = {}) {
  try {
    (await load()).clearSimulatorPreferences?.();
  } catch { /* the simulator did not load; the sweep below covers its keys */ }
  try {
    const store = storage();
    const keys = Array.from({ length: store.length }, (_, index) => store.key(index)).filter((key) => key?.startsWith(PREFIX));
    for (const key of keys) store.removeItem(key);
    return true;
  } catch {
    return false;
  }
}
