/* The simulated XDJ-RR running RRMODS, on a virtual clock.
 *
 * Firmware key events go to RRMODS' own C code first (menu-host.js), through the
 * key stream it hooks on the unit; what no module keeps goes on to the player.
 * The player's mixer section (Beat FX, Color FX, mic and AUX) is C too
 * (wasm/player_fx.c), because RRMODS patches it. The decks are JavaScript
 * (deck.js, pads.js): their state is pushed to the C before every call, and
 * what RRMODS did to them is taken over after it. Controls without a known
 * firmware key ID (PLAY, CUE, TEMPO, SYNC, loops) drive the decks directly.
 * Deterministic: the clock moves in fixed steps of STEP_MS, whatever the page's
 * frame rate, so the same inputs at the same virtual times give the same state.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { KEY, OP, keyName } from "./input.js";
import { MENU_TICK_MS, ModuleFault } from "./menu-host.js";
import * as Deck from "./deck.js";
import * as Pads from "./pads.js";
import { loaderSettings, withModules, beatFxRequest } from "./loader.js";
import { otherModules } from "./module-notes.js";
import { FX_BEATS, FX_CHANNEL_NAMES, PANEL, PANEL_MAX, PANEL_SEND } from "./switches.js";
import { SAMPLE_LIBRARY } from "./library.js";
import { explainKey, explainAction, explainHold } from "./explain.js";

/* How long a press is held before something happens, in ms. */
export const HOLD_MS = Object.freeze({
  player: 330,        /* the player sends HOLD: 330 ms is menu.c's figure for MENU; ESTIMATE for the other keys */
  colorBank: 1000,    /* a Color FX button picks its bank (colorfx.c BANK_HOLD_MS): for the demo only */
  beatChord: 1200,    /* both Beat arrows start or confirm the Beat FX choice (rrfx.c HOLD_MS): for the demo only */
  stock: 1000,        /* the player's own long presses: "over 1 second" (manual p.12-18) */
});

/* Waveform zoom, in waveform entries per screen column: powers of two. The
 * manual does not say which way zooms in; Studio zooms in clockwise. */
const ZOOM = Object.freeze({ min: 1, max: 16, start: 2 });

/* The pad-mode buttons, in panel order, and the firmware keys they send. */
export const PAD_MODE_KEYS = Object.freeze({
  "hot-cue": KEY.HOT_CUE, "beat-loop": KEY.BEAT_LOOP, "slip-loop": KEY.SLIP_LOOP, "beat-jump": KEY.BEAT_JUMP,
});
const PAD_MODE_OF_KEY = Object.fromEntries(Object.entries(PAD_MODE_KEYS).map(([mode, key]) => [key, mode]));
const PAD_LED = 17;                  /* Pad1-Pad4 = 17-20 (rrm.h) */
const MODE_LED = Object.freeze({ "hot-cue": 13, "beat-loop": 14, "slip-loop": 15, "beat-jump": 16 });

/* The mixer section's key IDs: 0x44.. (AUX, Beat FX) and 0x50.. (Color FX). */
const isMixerKey = (id) => id >> 8 === 0x44 || id >> 8 === 0x50;
/* Controls without a key ID that also have a long press (manual p.13, 16, 17). */
const LONG_PRESS = new Set(["time-mode", "sync", "loop-in"]);
const MAX_EVENTS = 2000;
const STEP_MS = 5;                   /* the decks move this often; the C code runs every MENU_TICK_MS, three steps */

/* Info's sample CPU (% of one core), load and RAM in MB: Studio cannot measure
 * a player. Where the defaults come from: "files" in wasm/host.c. */
export const SAMPLE_STATS = Object.freeze({ cpu: 95, load: 1, freeMB: 200, cacheMB: 100 });
export const SAMPLE_NOTE = "CPU, load and RAM here are sample values. Studio cannot measure a player.";

export class StudioEngine {
  /** menu: a StudioMenu (menu-host.js). */
  constructor(menu) {
    this.mode = "mods";
    this.stats = { ...SAMPLE_STATS };
    this.listeners = new Set();
    this.setMenu(menu);
    this.reset();
  }

