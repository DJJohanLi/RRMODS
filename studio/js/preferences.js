/*
 * RRMODS Studio: "Clear saved preferences" in the footer. Studio keeps only
 * interface choices in localStorage, all under "rrmods-studio-"; settings and
 * logs are never stored.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
const PREFIX = "rrmods-studio-";

/** Remove every stored preference. Resolves to false when the browser refused. */
export function clearPreferences({ storage = () => globalThis.localStorage } = {}) {
  try {
    const store = storage();
    const keys = Array.from({ length: store.length }, (_, index) => store.key(index)).filter((key) => key?.startsWith(PREFIX));
    for (const key of keys) store.removeItem(key);
    return true;
  } catch {
    return false;
  }
}

/** Storage can be blocked, including in private browsing. */
export function recall(key) { try { return globalThis.localStorage.getItem(key); } catch { return null; } }
export function remember(key, value) { try { globalThis.localStorage.setItem(key, value); } catch { /* not kept */ } }
