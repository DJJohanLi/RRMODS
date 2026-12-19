/* RRMODS itself, compiled to WebAssembly (studio/wasm), on Studio's simulated
 * player. This wrapper only moves bytes: keys, panel switches, deck state and
 * virtual time in; the overlay plane, settings, lights and log lines out. All
 * RRMODS behaviour is the C code, and so is every table read here (modules,
 * settings, Beat FX names, brake times), so none of them can drift from it.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */

import { loadSampleLibrary } from "./browser-library.js";

export const MENU_WASM_URL = new URL("../wasm/menu.wasm", import.meta.url);

/* The menu thread on the device wakes every 15 ms (menu.c, menu_thread). */
export const MENU_TICK_MS = 15;
/* The C clock runs this far ahead of Studio's: RRMODS uses 0 for "no time". */
const CLOCK_OFFSET_MS = 1;

/* Settings that are on/off; -1 from the C (the module is not running) reads as off. */
const BOOLEAN_SETTINGS = ["beatFxOn", "colorFxOn", "waveform", "playheadLeft", "eq600", "slipAfterLoad", "needleLock", "browserMods"];
/* menu.c g_page: 0 main, 1 Info, 2 Deck settings, 3 Mixer. A page added later is "page 4" and so on. */
const PAGES = ["main", "info", "deck", "mixer", "settings"];
/* studio_switch (player_fx.c): the panel switches and knobs without a key ID. */
const SWITCH = { effect: 0, on: 1, channel: 2, aux: 3, mic: 4, micHigh: 5, micLow: 6 };
/* studio_fx (player_fx.c): what the Beat FX panel shows. */
const FX_FIELDS = ["shown", "type", "on", "button", "ms", "percent", "isPercent", "quantize", "channel", "bpm100", "tapped", "between", "level", "colorFx"];
/* studio_deck_state (player.c): what RRMODS set on a deck. */
const DECK_FIELDS = ["slip", "reverse", "brake", "brakeOnTouch", "brakeOnRelease"];
/* studio_stock_screen (player.c), with the names on the player's buttons. */
const STOCK_SCREENS = ["play", "BROWSE", "TAG LIST", "INFO", "UTILITY"];
const TRACK_LOADED = 18;             /* a deck's load record (decks.h): 18 loaded, 1 empty */
const TRACK_EMPTY = 1;
const PAGE = 65536;

/** A log line without the device prefix ("<ms> tid=<tid> "), as rrm_core.c's rrm_log writes it. */
export const logMessage = (line) => line.replace(/^-?\d+ tid=\d+ /, "");

const decoder = new TextDecoder();
const encoder = new TextEncoder();

/** RRMODS' code called something Studio's player does not have. module: its name, or null when unknown. */
export class ModuleFault extends Error {
  constructor(module, cause) {
    super(module ? `${module} needs something Studio does not have` : `RRMODS stopped: ${cause.message}`);
    this.module = module;
  }
}

/** Compile menu.wasm bytes once; every StudioMenu made from the module starts from pristine memory. */
export async function compileMenu(bytes) {
  return bytes instanceof WebAssembly.Module ? bytes : WebAssembly.compile(bytes);
}

/**
 * One running RRMODS. The C code calls back into Studio through `player`:
 *   beatJump(deck, beats) -> whether there was room, setPosition(deck, ms),
 *   loaded(deck, trackId): the browser loaded a track.
 * Screenshots RRMODS takes are collected and handed out by takeScreenshots().
 */
export async function createMenu(module) {
  let menu;
  const imports = {
    studio: {
      screenshot: (number) => menu._screenshots.push({ number }),
      beat_jump: (deck, beats) => (menu.player?.beatJump(deck, beats) ? 1 : 0),
      set_position: (deck, ms) => menu.player?.setPosition(deck, ms),
      brw_loaded: (deck, id) => menu.player?.loaded(deck, id >>> 0),
    },
  };
  const { exports: api } = await WebAssembly.instantiate(module, imports);
  menu = new StudioMenu(api);
  return menu;
}

