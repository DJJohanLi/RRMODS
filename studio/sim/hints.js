/* The Hints panel: what you can do right now, what the highlighted MODS menu
 * row does, and "Show me" demos that press the real controls on the panel
 * (the same key events a hand would send), so the gesture can be watched.
 * To add a gesture, add an entry to GESTURES (see the comment there). A module
 * Studio has no entry for is listed with RRMODS' own text.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { h } from "../js/dom.js";
import { KEY, OP } from "./input.js";
import { HOLD_MS, SAMPLE_NOTE } from "./engine.js";
import { otherModules, unknownRowHelp } from "./module-notes.js";

/* What each MODS menu row (menu.c LABEL[]) does, in a sentence. A row that is
 * not here still shows, with RRMODS' own text for its module if there is one. */
export const ROW_HELP = {
  "Beat FX mod": "Switches the Beat FX mod on or off. On, the player has eight Beat FX in total. Off gives the stock three.",
  "Beat FX": "Picks which of the eight Beat FX plays.",
  "Beat FX extra": "Adds Backspin or Reverse roll as an extra effect.",
  "Color FX": "Switches the extra Sound Color FX banks on or off.",
  "Color FX bank": "Picks the Color FX bank. Holding a Color FX button for 1 s does the same.",
  Waveform: "3-BAND colours the waveform: blue lows, amber mids, white highs. STOCK is the player's own waveform, which Studio draws in plain blue.",
  Playhead: "Moves both playheads to the centre or the left of the waveform.",
  Keys: "Shows keys as exported, Camelot, Classic or Open Key.",
  "Deck settings": "Slip after load, vinyl brake and Needle Lock. Only the brake time is set per deck.",
  Mixer: "DJM-600 channel EQ, and Beat FX on the mic or AUX.",
  "Slip probe": "A research tool that acts on the decks. Leave it alone.",
  Info: `Version, running modules, and the player's CPU, load and free RAM. ${SAMPLE_NOTE} Studio's own timings are under More > Performance.`,
  Screenshot: "Saves what the screen shows as a .raw file in the player's memory, up to 9 per power-on. Studio downloads a PNG instead.",
  Browser: "STOCK keeps the player's browser. MODS makes BROWSE open the MODS browser.",
  Settings: "Every other setting of RRMODS.txt, also while the player runs. A change lasts until power off; the stick is never written.",
  Close: "Closes the menu.",
};

const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

/* Demo pacing, in real ms: long enough to watch, past each hold threshold. */
const PRESS_MS = 350;            /* a lit press (ui.press) */
const TAP_MS = 180;              /* a tap's DOWN to UP */
const TAP_GAP_MS = 120;          /* after a tap */
const PAST_HOLD_MS = 150;        /* a hold demo holds this much past its threshold */
const SHIFT_1 = '.xdj-deck-1 [data-control~="shift"]';
const BEAT_ARROWS = '[data-control="beat-left"], [data-control="beat-right"]';

/** SHIFT + MENU on deck 1, the way a hand does it. Also the toolbar's "Open MODS menu". */
export async function openMenu(ui) {
  await ui.press(SHIFT_1, () => ui.key(KEY.SHIFT, 1, OP.DOWN));
  await ui.tap('[data-control="menu"]', KEY.MENU, 0);
  await ui.press(SHIFT_1, () => ui.key(KEY.SHIFT, 1, OP.UP));
}

/* Hold SHIFT on deck 1 while run() works another control. */
async function withShift(ui, selector, run) {
  ui.light(`${SHIFT_1}, ${selector}`, true);
  ui.key(KEY.SHIFT, 1, OP.DOWN);
  await wait(TAP_MS);
  await run();
  ui.key(KEY.SHIFT, 1, OP.UP);
  ui.light(`${SHIFT_1}, ${selector}`, false);
}
async function sweep(ui, id, from, to, step) {
  for (let value = from; value <= to; value += step) { ui.key(id, 0, OP.ABSOLUTE, value); await wait(60); }
}

/* Gestures: what RRMODS adds on top of the stock controls. Optional help: a
 * module without one is listed under them with RRMODS' own text.
 *   title, how   the list entry (plain, short, no em dashes)
 *   module       the RRMODS.txt module name; the entry greys out while it is off
 *   run(ui)      optional "Show me": press controls with ui.press / ui.tap /
 *                ui.key / ui.player, lighting them with ui.light
 *   lesson       optional lesson id (js/lessons.js) for a "Lesson" link */
