/*
 * RRMODS Studio: a small Markdown renderer for the RRMODS manual (README.md).
 * No DOM and no dependencies, so Node tests can run it. Every piece of source
 * text is escaped; only the tags written here reach the output.
 *
 * Covers what the README uses: ATX headings, paragraphs, nested lists, tables,
 * fenced and inline code, links, images, bold, italic, strikethrough,
 * blockquotes, horizontal rules and hard line breaks.
 */
import { escapeHtml as esc } from "./dom.js";

const HEADING = /^ {0,3}(#{1,6})\s+(.*?)\s*#*\s*$/;
const FENCE = /^ {0,3}(`{3,}|~{3,})\s*([\w+-]*)/;
const RULE = /^ {0,3}([-*_])(\s*\1){2,}\s*$/;
const QUOTE = /^ {0,3}>\s?/;
const ITEM = /^(\s*)([-*+]|\d{1,9}[.)])\s+(.*)$/;
const TABLE_RULE = /^\s*\|?\s*:?-+:?\s*(\|\s*:?-+:?\s*)*\|?\s*$/;
const indentOf = (line) => line.match(/^\s*/)[0].replace(/\t/g, "    ").length;
const blank = (line) => !line.trim();

/** GitHub-style heading slug: "Settings: `RRMODS.txt`" -> "settings-rrmodstxt". */
export function slugify(text) {
  return plainText(text).toLowerCase().trim().replace(/[^\p{L}\p{N}\s_-]/gu, "").replace(/\s/g, "-");
}

/**
 * A function that gives each heading its GitHub id, numbering repeats
 * ("setup", "setup-1"). One per document, so ids match GitHub's anchors.
 */
export function headingIds() {
  const used = new Map();
  return (text) => {
    const id = slugify(text) || "section";
    const seen = used.get(id) || 0;
    used.set(id, seen + 1);
    return seen ? `${id}-${seen}` : id;
  };
}

/** Markdown inline source to plain text (for slugs, TOC labels and alt text). */
export function plainText(text) {
  return String(text)
    .replace(/!?\[([^\]]*)\]\([^)]*\)/g, "$1")
    .replace(/[`*~]|(^|\W)_+|_+(?=\W|$)/g, "$1")
    .replace(/\\(.)/g, "$1");
}

/**
 * Render Markdown to an HTML string.
 * options.base: URL that relative links and images resolve against.
 * options.repoWeb: URL that "../../" links (GitHub web routes like ../../issues) resolve against.
 * options.anchorRoute: route prefix for in-page anchors, e.g. "learn/manual/".
 * options.idPrefix: prefix for heading element ids.
 * Returns { html, headings: [{ level, id, text, html, line }] } (line: source line index).
 */
