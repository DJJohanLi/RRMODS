/*
 * RRMODS Studio: shared DOM helpers (el, routeLink, escapeHtml, download).
 * Every section builds its markup with these. No dependencies; escapeHtml is
 * pure, so Node-side modules such as markdown.js can import it too.
 */

/**
 * Create an element. props: class, text, dataset, on (event map); keys that
 * contain "-" (aria-*, data-*) or name an HTML attribute that has no matching
 * DOM property (role, for) become attributes; everything else is assigned as
 * a property. children may be a node, a string or an array of either.
 */
export function el(tag, props = {}, children = []) {
  const element = document.createElement(tag);
  for (const [key, value] of Object.entries(props)) {
    if (value == null) continue;
    if (key === "class") element.className = value;
    else if (key === "text") element.textContent = value;
    else if (key === "dataset") Object.assign(element.dataset, value);
    else if (key === "on") for (const [type, listener] of Object.entries(value)) element.addEventListener(type, listener);
    else if (key.includes("-") || key === "role" || key === "for") element.setAttribute(key, value);
    else element[key] = value;
  }
  for (const child of [children].flat()) {
    if (child != null && child !== false) element.append(child);
  }
  return element;
}

/** Build an element: attributes (class, text, on<event>, or plain) and children. */
export function h(tag, attributes = {}, ...children) {
  const node = document.createElement(tag);
  for (const [name, value] of Object.entries(attributes)) {
    if (value == null || value === false) continue;
    if (name === "class") node.className = value;
    else if (name === "text") node.textContent = value;
    else if (name.startsWith("on")) node.addEventListener(name.slice(2), value);
    else node.setAttribute(name, value === true ? "" : value);
  }
  node.append(...children.flat().filter((child) => child != null));
  return node;
}

/** Public route addresses use the action name. Older emulator links still resolve. */
export const routeHash = (route) => `#${route.replace(/^(?:simulate|emulator)(?=\/|$)/, "emulate")}`;

/** An in-app link: app.js turns a click on [data-route] into navigation without a reload. */
export function routeLink(text, route, className = "text-link") {
  return el("a", { class: className, href: routeHash(route), dataset: { route }, text });
}

/** Escape text for the rare places that build HTML strings. */
export function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
}

/** Save data as a local file. Nothing leaves the browser. */
export function download(name, data, type = "text/plain;charset=utf-8") {
  const url = URL.createObjectURL(data instanceof Blob ? data : new Blob([data], { type }));
  const anchor = el("a", { href: url, download: name, rel: "noopener", hidden: true });
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