  /** Run on this StudioMenu (e.g. a fresh build of the C code). Call reset() next. */
  setMenu(menu) {
    this.menu = menu;
    this.menu.player = {
      beatJump: (deck, beats) => this._jumped(deck, beats),
      setPosition: (deck, ms) => Deck.seek(this.decks[deck], ms),
      loaded: (deck, trackId) => this._loaded(deck, trackId),
    };
  }

  /**
   * Start over: a fresh boot with this RRMODS.txt text. modules: switch some on
   * (1) or off (0) whatever the file says; mode: "mods" or "stock"; stats:
   * Info's sample numbers.
   */
  reset({ config = this.configText ?? "", modules = this.overrides ?? {}, stats = null, mode = this.mode } = {}) {
    this.configText = config;
    this.overrides = { ...modules };
    this.mode = mode;
    if (stats) this.stats = { ...SAMPLE_STATS, ...stats };
    this.time = 0;
    this.owed = 0;                     /* real time not yet stepped: less than STEP_MS */
    this.timing = { stepMs: 0, menuMs: 0 };
    this.events = [];
    this.pressed = new Map();          // `${id}:${ch}` -> { id, ch, at, held, holdSent }
    this.longPress = new Map();        // `${action}:${deck}` -> { action, deck, at, done }
    this.activeDeck = 0;
    this.masterDeck = 0;
    this.autoCue = true;               /* ESTIMATE: the manual does not give the setting a new player has */
    this.zoom = ZOOM.start;
    this.knobMode = "zoom";            /* the play screen's rotary selector: "zoom" or "grid" (GRID ADJUST) */
    this.decks = [Deck.createDeck(), Deck.createDeck()];
    Deck.loadTrack(this.decks[0], SAMPLE_LIBRARY.tracks[2], { playing: true });
    Deck.loadTrack(this.decks[1], SAMPLE_LIBRARY.tracks[4]);
    this.panel = { ...PANEL };
    this.panelChanges = (this.panelChanges ?? 0) + 1;      /* the drawn switches and knobs follow (controller.js) */
    this._boot();
    this.emit("reset", {});
    return this;
  }

  get stock() { return this.mode === "stock"; }

  /* Start the C code: MODS boots RRMODS.txt as the loader hands it over;
   * STOCK is the player as shipped, so RRMODS is not loaded at all. The decks
   * and the panel stay as they are. */
  _boot() {
    const settings = withModules(loaderSettings(this.configText), this.overrides);
    this.pressed.clear();
    this.longPress.clear();
    this.shift = [false, false, false];
    this.stopped = null;
    this.menu.start({ config: settings, request: beatFxRequest(settings, this.menu.rrfxNames), library: SAMPLE_LIBRARY, now: this.time, stats: this.stats, stock: this.stock });
    this.decks.forEach((deck, index) => this._deckLoaded(index, deck.track));
    this._toC();
    for (const [name, send] of Object.entries(PANEL_SEND)) if (this.panel[name] !== PANEL[name]) this._call(() => send(this.menu, this.panel[name]));
    for (const [name, key] of [["level", KEY.LEVEL_DEPTH], ["aux", KEY.AUX_LEVEL]]) {
      if (this.panel[name] !== PANEL[name]) this._call(() => this.menu.key(key, 0, OP.ABSOLUTE, this.panel[name]));
    }
    this._fromC();
  }

  /** Switch between the stock player and RRMODS, keeping the decks where they are. */
  setMode(mode) {
    const next = mode === "stock" ? "stock" : "mods";
    if (next === this.mode) return;
    this.releaseAll();
    this.mode = next;
    this._boot();
    this.emit("mode", { mode: next });
  }

  /** Let go of everything still pressed (focus lost, the page left). */
  releaseAll() {
    for (const deck of [0, 1]) { if (this.decks[deck].cuePreview) this.player("cue-up", deck); if (this.decks[deck].scan) this.player("search", deck, 0); }
    for (const { action, deck } of [...this.longPress.values()]) this.player("release", deck, action);
    for (const { id, ch } of [...this.pressed.values()]) this.key(id, ch, OP.CANCEL);
  }