export function renderMarkdown(source, options = {}) {
  const headings = [];
  const idFor = headingIds();
  const lines = String(source).replace(/\r\n?/g, "\n").split("\n");

  function url(href) {
    href = href.trim().replace(/^<|>$/g, "");
    if (!href || /[\x00-\x1f\x7f\\]/.test(href)) return null;
    if (href.startsWith("#")) {
      const route = options.anchorRoute ? `${options.anchorRoute}${href.slice(1)}` : null;
      return { href: route ? `#${route}` : href, route };
    }
    if (/^(https?:|mailto:)/i.test(href)) return { href, external: true };
    if (/^[a-z][\w+.-]*:/i.test(href) || href.startsWith("//")) return null;   // javascript:, data: and friends
    const repoLink = options.repoWeb && href.startsWith("../../");
    const base = repoLink ? options.repoWeb : options.base;
    if (!base) return { href };
    try {
      const resolved = new URL(repoLink ? href.slice(6) : href, base);
      return ["http:", "https:"].includes(resolved.protocol) ? { href: resolved.href, external: Boolean(repoLink) } : null;
    } catch { return null; }
  }

  function link(target, label) {
    const resolved = url(target);
    if (!resolved) return label;
    const route = resolved.route ? ` data-route="${esc(resolved.route)}"` : "";
    const ext = resolved.external ? ' target="_blank" rel="noopener noreferrer"' : "";
    return `<a href="${esc(resolved.href)}"${route}${ext}>${label}</a>`;
  }

  // Find the "]" (or ")") that closes the bracket at text[start], honouring nesting and escapes.
  function closing(text, start, open, close) {
    for (let i = start + 1, depth = 0; i < text.length; i += 1) {
      if (text[i] === "\\") i += 1;
      else if (text[i] === open) depth += 1;
      else if (text[i] === close && depth-- === 0) return i;
    }
    return -1;
  }

  function inline(text) {
    let out = "";
    for (let i = 0; i < text.length;) {
      const c = text[i];
      const rest = text.slice(i);
      if (c === "\\" && text[i + 1] === "\n") { out += "<br>\n"; i += 2; continue; }
      if (c === "\\" && /[!-/:-@[-`{-~]/.test(text[i + 1] || "")) { out += esc(text[i + 1]); i += 2; continue; }
      if (c === " " && /^ {2,}\n/.test(rest)) { out += "<br>\n"; i += rest.indexOf("\n") + 1; continue; }
      if (c === "`") {
        const run = rest.match(/^`+/)[0];
        const end = text.indexOf(run, i + run.length);
        if (end > 0 && text[end + run.length] !== "`") {
          let code = text.slice(i + run.length, end).replace(/\n/g, " ");
          if (/^ .* $/.test(code) && code.trim()) code = code.slice(1, -1);
          out += `<code>${esc(code)}</code>`;
          i = end + run.length;
          continue;
        }
        out += esc(run); i += run.length; continue;
      }
      if ((c === "[" || (c === "!" && text[i + 1] === "[")) && text.includes("](", i)) {
        const open = c === "!" ? i + 1 : i;
        const labelEnd = closing(text, open, "[", "]");
        const targetEnd = labelEnd > 0 && text[labelEnd + 1] === "(" ? closing(text, labelEnd + 1, "(", ")") : -1;
        if (targetEnd > 0) {
          const label = text.slice(open + 1, labelEnd);
          const [, href, title] = text.slice(labelEnd + 2, targetEnd).match(/^\s*(\S*)(?:\s+["'(](.*)["')])?\s*$/) || [, ""];
          const titleAttr = title ? ` title="${esc(title)}"` : "";
          if (c === "!") {
            const resolved = url(href);
            out += resolved ? `<img src="${esc(resolved.href)}" alt="${esc(plainText(label))}"${titleAttr} loading="lazy">` : esc(plainText(label));
          } else out += link(href, inline(label));
          i = targetEnd + 1;
          continue;
        }
      }
      const auto = c === "<" && rest.match(/^<((?:https?:\/\/|mailto:)[^\s<>]+)>/);
      if (auto) { out += link(auto[1], esc(auto[1])); i += auto[0].length; continue; }
      const delim = rest.match(/^(\*\*|__|~~|\*|_)/);
      if (delim && /\S/.test(text[i + delim[0].length] || "") && !(c === "_" && /\w/.test(text[i - 1] || ""))) {
        const mark = delim[0];
        let end = i + mark.length;
        while ((end = text.indexOf(mark, end + 1)) > 0) {
          const ok = /\S/.test(text[end - 1]) && !(mark === "*" && text[end + 1] === "*") && !(c === "_" && /\w/.test(text[end + mark.length] || ""));
          if (ok) break;
        }
        if (end > 0) {
          const tag = mark === "~~" ? "del" : mark.length === 2 ? "strong" : "em";
          out += `<${tag}>${inline(text.slice(i + mark.length, end))}</${tag}>`;
          i = end + mark.length;
          continue;
        }
      }
      out += esc(c);
      i += 1;
    }
    return out;
  }

  const cells = (row) => row.trim().replace(/^\|/, "").replace(/(^|[^\\])\|$/, "$1").split(/(?<!\\)\|/).map((cell) => cell.trim());
  const startsBlock = (line) => HEADING.test(line) || FENCE.test(line) || RULE.test(line) || QUOTE.test(line) || /^ {0,3}([-*+]|\d{1,9}[.)])\s+\S/.test(line);

  function table(start) {
    const align = cells(lines[start + 1]).map((cell) => (cell.endsWith(":") ? (cell.startsWith(":") ? "center" : "right") : cell.startsWith(":") ? "left" : ""));
    const row = (line, tag) => `<tr>${align.map((a, n) => `<${tag}${a ? ` style="text-align:${a}"` : ""}>${inline(cells(line)[n] ?? "")}</${tag}>`).join("")}</tr>`;
    let i = start + 2;
    const body = [];
    while (i < lines.length && !blank(lines[i]) && lines[i].includes("|")) body.push(row(lines[i++], "td"));
    return [`<div class="md-table"><table><thead>${row(lines[start], "th")}</thead><tbody>${body.join("")}</tbody></table></div>`, i];
  }

  function list(start, indent) {
    const ordered = /\d/.test(lines[start].match(ITEM)[2]);
    const first = ordered ? parseInt(lines[start].match(ITEM)[2], 10) : 1;
    const items = [];
    let i = start;
    while (i < lines.length) {
      const line = lines[i];
      if (blank(line)) {
        let next = i + 1;
        while (next < lines.length && blank(lines[next])) next += 1;
        if (next >= lines.length || indentOf(lines[next]) < indent || (indentOf(lines[next]) === indent && !ITEM.test(lines[next]))) break;
        if (items.length && !ITEM.test(lines[next])) items.at(-1).paras.push([]);
        i = next;
        continue;
      }
      const m = line.match(ITEM);
      const depth = indentOf(line);
      if (m && depth < indent + 2 && depth >= indent) {
        if (/\d/.test(m[2]) !== ordered) break;
        items.push({ paras: [[m[3]]], nested: [] });
        i += 1;
      } else if (m && depth >= indent + 2 && items.length) {
        const [html, next] = list(i, depth);
        items.at(-1).nested.push(html);
        i = next;
      } else if (items.length && (depth > indent || !startsBlock(line))) {
        items.at(-1).paras.at(-1).push(line.trim());
        i += 1;
      } else break;
    }
    const body = items.map(({ paras, nested }) => {
      const text = paras.filter((p) => p.length).map((p) => inline(p.join("\n")));
      return `<li>${text.length > 1 ? text.map((p) => `<p>${p}</p>`).join("") : text.join("")}${nested.join("")}</li>`;
    }).join("\n");
    const tag = ordered ? "ol" : "ul";
    return [`<${tag}${ordered && first !== 1 ? ` start="${first}"` : ""}>\n${body}\n</${tag}>`, i];
  }

  function blocks(from, to) {
    const out = [];
    for (let i = from; i < to;) {
      const line = lines[i];
      let m;
      if (blank(line)) { i += 1; continue; }
      if ((m = line.match(FENCE))) {
        let end = i + 1;
        while (end < to && !lines[end].trim().startsWith(m[1])) end += 1;
        const lang = m[2] ? ` class="language-${esc(m[2])}"` : "";
        out.push(`<pre><code${lang}>${esc(lines.slice(i + 1, end).join("\n"))}</code></pre>`);
        i = end + 1;
      } else if ((m = line.match(HEADING))) {
        const level = m[1].length;
        const id = idFor(m[2]);
        const html = inline(m[2]);
        headings.push({ level, id, text: plainText(m[2]).trim(), html, line: i });
        const anchor = options.anchorRoute
          ? ` <a class="md-anchor" href="#${esc(options.anchorRoute + id)}" data-route="${esc(options.anchorRoute + id)}" aria-label="Link to this section">#</a>` : "";
        out.push(`<h${level} id="${esc((options.idPrefix || "") + id)}" data-heading-id="${esc(id)}">${html}${anchor}</h${level}>`);
        i += 1;
      } else if (RULE.test(line)) {
        out.push("<hr>");
        i += 1;
      } else if (QUOTE.test(line)) {
        const quoted = [];
        while (i < to && !blank(lines[i])) quoted.push(lines[i++].replace(QUOTE, ""));
        out.push(`<blockquote>\n${renderMarkdown(quoted.join("\n"), options).html}\n</blockquote>`);
      } else if (ITEM.test(line)) {
        const [html, next] = list(i, indentOf(line));
        out.push(html);
        i = next;
      } else if (line.includes("|") && i + 1 < to && TABLE_RULE.test(lines[i + 1]) && lines[i + 1].includes("-")) {
        const [html, next] = table(i);
        out.push(html);
        i = next;
      } else {
        const para = [];
        while (i < to && !blank(lines[i]) && (para.length === 0 || !startsBlock(lines[i]))) para.push(lines[i++]);
        const html = inline(para.join("\n").trim());
        out.push(/^<img [^>]*>$/.test(html) ? `<p class="md-figure">${html}</p>` : `<p>${html}</p>`);
      }
    }
    return out.join("\n");
  }

  return { html: blocks(0, lines.length), headings };
}
