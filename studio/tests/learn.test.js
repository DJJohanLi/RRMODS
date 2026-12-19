/* Learn is derived from README.md. A README feature with no hand-written extra, or a
 * reworded heading, is fine and must not fail. One test does fail when a heading that a
 * lesson belongs to is gone for good: then js/features.js has to name another. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { FEATURES, extrasFor, otherFeatures, placeFeatures } from "../js/features.js";
import { REFERENCE_ALIASES, resolveHeading } from "../js/manual.js";
import { learnIndex, readmeSections, summarize, usageRows } from "../js/readme.js";

const source = fs.readFileSync(new URL("../../README.md", import.meta.url), "utf8");
const sections = readmeSections(source);
const index = learnIndex(source);
const cards = index.flatMap((group) => group.cards);
const places = (list) => placeFeatures(list.map((card) => ({ id: card.id, text: card.title })));

test("every README h2 and h3 appears in Learn", () => {
  const shown = new Set([...index.map((group) => group.id), ...cards.map((card) => card.id)]);
  for (const section of sections.filter((item) => item.level === 2 || item.level === 3)) {
    assert.ok(shown.has(section.id), `"${section.text}" appears in Learn`);
  }
  for (const card of cards.filter((item) => item.level === 3)) assert.ok(card.summary, `"${card.title}" has a summary`);
  const inside = cards.find((card) => card.id === "whats-inside");
  if (inside) assert.match(inside.summary, /^All 8 Beat FX, .+ and \d+ more\.$/, "a section that is only a table is summed up from it");
});

test("every row of the README feature table lands on a card", () => {
  const rows = usageRows(source);
  assert.ok(rows.length >= 10);
  const placed = new Set(cards.flatMap((card) => card.how.map((row) => row.name)));
  for (const row of rows) assert.ok(placed.has(row.name), `"${row.name}" is shown in Learn`);
  const next = "## Inside\n\n| Feature | How |\n|---|---|\n| **Zebra mode** | Press Z |\n\n## Detail\n\n### Other\n\nText.";
  assert.deepEqual(learnIndex(next).flatMap((group) => group.cards).find((card) => card.id === "inside").how, [{ name: "Zebra mode", how: "Press Z" }]);
});

test("hand-written lessons and tools point at README headings that exist", () => {
  for (const [id, headings] of places(cards)) {
    assert.ok(headings.length, `README.md has no heading left for "${id}". Change its heading list in js/features.js, or remove it.`);
  }
  const renamed = cards.map((card) => (card.id === "mods-browser-experimental" ? { ...card, id: "mods-browser", title: "MODS browser" } : card));
  assert.ok(extrasFor("mods-browser", places(renamed)).some((feature) => feature.id === "browser"), "a reworded heading keeps its lesson");
});

test("old #learn/reference/<section> links still land on a heading", () => {
  const headings = sections;
  for (const [alias, target] of Object.entries(REFERENCE_ALIASES)) {
    const found = resolveHeading(alias, headings);
    assert.ok(found, `${alias} → ${target}`);
    if (headings.some((heading) => heading.id === target)) assert.equal(found, target);
  }
  assert.equal(resolveHeading("troubleshooting", headings), "troubleshooting");
  assert.equal(resolveHeading("keys", headings), FEATURES.find((feature) => feature.id === "keys").heading[0], "a feature id resolves through its extra");
  assert.equal(resolveHeading("", headings), null);
});

test("a new README feature shows up with no Studio edit", () => {
  const next = `${source.replace("| **FLAC playback** |", "| **Loop roll** | Hold a pad |\n| **FLAC playback** |")}`
    .replace("### FLAC", "### Loop roll\n\nRoll a loop from any pad. It ends when you let go.\n\n### FLAC");
  const nextCards = learnIndex(next).flatMap((group) => group.cards);
  const card = nextCards.find((item) => item.id === "loop-roll");
  assert.equal(card.summary, "Roll a loop from any pad. It ends when you let go.");
  assert.deepEqual(card.how, [{ name: "Loop roll", how: "Hold a pad" }]);
  assert.deepEqual(extrasFor("loop-roll", places(nextCards)), []);
  assert.ok(otherFeatures(next).some((item) => item.id === "loop-roll"), "Discover lists it too");
});

test("E12: Discover lists every manual feature its showcase leaves out", () => {
  const others = otherFeatures(source).map((card) => card.title);
  for (const title of ["FX EQ", "Backspin"]) assert.ok(others.some((other) => other.startsWith(title)), title);
  assert.ok(!others.some((other) => /^All 8 Beat FX|^Stems$/.test(other)), "and repeats none of it");
});

test("summaries take the first sentences of the first paragraph", () => {
  assert.equal(summarize("| a | b |\n|---|---|\n\nOne. Two three four.\n\nLater."), "One. Two three four.");
  assert.equal(summarize("- **First** item\n  more\n- second"), "First item more");
  assert.equal(summarize("Read `log.txt`:"), "Read log.txt.");
  assert.equal(summarize(""), "");
});
