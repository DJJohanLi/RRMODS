/*
 * RRMODS Studio: Configure's Color FX banks. One line per bank with a summary,
 * and a per-button editor behind Edit. A malformed bank stays editable only as
 * raw text, so nothing the user wrote is silently erased. Browser only.
 */
import { COLOR_FX_BUTTONS, COLOR_FX_EFFECTS, parseColorFxBank, settingValue } from "./config.js";
import { COLOR_FX_BANKS, bankSummary, buttonName, effectName } from "./config-groups.js";
import { el } from "./dom.js";

/** The bank lines shown under the Color FX row. Sets panel.bankBox. */
export function buildBanks(panel) {
  panel.bankBox = el("div", { class: "rrm-cp-banks", role: "group", "aria-label": "Color FX banks" });
  for (const bank of COLOR_FX_BANKS) panel.bankBox.append(bankLine(panel, bank));
  return panel.bankBox;
}

function bankLine(panel, { key, number }) {
  const primary = key === "colorfx";
  const summary = el("span", { class: "rrm-cp-bank-summary" });
  const changedEl = el("span", { class: "rrm-cp-changed", hidden: true, text: "Changed" });
  const selects = {};
  const editor = el("div", { class: "rrm-cp-bank" });
  for (const button of COLOR_FX_BUTTONS) {
    const select = el("select", {
      "aria-label": `Bank ${number}, ${buttonName(button)} button`,
      on: { change: () => setBankEffect(panel, key, button, select.value) },
    }, [
      el("option", { value: "stock", text: `Stock ${buttonName(button).toLowerCase()}` }),
      ...COLOR_FX_EFFECTS.map((effect) => el("option", { value: effect, text: effectName(effect) })),
    ]);
    selects[button] = select;
    editor.append(el("label", { class: "rrm-cp-bank-row" }, [el("span", { text: buttonName(button) }), select]));
  }
  const rawId = `rrm-cp-${key}-raw`;
  const raw = el("input", {
    id: rawId, type: "text", class: "rrm-cp-text", spellcheck: false,
    on: { change: () => panel._set(key, raw.value) },
  });
  editor.append(
    el("label", { class: "rrm-cp-raw-label", htmlFor: rawId, text: "As written in RRMODS.txt" }), raw,
    el("button", { type: "button", class: "button secondary", text: "Set this bank to stock", on: { click: () => panel._set(key, "stock") } }),
  );
  const line = el("div", { class: "rrm-cp-bank-line", dataset: { key } }, el("details", { class: "rrm-cp-bank-edit" }, [
    el("summary", {}, [
      el("span", { class: "rrm-cp-bank-name", text: `Bank ${number}` }), summary, changedEl,
      el("span", { class: "rrm-cp-edit", "aria-hidden": "true", text: "Edit" }),
    ]),
    editor,
  ]));
  panel.banks.set(key, { line, summary, changedEl, selects, raw, primary, search: `color fx colour bank ${number} ${key}` });
  return line;
}

function setBankEffect(panel, key, button, effect) {
  const assignments = parseColorFxBank(settingValue(panel.state, key), { primary: key === "colorfx" }).assignments;
  assignments[button] = effect;
  const pairs = COLOR_FX_BUTTONS.filter((name) => assignments[name] !== "stock").map((name) => `${assignments[name]} ${name}`);
  panel._set(key, pairs.join(", ") || "stock");
}

/** Show each bank's summary, selects, raw text and Changed marker. Banks hide while Color FX is off. */
export function syncBanks(panel, changed, invalid) {
  const off = settingValue(panel.state, "colorfx") === "off";
  panel.bankBox.hidden = off;
  for (const [key, bank] of panel.banks) {
    const value = settingValue(panel.state, key);
    const parsed = parseColorFxBank(value, { primary: bank.primary });
    bank.summary.textContent = bankSummary(value, { primary: bank.primary });
    bank.summary.classList.toggle("is-invalid", !parsed.valid);
    for (const button of COLOR_FX_BUTTONS) {
      bank.selects[button].value = parsed.assignments[button];
      bank.selects[button].disabled = !parsed.valid;
    }
    if (document.activeElement !== bank.raw) bank.raw.value = value;
    bank.raw.setAttribute("aria-invalid", String(invalid.has(key)));
    bank.line.classList.toggle("is-changed", changed.has(key));
    bank.changedEl.hidden = !changed.has(key);
    if (!bank.primary) bank.line.querySelector("details").classList.toggle("is-invalid", !parsed.valid);
  }
}