  /**
   * Change Info's sample CPU, load and RAM (Developer tools). Kept across
   * reboots; an input, so recordings replay it at the same virtual time.
   */
  setStats(values) {
    const changed = Object.fromEntries(Object.entries(values).filter(([name, value]) => name in SAMPLE_STATS && Number.isFinite(value) && value >= 0));
    Object.assign(this.stats, changed);
    this.menu.setStats(changed);
    this.emit("stats", changed);
  }

  on(listener) { this.listeners.add(listener); return () => this.listeners.delete(listener); }

  emit(type, data = {}) {
    const event = { type, time: this.time, ...data };
    this.events.push(event);
    if (this.events.length > MAX_EVENTS) this.events.splice(0, this.events.length - MAX_EVENTS);
    for (const listener of this.listeners) listener(event);
  }

  drainEvents() { const out = this.events; this.events = []; return out; }

  get settings() { return this.menu.settings(); }

  /* ------------------------- to and from the C code ------------------------ */
  _toC() {
    const master = this.decks[this.masterDeck];
    this.menu.masterDeck(this.masterDeck);
    this.decks.forEach((deck, index) => this.menu.deck(index, Deck.deckForC(deck, master)));
  }

  _fromC() {
    this.decks.forEach((deck, index) => {
      const state = this.menu.deckState(index);
      Deck.applyEngine(deck, state, state.brake ? this.menu.brakeMs(state.brake) : 0);
      /* stemctl puts the pad mode and the beat loop page back after its long press */
      if (state.pad !== undefined && deck.padMode === "beat-loop" && (state.pad & 255) !== 2) {
        deck.pages["beat-loop"] = (state.pad >> 8) + 1;
        deck.padMode = { 0: "hot-cue", 1: "hot-cue", 3: "slip-loop", 4: "beat-jump" }[state.pad & 255] ?? "hot-cue";
      }
    });
  }

  /* A call into RRMODS. When its code needs something Studio does not have, the
   * module is left out (it still shows as ON) and RRMODS starts again; the
   * decks play on. A fault nobody can be named for falls on the modules Studio
   * has never heard of, as the likely cause. */
  _call(call) {
    try { return call(); } catch (error) {
      if (!(error instanceof ModuleFault)) throw error;
      const { menu } = this;
      const suspects = (error.module ? [error.module] : otherModules(menu.moduleStates(), {}).map((other) => other.name)).filter((name) => !menu.blocked.has(name) && !menu.notSimulated().includes(name));
      if (!suspects.length) { this.stopped = error.message; this.mode = "stock"; this.emit("explain", { text: `${error.message}. Studio went on as STOCK. Reboot to try again.` }); }
      for (const name of suspects) menu.blocked.add(name);
      this._boot();
      if (suspects.length) this.emit("explain", { text: `${suspects.join(", ")}: Studio does not simulate this yet, so RRMODS started again without its code.` });
      return undefined;
    }
  }

  /* RRMODS' beat jump pages 3 and 4 (jump.c), through the player's own jump. */
  _jumped(index, beats) {
    const deck = this.decks[index];
    if (!Deck.jumpBeats(deck, beats)) return false;
    deck.last = `JUMP ${beats > 0 ? "+" : ""}${beats}`;
    this.emit("model", { what: `Deck ${index + 1} ${deck.last}` });
    return true;
  }

  _deckLoaded(index, track) {
    this.menu.loadDeck(index, track);
    this.menu.loadWave(index, this.decks[index].analysis);
  }

  /* The MODS browser loaded a track: the C side has its record already. */
  _loaded(index, trackId) {
    const track = SAMPLE_LIBRARY.tracks.find((item) => item.id === trackId);
    if (!track) return;
    Deck.loadTrack(this.decks[index], track);
    this.menu.loadWave(index, this.decks[index].analysis);
    this.emit("load", { deck: index + 1, title: track.title });
  }