/* The pages of memory that are not all zero, so a reboot need not keep 40 MB. */
function keepMemory(buffer) {
  const kept = [];
  for (let at = 0; at < buffer.byteLength; at += PAGE) {
    if (new Uint32Array(buffer, at, PAGE / 4).some((word) => word !== 0)) kept.push({ at, bytes: new Uint8Array(buffer, at, PAGE).slice() });
  }
  return kept;
}

export class StudioMenu {
  constructor(api) {
    this.api = api;
    this.player = null;
    this.generation = 0;
    this.blocked = new Set();        /* modules whose code Studio cannot run; they still start as ON */
    this._screenshots = [];
    this._pristine = keepMemory(api.memory.buffer);
    this._logSeen = 0;
    /* Constant tables in the C code, read once. */
    const list = (count, at) => Array.from({ length: count }, (_, index) => at(index));
    this.modules = list(api.studio_module_count(), (i) => this._string(api.studio_module_name(i)));
    this.settingNames = list(api.studio_setting_count(), (i) => this._string(api.studio_setting_name(i)));
    this.rrfxNames = list(9, (i) => this._string(api.studio_rrfx_name(i)));      /* 0 "?", then types 1-8 */
    this.brakeSteps = list(api.studio_brake_steps(), (i) => api.studio_brake_step(i));
    this.logCapacity = api.studio_log_capacity();
    /** What RRMODS.txt or modules.c says about each module, and whether it starts by default. */
    this.about = Object.fromEntries(this.modules.map((name, i) => [name, { text: this._string(api.studio_module_about(i)), default: api.studio_module_default(i) }]));
  }

  _bytes() { return new Uint8Array(this.api.memory.buffer); }

  _string(pointer) {
    const bytes = this._bytes();
    let end = pointer;
    while (bytes[end]) end += 1;
    return decoder.decode(bytes.subarray(pointer, end));
  }

  /* Write a NUL-terminated string into a C buffer of `capacity` bytes. */
  _write(pointer, text, capacity) {
    const bytes = encoder.encode(String(text));
    if (bytes.length >= capacity) throw new Error(`Text of ${bytes.length} bytes is larger than the ${capacity - 1} RRMODS reads`);
    const memory = this._bytes();
    memory.set(bytes, pointer);
    memory[pointer + bytes.length] = 0;
  }

  /* Run C code; a trap becomes a ModuleFault that names the module. */
  _run(call) {
    try { return call(); } catch (error) {
      if (!(error instanceof WebAssembly.RuntimeError)) throw error;
      throw new ModuleFault(this.modules[this.api.studio_fault()] ?? null, error);
    }
  }

  _restore() {
    const memory = this._bytes();
    memory.fill(0);
    for (const { at, bytes } of this._pristine) memory.set(bytes, at);
    this.generation += 1;            /* anything cached in WASM memory is gone */
    this._logSeen = 0;
    this._screenshots = [];
    for (const name of this.blocked) this.api.studio_block(this.modules.indexOf(name));
  }

  /**
   * Boot: the player from its just-loaded memory with `library` on its sticks,
   * then RRMODS with this RRMODS.txt text (as the loader hands it over). stock:
   * the player as shipped. request: a Beat FX type 1..8 to start with
   * (rrfx_select), 0 none. A module whose start needs something Studio does not
   * have is blocked and the boot starts over, so the others always run.
   */
  start({ config = "", request = 0, library = null, now = 0, stats = null, stock = false } = {}) {
    for (;;) {
      this._restore();
      if (library) loadSampleLibrary(this.api, this.api.memory, library);
      this._write(this.api.studio_config(), config, this.api.studio_config_size());
      this._write(this.api.studio_request(), request ? `${request}\n` : "", this.api.studio_request_size());
      if (stats) this.setStats(stats);
      try { this._run(() => this.api.studio_start(Math.floor(now) + CLOCK_OFFSET_MS, stock ? 1 : 0)); return; } catch (error) {
        if (!(error instanceof ModuleFault) || !error.module || this.blocked.has(error.module)) throw error;
        this.blocked.add(error.module);
      }
    }
  }

