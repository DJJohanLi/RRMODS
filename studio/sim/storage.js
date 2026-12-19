/* The few choices the simulator remembers in this browser. A browser may
 * block storage (private windows, strict settings): then nothing is kept and
 * everything else works.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
export function recall(key) { try { return globalThis.localStorage.getItem(key); } catch { return null; } }
export function remember(key, value) { try { globalThis.localStorage.setItem(key, value); } catch { /* not kept */ } }
export function forget(key) { try { globalThis.localStorage.removeItem(key); } catch { /* nothing was kept */ } }