  /** Load a sample track onto a deck without the browser (TRACK SEARCH, instant doubles). */
  load(index, trackId, options = {}) {
    const track = SAMPLE_LIBRARY.tracks.find((item) => item.id === trackId);
    if (!track) return;
    Deck.loadTrack(this.decks[index], track, options);
    this._deckLoaded(index, track);
    this.emit("load", { deck: index + 1, title: track.title });
  }

  /* ----------------------------- the clock ------------------------------ */
  /** Advance virtual time by ms, in whole steps (the rest waits for the next call). */
  step(ms) {
    const started = performance.now();
    let menuMs = 0;
    this.owed += Math.max(0, Number(ms) || 0);
    while (this.owed >= STEP_MS) {
      this.owed -= STEP_MS;
      this.time += STEP_MS;
      const master = this.decks[this.masterDeck];
      this.decks.forEach((deck, index) => { if (Deck.stepDeck(deck, STEP_MS, master)) this.menu.endReverse(index); });
      this._holds();
      if (this.time % MENU_TICK_MS) continue;
      const tick = performance.now();
      this._toC();
      this._call(() => this.menu.tick(this.time));
      this._fromC();
      menuMs += performance.now() - tick;
    }
    this.timing.stepMs = performance.now() - started;
    this.timing.menuMs = menuMs;
    for (const line of this.menu.drainLog()) this.emit("log", { line });
    for (const shot of this.menu.takeScreenshots()) this.emit("screenshot", shot);
  }

  _holds() {
    for (const press of [...this.pressed.values()]) {
      const held = this.time - press.at;
      /* No HOLD for a press RRMODS kept (input.h), nor for the mixer section:
       * rrfx.c and colorfx.c take any later event as the release, and their
       * 1 s holds work on the unit. */
      if (!press.holdSent && !press.held && !isMixerKey(press.id) && held >= HOLD_MS.player) {
        press.holdSent = true;
        this.key(press.id, press.ch, OP.HOLD, 0, { auto: true });
      }
      if (press.held || press.longSent || held < HOLD_MS.stock) continue;
      press.longSent = true;
      if (press.id === KEY.KNOB) this._toggleKnobMode();
      const text = explainHold(press.id, this);
      if (text) this.emit("explain", { text });
    }
    for (const press of this.longPress.values()) {
      if (press.done || this.time - press.at < HOLD_MS.stock) continue;
      press.done = true;
      this._longPress(press.action, press.deck);
    }
  }

  /* ---------------------------- firmware keys --------------------------- */
  /**
   * One key event as uif::IKeyManager::onKey delivers it. Returns true when
   * RRMODS kept it from the player. auto marks the HOLD the player itself
   * sends, so a recording does not replay it twice.
   */
  key(id, channel = 0, op = OP.DOWN, value = 0, { auto = false } = {}) {
    if (id === KEY.SHIFT && (channel === 1 || channel === 2)) this.shift[channel] = op === OP.DOWN || op === OP.HOLD;
    if (id === KEY.LEVEL_DEPTH && op === OP.ABSOLUTE) this.panel.level = value;
    if (id === KEY.AUX_LEVEL && op === OP.ABSOLUTE) this.panel.aux = value;
    const shifted = this._shifted(isMixerKey(id) ? 0 : channel);
    this._toC();
    const held = Boolean(this._call(() => this.menu.key(id, channel, op, value)));
    this._fromC();
    const token = `${id}:${channel}`;
    if (op === OP.DOWN) this.pressed.set(token, { id, ch: channel, at: this.time, held, holdSent: false });
    if (op === OP.UP || op === OP.CANCEL) this.pressed.delete(token);
    this.emit("key", { id, name: keyName(id), channel, op, value, held, ...(auto ? { auto } : {}) });
    if (!held) this._player(id, channel, op, value);
    if (!held || id === KEY.AUX_LEVEL || id === KEY.TAG_LIST) {
      const text = explainKey(id, { engine: this, shifted, op, channel });
      if (text) this.emit("explain", { text });
    }
    this._toC();
    return held;
  }

  /** Tap a key: DOWN then UP at the same virtual time. */
  tap(id, channel = 0) { this.key(id, channel, OP.DOWN); this.key(id, channel, OP.UP); }

