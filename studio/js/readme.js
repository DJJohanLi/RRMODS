/*
 * RRMODS Studio: Learn's feature index, derived from the repository's README.md.
 * Pure functions, no DOM, so Node tests run them; repo-files.js fetches the text.
 * Nothing here names a README section, so new features appear without a Studio edit.
 */
import { plainText, renderMarkdown } from "./markdown.js";

const STOP = new Set(["a", "an", "and", "the", "in", "on", "or", "of", "to", "for", "like", "with", "it"]);
const words = (text) => new Set(plainText(text).toLowerCase().split(/[^\p{L}\p{N}]+/u).filter((word) => word && !STOP.has(word)));
const squash = (text) => plainText(text).replace(/\s+/g, " ").trim();

/** Each heading with its own text (body) and its text including subsections (full). */
export function readmeSections(source) {
  const lines = String(source).replace(/\r\n?/g, "\n").split("\n");
  const { headings } = renderMarkdown(source);
  let h2 = null;
  return headings.map((heading, index) => {
    const later = headings.slice(index + 1);
    const next = later[0]?.line ?? lines.length;
    const end = later.find((other) => other.level <= heading.level)?.line ?? lines.length;
    if (heading.level <= 2) h2 = heading.level === 2 ? heading : null;
    return {
      ...heading,
      parent: heading.level > 2 ? h2?.id ?? null : null,
      body: lines.slice(heading.line + 1, next).join("\n"),
      full: lines.slice(heading.line + 1, end).join("\n"),
    };
  });
}

/** The first one or two sentences of a section's first paragraph, as plain text. */
export function summarize(markdown, limit = 90) {
  const chunks = markdown.split(/\n\s*\n/).map((chunk) => chunk.trim());
  const paragraph = chunks.find((chunk) => chunk && !/^([#|>!]|[-*+] |\d+[.)] |```|---|\*\*\*)/.test(chunk))
    ?? chunks.find((chunk) => /^[-*+] /.test(chunk))?.split(/\n(?=\s*[-*+] )/)[0].slice(2);   // else the first list item
  if (!paragraph) return "";
  let summary = "";
  for (const sentence of squash(paragraph).split(/(?<=[.!?])\s+(?=[A-Z0-9])/)) {
    summary += (summary ? " " : "") + sentence;
    if (summary.length >= limit) break;
  }
  return summary.replace(/:$/, ".");
}

/** Rows of the README's first table: the feature list. { name, how } as plain text. */
export function usageRows(source) {
  const lines = String(source).split(/\r?\n/);
  const start = lines.findIndex((line, i) => line.trim().startsWith("|") && /^\s*\|?[\s:|-]+\|?\s*$/.test(lines[i + 1] || "") && lines[i + 1].includes("-"));
  if (start < 0) return [];
  const rows = [];
  for (let i = start + 2; i < lines.length && lines[i].trim().startsWith("|"); i += 1) {
    const [first = "", how = ""] = lines[i].trim().replace(/^\||\|$/g, "").split(/(?<!\\)\|/).map((cell) => cell.trim());
    rows.push({ name: squash(first.match(/\*\*(.+?)\*\*/)?.[1] ?? first), how: squash(how) });
  }
  return rows;
}

/** The heading whose words best cover `text`, or null. Shared words / the smaller word count, at least 0.5. */
export function bestHeading(text, headings) {
  const target = words(text);
  let best = null;
  let score = 0.5;
  for (const heading of headings) {
    const other = words(heading.text);
    const shared = [...target].filter((word) => other.has(word)).length;
    const value = shared / Math.max(1, Math.min(target.size, other.size));
    if (shared && (value > score || (value === score && !best))) [best, score] = [heading, value];
  }
  return best;
}

/** A section with no prose but a table: its first column, such as "All 8 Beat FX, Free Beat FX time, ...". */
function tableSummary(markdown, limit = 4) {
  const names = usageRows(markdown).map((row) => row.name).filter(Boolean);
  return names.length ? `${names.slice(0, limit).join(", ")}${names.length > limit ? ` and ${names.length - limit} more` : ""}.` : "";
}

/**
 * Learn's directory, derived from the README:
 * every h3 is a feature card, grouped under its h2; h2 sections without h3s
 * are listed after them. Cards carry a short summary, the "how you use it"
 * text from the feature table, and the section's full text for search. A table
 * row that no section covers stays with the section that holds the table.
 */
export function learnIndex(source) {
  const sections = readmeSections(source);
  const features = sections.filter((section) => section.level === 3);
  const card = (section) => ({
    id: section.id, title: section.text, level: section.level, summary: summarize(section.body) || tableSummary(section.body), how: [],
    search: squash(`${section.text} ${section.full}`).toLowerCase(),
  });
  const cards = new Map(sections.filter((section) => section.level === 2 || section.level === 3).map((section) => [section.id, card(section)]));
  const rows = usageRows(source);
  const home = sections.find((section) => cards.has(section.id) && usageRows(section.body).length);
  for (const row of rows) {
    const match = bestHeading(row.name, features) ?? home;
    if (match) cards.get(match.id).how.push(row);
  }
  const groups = sections.filter((section) => section.level === 2 && features.some((feature) => feature.parent === section.id))
    .map((section) => ({ id: section.id, title: section.text, cards: features.filter((feature) => feature.parent === section.id).map((feature) => cards.get(feature.id)) }));
  const others = sections.filter((section) => section.level === 2 && !groups.some((group) => group.id === section.id));
  if (others.length) groups.push({ id: null, title: "More in the manual", cards: others.map((section) => cards.get(section.id)) });
  return groups;
}
