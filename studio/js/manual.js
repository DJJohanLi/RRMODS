/*
 * RRMODS Studio: the RRMODS manual (Learn > Manual, #learn/manual/<heading-id>).
 * Fetches the repository's README.md at runtime, so it always matches the
 * release, and renders it with js/markdown.js. Setting names in it link to
 * Configure when the release RRMODS.txt has them. Owns scrolling to a manual
 * heading, including keeping it in place while README images load. Browser only.
 */
import { el, routeLink } from "./dom.js";
import { SETTING_ORDER } from "./config.js";
import { featureById } from "./features.js";
import { trackContents } from "./manual-contents.js";
import { renderMarkdown } from "./markdown.js";
import { bestHeading } from "./readme.js";
import { README_URL, loadReadme, releaseConfigText } from "./repo-files.js";

const REPO_WEB = "https://github.com/DJJohanLi/RRMODS/";
const ROUTE = "learn/manual/";

/** Section ids of the old hand-written guide, kept so #learn/reference/<id> links still land. */
export const REFERENCE_ALIASES = Object.freeze({
  "install-removal": "install-each-time-you-power-on",
  "first-use": "mods-menu",
  "beat-fx": "all-8-beat-fx",
  "color-fx": "color-fx-12-new-effects-in-4-banks",
  "slip-reverse-brake": "slip-mode-reverse-and-vinyl-brake",
  "waveform-playhead-jump": "3-band-waveforms",
  "stems-flac-keys": "stems",
  configuration: "settings-rrmodstxt",
});

/** The README heading id for a manual or reference route: a heading id, an alias, a feature id or the closest title. */
export function resolveHeading(id, headings) {
  if (!id) return null;
  const known = (candidate) => (headings.some((heading) => heading.id === candidate) ? candidate : null);
  return known(id) || known(REFERENCE_ALIASES[id]) || known(featureById(id)?.heading[0])
    || bestHeading(id.replace(/-/g, " "), headings.filter((heading) => heading.level > 1))?.id || null;
}

/** Turn `key` code spans that name a setting Configure offers into links to it. */
async function linkSettings(article) {
  const text = await releaseConfigText();
  const keys = new Set([...SETTING_ORDER, ...[...text.matchAll(/^#?\s*([a-z][a-z0-9_]*)\s*=/gm)].map((match) => match[1])]);
  for (const code of article.querySelectorAll("code")) {
    if (!keys.has(code.textContent) || code.closest("a")) continue;
    const route = `configure/${code.textContent}`;
    code.replaceWith(el("a", { href: `#${route}`, dataset: { route }, title: "Open in Configure" }, code.cloneNode(true)));
  }
}

function tocList(headings) {
  const list = el("ol");
  let sub;
  for (const heading of headings) {
    if (heading.level !== 2 && heading.level !== 3) continue;
    const item = el("li", {}, routeLink(heading.text, ROUTE + heading.id, null));
    if (heading.level === 3 && list.lastElementChild) {
      if (!sub) list.lastElementChild.append(sub = el("ol"));
      sub.append(item);
    } else {
      list.append(item);
      sub = null;
    }
  }
  return list;
}

/** Mount the manual. Returns { element, ready, show(headingId) }. */
export function mountManual(container) {
  const wide = () => matchMedia("(min-width: 901px)").matches;
  const here = el("span", { class: "manual-toc-current" });
  const contents = el("details", { class: "manual-toc-details", open: wide() }, [
    el("summary", {}, ["Contents", here]),
  ]);
  const nav = el("nav", { class: "manual-toc", "aria-label": "Manual contents" }, contents);
  const article = el("article", { class: "manual-body md", "aria-busy": "true" }, [
    el("p", { class: "loading-panel", text: "Loading the manual…" }),
  ]);
  const root = el("div", { class: "manual" }, [
    el("div", { class: "manual-bar" }, [
      routeLink("← Back to Learn", "learn"),
      el("span", { text: "From README.md in this repository" }),
    ]),
    el("div", { class: "manual-layout" }, [nav, article]),
  ]);
  container.append(root);

  let headings = null;
  let pending;
  const find = (id) => {
    const heading = headings && resolveHeading(id, headings);
    return heading ? [...article.querySelectorAll("[data-heading-id]")].find((node) => node.dataset.headingId === heading) : null;
  };
  // README images carry no sizes, so one loading above the target moves it. Until the reader
  // scrolls, put the target back at the top whenever an earlier image finishes loading.
  let revealed = null;
  const reveal = (node) => {
    revealed = node;
    node?.scrollIntoView({ block: "start" });
  };
  article.addEventListener("load", (event) => {
    if (revealed && event.target.compareDocumentPosition(revealed) & Node.DOCUMENT_POSITION_FOLLOWING) {
      revealed.scrollIntoView({ block: "start" });
    }
  }, true);
  for (const type of ["wheel", "touchstart", "keydown"]) addEventListener(type, () => { revealed = null; }, { passive: true });

  // A link into the manual always scrolls, even when the address bar (kept in step while
  // reading, below) already names that section, or app.js has just shown it.
  root.addEventListener("click", (event) => {
    const link = event.target.closest(`a[data-route^="${ROUTE}"]`);
    if (!link) return;
    if (!wide()) contents.open = false;
    reveal(find(link.dataset.route.slice(ROUTE.length)));
  });

  // While reading, the address bar names the section in view, without a history entry or a
  // route change. A pinned deep link keeps its own address until the reader scrolls.
  const followHash = (id) => {
    if (revealed || !/^#learn\/manual(\/|$)/.test(location.hash)) return;
    const hash = id ? `#${ROUTE}${id}` : "#learn/manual";
    if (location.hash !== hash) history.replaceState(history.state, "", hash);
  };
  let spy = null;

  const ready = loadReadme()
    .then((source) => {
      const rendered = renderMarkdown(source, { base: README_URL.href, repoWeb: REPO_WEB, anchorRoute: ROUTE, idPrefix: "manual-" });
      article.innerHTML = rendered.html;   // markdown.js escapes every piece of source text
      for (const image of article.querySelectorAll("img")) image.dataset.lightbox = image.src;
      contents.append(tocList(rendered.headings));
      headings = rendered.headings;
      if (pending) reveal(find(pending));
      spy = trackContents({ article, nav, label: here, onChange: followHash });
      return linkSettings(article);
    })
    .catch((error) => {
      article.replaceChildren(el("div", { class: "notice warning" }, [
        el("strong", { text: "The manual could not load." }),
        el("p", { text: `${error.message} Serve Studio from the repository root so README.md is reachable.` }),
        el("p", {}, el("a", { href: `${REPO_WEB}#readme`, target: "_blank", rel: "noopener noreferrer", text: "Read the manual on GitHub" })),
      ]));
    })
    .finally(() => article.setAttribute("aria-busy", "false"));

  return {
    element: root,
    ready,
    /**
     * The heading to scroll to, or null. Before the README loads, it scrolls once loading ends.
     * The caller scrolls; an image that loads above the heading afterwards puts it back on top.
     */
    show(id) {
      if (!headings) { pending = id; return null; }
      if (id && !wide()) contents.open = false;
      revealed = find(id);
      spy?.refresh();
      return revealed;
    },
  };
}