  _shifted(channel) { return channel ? this.shift[channel] : this.shift[1] || this.shift[2]; }

  /* What the player's decks and screen do with a key RRMODS left alone. Its
   * mixer section had the key already (wasm/player_fx.c). */
  _player(id, ch, op, value) {
    const deck = this.decks[ch - 1];
    const down = op === OP.DOWN;
    if (id === KEY.KNOB && op === OP.TURN) return this._turnKnob(value);
    if (!deck) return undefined;
    if (id === KEY.JOG && op === OP.TURN) return Deck.jog(deck, value);
    if (id === KEY.JOG_TOUCH && (down || op === OP.UP || op === OP.CANCEL)) return Deck.jogTouch(deck, down);
    if (id === KEY.VINYL && down) return Deck.toggleVinyl(deck);
    if (id === KEY.CUE_MEMORY && down) return this._did(ch, Deck.storeCue(deck) ? "CUE stored" : "");
    if (id === KEY.CUE_DELETE && down) return this._did(ch, Deck.deleteCue(deck) ? "CUE deleted" : "");
    const mode = PAD_MODE_OF_KEY[id];
    if (mode && down) return Pads.setPadMode(deck, mode);
    if (id >= KEY.PAD1 && id <= KEY.PAD4 && (down || op === OP.UP || op === OP.CANCEL)) {
      this._did(ch, Pads.pad(deck, id - KEY.PAD1, down, { shift: this._shifted(ch) }));
    }
    return undefined;
  }

  _did(ch, what) {
    if (!what) return;
    this.decks[ch - 1].last = what;
    this.emit("model", { what: `Deck ${ch} ${what}` });
  }

  /* The stock play screen's rotary selector (manual p.18, item s), when no
   * MODS view took the turn: ZOOM zooms both waveforms; GRID ADJUST would
   * move the active deck's beat grid, which Studio does not model. */
  _turnKnob(detents) {
    if (!detents) return;
    if (this.knobMode === "grid") {
      this.emit("explain", { text: "GRID ADJUST: turning moves the active deck's beat grid on the player. Grid adjust is not simulated. Hold the selector 1 s for ZOOM." });
      return;
    }
    const exponent = Math.log2(this.zoom) - Math.sign(detents) * Math.min(Math.abs(detents), 4);
    const zoom = 2 ** Math.max(Math.log2(ZOOM.min), Math.min(Math.log2(ZOOM.max), Math.round(exponent)));
    if (zoom === this.zoom) return;
    this.zoom = zoom;
    this.emit("model", { what: `ZOOM ${this.zoom} entries per column` });
  }

  _toggleKnobMode() {
    this.knobMode = this.knobMode === "zoom" ? "grid" : "zoom";
    this.emit("explain", { text: this.knobMode === "grid"
      ? "GRID ADJUST mode: on the player, turning moves the beat grid. Grid adjust is not simulated. Hold the selector 1 s again for ZOOM."
      : "ZOOM mode: turn the selector to zoom both waveforms in or out." });
  }

