/* RRMODS Studio: how Configure groups and explains settings. Pure data and
 * functions, no DOM, so Node tests can check that every key is shown once.
 * The schema itself (types, values, defaults) lives in config.js. */
import { SETTINGS_SCHEMA, COLOR_FX_BUTTONS, parseColorFxBank } from "./config.js";

/**
 * When a change reaches the player, in words a DJ uses. RRMODS runs from RAM:
 * the mods load at the first insertion after the player is switched on, and a
 * power cycle returns the player to stock. Never present a restart as a step.
 */
export const TIMING = Object.freeze({
  restart: "Applies the next time you switch on the player and insert the stick.",
  live: "Applies when you reinsert the stick.",
  insertion: "Applies each time you insert the stick.",
  conditional: "Applies when you reinsert the stick with no MODS screen open.",
  "on-open": "Applies the next time the menu opens.",
});

/** One plain sentence per setting, shown under its name. */
export const HELP = Object.freeze({
  rrfx: "Hold BEAT < and > for 1.2 s to pick any of the eight Beat FX.",
  fxtime: "Hold SHIFT and turn LEVEL/DEPTH to set any effect time.",
  colorfx: "Hold a Color FX button for 1 s to switch banks: DUB ECHO is bank 1, PITCH 2, NOISE 3, FILTER 4.",
  parameter: "With the AUX switch off, the AUX knob shapes each Color FX.",
  beatx: "Adds Backspin and Rev Roll to the MODS menu. Pick which one starts selected.",
  rrfx_select: "Selects a Beat FX each time you insert the stick.",

  wave: "Colour waveforms from rekordbox's 3-band analysis. Change it live in the MODS menu.",
  screen: "Lets you move the playhead left to see more of the track ahead.",
  slip: "SHIFT + MEMORY for slip, SHIFT + DELETE for reverse, SHIFT + AUX for vinyl brake.",
  jump: "Press BEAT JUMP again on page 2 for jumps of up to 128 beats.",
  stems: "Plays stems banks from the stick. Hold BEAT LOOP, then pads mute parts.",
  flac: "Plays FLAC files. Reinsert the music stick after the mods load.",
  wave_overview: "Draws the track overview in 3 bands too. Needs 3-band waveforms.",
  playhead: "Where the playhead starts. Change it live in the MODS menu.",
  slipkeep: "Starts with SLIP on after you load a track. The MODS menu has its own switch.",
  keys: "How key names are shown. Change it live in the MODS menu.",

  mixer: "DJM-600 style channel EQ, and Beat FX on the MIC and AUX channels.",
  fxeq: "With MIC off, the mic EQ knobs shape only the effects.",
  eqcurve: "DJM-600 boosts up to +12 dB, so watch the master level. Change it live in the MODS menu.",
  fxeq_low_hz: "40 to 2000 Hz. Must be below the high shelf.",
  fxeq_high_hz: "500 to 16000 Hz. Must be above the low shelf.",

  menu: "Open it with SHIFT + MENU. The load splash needs it.",
  splash: "Shows for 3 s once the mods have loaded.",
  browse: "Reads your rekordbox library for Screenshot and the MODS browser. It never writes.",
  menu_alpha: "255 is solid. Lower is more see-through. Applies the next time the menu opens.",
  browser: "Which browser BROWSE opens. The MODS browser needs the library reader.",

  cpu_log: "Writes CPU load to the log file on the stick.",
  debug: "Writes every key press to the log file on the stick.",
  stemprobe: "Captures data for stems research. Cannot run with stems playback on.",
  browse_fb0: "Bench use only. Leave blank so screenshots use /dev/fb0.",
});

/**
 * Groups in page order. `main` rows are visible at a glance; `more` rows sit
 * behind a per-group "More options" disclosure. `advanced` groups are
 * collapsed as a whole. Color FX banks are drawn by the panel under colorfx.
 */
export const CONFIG_GROUPS = Object.freeze([
  { id: "effects", title: "Effects", main: ["rrfx", "fxtime", "colorfx", "parameter"], more: ["beatx", "rrfx_select"] },
  {
    id: "decks", title: "Decks and waveforms",
    main: ["wave", "screen", "slip", "jump", "stems", "flac"],
    more: ["wave_overview", "playhead", "slipkeep", "keys"],
  },
  { id: "mixer", title: "Mixer", main: ["mixer", "fxeq"], more: ["eqcurve", "fxeq_low_hz", "fxeq_high_hz"] },
  { id: "browser", title: "Browser and menu", main: ["menu", "splash", "browse"], more: ["menu_alpha", "browser"] },
  {
    id: "advanced", title: "Advanced: diagnostics and research", advanced: true,
    note: "Leave these off unless you are collecting a bug report.",
    main: ["cpu_log", "debug", "stemprobe", "browse_fb0"], more: [],
  },
].map(Object.freeze));

/** The Color FX banks, with the button you hold to reach each one. */
export const COLOR_FX_BANKS = Object.freeze([
  { key: "colorfx", number: 1, button: "dubecho" },
  { key: "colorfx_bank2", number: 2, button: "pitch" },
  { key: "colorfx_bank3", number: 3, button: "noise" },
  { key: "colorfx_bank4", number: 4, button: "filter" },
].map(Object.freeze));
export const BANK_KEYS = Object.freeze(COLOR_FX_BANKS.map((bank) => bank.key));

const EFFECT_NAMES = Object.freeze({
  crush: "Crush", sweep: "Sweep", space: "Space", noiseplus: "Noise+", pitchplus: "Pitch+", jet: "Jet",
  gatecomp: "Gate comp", filterecho: "Filter echo", tremolo: "Tremolo", zip: "Zip",
  classicsweep: "Classic sweep", vowel: "Vowel",
});
const BUTTON_NAMES = Object.freeze({ dubecho: "Dub echo", pitch: "Pitch", noise: "Noise", filter: "Filter" });

