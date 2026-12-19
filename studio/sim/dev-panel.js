/* Developer tools for the simulator: the event log (key events and the C
 * code's own log lines), firmware key IDs on the controls, booting with any
 * RRMODS.txt, module switches, Info's sample CPU / load / RAM, and record / replay
 * (replay.js; also a repeatable workload for the Performance panel).
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { h, download } from "../js/dom.js";
import { hexId } from "./input.js";
import { SAMPLE_STATS, SAMPLE_NOTE } from "./engine.js";
import { logMessage } from "./menu-host.js";
import { REPLAY_LIMITS, validateReplay, replayInPieces, startRecording, endRecording, inputOf } from "./replay.js";

const MAX_LOG = 300;
const saveJson = (name, value) => download(name, new Blob([JSON.stringify(value, null, 1)], { type: "application/json" }));

/** One event as a log line. */
function describeEvent(event) {
  switch (event.type) {
  case "log": return logMessage(event.line);          /* the time column already shows the clock */
  case "key": return `${event.name || hexId(event.id)} ch${event.channel} op${event.op}${event.value ? ` ${event.value}` : ""}${event.held ? " · kept by MODS" : ""}${event.auto ? " · player HOLD" : ""}`;
  case "player": return `player ${event.action} deck ${event.deck}${event.value != null ? ` ${event.value}` : ""}`;
  case "stats": return `Info samples ${Object.entries(event).filter(([name]) => name in SAMPLE_STATS).map(([name, value]) => `${name} ${value}`).join(", ")}`;
  default: return [event.type, event.title ?? event.what ?? event.text ?? event.mode].filter(Boolean).join(" ");
  }
}

export class DevPanel {
  constructor(engine, root) {
    this.engine = engine;
    this.recording = null;
    this.recordingLive = false;
    this.replaying = false;
    this.log = h("ol", { class: "dev-log", "aria-label": "Event log" });
    this.status = h("p", { class: "dev-status", role: "status" });
    this.config = h("textarea", { class: "dev-config", spellcheck: "false", rows: "8", "aria-label": "RRMODS.txt to boot with" });
    this.config.value = engine.configText;
    this.modules = h("div", { class: "dev-modules" }, engine.menu.modules.map((name) =>
      h("label", { title: engine.menu.about[name].text || name }, h("input", { type: "checkbox", "data-module": name }), ` ${name}`)));
    const button = (text, onclick) => h("button", { type: "button", class: "sim-button", text, onclick });
    this.recordButton = button("Record", () => this.toggleRecord());
    this.replayButton = button("Replay", () => this.replay());
    /* Info's sample CPU, load and RAM: each change is an engine input, so it records and replays. */
    const STATS_FIELDS = [["cpu", "CPU % (of one core)", "1"], ["load", "Load", "0.01"], ["freeMB", "RAM free MB", "1"], ["cacheMB", "RAM cache MB", "1"]];
    this.statsFields = h("div", { class: "dev-stats" }, STATS_FIELDS.map(([name, label, step]) =>
      h("label", { class: "dev-field" }, label, h("input", { type: "number", min: "0", step, "data-stat": name,
        onchange: (event) => { const value = Number(event.target.value); if (event.target.value !== "" && value >= 0) engine.setStats({ [name]: value }); } }))));
    this.element = h("div", { class: "dev" },
      h("div", { class: "dev-col" },
        h("h3", { text: "Event log" }),
        h("div", { class: "dev-actions" },
          h("label", {}, h("input", { type: "checkbox", onchange: (event) => root.classList.toggle("show-fw", event.target.checked) }), " Show firmware key IDs on the controls"),
          button("Clear", () => this.log.replaceChildren())),
        this.log),
      h("div", { class: "dev-col" },
        h("h3", { text: "Boot" }),
        h("label", { class: "dev-field" }, "RRMODS.txt", this.config),
        h("p", { class: "dev-hint", text: "Booting runs this file through the loader's filter, then starts the modules it enables, as the unit does." }),
        h("h4", { text: "Modules (override)" }), this.modules,
        h("div", { class: "dev-actions" }, button("Boot", () => this.boot())),
        h("h3", { text: "Info samples" }),
        h("p", { class: "dev-hint", text: `MODS menu > Info. ${SAMPLE_NOTE} Try long or extreme values here.` }),
        this.statsFields,
        h("h3", { text: "Record and replay" }),
        h("div", { class: "dev-actions" }, this.recordButton,
          this.replayButton,
          button("Download", () => this.recording && saveJson("rrmods-studio-replay.json", this.recordingLive ? endRecording(this.recording, engine) : this.recording)),
          button("Load file", () => this.pick()),
          button("Snapshot JSON", () => saveJson("rrmods-studio-snapshot.json", engine.snapshot()))),
        this.status));
    this.modules.addEventListener("change", () => { this.status.textContent = "Press Boot to apply the module changes."; });
    this.syncModules();
    engine.on((event) => this.onEvent(event));
  }