export const GESTURES = [
  {
    title: "Open the MODS menu", how: "Hold Shift on your keyboard and click MENU. Holding INFO also works.", module: "menu",
    run: openMenu,
  },
  {
    title: "Pick one of 8 Beat FX", how: "Hold both BEAT ◀ ▶ for 1.2 s and let go, tap ▶ to choose, then hold both again.", module: "rrfx",
    run: async (ui) => {
      const both = async (ms) => {
        ui.light(BEAT_ARROWS, true);
        ui.key(KEY.BEAT_LEFT, 0, OP.DOWN); ui.key(KEY.BEAT_RIGHT, 0, OP.DOWN);
        await wait(ms);
        ui.key(KEY.BEAT_LEFT, 0, OP.UP); ui.key(KEY.BEAT_RIGHT, 0, OP.UP);
        ui.light(BEAT_ARROWS, false);
      };
      await both(HOLD_MS.beatChord + PAST_HOLD_MS);
      await wait(400);
      await ui.tap('[data-control="beat-right"]', KEY.BEAT_RIGHT, 0);
      await wait(600);
      await both(HOLD_MS.beatChord + PAST_HOLD_MS);
    },
  },
  {
    title: "Free Beat FX time", how: "Hold SHIFT and turn LEVEL/DEPTH: the readout shows the time in ms.", module: "fxtime",
    run: (ui) => withShift(ui, '[data-control="level-depth"]', () => sweep(ui, KEY.LEVEL_DEPTH, 512, 700, 24)),
  },
  {
    title: "Switch Color FX bank", how: "Hold a SOUND COLOR FX button for one second: D.ECHO = bank 1 … FILTER = bank 4.", module: "colorfx",
    run: async (ui) => {
      ui.light('[data-control~="color-fx-1"]', true);
      ui.key(KEY.COLOR_PITCH, 1, OP.DOWN);
      await wait(HOLD_MS.colorBank + PAST_HOLD_MS);
      ui.key(KEY.COLOR_PITCH, 1, OP.UP);
      ui.light('[data-control~="color-fx-1"]', false);
    },
  },
  {
    title: "Color FX PARAMETER knob", how: "With the AUX switch on OFF, AUX TRIM changes the Color FX that is on. It changes sound, so Studio only logs it.", module: "parameter",
  },
  {
    title: "EQ for the effects", how: "With the MIC switch on OFF, the mic's HI and LOW knobs set the EQ of the effects. It changes sound, so Studio only logs it.", module: "fxeq",
  },
  {
    title: "Beat FX on MIC or AUX", how: "Hold SHIFT and move CH SELECT: left is MIC, middle is AUX. The effect panel shows the channel.", module: "mixer",
    run: (ui) => withShift(ui, '[data-control="fx-channel"]', async () => { ui.player("fx-channel", 0, 0); await wait(PRESS_MS); }),
  },
  {
    title: "Slip and reverse", how: "SHIFT + MEMORY switches slip on and the playhead turns yellow. With slip on, hold SHIFT + DELETE to play backwards.", module: "slip",
    run: async (ui) => {
      if (!ui.api.engine.decks[0].slip) await withShift(ui, '.xdj-deck-1 [data-control~="memory"]', () => ui.tap('.xdj-deck-1 [data-control~="memory"]', KEY.CUE_MEMORY, 1));
      await wait(400);
      await withShift(ui, '.xdj-deck-1 [data-control~="delete"]', async () => {
        ui.key(KEY.CUE_DELETE, 1, OP.DOWN); await wait(1200); ui.key(KEY.CUE_DELETE, 1, OP.UP);
      });
    },
  },
  {
    title: "Vinyl brake and spin-up", how: "Hold SHIFT and turn AUX TRIM, then press PLAY. Fully left is instant. Most brake times here are estimates.", module: "slip",
    run: async (ui) => {
      await withShift(ui, '[data-control="aux-knob"]', () => sweep(ui, KEY.AUX_LEVEL, 512, 896, 48));
      ui.player("play", 0);
    },
  },
  {
    title: "Beat Jump pages 3 and 4", how: "Press BEAT JUMP three times for page 3 (±16, ±32 beats), four for page 4, then a pad.", module: "jump",
    run: async (ui) => {
      for (let i = 0; i < 3; i += 1) { await ui.tap('.xdj-deck-1 [data-control~="beat-jump"]', KEY.BEAT_JUMP, 1); await wait(250); }
      await ui.tap('[data-control~="pad-1-2"]', KEY.PAD1 + 1, 1);
    },
  },
  {
    title: "Stems on the pads", how: "Hold BEAT LOOP for half a second, then pads 1 to 3 mute vocals, harmonics and drums. Pad 4 bypasses. No sound in Studio.", module: "stems",
    run: async (ui) => {
      const button = '.xdj-deck-1 [data-control~="beat-loop"]';
      ui.light(button, true);
      ui.key(KEY.BEAT_LOOP, 1, OP.DOWN); await wait(700); ui.key(KEY.BEAT_LOOP, 1, OP.UP);
      ui.light(button, false);
      await wait(400);
      await ui.tap('[data-control~="pad-1-1"]', KEY.PAD1, 1);
    },
  },
  {
    title: "MODS browser", how: "In the MODS menu set Browser to MODS. Then BROWSE opens it, PUSH opens a folder, LOAD 1 or 2 loads a paused deck.", module: "browse",
    lesson: "browser",
  },
  {
    title: "Player CPU and memory (Info)", how: `MODS menu > Info shows the version, running modules, CPU, load and RAM. ${SAMPLE_NOTE}`, module: "menu",
    run: async (ui) => {
      await openMenu(ui);
      for (let i = 0; i < 20 && ui.api.engine.snapshot().menu.label !== "Info"; i += 1) {
        ui.light(".hw-encoder", true); ui.key(KEY.KNOB, 0, OP.TURN, 1); await wait(160); ui.light(".hw-encoder", false);
      }
      await ui.tap('[data-control="knob"]', KEY.KNOB, 0);
    },
  },
  { title: "Screenshot", how: "Hold SHIFT and press TAG LIST, up to 9 times per power-on. The player keeps a .raw file in memory. Studio downloads a PNG.", module: "browse" },
];

