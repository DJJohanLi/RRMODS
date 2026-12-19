/* RRMODS Studio: open an image in the page instead of a raw image tab. Browser only. */
import { el } from "./dom.js";

let dialog;

/** Show one image in a modal viewer. Escape, the Close button or a click closes it. */
function openLightbox(src, alt = "") {
  if (!dialog) {
    const close = el("button", { type: "button", class: "button secondary lightbox-close", text: "Close" });
    dialog = el("dialog", { class: "lightbox", "aria-label": "Image viewer" }, [close, el("img", { class: "lightbox-image" })]);
    dialog.addEventListener("click", (event) => { if (event.target !== dialog.querySelector("img")) dialog.close(); });
    dialog.addEventListener("close", () => dialog.querySelector("img").removeAttribute("src"));
    document.body.append(dialog);
  }
  const image = dialog.querySelector("img");
  image.alt = alt;
  image.src = src;
  dialog.showModal();
  dialog.querySelector(".lightbox-close").focus();
}

/**
 * Any element with data-lightbox opens in the viewer. The value, the link's
 * href or the image's src names the image. Modified clicks keep the browser's
 * own behaviour, so "open in new tab" still works on links.
 */
export function installLightbox(root = document) {
  root.addEventListener("click", (event) => {
    const trigger = event.target.closest("[data-lightbox]");
    if (!trigger || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
    const src = trigger.dataset.lightbox || trigger.href || trigger.currentSrc || trigger.src;
    if (!src) return;
    event.preventDefault();
    openLightbox(src, trigger.dataset.lightboxAlt || trigger.alt || trigger.querySelector("img")?.alt || "");
  });
}
