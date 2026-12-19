/* RRMODS Studio: the "Details" shown under a Configure row. No DOM, so Node
 * tests can run it. Almost everything is derived, so a new setting gets useful
 * details without hand edits:
 *  - README.md: the feature section that matches the setting, paragraphs that
 *    mention it, its row in the settings table, and the MODS menu items;
 *  - RRMODS.txt: the full comment block above the setting;
 *  - the schema in config.js: allowed values, player default, timing.
 * Optional hand-written extras live in config-groups.js (DETAIL_EXTRAS). */
import { SETTINGS_SCHEMA, FIRMWARE_DEFAULTS } from "./config.js";
import { headingIds, plainText } from "./markdown.js";
import { TIMING, HELP, DETAIL_EXTRAS } from "./config-groups.js";

export const MANUAL_ROUTE = "learn/manual/";
const clean = (text) => plainText(String(text)).replace(/\s+/g, " ").trim();

/**
 * Split README.md into headed sections. Heading ids follow markdown.js, so
 * links land on the in-site manual (#learn/manual/<id>). Settings table rows
 * whose first cell names keys in backticks become Map(key -> description).
 */
export function parseReadme(source) {
  const sections = [];
  const table = new Map();
  const idFor = headingIds();
  let section = { level: 0, id: "", text: "", raw: "", paragraphs: [] };
  let block = [];
  let fence = false;
  const flush = () => {
    const text = block.join("\n").trim();
    block = [];
    if (!text || text.startsWith("|") || /^-{3,}$/.test(text)) return;
    section.paragraphs.push(clean(text.replace(/^\s*(?:[-*+]|\d+[.)])\s+/gm, "")));
  };
  for (const line of String(source || "").split(/\r?\n/)) {
    if (/^\s*(```|~~~)/.test(line)) { fence = !fence; continue; }
    if (fence) continue;
    const heading = /^ {0,3}(#{1,6})\s+(.*?)\s*#*\s*$/.exec(line);
    if (heading) {
      flush();
      section = { level: heading[1].length, id: idFor(heading[2]), text: clean(heading[2]), raw: "", paragraphs: [] };
      sections.push(section);
      continue;
    }
    section.raw += `${line}\n`;
    if (/^\s*\|/.test(line)) {
      flush();
      const cells = line.split("|").slice(1, -1).map((cell) => cell.trim());
      const keys = [...(cells[0] || "").matchAll(/`([a-z0-9_]+)`/g)].map((match) => match[1]);
      for (const key of keys) if (cells[1] && !table.has(key)) table.set(key, clean(cells[1]));
      continue;
    }
    if (!line.trim()) flush();
    else block.push(line);
  }
  flush();
  const itemsLine = sections.map((item) => /Items:\s*([^.]+)\./.exec(item.raw)).find(Boolean);
  const menuItems = itemsLine ? itemsLine[1].replace(/\s+/g, " ").split(/,\s*/).map((item) => item.trim()).filter(Boolean) : [];
  const settings = sections.find((item) => item.level === 2 && /settings/i.test(item.text) && /RRMODS\.txt/i.test(item.text));
  return { sections, table, menuItems, settingsId: settings?.id || "" };
}

const STOP = new Set([
  "a", "an", "as", "at", "by", "in", "is", "it", "of", "on", "or", "to", "the", "and", "for", "with", "mods", "your",
  "this", "that", "from", "each", "all", "off", "button", "control", "controls",
]);
const words = (text) => new Set(clean(text).toLowerCase().replace(/-/g, "").replace(/[^a-z0-9+ ]/g, " ").split(/\s+/)
  .map((word) => (word.length > 4 ? word.replace(/s$/, "") : word)).filter((word) => word.length > 1 && !STOP.has(word)));

/**
 * The feature section that best matches a setting. Score: words the heading
 * shares with the setting's label, settings-table text and file comment, plus
 * bonuses when the section names the key or the label, or when the heading's
 * lead ("FX EQ" in "FX EQ: EQ the effects") is in the label. One shared word
 * alone must cover the whole heading. A hand-written section wins.
 */
export function matchSection(key, readme, note, derivedLabel = "") {
  const extra = DETAIL_EXTRAS[key]?.manual;
  const named = extra && readme.sections.find((section) => section.text === extra);
  if (named) return named;   // a renamed heading falls back to the match below
  const features = readme.sections.filter((section) => section.level === 3);
  const label = String(SETTINGS_SCHEMA[key]?.label || derivedLabel).toLowerCase();
  const lead = [label, String(note?.help || "").split(/[.:]/)[0].toLowerCase()].join(" ");
  const about = words([label, readme.table.get(key), lead].filter(Boolean).join(" "));
  let best = null;
  let bestScore = 0;
  for (const section of features) {
    const head = words(section.text);
    const shared = [...head].filter((word) => about.has(word)).length;
    const ratio = head.size ? shared / head.size : 0;
    let score = shared >= 2 || ratio === 1 ? shared + ratio : 0;
    if (new RegExp(`\`${key}\\b`).test(section.raw)) score += 1;
    if (label.length > 3 && section.raw.toLowerCase().includes(label)) score += 1;
    const head0 = section.text.split(":")[0].toLowerCase();
    if (section.text.includes(":") && lead.includes(head0)) score += 1;
    if (score > bestScore) { best = section; bestScore = score; }
  }
  return best;
}

