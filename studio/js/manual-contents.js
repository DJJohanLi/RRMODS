/*
 * RRMODS Studio: "you are here" for the manual's Contents. Marks the entry for
 * the section in view with aria-current="location" (and its ## parent with
 * .is-current-parent), keeps that entry visible inside the sticky Contents,
 * and names the section on the collapsed Contents box on a phone.
 * The section in view is the last heading above a line 30% down the window;
 * at the end of the page, where a short last section cannot reach that line,
 * it is the last heading on screen. Browser only.
 */

const LINE = 0.3;

/** Scroll the Contents list itself (never the page) so link is inside it. */
function keepVisible(nav, link) {
  if (nav.scrollHeight <= nav.clientHeight) return;
  const box = nav.getBoundingClientRect();
  const item = link.getBoundingClientRect();
  if (item.top < box.top + 8) nav.scrollTop -= box.top + 8 - item.top;
  else if (item.bottom > box.bottom - 8) nav.scrollTop += item.bottom - box.bottom + 8;
}

/**
 * Follow the reader through article. nav holds the Contents links
 * (data-route ".../<heading id>"); label is the span after "Contents".
 * onChange(headingId | null) runs when the section in view changes.
 * Returns { refresh() } for when the manual becomes visible again.
 */
export function trackContents({ article, nav, label, onChange }) {
  const links = new Map([...nav.querySelectorAll("a[data-route]")].map((link) => [link.dataset.route.split("/").pop(), link]));
  const headings = [...article.querySelectorAll("[data-heading-id]")].filter((node) => links.has(node.dataset.headingId));
  let current;
  let frame = 0;

  function inView() {
    const line = innerHeight * LINE;
    const atEnd = innerHeight + scrollY >= document.documentElement.scrollHeight - 2;
    let found = null;
    for (const heading of headings) {
      const top = heading.getBoundingClientRect().top;
      if (top <= line || (atEnd && top < innerHeight)) found = heading;
      else break;
    }
    return found;
  }

  function update() {
    frame = 0;
    if (!article.offsetParent) return;   // the manual is hidden behind Learn's index or another route
    const heading = inView();
    if (heading === current) return;
    current = heading;
    for (const link of nav.querySelectorAll('[aria-current="location"], .is-current-parent')) {
      link.removeAttribute("aria-current");
      link.classList.remove("is-current-parent");
    }
    const link = heading && links.get(heading.dataset.headingId);
    if (link) {
      link.setAttribute("aria-current", "location");
      link.parentElement.parentElement.closest("li")?.querySelector(":scope > a")?.classList.add("is-current-parent");
      keepVisible(nav, link);
    }
    label.textContent = link ? ` · ${link.textContent}` : "";
    onChange?.(heading ? heading.dataset.headingId : null);
  }
  const schedule = () => { frame ||= requestAnimationFrame(update); };

  // A heading crossing the line (the bottom of this band) is when the section changes.
  const observer = new IntersectionObserver(schedule, { rootMargin: `0px 0px -${100 - LINE * 100}% 0px` });
  for (const heading of headings) observer.observe(heading);
  // The end of the page changes the answer without a heading crossing the line.
  addEventListener("scroll", () => {
    if (innerHeight + scrollY >= document.documentElement.scrollHeight - innerHeight * LINE) schedule();
  }, { passive: true });
  addEventListener("resize", schedule, { passive: true });
  schedule();
  return { refresh: schedule };
}
