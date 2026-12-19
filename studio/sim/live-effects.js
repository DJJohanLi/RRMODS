/* Read-only feedback from the simulated player and RRMODS modules.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { effectName, buttonName } from "../js/config-groups.js";
import { h } from "../js/dom.js";

const STOCK_COLOR = ["Off", "Filter", "Noise", "Dub echo", "Pitch"];
const pct = (value) => Math.max(0, Math.min(100, Math.round((value || 0) * 100 / 1023)));

/** The visible panel's state, derived from the actual simulator snapshot. */
export function effectStatus(snapshot) {
  const { fx, settings, panel, modules, decks, mode } = snapshot;
  const rawName = fx.colorFxName?.toLowerCase();
  const color = fx.colorFx ? (rawName ? effectName(buttonName(rawName)) : STOCK_COLOR[fx.colorFx]) : "Off";
  const hasParameter = Boolean(modules.parameter) && panel["aux-select"] === 0;
  const beatValue = fx.name !== fx.activeName ? `Choosing ${fx.name}`
    : fx.ms === null ? `${fx.value}%` : `${fx.value ?? ""} beat · ${Math.round(fx.ms)} ms`;
  return {
    beat: { name: fx.on ? fx.activeName : fx.name, on: fx.on, detail: `${fx.channel} · ${beatValue}`, value: pct(fx.level), label: "Depth" },
    color: { name: color || "Unknown effect", on: Boolean(fx.colorFx), detail: mode === "mods" && settings.colorFxBank >= 0 ? `Bank ${settings.colorFxBank + 1} · both channels` : "Both channels", value: hasParameter ? pct(panel.aux) : null, label: "PARAMETER" },
    decks: decks.map((deck) => {
      const parts = [];
      if (deck.reverse) parts.push("Reverse");
      if (deck.slip) parts.push("Slip");
      if (deck.loop) parts.push("Loop");
      if (deck.jumpPage > 2 && deck.padMode === "beat-jump") parts.push(`Jump page ${deck.jumpPage}`);
      if (deck.stems & 16) parts.push("Stems bypass");
      else if (deck.stems & 1) {
        const muted = ["Vocals", "Drums", "Harmonics"].filter((_, index) => deck.stems & (2 << index));
        parts.push(muted.length ? `${muted.join(", ")} muted` : "Stems ready");
      }
      return { playing: Boolean(deck.playing), loaded: Boolean(deck.loaded), detail: parts.join(" · ") || (deck.loaded ? "Normal playback" : "No track loaded") };
    }),
  };
}

export class LiveEffects {
  constructor() {
    this.key = "";
    this.cards = ["Beat FX", "Color FX", "Deck 1", "Deck 2"].map((label, index) => {
      const name = h("strong", { class: "sim-live-name" });
      const detail = h("span", { class: "sim-live-detail" });
      const meter = h("meter", { min: 0, max: 100, value: 0, "aria-label": index === 0 ? "Beat FX depth" : "Color FX parameter", hidden: true });
      const amount = h("span", { class: "sim-live-amount", hidden: true });
      const element = h("div", { class: "sim-live-card" },
        h("span", { class: "sim-live-label", text: label }), name, detail,
        h("div", { class: "sim-live-meter" }, meter, amount));
      return { element, name, detail, meter, amount };
    });
    this.element = h("section", { class: "sim-live", "aria-label": "Live effects" },
      h("div", { class: "sim-live-heading" }, h("strong", { text: "Live effects" }), h("span", { text: "Control state · no audio" })),
      h("div", { class: "sim-live-grid" }, this.cards.map((card) => card.element)));
  }

  update(snapshot) {
    const data = effectStatus(snapshot);
    const key = JSON.stringify(data);
    if (key === this.key) return;
    this.key = key;
    const values = [data.beat, data.color, ...data.decks.map((deck) => ({ ...deck, on: deck.playing, name: deck.playing ? "Playing" : deck.loaded ? "Paused" : "Empty" }))];
    values.forEach((value, index) => {
      const card = this.cards[index];
      card.element.classList.toggle("is-active", Boolean(value.on));
      card.name.textContent = `${value.name}${index < 2 && !value.on && value.name !== "Off" ? " · off" : ""}`;
      card.name.title = card.name.textContent;
      card.detail.textContent = value.detail;
      card.detail.title = value.detail;
      card.meter.hidden = card.amount.hidden = value.value === null || value.value === undefined;
      if (!card.meter.hidden) {
        card.meter.value = value.value;
        card.amount.textContent = `${value.label} ${value.value}%`;
      }
    });
  }
}