  /* --------------------- controls without a firmware ID ------------------ */
  /**
   * Panel actions: play, cue, sync, master, tempo, loops, switches. "release"
   * (value: the action) ends a press of a control that also has a long press.
   */
  player(action, index = 0, value) {
    const deck = this.decks[index];
    const master = this.decks[this.masterDeck];
    if (LONG_PRESS.has(action)) this.longPress.set(`${action}:${index}`, { action, deck: index, at: this.time, done: false });
    switch (action) {
    case "play": Deck.play(deck); if (deck.playing && !master.playing) this.masterDeck = index; break;
    case "cue-down": Deck.cueDown(deck); break;
    case "cue-up": Deck.cueUp(deck); break;
    case "tempo": Deck.setTempo(deck, value); break;
    case "tempo-range": Deck.nextRange(deck); break;
    case "master-tempo": Deck.toggleMasterTempo(deck); break;
    case "sync": Deck.toggleSync(deck, master); break;
    case "master": this.masterDeck = index; break;
    case "loop-in": Deck.loopIn(deck); break;
    case "loop-out": Deck.loopOut(deck); break;
    case "reloop": Deck.reloopExit(deck); break;
    case "call": this._did(index + 1, Deck.callOrResize(deck, Number(value) < 0 ? -1 : 1)); break;
    case "quantize": this._shiftedDecks("quantize"); break;
    case "time-mode": break;                                            /* acts on release: its long press is AUTO CUE */
    case "deck-select": this.activeDeck = 1 - this.activeDeck; break;
    case "search": Deck.search(deck, Math.sign(Number(value))); break;   /* hold ◀◀ / ▶▶ */
    case "track-search": this._trackSearch(index, Math.sign(Number(value))); break;
    case "fx-on": this._toC(); this._call(() => this.menu.switch("on", 1)); break;
    case "release": {
      const press = this.longPress.get(`${value}:${index}`);
      this.longPress.delete(`${value}:${index}`);
      if (press && !press.done && value === "time-mode") this._shiftedDecks("elapsed");
      break;
    }
    default: {
      if (!(action in PANEL_SEND)) throw new RangeError(`Unknown player action ${action}`);
      this.panel[action] = Math.max(0, Math.min(PANEL_MAX[action], Math.round(Number(value)) || 0));
      this._toC();
      this._call(() => PANEL_SEND[action](this.menu, this.panel[action]));
    }
    }
    this.emit("player", { action, deck: index + 1, value });
    const text = explainAction(action, { engine: this, deck, value });
    if (text) this.emit("explain", { text });
    this._toC();
  }

  /* QUANTIZE and TIME MODE: both decks, or with SHIFT that deck alone (manual p.17). */
  _shiftedDecks(field) {
    const only = [0, 1].filter((index) => this.shift[index + 1]);
    const decks = only.length ? only : [0, 1];
    const next = !this.decks[decks[0]][field];
    for (const index of decks) this.decks[index][field] = next;
  }

  _longPress(action, index) {
    const deck = this.decks[index];
    if (action === "time-mode") {
      this.autoCue = !this.autoCue;
      this.emit("explain", { text: `AUTO CUE ${this.autoCue ? "on" : "off"}. It sets the cue at the first sound of a track. Studio's sample tracks have no silence to skip.` });
    }
    if (action === "loop-in") { Deck.fourBeatLoop(deck); this._did(index + 1, "LOOP 4 BEAT"); }
    if (action === "sync") {
      const other = this.decks[1 - index];
      if (!other.track) return;
      this.load(index, other.track.id, { playing: other.playing, positionMs: other.positionMs });
      deck.sync = true;
      this._did(index + 1, "INSTANT DOUBLES");
    }
  }

  /* TRACK SEARCH (manual p.12): back goes to the start of the track first, then
   * to the track before. The list ends where it ends. */
  _trackSearch(index, direction) {
    const deck = this.decks[index];
    if (!deck.track || (direction < 0 && !Deck.toStart(deck))) return;
    const list = SAMPLE_LIBRARY.tracks.filter((track) => track.source === deck.track.source);
    const next = list[list.findIndex((track) => track.id === deck.track.id) + direction];
    if (next) this.load(index, next.id, { playing: deck.playing });
  }

  /* -------------------------------- views ------------------------------- */
  fxView() {
    const fx = this.menu.fx();
    return {
      name: this.menu.rrfxNames[fx.shown] ?? "?",
      activeName: this.menu.rrfxNames[fx.type] ?? "?",
      type: fx.type, on: Boolean(fx.on), channel: FX_CHANNEL_NAMES[fx.channel] ?? "?",
      bpm: fx.bpm100 / 100, tapped: Boolean(fx.tapped),
      value: fx.isPercent ? String(fx.percent) : FX_BEATS[fx.button], unit: fx.isPercent ? "%" : "BEAT", ms: fx.isPercent ? null : fx.ms,
      between: Boolean(fx.between), quantize: Boolean(fx.quantize) && this.decks.some((deck) => deck.quantize), colorFx: fx.colorFx,
      level: fx.level, colorFxName: this.menu.colorFxName(fx.colorFx),
    };
  }

