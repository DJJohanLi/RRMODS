/* Manual renderer: js/markdown.js on small fixtures and on the real README.md. */
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { plainText, renderMarkdown, slugify } from "../js/markdown.js";

const html = (source, options) => renderMarkdown(source, options).html;
const README = new URL("../../README.md", import.meta.url);

test("headings get GitHub-style ids and are listed", () => {
  const { html: out, headings } = renderMarkdown("# Title\n\n## Settings: `RRMODS.txt`\n\n### What's inside\n\n## Settings: `RRMODS.txt`");
  assert.match(out, /<h2 id="settings-rrmodstxt" data-heading-id="settings-rrmodstxt">Settings: <code>RRMODS.txt<\/code><\/h2>/);
  assert.deepEqual(headings.map((h) => [h.level, h.id, h.text]), [
    [1, "title", "Title"], [2, "settings-rrmodstxt", "Settings: RRMODS.txt"], [3, "whats-inside", "What's inside"], [2, "settings-rrmodstxt-1", "Settings: RRMODS.txt"],
  ]);
  assert.equal(slugify("Install (each time you power on)"), "install-each-time-you-power-on");
  assert.equal(plainText("**Bold** [link](x) `code`"), "Bold link code");
});

test("escapes HTML in text, code, attributes and URLs", () => {
  const out = html('<script>alert(1)</script> & `<b>` [x](https://a.test/?q="1"&r=2) ![a"b](i.png)');
  assert.doesNotMatch(out, /<script|<b>/);
  assert.match(out, /&lt;script&gt;alert\(1\)&lt;\/script&gt; &amp; <code>&lt;b&gt;<\/code>/);
  assert.match(out, /href="https:\/\/a\.test\/\?q=&quot;1&quot;&amp;r=2"/);
  assert.match(out, /alt="a&quot;b"/);
  assert.equal(html("[x](javascript:alert(1))"), "<p>x</p>");
  assert.equal(html("```\n<i>&\n```"), "<pre><code>&lt;i&gt;&amp;</code></pre>");
});

test("inline formatting", () => {
  assert.equal(html("**bold** *em* _em_ ~~gone~~ `a*b*c` snake_case_name"),
    "<p><strong>bold</strong> <em>em</em> <em>em</em> <del>gone</del> <code>a*b*c</code> snake_case_name</p>");
  assert.equal(html("[**OverCue**](https://overcue.gg)"), '<p><a href="https://overcue.gg" target="_blank" rel="noopener noreferrer"><strong>OverCue</strong></a></p>');
  assert.equal(html("a\\*b\\* 2 * 3"), "<p>a*b* 2 * 3</p>");
  assert.equal(html("one  \ntwo"), "<p>one<br>\ntwo</p>");
});

test("links and images resolve against the README and anchors become routes", () => {
  const options = { base: "http://host/repo/README.md", repoWeb: "https://github.com/o/r/", anchorRoute: "learn/manual/", idPrefix: "manual-" };
  const out = html("![Poster](images/p.png)\n\nSee [Settings](#settings-rrmodstxt), [LICENSE](LICENSE), [issues](../../issues).\n\n## Hi", options);
  assert.match(out, /^<p class="md-figure"><img src="http:\/\/host\/repo\/images\/p\.png" alt="Poster" loading="lazy"><\/p>/);
  assert.match(out, /<a href="#learn\/manual\/settings-rrmodstxt" data-route="learn\/manual\/settings-rrmodstxt">Settings<\/a>/);
  assert.match(out, /<a href="http:\/\/host\/repo\/LICENSE">LICENSE<\/a>/);
  assert.match(out, /<a href="https:\/\/github\.com\/o\/r\/issues" target="_blank"/);
  assert.match(out, /<h2 id="manual-hi" data-heading-id="hi">Hi <a class="md-anchor" href="#learn\/manual\/hi"/);
});

test("lists nest, continue across lines and keep their numbering", () => {
  const out = html("1. One\n   more\n2. Two\n\n- **Known:**\n  - a\n    wrapped\n  - b\n- after\n\n3. three");
  assert.equal(out, [
    "<ol>\n<li>One\nmore</li>\n<li>Two</li>\n</ol>",
    "<ul>\n<li><strong>Known:</strong><ul>\n<li>a\nwrapped</li>\n<li>b</li>\n</ul></li>\n<li>after</li>\n</ul>",
    '<ol start="3">\n<li>three</li>\n</ol>',
  ].join("\n"));
});

test("tables, blockquotes and rules", () => {
  const out = html("| A | B |\n|---|:-:|\n| `x` | **y** |\n| only | |\n\n> quote\n> more\n\n---");
  assert.equal(out, [
    '<div class="md-table"><table><thead><tr><th>A</th><th style="text-align:center">B</th></tr></thead>'
      + '<tbody><tr><td><code>x</code></td><td style="text-align:center"><strong>y</strong></td></tr>'
      + '<tr><td>only</td><td style="text-align:center"></td></tr></tbody></table></div>',
    "<blockquote>\n<p>quote\nmore</p>\n</blockquote>",
    "<hr>",
  ].join("\n"));
});

test("renders the real README.md", () => {
  const source = fs.readFileSync(README, "utf8");
  const { html: out, headings } = renderMarkdown(source, { base: README.href, anchorRoute: "learn/manual/" });
  const h2 = (source.match(/^## /gm) || []).length;
  assert.ok(h2 >= 5, "README has its main sections");
  assert.equal(headings.filter((h) => h.level === 2).length, h2);
  assert.equal((out.match(/<h2 /g) || []).length, h2);
  assert.equal(headings.filter((h) => h.level === 1).length, 1);
  const tables = (source.match(/^\|[\s:|-]+\|\s*$/gm) || []).length;
  assert.equal((out.match(/<table>/g) || []).length, tables);
  // Every in-page anchor in the README points at a heading that exists.
  const ids = new Set(headings.map((h) => h.id));
  for (const [, id] of out.matchAll(/href="#learn\/manual\/([^"]+)"/g)) assert.ok(ids.has(id), `anchor #${id} has a heading`);
  // No Markdown syntax leaks into the text.
  const text = out.replace(/<code>[^<]*<\/code>/g, "").replace(/<[^>]+>/g, "");
  assert.doesNotMatch(text, /\*\*|\]\(|^#+ |^\|/m);
});


test("relative GitHub links cannot become executable URL schemes", () => {
  const options = { base: "https://example.test/README.md", repoWeb: "https://github.com/o/r/" };
  assert.equal(renderMarkdown("[x](../../javascript:alert(1))", options).html, "<p>x</p>");
  assert.doesNotMatch(renderMarkdown("[x](java\tscript:alert(1))", options).html, /href=/);
});