  /**
   * Info's sample numbers, served to menu.c as /proc files (wasm/host.c):
   * { cpu: % of one core, load: 1-minute load, freeMB, cacheMB }. Missing
   * fields keep their value. Studio cannot measure a player.
   */
  setStats({ cpu, load, freeMB, cacheMB } = {}) {
    const whole = (value, scale = 1) => (Number.isFinite(value) && value >= 0 ? Math.min(2 ** 31 - 1, Math.round(value * scale)) : -1);
    this.api.studio_proc(whole(cpu), whole(load, 100), whole(freeMB), whole(cacheMB));
  }

  /** Info's lines as menu.c last formatted them (version, modules, CPU, load, RAM, see-through). */
  infoLines() {
    return Array.from({ length: this.api.studio_info_count() }, (_, index) => this._string(this.api.studio_info_line(index)));
  }

  /** A firmware key event. Returns true when RRMODS keeps it from the player. */
  key(id, channel, op, value = 0) {
    return this._run(() => this.api.studio_key(id >>> 0, channel >>> 0, op >>> 0, value | 0)) === 1;
  }

  /** A panel switch or knob without a key ID (see SWITCH). */
  switch(name, value) { this._run(() => this.api.studio_switch(SWITCH[name], value | 0)); }

  /** One pass of every RRMODS thread that is due at virtual time `now` (ms), then the panel and screen. */
  tick(now) { this._run(() => this.api.studio_tick(Math.floor(now) + CLOCK_OFFSET_MS)); }

  /* -------------------------------- decks ------------------------------- */
  /** Where Studio's deck is now (sim/deck.js deckForC). */
  deck(index, d) {
    this.api.studio_deck(index, d.playing ? 1 : 0, d.ms, d.totalMs, d.bpm, d.loop ? 1 : 0, d.padMode, d.jumpPage, d.loopPage, d.slipping ? 1 : 0);
    this.api.studio_deck_track(index, d.trackBpm, d.firstBeatMs, d.cueMs);
  }

  masterDeck(index) { this.api.studio_master_deck(index); }

  /** A track put on a deck without the browser, or null for an empty deck. */
  loadDeck(index, track) { this._run(() => this.api.studio_deck_load(index, track ? TRACK_LOADED : TRACK_EMPTY, track?.source ?? 0, track?.id ?? 0)); }

  /** The analysis of the track now on the deck, for both waveforms (tracks.js). */
  loadWave(index, analysis) {
    const count = analysis?.count ?? 0;
    const pointer = this.api.studio_wave_bands(index, count);
    if (count) this._bytes().set(analysis.bands, pointer);
    this.api.studio_wave_ready(index, count);
    this.api.studio_wave_changed(index);
  }

  /** What RRMODS set on the deck: slip, reverse, brake value and when it applies, its beat jump page (0 = stock). */
  deckState(index) {
    const state = Object.fromEntries(DECK_FIELDS.map((name, what) => [name, this.api.studio_deck_state(index, what)]));
    return { ...state, jumpPage: this.api.studio_jump_page(index), stems: this.api.studio_stems(index), pad: this.api.studio_deck_pad_mode(index) };
  }

  /** The stock screen a key opened: "play", or one Studio does not draw. */
  stockScreen() { return STOCK_SCREENS[this.api.studio_stock_screen()]; }

  endReverse(index) { this.api.studio_deck_end_reverse(index); }

  /** The key text on the play screen, as keys.c writes it. */
  deckKey(index) { return this._string(this.api.studio_deck_key(index)); }

  /** Brake time in ms for a brake value 0..255, from the simulated player's table. */
  brakeMs(value) { return this.api.studio_vsa_ms(value); }

