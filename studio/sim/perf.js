/* Performance panel: what each simulated frame costs in this browser, split
 * into the C code (RRMODS waveform painter, MODS menu passes) and Studio's own
 * drawing. Use it to compare a change before and after on the same machine.
 * Browser timings are not XDJ-RR timings: the unit's ARM CPU is much slower,
 * and the player's GUI thread already takes 38-46 ms per frame with two decks
 * playing (source/src/mods/screen/screen.c, d31 notes).
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { h } from "../js/dom.js";
import { KEY, OP } from "./input.js";

const SAMPLES = 300;                 /* frames kept for the table and chart */
const STRESS_MS = 10000;
const STRESS_TURN_MS = 100;          /* the selector turns this often during the stress test */
const SERIES = [
  ["frameMs", "Whole frame", "Studio canvas + C"],
  ["wasmMs", "C waveform painter", "wave.c + XZ layered_wave.c, both lanes"],
  ["menuMs", "C passes", "RRMODS' threads and the simulated player, 15 ms passes"],
  ["overlayMs", "Overlay composite", "fb1 plane onto the screen"],
];

function percentile(sorted, p) {
  if (!sorted.length) return 0;
  return sorted[Math.min(sorted.length - 1, Math.floor(p * sorted.length))];
}

export class PerfPanel {
  /** engine: the StudioEngine the stress test drives. */
  constructor(engine) {
    this.engine = engine;
    this.samples = Object.fromEntries(SERIES.map(([key]) => [key, []]));
    this.frames = [];
    this.stress = null;
    this.rows = new Map();
    this.chart = h("canvas", { class: "perf-chart", width: 600, height: 90, "aria-hidden": "true" });
    this.result = h("p", { class: "perf-result", role: "status" });
    const table = h("table", { class: "perf-table" },
      h("thead", {}, h("tr", {}, ["", "last", "median", "p95", "max"].map((text) => h("th", { scope: "col", text })))),
      h("tbody", {}, SERIES.map(([key, label, title]) => {
        const cells = [0, 1, 2, 3].map(() => h("td"));
        this.rows.set(key, cells);
        return h("tr", {}, h("th", { scope: "row", title, text: label }), cells);
      })));
    this.fps = h("strong", { text: "--" });
    this.element = h("section", { class: "perf", "aria-label": "Performance" },
      h("div", { class: "perf-head" },
        h("span", {}, "Frames per second ", this.fps),
        h("button", { type: "button", class: "sim-button", text: "Run 10 s stress test", onclick: () => this.startStress() }),
        h("button", { type: "button", class: "sim-button", text: "Reset", onclick: () => this.clear() })),
      table, this.chart, this.result,
      h("p", { class: "perf-note", text: "Times are this browser on this computer, in milliseconds. Compare a change before and after on the same machine. They are not XDJ-RR timings: on the unit the player's own frame already takes 38 to 46 ms with two decks playing." }));
  }

  clear() {
    for (const key of Object.keys(this.samples)) this.samples[key] = [];
    this.frames = [];
    this.result.textContent = "";
  }

  /** One frame: screen timing { frameMs, wasmMs, overlayMs }, the C menu's ms, and the frame's time. */
  record(timing, menuMs, now) {
    for (const [key] of SERIES) {
      const value = (key === "menuMs" ? menuMs : timing[key]) || 0;
      const list = this.samples[key];
      list.push(value);
      if (list.length > SAMPLES) list.shift();
      this.stress?.samples[key].push(value);
    }
    this.frames.push(now);
    while (this.frames.length && now - this.frames[0] > 1000) this.frames.shift();
  }

  /** Repaint the table and chart (call a few times a second, not every frame). */
  render() {
    this.fps.textContent = String(this.frames.length);
    for (const [key] of SERIES) {
      const list = this.samples[key];
      const sorted = [...list].sort((a, b) => a - b);
      const values = [list.at(-1) || 0, percentile(sorted, 0.5), percentile(sorted, 0.95), sorted.at(-1) || 0];
      this.rows.get(key).forEach((cell, index) => { cell.textContent = values[index].toFixed(2); });
    }
    const ctx = this.chart.getContext("2d");
    const { width, height } = this.chart;
    ctx.clearRect(0, 0, width, height);
    const frames = this.samples.frameMs;
    const top = Math.max(4, ...frames);
    for (const [key, color] of [["frameMs", "#7cc4ff"], ["wasmMs", "#ffb347"], ["menuMs", "#8be28b"]]) {
      ctx.strokeStyle = color;
      ctx.beginPath();
      this.samples[key].forEach((value, index) => {
        const x = index / (SAMPLES - 1) * width;
        const y = height - value / top * (height - 4) - 2;
        if (index) ctx.lineTo(x, y); else ctx.moveTo(x, y);
      });
      ctx.stroke();
    }
    ctx.fillStyle = "#9aa4b2";
    ctx.font = "11px system-ui, sans-serif";
    ctx.fillText(`${top.toFixed(1)} ms`, 4, 12);
  }

  /**
   * Stress: both decks playing, the MODS menu open and the selector turning
   * every 100 ms for 10 s of real time. Reports median/p95/max per series.
   */
  startStress() {
    const { engine } = this;
    engine.reset();
    engine.player("play", 1);
    engine.key(KEY.SHIFT, 1, OP.DOWN); engine.tap(KEY.MENU); engine.key(KEY.SHIFT, 1, OP.UP);
    this.stress = { samples: Object.fromEntries(SERIES.map(([key]) => [key, []])), started: performance.now(), turns: 0 };
    this.result.textContent = `Stress test running for ${STRESS_MS / 1000} s…`;
    const timer = setInterval(() => {
      if (!this.stress) { clearInterval(timer); return; }
      engine.key(KEY.KNOB, 0, OP.TURN, this.stress.turns++ % 20 < 10 ? 1 : -1);
      if (performance.now() - this.stress.started < STRESS_MS) return;
      clearInterval(timer);
      const lines = SERIES.map(([key, label]) => {
        const sorted = [...this.stress.samples[key]].sort((a, b) => a - b);
        return `${label}: median ${percentile(sorted, 0.5).toFixed(2)}, p95 ${percentile(sorted, 0.95).toFixed(2)}, max ${(sorted.at(-1) || 0).toFixed(2)} ms`;
      });
      this.result.textContent = `Stress test, ${this.stress.samples.frameMs.length} frames. ${lines.join(" · ")}`;
      this.stress = null;
    }, STRESS_TURN_MS);
  }
}