export const effectName = (effect) => EFFECT_NAMES[effect] || effect;
export const buttonName = (button) => BUTTON_NAMES[button] || button;

/**
 * One line for a bank. Full banks list effects in button order (Dub echo,
 * Pitch, Noise, Filter); partial banks name the button for each effect.
 */
export function bankSummary(value, { primary = false } = {}) {
  const parsed = parseColorFxBank(value, { primary });
  if (!parsed.valid) return `Needs fixing: ${parsed.error}`;
  if (parsed.value === "off") return "Off";
  if (!parsed.entries.length) return "Stock";
  const names = COLOR_FX_BUTTONS.map((button) => parsed.assignments[button]);
  if (names.every((effect) => effect !== "stock")) return names.map(effectName).join(", ");
  return `${parsed.entries.map((entry) => `${effectName(entry.effect)} on ${buttonName(entry.button)}`).join(", ")}. Other buttons stock.`;
}

/** Text the Find box searches for one setting. */
export function searchText(key, groupTitle = "") {
  const spec = SETTINGS_SCHEMA[key];
  return [spec?.label, HELP[key], spec?.description, key, groupTitle].filter(Boolean).join(" ").toLowerCase();
}

/**
 * Optional hand-written extras for a setting's Details, used only where the
 * README and RRMODS.txt say nothing derivable. Every field is optional:
 * manual (README heading text), about, live[], controls[], needs[].
 */
export const DETAIL_EXTRAS = Object.freeze({
  browser: { manual: "MODS browser (experimental)" },
});

/** Group for a "# --- Section ---" header in RRMODS.txt, or "other". */
export function groupForSection(section) {
  const name = String(section || "").toLowerCase();
  if (/beat fx|color fx|colour fx|effect/.test(name)) return "effects";
  if (/deck|wave/.test(name)) return "decks";
  if (/mixer|eq/.test(name)) return "mixer";
  if (/menu|brows/.test(name)) return "browser";
  if (/log|diagnos|debug|research/.test(name)) return "advanced";
  return "other";
}

const ON_OFF = new Set(["on", "off", "yes", "no", "1", "0", "true", "false"]);
/** True when a raw value reads as an on/off switch to the core. */
export const isOnOffValue = (value) => ON_OFF.has(String(value ?? "").trim().toLowerCase());
export const isOn = (value) => ["on", "yes", "1", "true"].includes(String(value ?? "").trim().toLowerCase());

/**
 * What RRMODS.txt itself says about each key: the "# --- Section ---" it sits
 * under, the comment block above it, and whether that comment offers
 * "on / off". Commented-out examples such as "# keys = camelot" count as keys.
 * This lets a key added to the release file show up with its own help text
 * before Studio's overlay knows it. Returns Map(lowercase key -> note); value is
 * what the line sets, first is true for the key the comment sits right above.
 */
export function fileNotes(text) {
  const notes = new Map();
  let section = "";
  let block = [];
  let afterAssignment = false;
  let firstKey = "";
  for (const raw of String(text || "").split(/\r?\n/)) {
    const line = raw.trim();
    const header = /^#\s*-{2,}\s*(.*?)\s*-*$/.exec(line);
    if (header) {
      section = header[1];
      block = [];
      continue;
    }
    const live = /^([A-Za-z0-9_]+)\s*=\s*([^#]*)/.exec(line);
    // A commented-out example has a single-word value: "# rrfx_select = spiral".
    const example = /^#\s*([A-Za-z0-9_]+)\s*=\s*([A-Za-z0-9_.]*)\s*$/.exec(line);
    const match = live || example;
    if (match) {
      const key = match[1].toLowerCase();
      const comment = block.join(" ").replace(/\s+/g, " ").trim();
      // A comment covers the first key under it, and later keys it names or that
      // share that key's prefix (screen + playhead, colorfx + colorfx_bank2).
      if (!afterAssignment) firstKey = key;
      const covered = key === firstKey || key.startsWith(`${firstKey.split("_")[0]}_`)
        || new RegExp(`\\b${key}\\b`).test(comment.toLowerCase());
      const help = covered ? comment : "";
      if (!notes.has(key) || live) notes.set(key, { section, help, value: match[2].trim(), first: key === firstKey, example: !live });
      afterAssignment = true;
      continue;
    }
    if (!line) {
      block = [];
      afterAssignment = false;
    } else if (line.startsWith("#")) {
      if (afterAssignment) block = [];
      afterAssignment = false;
      const comment = line.replace(/^#+\s?/, "");
      if (comment) block.push(comment);
    }
  }
  return notes;
}

/**
 * Bench, probe and research switches in the C source that Configure leaves out
 * on purpose. Optional: a key in neither this list nor SETTINGS_SCHEMA shows up
 * by itself under Advanced (config-derived.js), and a file that sets a listed
 * one still shows it. Add a key here only to hide it.
 */
export const SOURCE_ONLY_MODULES = Object.freeze(["prof", "pmwatch", "observe", "ledtest", "slipprobe"]);
export const SOURCE_ONLY_KEYS = Object.freeze([
  "bfx_tail_ms", "browse_media", "browse_settle_ms", "cdjview_fps", "cdjview_unsafe", "cpu_log_ms", "cpu_proc", "jump_phase", "keys_live",
  "ledtest_speed", "menu_dump", "menu_fb", "mic_peaks", "needlelock", "playhead_column", "pmwatch_ms",
  "prof_stat_ms", "screen_stat_ms", "stemprobe_fast", "stemprobe_media", "stems_media", "stems_mix",
  "stems_mute", "stems_worker", "wave_media", "worker_cpu",
]);