  /** An LED: null when nobody sets it, else { on, blinkMs }. channel 0 = mixer. */
  led(id, channel) {
    const state = this.api.studio_led(id, channel);
    return state < 0 ? null : { on: (state & 255) !== 0, blinkMs: (state & 255) === 2 ? state >> 8 : 0 };
  }

  /* -------------------------------- views ------------------------------- */
  fx() { return Object.fromEntries(FX_FIELDS.map((name, what) => [name, this.api.studio_fx(what)])); }

  colorFxName(slot) {
    const pointer = this.api.studio_color_fx_name?.(slot);
    return pointer ? this._string(pointer) : "";
  }

  /** Screenshots RRMODS took since the last call ({ number }: shot-N.raw). */
  takeScreenshots() { const shots = this._screenshots; this._screenshots = []; return shots; }

  /** Goes up whenever the overlay plane may have changed. */
  get viewChanges() { return this.api.studio_view_changes(); }

  /** The overlay plane, or null. pixels is a copy: it survives later calls and memory growth. */
  view() {
    const { api } = this;
    if (!api.studio_view_on()) return null;
    const w = api.studio_view_w();
    const h = api.studio_view_h();
    return {
      name: this._string(api.studio_view_name()),
      x: api.studio_view_x(), y: api.studio_view_y(), w, h,
      alpha: api.studio_view_alpha(),
      pixels: new Uint16Array(api.memory.buffer, api.studio_view_px(), w * h).slice(),
    };
  }

  /** Each module: 1 ON, 2 READY (started, not wanted), 0 OFF, as the boot log says. */
  moduleStates() { return Object.fromEntries(this.modules.map((name, i) => [name, this.api.studio_module_state(i)])); }

  /** The modules that are ON but whose code Studio does not run. */
  notSimulated() { return this.modules.filter((_, i) => !this.api.studio_module_simulated(i)); }

  /** A setting as the module reports it: -1 while the module is not running. */
  get(name) { return this._run(() => this.api.studio_get(this._settingIndex(name))); }

  settings() {
    const values = Object.fromEntries(this.settingNames.map((name) => [name, this.get(name)]));
    for (const name of BOOLEAN_SETTINGS) values[name] = values[name] > 0;
    return values;
  }

  /** Change a setting through the module's own setter, as the menu does. False when the module refused. */
  set(name, value) { return this._run(() => this.api.studio_set(this._settingIndex(name), Number(value) | 0)) >= 0; }

  _settingIndex(name) {
    const index = this.settingNames.indexOf(name);
    if (index < 0) throw new RangeError(`Unknown menu setting ${name}`);
    return index;
  }

  /** The rows of a menu page (0 main, 2 Deck settings, 3 Mixer, 4 Settings), as menu.c prints them. */
  menuRows(page = 0) { return Array.from({ length: this.api.studio_menu_rows(page) }, (_, row) => this._string(this.api.studio_menu_label(page, row))); }

  /** What the menu shows, for lessons and the text transcript. */
  state() {
    const { api } = this;
    const open = Boolean(api.studio_menu_open());
    const row = api.studio_menu_row();
    const number = api.studio_menu_page();
    const page = PAGES[number] ?? `page ${number + 1}`;
    return {
      open,
      overlay: open ? (api.studio_menu_mode() ? "browser" : "menu") : api.studio_view_on() ? this._string(api.studio_view_name()) : "none",
      page,
      row,
      label: this._string(api.studio_menu_label(number, row)),
      value: this._string(api.studio_menu_page_value(number, row)),
      editing: Boolean(api.studio_menu_editing()),
      choice: api.studio_menu_choice(),
      ...(open && page === "info" ? { info: this.infoLines() } : {}),
    };
  }

  /** New log lines since the last call, in rrmods_log.txt form (the C ring keeps the latest logCapacity). */
  drainLog() {
    const { api } = this;
    const count = api.studio_log_count();
    const first = Math.max(this._logSeen, count - this.logCapacity);
    const lines = [];
    for (let index = first; index < count; index += 1) lines.push(this._string(api.studio_log_line(index)));
    this._logSeen = count;
    return lines;
  }
}
