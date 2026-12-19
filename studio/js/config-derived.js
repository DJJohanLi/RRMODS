/*
 * RRMODS Studio: a description for a setting config.js does not know, derived
 * from RRMODS.txt's comments and the C source (config-source.js). A new or
 * experimental RRMODS setting gets a row with the right control, choices,
 * default and help with no Studio edit. Derived facts can be wrong, so they
 * only ever warn; they never stop an export or an install. Pure.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { SETTINGS_SCHEMA } from "./config.js";
import { SOURCE_ONLY_KEYS, SOURCE_ONLY_MODULES, groupForSection, isOnOffValue } from "./config-groups.js";

const LABEL_MAX = 44;
const SWITCH_WORDS = new Set(["on", "off"]);

/** "looper_size" -> "Looper size". */
const humanize = (key) => key.replace(/_+/g, " ").trim().replace(/^./, (c) => c.toUpperCase());

/**
 * Values a comment offers for a key: "key = a / b" when it names the key, else
 * the list of plain words that holds the current value, else "on / off".
 */
export function offeredValues(comment, key, value = "") {
  const lists = [...String(comment || "").matchAll(/(?:\b([A-Za-z0-9_]+)\s*=\s*)?(?<![\w/+-])([a-z0-9_]+(?: \/ [a-z0-9_]+)+)(?![\w/])/g)]
    .map((match) => ({ key: match[1]?.toLowerCase(), values: [...new Set(match[2].split(" / "))] }));
  const current = String(value ?? "").trim().toLowerCase();
  const open = lists.filter((list) => !list.key);
  return (lists.find((list) => list.key === key) ?? open.find((list) => current && list.values.includes(current))
    ?? open.find((list) => list.values.includes("on") && list.values.includes("off")))?.values ?? [];
}

/** "0-255" or "40 to 2000" in a comment, when the current value is a number inside it. */
function offeredRange(comment, value) {
  if (!/^\d+$/.test(String(value ?? "").trim())) return null;
  for (const [, low, high] of String(comment || "").matchAll(/(?<![\w.+-])(\d+)\s*(?:-|–|\.\.|to)\s*(\d+)(?![\w.]*\w)/g)) {
    const [min, max] = [Number(low), Number(high)];
    if (min < max && Number(value) >= min && Number(value) <= max) return { min, max };
  }
  return null;
}

/**
 * A setting's description: { key, label, type, values, min, max, fallback, description,
 * group, section, module, inSource, onlyInSource }. note is its fileNotes()
 * entry, source its parseSource() entry, value what a file sets it to.
 */
export function deriveSetting(key, { note = null, source = null, value } = {}) {
  const lower = key.toLowerCase();
  const sample = String(value ?? note?.value ?? source?.fallback ?? "").trim().toLowerCase();
  const offered = offeredValues(note?.help, lower, sample);
  const range = offeredRange(note?.help, sample);
  const spec = { type: "text", values: [], min: null, max: null };
  if (offered.length && !offered.every((item) => SWITCH_WORDS.has(item))) Object.assign(spec, { type: "select", values: offered });
  else if (source?.type === "integer") Object.assign(spec, { type: "integer", min: source.min, max: source.max });
  else if (offered.length || (source?.type === "boolean" && (!source.readAsText || isOnOffValue(sample)))) spec.type = "boolean";
  else if (range) Object.assign(spec, { type: "integer", ...range });
  else if (/^\d+$/.test(sample)) spec.type = "integer";
  else if (isOnOffValue(sample)) spec.type = "boolean";
  const lead = note?.first ? note.help.split(/[.:]/)[0].replace(/[\s,(]*\b\d+\s*(?:-|–|to)\s*\d+\)?\s*$/, "").trim() : "";
  const comment = source?.comment ? `${source.comment.replace(/^./, (c) => c.toUpperCase()).replace(/[.]?$/, ".")} ` : "";
  const onlyInSource = !note && Boolean(source);
  const known = source?.values.length && spec.type === "text" ? `The source knows: ${source.values.join(", ")}. ` : "";
  return {
    key, ...spec, fallback: source?.fallback ?? null, section: note?.section ?? "", module: Boolean(source?.module), inSource: Boolean(source), onlyInSource,
    label: lead.length > 1 && lead.length <= LABEL_MAX && !/^optional$/i.test(lead) ? lead : humanize(key),
    group: onlyInSource ? "advanced" : groupForSection(note?.section),
    description: note?.help || (onlyInSource ? `${comment}${known}Found in the RRMODS source, not in the release RRMODS.txt, so it may be experimental.`
      : `${comment}${known}Studio has no description for this setting. It is kept as written.`),
  };
}

const HIDDEN = new Set([...SOURCE_ONLY_KEYS, ...SOURCE_ONLY_MODULES]);

/** Keys to show besides the schema's: in RRMODS.txt's lines or commented examples, or in the C source and not a listed bench switch. */
export function extraKeys({ notes = new Map(), source = new Map() } = {}) {
  const known = (key) => Object.hasOwn(SETTINGS_SCHEMA, key);
  return [...new Set([...[...notes.keys()].filter((key) => !known(key)), ...[...source.keys()].filter((key) => !known(key) && !HIDDEN.has(key))])];
}

/** Warnings for derived settings whose value is not one the comments or the source name: [{ key, message }]. */
export function derivedWarnings(state, specs) {
  const out = [];
  for (const [key, spec] of specs) {
    const value = String(state[key] ?? "").trim().toLowerCase();
    if (!Object.hasOwn(state, key) || !value) continue;
    const expected = spec.type === "boolean" && !isOnOffValue(value) ? "on or off"
      : spec.type === "select" && !spec.values.includes(value) ? spec.values.join(", ")
        : spec.type === "integer" && (!/^\d+$/.test(value) || (spec.min !== null && (Number(value) < spec.min || Number(value) > spec.max)))
          ? spec.min === null ? "a whole number" : `${spec.min} to ${spec.max}` : "";
    if (expected) out.push({ key, message: `RRMODS seems to expect ${expected}; this is "${value}". Studio keeps it as written.` });
  }
  return out;
}