  syncModules() {
    this.states = this.engine.menu.moduleStates();      /* 1 ON; READY (2) is a module that was not asked for */
    for (const input of this.modules.querySelectorAll("input")) input.checked = this.states[input.dataset.module] === 1;
    for (const input of this.statsFields.querySelectorAll("input")) input.value = String(this.engine.stats[input.dataset.stat]);
  }

  boot() {
    /* only the switches that were changed: the file decides the rest (colorfx = stock is neither on nor off) */
    const changed = [...this.modules.querySelectorAll("input")].filter((input) => input.checked !== (this.states[input.dataset.module] === 1));
    const same = this.config.value === this.engine.configText;
    this.engine.reset({ config: this.config.value, modules: { ...(same ? this.engine.overrides : {}), ...Object.fromEntries(changed.map((input) => [input.dataset.module, input.checked ? 1 : 0])) } });
    this.status.textContent = "Booted.";
  }

  onEvent(event) {
    if (this.recordingLive && !this.replaying) {
      const input = inputOf(event);
      if (input) this.recording.inputs.push(input);
    }
    if (event.type === "reset") {
      this.syncModules();
      if (this.recordingLive && !this.starting) this.stopRecording("The player was started again, so the recording ended.");
    }
    const item = h("li", { class: `is-${event.type}` }, h("time", { text: `${(event.time / 1000).toFixed(3)}s` }), ` ${describeEvent(event)}`);
    this.log.prepend(item);
    while (this.log.childElementCount > MAX_LOG) this.log.lastElementChild.remove();
  }

  toggleRecord() {
    if (this.recordingLive) { this.stopRecording(); return; }
    this.starting = true;
    this.engine.reset();
    this.starting = false;
    this.recording = startRecording(this.engine);
    this.recordingLive = true;
    this.recordButton.textContent = "Stop";
    this.status.textContent = "Recording from a fresh boot…";
  }

  stopRecording(why) {
    if (!why) endRecording(this.recording, this.engine);
    else this.recording.endTime = this.recording.inputs.at(-1)?.time ?? 0;      /* the clock is back at 0 already */
    this.recordingLive = false;
    this.recordButton.textContent = "Record";
    this.status.textContent = why ?? `Recorded ${this.recording.inputs.length} inputs over ${(this.recording.endTime / 1000).toFixed(1)} s.`;
  }

  async replay() {
    if (this.replaying) { this.cancel = true; return; }
    if (this.recordingLive) this.stopRecording();
    if (!this.recording) { this.status.textContent = "Record or load a replay first."; return; }
    const { recording, engine } = this;
    this.replaying = true;
    this.cancel = false;
    engine.busy = true;                              /* the page's own clock waits (ui.js) */
    this.replayButton.textContent = "Cancel replay";
    try {
      const started = performance.now();
      const done = await replayInPieces(engine, recording, { cancelled: () => this.cancel,
        onProgress: (time) => { this.status.textContent = `Replaying… ${(time / 1000).toFixed(1)} of ${(recording.endTime / 1000).toFixed(1)} s`; } });
      this.status.textContent = done ? `Replayed ${recording.inputs.length} inputs (${(engine.time / 1000).toFixed(1)} s of virtual time) in ${(performance.now() - started).toFixed(0)} ms.` : "Replay cancelled.";
    } catch (error) { this.status.textContent = error.message; }
    engine.busy = false;
    this.replaying = false;
    this.replayButton.textContent = "Replay";
  }

  pick() {
    const input = h("input", { type: "file", accept: "application/json,.json" });
    input.addEventListener("change", async () => {
      try {
        if (input.files[0].size > REPLAY_LIMITS.fileBytes) throw new Error("The recording is too large");
        this.recording = validateReplay(await input.files[0].text());
        this.status.textContent = `Loaded ${this.recording.inputs.length} inputs.`;
      } catch (error) { this.status.textContent = error.message; }
    });
    input.click();
  }
}
