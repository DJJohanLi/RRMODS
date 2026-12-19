/* Simulator lessons: step-by-step programs shown at the top of the Hints
 * panel. Each step names the controls to highlight (their data-control names,
 * see sim/controller.js) and, for practice steps, a done(snapshot) test that
 * advances it. Walkthroughs of hardware-only behaviour have no done() and use
 * the Next button. A lesson id must also be a feature id (js/features.js).
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { featureById } from "./features.js";
import { h } from "../sim/dom.js";

const step = (text, controls, done, hint = "") => ({ text, controls, done, hint });
/* Steps read the simulator snapshot: menu state comes from the production
 * menu.c (row label, page, editing, choice), the rest from the deck models. */
const open = step("Hold either SHIFT and press MENU.", ["shift", "menu"],
  (s) => s.overlay === "menu",
  "With a mouse, switch on HOLD, click SHIFT, then MENU. On a keyboard, hold Shift and press M while the emulator has focus.");
const row = (label) => step(`Turn the rotary selector to ${label}.`, ["encoder"],
  (s) => s.overlay === "menu" && s.menu.page === "main" && s.menu.label === label,
  "Scroll over the selector, drag around it, or press the arrow keys.");
const push = (text, done) => step(text, ["knob"], done, "Press PUSH in the centre of the rotary selector.");
const back = step("Press BACK to return to the play screen.", ["back"], (s) => s.overlay !== "menu");
const chooseValue = (name, choice, changed) => [
  push("Push the selector to edit the value.", (s) => s.menu.editing),
  step(`Turn the selector until ${name} is shown.`, ["encoder"], (s) => s.menu.editing && s.menu.choice === choice),
  push(`Push to apply ${name}.`, (s) => !s.menu.editing && changed(s)),
];

export const PROGRAMS = {
  mods: [open, row("Info"), push("Push the selector to open Info.", (s) => s.menu.page === "info"),
    step("Press BACK to return to the main menu.", ["back"], (s) => s.menu.page === "main"), back],
  "beat-fx": [open, row("Beat FX"), ...chooseValue("Delay", 6, (s) => s.settings.beatFxType === 6), back,
    step("Press Beat FX ON/OFF: the Beat FX panel shows Delay.", ["fx-on"], (s) => s.fx.on)],
  "color-fx": [open, row("Color FX bank"), ...chooseValue("bank 2", 1, (s) => s.settings.colorFxBank === 1), back],
  waveform: [open, row("Waveform"), push("Push to switch the 3-band waveform to stock.", (s) => !s.settings.waveform),
    row("Playhead"), push("Push to move both playheads left.", (s) => s.settings.playheadLeft), back],
  keys: [open, row("Keys"), ...chooseValue("Camelot", 1, (s) => s.settings.keyNotation === 1), back],
  browser: [open, row("Browser"), push("Push to set Browser to MODS.", (s) => s.settings.browserMods), back,
    step("Press BROWSE to open the sample USB library.", ["browse"], (s) => s.overlay === "browser"),
    step("Push to open USB 1, push TRACK, turn to a track, then press LOAD 2.", ["encoder", "knob", "load"])],
  mixer: [open, row("Mixer"), push("Push to open Mixer.", (s) => s.menu.page === "mixer"),
    push("With Channel EQ selected, push to choose DJM600.", (s) => s.settings.eq600),
    step("Press BACK to leave Mixer.", ["back"], (s) => s.menu.page === "main"), back],
  jump: [
    step("Press Deck 1 BEAT JUMP until page 3 is shown.", ["jump-1"], (s) => s.decks[0].padMode === "beat-jump" && s.decks[0].jumpPage === 3,
      "Each press of BEAT JUMP moves to the next page. Pages 3 and 4 come from RRMODS."),
    step("Press Deck 1 pad 2 to jump forward 16 beats.", ["pad-1-2"], (s) => s.decks[0].last === "JUMP +16"),
  ],
  aux: [step("Move the AUX switch to OFF.", ["aux-select"], (s) => s.panel["aux-select"] === 0), step("Turn AUX TRIM. It adjusts the selected Color FX on both channels. Centre is the stock character.", ["aux-knob", "color-knob"])],
  slip: [step("Hold SHIFT and press MEMORY on a deck to switch Slip on. The playhead turns yellow.", ["shift", "memory"], (s) => s.decks.some((deck) => deck.slip),
    "With a mouse, switch on HOLD, click SHIFT, then MEMORY."),
    step("With Slip on, hold SHIFT + DELETE to play backwards.", ["shift", "delete"], (s) => s.decks.some((deck) => deck.reverse)),
    step("Let go. The track goes on from where it would have been.", ["delete"], (s) => s.decks.every((deck) => !deck.reverse))],
  stems: [step("Hold Deck 1 BEAT LOOP for half a second. The sample track has stems. On the player, prepare them first.", ["beat-loop-1"], (s) => s.decks[0].stems & 1),
    step("Press pad 1 to mute the vocals. Studio plays no sound.", ["pad-1-1"], (s) => s.decks[0].stems & 2),
    step("Pads 2 and 3 mute harmonics and drums. Press pad 4 to bypass the mutes.", ["pad-1-4"], (s) => s.decks[0].stems & 16)],
  flac: [step("After RRMODS loads, insert or reinsert the music USB so FLAC tracks appear in folder view.", ["browse"]),
    step("Select the track and load it to a paused deck.", ["encoder", "load"])],
  stock: [step("Power the player off. Power it on again to load the stock software.", []),
    step("Let the player boot before inserting the RRMODS stick again.", [])],
};

