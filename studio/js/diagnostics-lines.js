/*
 * RRMODS Studio: Diagnose's line reader. Splits a log into lines that keep the
 * exact source text next to the normalized text, and into starts (one boot or
 * one loader attempt each), so evidence from one is never read as another's.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 *
 * rrmods_log.txt lines are "<ms> tid=<tid> <message>" (rrm_core.c, rrm_log).
 * The time is read under the log's lock, so it never goes back within a boot.
 */

export const UNKNOWN = "unknown";
const PREFIX = /^\s*(-?\d+)\s+tid=(-?\d+)\s+/;
/** Studio's simulator writes this where it dropped lines to keep its log short. */
const OMITTED = /^#\s*studio:\s*(\d+)\s+lines?\s+omitted\s*$/i;
/** A step back in time larger than this means another boot. */
const CLOCK_RESET_MS = 1000;
/** The core stops logging once the file passes this size (rrm_core.c, rrm_log). */
const CORE_LOG_CAP_BYTES = 512 * 1024;

const decoder = new TextDecoder("utf-8", { fatal: false, ignoreBOM: true });

/** Exact text of a log given as a string or bytes. */
export const rawText = (input) => (input instanceof Uint8Array ? decoder.decode(input) : String(input ?? ""));

/** Non-blank lines: { source, line, raw, text, ms, tid }. raw is exact; text has no time, thread or outer spaces. */
export function sourceLines(raw, source) {
  const entries = [];
  raw.split(/\r\n?|\n/).forEach((original, index) => {
    const line = index === 0 ? original.replace(/^﻿/, "") : original;
    const prefix = PREFIX.exec(line);
    const text = (prefix ? line.slice(prefix[0].length) : line).trim();
    if (!text) return;
    entries.push({ source, line: index + 1, raw: original, text, ms: prefix ? Number(prefix[1]) : null, tid: prefix ? Number(prefix[2]) : null });
  });
  return entries;
}

/**
 * Split entries into starts. begins(text) is true for the line a start opens
 * with. A clock that goes back opens one too, even without that line: its
 * beginning is then not in the log (opened: false).
 */
export function splitStarts(entries, begins) {
  const starts = [];
  let current = null;
  let clock = null;
  for (const entry of entries) {
    const opened = begins(entry.text);
    const reset = entry.ms !== null && clock !== null && entry.ms < clock - CLOCK_RESET_MS;
    if (!current || opened || reset) starts.push(current = { opened, entries: [] });
    current.entries.push(entry);
    if (opened || reset) clock = entry.ms;
    else if (entry.ms !== null) clock = Math.max(clock ?? entry.ms, entry.ms);
  }
  return starts;
}

/** Lines Studio's simulator left out, as its marker says; 0 when the log has no marker. */
export const omittedLines = (entries) => entries.reduce((sum, { text }) => sum + Number(OMITTED.exec(text)?.[1] ?? 0), 0);

/** True when a player's core log reached its size limit, so later lines were never written. */
export const reachedCap = (raw) => new TextEncoder().encode(raw).length > CORE_LOG_CAP_BYTES;

/** Where a fact comes from: source, line number and exact text. */
export const proof = (entry) => (entry ? { source: entry.source, line: entry.line, text: entry.text, raw: entry.raw } : null);