/** "MODS menu > Waveform", "MODS menu > Mixer > Channel EQ": live controls named in the text. */
export function liveMenuPaths(text, menuItems) {
  const items = [...menuItems].sort((a, b) => b.length - a.length);
  const found = [];
  const source = String(text || "").replace(/`/g, "");
  for (const match of source.matchAll(/MODS menu\s*(?:>\s*|\()([^\n]*)/g)) {
    const rest = match[1];
    const item = items.find((name) => rest.startsWith(name) && !/^[A-Za-z0-9]/.test(rest.slice(name.length)));
    if (!item) continue;
    let path = `MODS menu > ${item}`;
    const sub = /^\s*>\s*([^:.,(*\n]+)/.exec(rest.slice(item.length));
    if (sub && sub[1].trim().split(/\s+/).length <= 4) path += ` > ${sub[1].trim()}`;
    if (!found.includes(path)) found.push(path);
  }
  return found.filter((path) => !found.some((other) => other.startsWith(`${path} > `)));
}

/** Bold phrases in a section that name hardware controls, e.g. "SHIFT + MEMORY". */
function controlPhrases(raw) {
  const found = [];
  for (const [, phrase] of String(raw || "").matchAll(/\*\*([^*\n]{3,48})\*\*/g)) {
    const text = clean(phrase);
    if (/\bMODS\b|\bdB\b/.test(text)) continue;
    if (!/^(Hold|Tap|Press|Turn|Push|Move)\b|\+|\b(knob|switch|button)\b/i.test(text)) continue;
    if (!found.includes(text)) found.push(text);
  }
  return found.slice(0, 4);
}

function allowedValues(spec, tableText) {
  if (!spec) return tableText || "";
  if (spec.type === "boolean") return "on or off";
  if (spec.type === "integer" && spec.min == null) return tableText || "a whole number";
  if (spec.type === "integer") return `a whole number from ${spec.min} to ${spec.max}`;
  if (spec.type === "select") {
    const name = (value) => String(spec.labels?.[value] || "").replace(/\s*\(.*\)\s*$/, "");
    return spec.values.map((value) => (value
      ? `${value}${name(value) && name(value).toLowerCase() !== value ? ` (${name(value)})` : ""}` : "blank")).join(", ");
  }
  if (spec.type === "bank") {
    return `stock${spec.primaryBank ? ", off" : ""}, or up to four "effect button" pairs, like "crush pitch, sweep noise"`;
  }
  return tableText || "any text";
}

const sentences = (text) => String(text || "").split(/(?<=[.!?])\s+|;\s*/).map((part) => part.trim()).filter(Boolean);

/**
 * Details for one setting, as a list of { label, text | lines | code | link }.
 * Only entries that exist are returned. `readme` is parseReadme() output
 * (or null before it loads), `note` is the fileNotes() entry for the key, and
 * `derived` the deriveSetting() spec of a key the schema does not have.
 */
export function settingDetails(key, { readme = null, note = null, value, derived = null } = {}) {
  const spec = SETTINGS_SCHEMA[key];
  const extras = DETAIL_EXTRAS[key] || {};
  const docs = readme || { sections: [], table: new Map(), menuItems: [], settingsId: "" };
  const section = matchSection(key, docs, note, derived?.label);
  const out = [];

  // What it does: the manual's section, then other paragraphs that name the key.
  const about = [...(extras.about ? [extras.about] : []), ...(section?.paragraphs.slice(0, 2) || [])];
  const mention = new RegExp(`\`${key}(?:\`| =)`);
  for (const other of docs.sections) {
    if (other === section || other.id === docs.settingsId) continue;
    const raw = other.raw.split(/\n\s*\n/).filter((part) => mention.test(part) && !part.trim().startsWith("|"));
    for (const part of raw) if (about.length < 4) about.push(clean(part));
  }
  if (!about.length && docs.table.has(key)) about.push(`${docs.table.get(key).replace(/^./, (c) => c.toUpperCase())}.`);
  if (about.length) out.push({ label: "What it does", lines: [...new Set(about)] });
  if (note?.help && !about.some((line) => line.includes(note.help))) out.push({ label: "Notes in RRMODS.txt", text: note.help });
  if (derived?.onlyInSource) out.push({ label: "Where this comes from", text: derived.description });

  const current = value ?? (spec ? FIRMWARE_DEFAULTS[key] : "");
  out.push({ label: "In RRMODS.txt", code: `${key} = ${current}`, text: `Allowed: ${allowedValues(spec ?? derived, docs.table.get(key)) || "see the manual"}.` });
  if (spec) {
    const fallback = FIRMWARE_DEFAULTS[key];
    out.push({ label: "If the line is missing", text: `The player uses ${fallback === "" ? "a blank value" : `"${fallback}"`}.` });
    if (TIMING[spec.reload]) out.push({ label: "When a change applies", text: TIMING[spec.reload] });
  } else {
    out.push({ label: "If the line is missing", text: derived?.fallback ? `The player uses "${derived.fallback}".` : "Studio does not know this setting's default yet." });
    if (derived) out.push({ label: "When a change applies", text: "Studio cannot tell for this setting. Switching the player off and on, then inserting the stick, always applies it." });
  }

  const live = [...new Set([...(extras.live || []), ...liveMenuPaths(
    [section?.raw, note?.help, spec?.description, HELP[key]].filter(Boolean).join("\n"), docs.menuItems,
  )])];
  if (live.length) out.push({ label: "Change it live", text: `${live.join(", ")}. Menu changes are not saved to the file.` });

  const controls = [...new Set([...(extras.controls || []), ...controlPhrases(section?.raw)])];
  if (controls.length) out.push({ label: "Controls", text: controls.join(" · ") });

  const rules = /\b(needs?|needed|requires?|cannot|conflicts?|must be)\b/i;
  const fromFile = [...String(note?.help || "").matchAll(/\(((?:needs?|needed|requires?)[^)]*)\)/gi)]
    .map((match) => `${match[1][0].toUpperCase()}${match[1].slice(1)}.`);
  const fromSchema = sentences(spec?.description).filter((part) => rules.test(part));
  const needs = [...(extras.needs || []), ...fromSchema, ...(fromSchema.length ? [] : fromFile)];
  if (needs.length) out.push({ label: "Needs and conflicts", lines: [...new Set(needs)] });

  const target = section || (docs.table.has(key) && docs.settingsId ? { id: docs.settingsId, text: "Settings" } : null);
  if (target) out.push({ label: "Manual", link: { href: `#${MANUAL_ROUTE}${target.id}`, route: `${MANUAL_ROUTE}${target.id}`, text: `Read more in the manual: ${target.text}` } });
  return out;
}