  /* A light as it is now: a blinking one is on for a period, then off for one. */
  _lit(light) { return Boolean(light?.on) && (!light.blinkMs || Math.floor(this.time / light.blinkMs) % 2 === 0); }

  /** What is lit on the panel. RRMODS' lights (pads, BEAT JUMP, Color FX) are the C code's. */
  lights() {
    return {
      decks: this.decks.map((deck, index) => {
        const stock = Pads.padLights(deck);
        return {
          modes: Object.fromEntries(Object.entries(MODE_LED).map(([mode, id]) => [mode, this._lit(this.menu.led(id, index + 1))])),
          pads: stock.map((light, pad) => {
            const led = this.menu.led(PAD_LED + pad, index + 1);
            return led ? this._lit(led) : this._lit({ on: Boolean(light), blinkMs: light === "blink" ? 250 : 0 });
          }),
        };
      }),
      colorFx: [41, 42, 43, 38].map((id) => this._lit(this.menu.led(id, 0))),      /* D.ECHO, PITCH, NOISE, FILTER (rrm.h) */
    };
  }

  /** Everything the play screen needs for one frame. */
  screenState() {
    const master = this.decks[this.masterDeck];
    return {
      decks: this.decks.map((deck, index) => ({ ...Deck.deckView(deck, master), key: deck.track ? this.menu.deckKey(index) : "" })),
      analyses: this.decks.map((deck) => deck.analysis),
      playheadLeft: this.menu.get("playheadLeft") > 0,
      waveform: this.menu.get("waveform"),                                /* -1 stock, 0 stock by choice, 1 3-band */
      zoom: this.zoom, knobMode: this.knobMode, autoCue: this.autoCue,
      activeDeck: this.activeDeck, masterDeck: this.masterDeck,
      fx: this.fxView(), time: this.time,
      stockScreen: this.menu.stockScreen(),
      overlay: this.menu.view(),
    };
  }

  /** Changes whenever the next frame would look different. */
  screenKey() {
    const parts = [this.menu.generation, this.menu.viewChanges, this.menu.stockScreen(), this.zoom, this.knobMode, this.autoCue, this.activeDeck, this.masterDeck,
      this.menu.get("playheadLeft"), this.menu.get("waveform"), JSON.stringify(this.menu.fx())];
    this.decks.forEach((deck, index) => parts.push(this.menu.deckKey(index), JSON.stringify({ ...deck, track: deck.track?.id, analysis: 0 })));
    if (this.decks.some((deck) => deck.track)) parts.push(Math.floor(this.time / 250));     /* blinking lights and flashing bars */
    return parts.join("|");
  }

  /** A JSON-friendly summary for lessons, the transcript and tests. */
  snapshot() {
    const menu = this.menu.state();
    const states = this.menu.moduleStates();
    const running = (name) => ({ colorfx: "colorFxOn", wave: "waveform", keys: "keyNotation" })[name];
    return {
      time: this.time, mode: this.mode,
      overlay: menu.overlay, menu,
      settings: this.settings, moduleStates: states,
      /* 1 = it works now. A dynamic module can be READY and work (colorfx = stock) or not (wave = off): ask it. */
      modules: Object.fromEntries(Object.entries(states).map(([name, state]) => [name, Number(running(name) ? state > 0 && this.menu.get(running(name)) >= 0 : state === 1)])),
      notSimulated: this.menu.notSimulated(),
      shift: [...this.shift], autoCue: this.autoCue, quantize: this.decks.every((deck) => deck.quantize), elapsed: this.decks.some((deck) => deck.elapsed),
      activeDeck: this.activeDeck, masterDeck: this.masterDeck, zoom: this.zoom, knobMode: this.knobMode,
      decks: this.decks.map((deck, index) => ({ ...Deck.deckView(deck, this.decks[this.masterDeck]), stems: this.menu.deckState(index).stems })),
      fx: this.fxView(), panel: { ...this.panel }, lights: this.lights(),
      stats: { ...this.stats },
    };
  }
}

export { KEY, OP, loaderSettings };
