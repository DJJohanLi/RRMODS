/*
 * RRMODS Studio: do log.txt and rrmods_log.txt describe the same start? The
 * core log lives in RAM and grows for the whole power-on; the loader copies it
 * next to each attempt's log.txt. People also pick files from two folders, so
 * one file's CORE_READY must not confirm the other file's failed load. Pure.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * Both clocks count from power-on: the loader logs UPTIME= in seconds
 * (autoexec.in.sh:133) and the core logs CLOCK_MONOTONIC in ms (rrm_core.c:16).
 */

const CLOCK_SLACK_MS = 5_000;
/** The loader injects within this time of its UPTIME line, even on a slow stick. */
const INJECT_WINDOW_MS = 180_000;
/** The core writes a MEM line every 60 s, so its copy never ends long before the attempt (rrm_core.c, mem_report). */
const STALE_MS = 150_000;

const minutes = (ms) => `${Math.max(1, Math.round(ms / 60_000))} min`;

/**
 * { status, reason } for one attempt and one core start, or null when either
 * file is missing. "same": the times fit. "different": something contradicts
 * it. "unknown": nothing contradicts it, but nothing proves it either.
 */
export function relateLogs(attempt, boot) {
  if (!attempt?.entries.length || !boot?.entries.length) return null;
  const different = (reason) => ({ status: "different", reason });
  const both = (a, b) => a !== null && b !== null && a !== undefined && b !== undefined;
  if (attempt.versionEvidence && boot.versionEvidence && (attempt.version !== boot.version || attempt.build !== boot.build)) {
    return different(`log.txt is from RRMODS ${attempt.version} (${attempt.build}), rrmods_log.txt from ${boot.version} (${boot.build}).`);
  }
  if (both(attempt.pid, boot.pid) && attempt.pid !== boot.pid) {
    return different(`the player had process number ${attempt.pid} in log.txt and ${boot.pid} in rrmods_log.txt.`);
  }
  const began = boot.loadedMs ?? boot.readyMs;
  if (!both(attempt.uptimeMs, began)) return { status: "unknown", reason: "they have no times to compare." };
  const after = began - attempt.uptimeMs;
  if (attempt.injection.attempted) {
    if (after < -CLOCK_SLACK_MS) return different("the core in rrmods_log.txt started before this attempt.");
    if (after > INJECT_WINDOW_MS) return different(`the core in rrmods_log.txt started ${minutes(after)} after this attempt.`);
  } else {
    if (after > CLOCK_SLACK_MS) return different("the core in rrmods_log.txt started after this attempt.");
    const gap = attempt.uptimeMs - (boot.lastMs ?? attempt.uptimeMs);
    if (gap > STALE_MS && !boot.capped) return different(`rrmods_log.txt ends ${minutes(gap)} before this attempt.`);
  }
  return { status: "same", reason: "the times in both files fit one start." };
}