const LEGEND = [
  ["Blue, amber and white waveform", "The 3-band waveform from RRMODS (wave), in CDJ-3000 colours: blue lows outside, amber mids, white highs at the core. Studio draws the stock waveform in plain blue. The player has its own colour settings."],
  ["Red and white ticks", "The stock beat grid: red marks each bar."],
  ["Orange number by “Bars”", "Stock (manual p.17, “Beat count down”): bars and beats from the play position to the nearest stored cue. It shows --.- in white when there is no cue ahead."],
  ["Panel on the right", "The stock Beat FX panel. With RRMODS it can name all eight effects."],
  ["ZOOM and GRID under it", "Stock (manual p.18): what turning the selector does here. The lit word is the mode. Hold the selector 1 s to switch."],
  ["Box over the waveform", "The MODS overlay: menu, browser, splash or a short readout. It is see-through on purpose (menu_alpha)."],
];

/* What nobody can know without measuring a player. */
const ESTIMATES = [
  "Brake and spin-up times, apart from instant, about 0.33 s and about 5.5 s.",
  "The shortest and longest Beat FX times, and the steps of the Reverb setting.",
  "How long a key is held before the player sends HOLD (330 ms is known for MENU only).",
  "Where the stock switches and settings stand when the player starts.",
  "Search speed, jog bend, the on-air mark and the end-of-track flash speed.",
  "The Beat FX BPM: Studio takes the tempo of the deck on that channel.",
  "The panel is drawn closer together. On the player, SEARCH is in the left column above SHIFT and MASTER LEVEL is at the top right of the mixer.",
  "Track numbers, Info's CPU, load and RAM, and the whole track library are samples.",
];

/* Lesson links: ids from js/lessons.js PROGRAMS (a test checks them). */
export const LESSONS = [["mods", "Open the MODS menu"], ["beat-fx", "Beat FX"], ["color-fx", "Color FX banks"], ["waveform", "Waveform and playhead"],
  ["keys", "Key notation"], ["browser", "MODS browser"], ["mixer", "Mixer"], ["jump", "Beat Jump pages"], ["slip", "Slip and reverse"]];

export class HintsPanel {
  constructor(api) {
    this.api = api;
    this.busy = false;
    this.now = h("div", { class: "hint-now", "aria-live": "polite" });
    this.list = h("ol", { class: "hint-list" });
    this.others = h("div", { class: "hint-others" });
    this.lessonSlot = h("div", { class: "hint-lesson" });
    this.element = h("aside", { class: "sim-hints", "aria-label": "Hints" },
      this.lessonSlot,
      this.now,
      h("h3", { text: "Things RRMODS adds" }), this.list, this.others,
      h("details", { class: "hint-more" }, h("summary", { text: "What's on the screen?" }),
        h("dl", {}, LEGEND.flatMap(([term, text]) => [h("dt", { text: term }), h("dd", { text })]))),
      h("details", { class: "hint-more" }, h("summary", { text: "What is estimated here?" }),
        h("ul", {}, ESTIMATES.map((text) => h("li", { text })))),
      h("details", { class: "hint-more" }, h("summary", { text: "Guided lessons" }),
        h("ul", {}, LESSONS.map(([id, title]) => h("li", {}, h("a", { href: `#simulate/${id}`, text: title }))))));
    this.stateKey = "";
  }