const TAKEAWAYS = {
  mods: "On the player, SHIFT + MENU opens or closes MODS. Holding INFO or SHIFT + BACK also opens it.",
  "beat-fx": "On the player, you can also hold both BEAT arrows for 1.2 s and let go to enter selection, tap an arrow to choose, then hold both again to confirm.",
  "color-fx": "On the player, hold D.ECHO, PITCH, NOISE or FILTER for one second to switch to bank 1, 2, 3 or 4.",
  waveform: "Use MODS → Waveform or MODS → Playhead. These choices change the display.",
  keys: "Use MODS → Keys. The track's pitch stays where it was.",
  browser: "Set MODS → Browser to MODS, then press BROWSE. LOAD 1 or LOAD 2 sends the highlighted track to a paused deck.",
  mixer: "Use MODS → Mixer for Channel EQ and Beat FX channel routing.",
  jump: "Beat Jump page 3 provides ±16 and ±32. The next page provides ±64 and ±128.",
  aux: "AUX OFF makes AUX TRIM the shared PARAMETER control.",
  slip: "SHIFT + MEMORY toggles Slip. SHIFT + DELETE controls reverse.",
  stems: "Hold BEAT LOOP on a track with prepared stems. Pad 4 returns to the full mix.",
  flac: "Insert your music USB after the mods have loaded, then browse and load the FLAC track.",
  stock: "Power-cycle to return to stock.",
};

export function startLesson(simulator, id, { onExit } = {}) {
  const stages = PROGRAMS[id];
  const feature = featureById(id);
  if (!stages || !feature) return null;
  const { root, container } = simulator;
  const button = (text, onclick) => h("button", { type: "button", text, onclick });
  const title = h("h2", { text: feature.title });
  const instructions = h("p", { "aria-live": "polite" });
  const progress = h("p");
  const hintText = h("p");
  let index = 0;
  let completed = false;
  const next = button("Next", () => { index += 1; show(); });
  const hint = button("Hint", () => { hintText.textContent = stages[index]?.hint || ""; });
  const restart = button("Restart", () => reset());
  const exit = button("Exit lesson", onExit);
  const panel = h("section", { class: "studio-tutorial", "data-lesson": id, "aria-label": feature.title },
    title, progress, instructions, h("div", { class: "lesson-actions" }, next, hint, restart, exit), hintText);
  const unhighlight = () => root.querySelectorAll(".tutorial-highlight").forEach((node) => node.classList.remove("tutorial-highlight"));
  const highlight = () => {
    unhighlight();
    for (const control of stages[index]?.controls || []) {
      root.querySelectorAll(`[data-control~="${control}"]`).forEach((node) => {
        const details = node.closest("details");
        if (details) details.open = true;
        node.classList.add("tutorial-highlight");
      });
    }
  };
  const show = () => {
    highlight();
    const current = stages[index];
    completed = !current;
    progress.textContent = completed ? "Complete" : `${feature.interactive ? "Practice" : "Walkthrough"} · ${index + 1} of ${stages.length}`;
    instructions.textContent = completed ? TAKEAWAYS[id] : current.text;
    hintText.textContent = "";
    hint.hidden = completed || !current.hint;
    next.hidden = completed || Boolean(current.done);
  };
  const reset = () => {
    simulator.setMode?.("mods");
    simulator.reset();
    index = 0;
    show();
  };
  let gone = false;
  Promise.resolve(simulator.ready).then(() => {      // the C code may still be loading
    if (gone) return;
    simulator.setLayout("full");
    simulator.showHints?.();
    reset();
    (simulator.lessonSlot || container).prepend(panel);
  }, () => {});
  const unsubscribe = simulator.subscribe((snapshot) => {
    if (!completed && stages[index].done?.(snapshot)) {
      index += 1;
      show();
    }
  });
  return { id, destroy() {
    gone = true;
    unsubscribe();
    unhighlight();
    panel.remove();
  } };
}
