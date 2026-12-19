/*
 * RRMODS Studio: Configure's Review panel (changes, raw text, what the loader
 * copies) and its small confirm dialog. Browser only.
 */
import { LOADER_MAX_LINES, diffConfig, getLoaderReport, serializeConfig } from "./config.js";
import { el } from "./dom.js";

/** The "Review changes and raw text" disclosure. Sets the panel fields it renders into. */
export function buildReview(panel) {
  panel.changes = el("ul", { class: "rrm-cp-changes" });
  panel.raw = el("textarea", { readOnly: true, rows: 12, spellcheck: false, "aria-label": "Raw RRMODS.txt preview" });
  panel.loaderSummary = el("p", { class: "rrm-cp-note" });
  panel.loaderWarnings = el("div", { class: "rrm-cp-messages" });
  const showKeys = el("input", {
    type: "checkbox", on: { change: () => panel.root.classList.toggle("show-config-keys", showKeys.checked) },
  });
  panel.loaderButton = el("button", {
    type: "button", class: "button secondary", text: "Export loader copy",
    on: { click: () => panel.exportFile({ loaderCopy: true }) },
  });
  // Hands these settings to Install; app.js supplies onInstall. Install re-reads them when it verifies and plans.
  panel.installButton = el("button", {
    type: "button", class: "button primary", text: "Install with these settings →", hidden: typeof panel.onInstall !== "function",
    on: { click: () => panel.onInstall?.() },
  });
  panel.reviewSummary = el("summary", { text: "Review changes and raw text" });
  panel.review = el("details", { class: "rrm-cp-panel", open: true }, [
    panel.reviewSummary,
    panel.changes,
    el("label", { class: "rrm-cp-check" }, [showKeys, " Show the name each setting has in RRMODS.txt"]),
    panel.raw,
    el("h3", { text: "What the player reads" }),
    panel.loaderSummary, panel.loaderWarnings,
    el("div", { class: "rrm-cp-row" }, [panel.loaderButton, panel.installButton]),
  ]);
  panel.review.addEventListener("toggle", () => renderReview(panel));
  return panel.review;
}

/** Fill the Review panel while it is open. */
export function renderReview(panel) {
  if (!panel.review.open || !panel.state) return;
  const changes = diffConfig(panel.baseline.state, panel.state);
  const describe = (value, written) => `${value || "blank"}${written ? "" : " (player default)"}`;
  panel.changes.replaceChildren(...(changes.length
    ? changes.map((change) => el("li", {
      text: `${change.label} · ${describe(change.before, change.wasWritten)} → ${change.isWritten ? describe(change.after, true) : "removed"}`,
    }))
    : [el("li", { text: `No changes from ${panel.baseline.name}.` })]));
  panel.raw.value = serializeConfig(panel.state);
  const report = getLoaderReport(panel.raw.value);
  panel.loaderSummary.textContent = `The loader copies ${report.lineCount} of ${LOADER_MAX_LINES} allowed setting lines `
    + "to the player, without comments. The loader copy is that exact text.";
  panel.loaderWarnings.replaceChildren(...report.warnings.map((warning) => el("p", { class: "notice warning", text: warning.message })));
}

/** A modal question inside root. Escape or Cancel closes it; Confirm runs action. Focus returns where it was. */
export function confirmDialog(root, message, action) {
  if (root.querySelector(".rrm-cp-dialog")) return;
  const previousFocus = document.activeElement;
  const close = () => { overlay.remove(); previousFocus?.focus?.(); };
  const confirm = el("button", { type: "button", class: "button primary", text: "Confirm", on: { click: () => { close(); action(); } } });
  const overlay = el("div", {
    class: "rrm-cp-dialog", role: "dialog", "aria-modal": "true", "aria-label": "Confirm configuration change",
    on: { keydown: (event) => { if (event.key === "Escape") close(); } },
  }, el("div", { class: "rrm-cp-dialog-box" }, [
    el("p", { text: message }),
    el("div", { class: "rrm-cp-row" }, [confirm, el("button", { type: "button", class: "button secondary", text: "Cancel", on: { click: close } })]),
  ]));
  root.append(overlay);
  confirm.focus();
}