  /* Helpers the demos use: press a control visibly while sending its events. */
  light(selector, on) { this.api.root.querySelectorAll(selector).forEach((node) => node.classList.toggle("is-demo", on)); }
  key(id, channel, op, value = 0) { this.api.engine.key(id, channel, op, value); }
  player(action, deck, value) { this.api.engine.player(action, deck, value); }
  async press(selector, fn) { this.light(selector, true); fn(); await wait(PRESS_MS); this.light(selector, false); }
  async tap(selector, id, channel) {
    this.light(selector, true);
    this.key(id, channel, OP.DOWN);
    await wait(TAP_MS);
    this.key(id, channel, OP.UP);
    this.light(selector, false);
    await wait(TAP_GAP_MS);
  }

  async demo(gesture) {
    if (this.busy) return;
    this.busy = true;
    this.element.classList.add("is-busy");
    try { await gesture.run(this); } finally { this.busy = false; this.element.classList.remove("is-busy"); }
  }

  /** Refresh from a snapshot (a few times a second). Rebuilds only on change. */
  update(snapshot) {
    const { menu, modules, mode } = snapshot;
    const key = [mode, menu.overlay, menu.page, menu.label, menu.value, menu.editing, snapshot.settings.colorFxOn, Object.values(modules).join(""), snapshot.notSimulated.join()].join("|");
    if (key === this.stateKey) return;
    this.stateKey = key;
    this.now.replaceChildren(...this.describe(snapshot));
    if (mode === "stock") {
      this.list.replaceChildren(h("li", { class: "is-off", text: "STOCK is running: the player as shipped, no mods. Switch to MODS to try these." }));
      this.others.replaceChildren();
      return;
    }
    this.list.replaceChildren(...GESTURES.filter((gesture) => gesture.module in modules).map((gesture) => {
      const on = (!gesture.module || modules[gesture.module]) && (gesture.module !== "colorfx" || snapshot.settings.colorFxOn);
      return h("li", { class: on ? "" : "is-off" },
        h("strong", { text: gesture.title }),
        h("span", { text: on ? gesture.how : `Off in this RRMODS.txt (${gesture.module}). Turn it on in Configure.` }),
        on && gesture.run ? h("button", { type: "button", class: "hint-show", text: "Show me", onclick: () => this.demo(gesture) }) : null,
        on && gesture.lesson ? h("a", { class: "hint-show", href: `#simulate/${gesture.lesson}`, text: "Lesson" }) : null);
    }));
    const others = otherModules(modules, this.api.engine.menu.about, snapshot.notSimulated);
    this.others.replaceChildren(...(others.length ? [h("h3", { text: "Also running" }),
      h("ul", { class: "hint-list" }, others.map(({ name, text }) => h("li", {}, h("strong", { text: name }), h("span", { text }))))] : []));
  }

  describe({ menu, mode }) {
    if (mode === "stock") return [h("p", { text: "This is the player without RRMODS. Switch to MODS above to see what changes on the same decks." })];
    if (menu.overlay === "menu" && menu.page === "main") {
      return [
        h("h3", { text: "You're in the MODS menu" }),
        h("p", { text: menu.editing ? "Turn the selector to choose a value, then PUSH to apply it." : "Turn the selector to move. PUSH changes the highlighted row. BACK closes the menu." }),
        h("p", { class: "hint-row" }, h("strong", { text: `${menu.label}: ${menu.value || "›"}` }), ` ${ROW_HELP[menu.label] ?? unknownRowHelp(menu.label, this.api.engine.menu.about)}`),
      ];
    }
    if (menu.overlay === "menu") return [h("h3", { text: `MODS menu · ${menu.page}` }), h("p", { text: "Turn to move, PUSH to change, BACK goes up a level." })];
    if (menu.overlay === "browser") return [h("h3", { text: "You're in the MODS browser" }), h("p", { text: "Turn to move, PUSH opens, BACK goes up. LOAD 1 or LOAD 2 loads the highlighted track onto a paused deck." })];
    return [h("h3", { text: "Try it" }),
      h("p", { text: "Use the panel like the player: click buttons, drag the jog and knobs, scroll over the selector." }),
      h("p", { text: "On this screen, turning the selector zooms both waveforms. Holding it for a second switches ZOOM and GRID ADJUST (grid adjust is not simulated)." }),
      h("p", { class: "hint-tip" }, h("kbd", { text: "Shift" }), " on your keyboard holds SHIFT while you click. For other pairs, switch on ", h("strong", { text: "HOLD" }), ": a clicked button stays down until you click it again.")];
  }
}
