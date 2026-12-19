/* RRMODS Studio simulator: mounts the XDJ-RR panel, its play screen and the
 * tools (toolbar, Hints, Performance, Developer tools) into a container, runs
 * the frame loop on the virtual clock, and handles keyboard shortcuts and the
 * local development rebuild. Everything runs locally. It draws only while the
 * player is in view and something on it changed.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { compileMenu, createMenu, MENU_WASM_URL } from "./menu-host.js";
import { StudioEngine, KEY, OP, SAMPLE_NOTE } from "./engine.js";
import { Waveforms } from "./wave.js";
import { PlayScreen, WIDTH, HEIGHT } from "./screen.js";
import { Controls } from "./controls.js";
import { createController } from "./controller.js";
import { PerfPanel } from "./perf.js";
import { DevPanel } from "./dev-panel.js";
import { HintsPanel, openMenu } from "./hints.js";
import { LogPanel, LOG_STORAGE } from "./log-panel.js";
import { LiveEffects } from "./live-effects.js";
import { fitToWindow } from "./layout.js";
import { h, download } from "./dom.js";
import { recall, remember, forget } from "./storage.js";

const CSS_URLS = ["./simulator.css", "./panel.css"].map((file) => new URL(file, import.meta.url));
const MAX_STEP_MS = 100;          /* a frame never advances the clock more than this (a hidden tab) */
const SNAPSHOT_EVERY = 6;         /* frames between snapshots: lights, Hints, status, subscribers */
const PERF_EVERY = 15;            /* frames between Performance table repaints */
const EXPLAIN_MS = 2500;          /* an explanation stays in the status line this long */
const BUILD_POLL_MS = 2000;       /* local development: how often to look for a new build */
const HINTS_STORAGE = "rrmods-studio-hints";   /* "on" / "off" once the user chooses; layout.js decides before */

/** Forget what the simulator keeps in this browser: the Hints choice and the log strip's open state. */
export function clearSimulatorPreferences() {
  for (const key of [HINTS_STORAGE, LOG_STORAGE]) forget(key);
}

/* Keyboard: key -> [firmware key, channel]. Scoped to the simulator. */
const KEYBOARD = {
  m: [KEY.MENU, 0], b: [KEY.BROWSE, 0], i: [KEY.INFO, 0], t: [KEY.TAG_LIST, 0], Backspace: [KEY.BACK, 0],
  Enter: [KEY.KNOB, 0], "[": [KEY.BEAT_LEFT, 0], "]": [KEY.BEAT_RIGHT, 0], Shift: [KEY.SHIFT, 1],
  1: [KEY.PAD1, 1], 2: [KEY.PAD1 + 1, 1], 3: [KEY.PAD1 + 2, 1], 4: [KEY.PAD4, 1],
};
const PLAYER_KEYS = { z: ["play", 0], x: ["cue", 0], ",": ["play", 1], ".": ["cue", 1] };
/* The keyboard list under More: keep in step with KEYBOARD and PLAYER_KEYS. */
const SHORTCUTS = [
  ["Shift", "SHIFT (deck 1)"], ["M", "MENU"], ["B", "BROWSE"], ["I", "INFO"], ["T", "TAG LIST"], ["Backspace", "BACK"],
  ["↑ ↓ or scroll", "Rotary selector"], ["Enter", "Selector push"], ["[ ]", "BEAT ◀ ▶"], ["1-4", "Deck 1 pads"],
  ["Z / X", "Deck 1 PLAY / CUE"], [", / .", "Deck 2 PLAY / CUE"], ["H", "HOLD"], ["Alt + click", "Latch one button"],
  ["F", "Big screen"], ["Esc", "Leave Big screen"],
];

function ensureStyles() {
  for (const { href } of CSS_URLS) if (!document.querySelector(`link[href="${href}"]`)) document.head.append(h("link", { rel: "stylesheet", href }));
}

function savePng(canvas, name) {
  canvas.toBlob((blob) => { if (blob) download(name, blob); }, "image/png");
}

/* Fetch and compile menu.wasm. In local development (npm start) the server
 * builds it from this checkout and says where the build came from. */
async function fetchMenu() {
  const url = new URL(MENU_WASM_URL);
  if (new URL(location.href).searchParams.get("build") === "bundled") url.searchParams.set("build", "bundled");
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error(`menu.wasm unavailable (HTTP ${response.status})`);
  const bytes = await response.arrayBuffer();
  const status = response.headers.get("X-Studio-Menu");
  return { module: await compileMenu(bytes), etag: response.headers.get("ETag"), source: status === "bundled" ? "fallback" : status || "bundled" };
}

function describeBuild(source) {
  return { source: "C code: built from this checkout", previous: "C code: last good build (see terminal)", fallback: "C code: bundled fallback (see terminal)" }[source] || "C code: bundled build";
}

/**
 * Mount the simulator. Returns at once; the C code loads in the background
 * (api.ready). config is the RRMODS.txt text to boot with, or a promise of it.
 * followConfig: a URL to poll for RRMODS.txt changes in local development.
 * onOpenLog(text): optional; the log strip's "Open in Diagnose" calls it with
 * the session's log as rrmods_log.txt text. Without it the button is hidden.
 */
export function mountSimulator(container, { config = "", followConfig = null, onOpenLog = null } = {}) {
  ensureStyles();
  const root = h("div", { class: "sim", "data-layout": "full" });
  const status = h("p", { class: "sim-status", role: "status", "aria-live": "polite", text: "Loading the RRMODS C code…" });
  container.replaceChildren(root);
  root.append(status);
  const listeners = new Set();
  let engine, screen, controls, controller, perf, hints, log, stage, fit, device, hintsBox, hintsButton, perfBox, resizeObserver;
  let bigButton, fullscreenButton, liveEffects;
  const storedHints = recall(HINTS_STORAGE);
  let hintsChoice = storedHints === "on" ? true : storedHints === "off" ? false : "auto";
  let frame = 0, lastNow = null, running = true, active = true, destroyed = false;
  let explainText = "", explainUntil = 0;
  let configText = config;
  const shots = [];
  let inView = true, drawnKey = "", seen = null;

  const api = {
    root, container, listeners,
    get engine() { return engine; },
    ready: null,
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
    snapshot: () => engine?.snapshot(),
    /** The session's RRMODS log as rrmods_log.txt text. */
    logText: () => log?.text() ?? "",
    reset() { dropInput(); engine?.reset({ config: configText, modules: {} }); },
    /** Boot again with new RRMODS.txt text (Configure calls this). */
    applyConfig(text) {
      if (typeof text === "string") configText = text;
      followConfig = null;                     /* Configure owns the file from now on */
      dropInput();
      engine?.reset({ config: configText, modules: {} });
    },
    setActive(on) { if (!on) dropInput(); active = on; lastNow = null; },
    /** "full" (the whole player) or "big" (Big screen; "screen" is an older name for it). */
    setLayout(name) { setBig(name === "big" || name === "screen"); },
    /** Open the Hints panel for now (lessons put their steps at its top). */
    showHints() { if (hintsBox?.hidden) setHints(true, { keep: false }); },
    destroy() {
      destroyed = true;
      root.removeEventListener("pointerdown", onPointer, true);
      window.removeEventListener("keydown", onKey, true);
      window.removeEventListener("keyup", onKey, true);
      window.removeEventListener("blur", dropInput);
      window.removeEventListener("resize", layout);
      document.removeEventListener("visibilitychange", onVisibility);
      document.removeEventListener("fullscreenchange", onFullscreen);
      seen?.disconnect();
      resizeObserver?.disconnect();
      container.replaceChildren();
    },
  };

  const send = (input) => {
    if (!engine || engine.busy) return;
    if (input.kind === "key") engine.key(input.id, input.channel, input.op, input.value);
    else engine.player(input.action, input.deck, input.value);
  };

  /* Keyboard shortcuts: inside the simulator, or nowhere in particular (the
   * page body); never while typing in a field. */
  const pressed = new Map();          /* what the keyboard holds down: key name -> how to let it go */
  let clicked = null;                 /* the button the mouse pressed last: it keeps the focus, but Enter is PUSH, not that button again */
  const onPointer = (event) => { clicked = event.target.closest("button"); };
  function onKey(event) {
    const focus = document.activeElement;
    const released = event.key.length === 1 ? event.key.toLowerCase() : event.key;
    if (event.key === "Tab") clicked = null;                     /* from here on the focus is the keyboard's */
    if (pressed.has(released)) {                                 /* wherever the focus is by now */
      event.preventDefault();
      event.stopPropagation();
      if (event.type === "keydown") return;
      pressed.get(released)();
      pressed.delete(released);
      return;
    }
    if (!engine || engine.busy || !active || !(root.contains(focus) || focus === document.body || !focus) || event.target.matches("input:not([type=range]), textarea, select")) return;
    const down = event.type === "keydown";
    const name = event.key.length === 1 ? event.key.toLowerCase() : event.key;
    if (down && name === "h" && !event.repeat) { controls.setHold(!controls.hold); return; }
    const plain = !event.ctrlKey && !event.metaKey && !event.altKey;
    if (down && name === "f" && plain && !event.repeat) { setBig(root.dataset.layout !== "big"); return; }
    if (down && name === "Escape" && root.dataset.layout === "big") { setBig(false); return; }
    if ((name === "ArrowUp" || name === "ArrowDown") && down && !event.target.closest(".hw-knob, .hw-jog, .hw-encoder, input")) {
      event.preventDefault(); controller.encoder.turn(name === "ArrowDown" ? 1 : -1); return;
    }
    const player = PLAYER_KEYS[name];
    if (!down || event.repeat || pressed.has(name)) return;
    if (player) {
      event.preventDefault();
      engine.player(player[0] === "play" ? "play" : "cue-down", player[1]);
      if (player[0] === "cue") pressed.set(name, () => engine.player("cue-up", player[1]));
      return;
    }
    const mapped = KEYBOARD[name];
    const button = event.target.closest("button, a, summary");
    if (!mapped || (name === "Enter" && button && button !== clicked)) return;        /* reached with Tab: Enter presses it */
    event.preventDefault();
    event.stopPropagation();
    pressed.set(name, () => engine.key(mapped[0], mapped[1], OP.UP));
    engine.key(mapped[0], mapped[1], OP.DOWN);
  }

  /* Let go of everything: the window lost focus, the page was left, the player starts over. */
  function dropInput() {
    pressed.clear();
    controls?.releaseAll();
    if (engine && !engine.busy) engine.releaseAll();
  }
  function onVisibility() { if (document.hidden) dropInput(); lastNow = null; }

  /* The status line when nothing needs explaining. */
  function summary(snapshot) {
    const { menu } = snapshot;
    if (menu.overlay === "menu" && menu.page === "info") return `MODS menu · Info · ${SAMPLE_NOTE}`;
    if (menu.overlay === "menu") return menu.page === "main" ? `MODS menu · ${menu.label}: ${menu.value}${menu.editing ? " (editing)" : ""}` : `MODS menu · ${menu.page}`;
    if (menu.overlay === "browser") return "MODS browser";
    const d = snapshot.decks;
    return `${snapshot.mode === "stock" ? "STOCK" : "MODS"} · Deck 1 ${d[0].playing ? "playing" : "paused"} ${d[0].bpm.toFixed(1)} BPM · Deck 2 ${d[1].playing ? "playing" : "paused"} ${d[1].bpm.toFixed(1)} BPM`;
  }

  /* Scale the player to the window and place Hints and the log (layout.js). */
  function layout() {
    if (!stage) return;
    const wasHidden = hintsBox.hidden;
    fitToWindow({ root, stage, fit, device, canvas: screen.canvas, hintsBox, hintsButton, log }, hintsChoice);
    if (wasHidden && !hintsBox.hidden) hints.stateKey = "";      /* refresh on the next snapshot */
  }

  /* keep: the user's own choice (kept across visits), not a lesson's. */
  function setHints(open, { keep = true } = {}) {
    hintsChoice = open;
    if (keep) remember(HINTS_STORAGE, open ? "on" : "off");
    layout();
  }

  /* Big screen: the screen fills most of the window, the controls shrink around it. */
  function setBig(on) {
    if (!bigButton) return;
    root.dataset.layout = on ? "big" : "full";
    bigButton.setAttribute("aria-pressed", String(on));
    fullscreenButton.hidden = !on || !document.fullscreenEnabled;
    if (!on && document.fullscreenElement === root) document.exitFullscreen?.();
    layout();
  }

  function onFullscreen() {
    if (!fullscreenButton) return;
    fullscreenButton.textContent = document.fullscreenElement === root ? "Exit fullscreen" : "Fullscreen";
    layout();
  }

  function loop(now) {
    if (destroyed) return;
    requestAnimationFrame(loop);
    if (!engine || !active) { lastNow = null; return; }
    const dt = lastNow == null ? 0 : Math.min(MAX_STEP_MS, now - lastNow);
    lastNow = now;
    if (running && dt > 0 && !engine.busy) engine.step(dt);
    log.flush();
    /* Nothing new on the player, or it is scrolled out of view: keep the picture. */
    const key = inView ? engine.screenKey() : drawnKey;
    const drew = key !== drawnKey;
    if (drew) {
      drawnKey = key;
      screen.draw(engine.screenState());
      controller.spin(engine.decks);
      perf.record(screen.timing, engine.timing.menuMs, now);
    }
    if (shots.length) {                          /* RRMODS copies the screen as it is now (probe.c) */
      const { number } = shots.pop();
      shots.length = 0;
      if (!drew) screen.draw(engine.screenState());
      savePng(screen.canvas, `shot-${number}.png`);
    }
    if (frame++ % SNAPSHOT_EVERY === 0) {
      const snapshot = engine.snapshot();
      if (inView) controller.update(snapshot, engine.panelChanges);
      if (!liveEffects.element.hidden) liveEffects.update(snapshot);
      if (!hintsBox.hidden) hints.update(snapshot);
      const explaining = explainUntil > now;
      const text = explaining ? explainText : summary(snapshot);
      if (status.textContent !== text) { status.textContent = text; status.title = text; status.classList.toggle("is-explain", explaining); }
      for (const listener of listeners) listener(snapshot);
    }
    if (frame % PERF_EVERY === 0 && !perfBox.hidden) perf.render();
  }

  async function boot() {
    configText = await config;
    const build = await fetchMenu();
    const menu = await createMenu(build.module);
    engine = new StudioEngine(menu);
    engine.reset({ config: configText });
    engine.on((event) => {
      if (event.type === "screenshot") shots.push(event);
      if (event.type === "reset" || event.type === "mode") { controls?.forget(); pressed.clear(); drawnKey = ""; }
      if (event.type === "explain") { explainText = event.text; explainUntil = performance.now() + EXPLAIN_MS; }
      if (event.type === "key" && event.held) explainUntil = 0;
      if (event.type === "log") log.add(event.line);
    });
    const canvas = h("canvas", { class: "sim-screen", width: WIDTH, height: HEIGHT, role: "img", "aria-label": "XDJ-RR play screen with the RRMODS overlay" });
    screen = new PlayScreen(canvas, new Waveforms(menu));
    controls = new Controls(send);
    controller = createController(controls, canvas);
    perf = new PerfPanel(engine);
    const dev = new DevPanel(engine, root);
    hints = new HintsPanel(api);
    liveEffects = new LiveEffects();
    log = new LogPanel({ onOpenLog, onToggle: () => layout() });
    api.lessonSlot = hints.lessonSlot;
    const button = (text, attrs = {}) => h("button", { type: "button", class: "sim-button", text, ...attrs });

    /* MODS / STOCK: the same decks, with and without RRMODS. */
    const modeGroup = h("div", { class: "sim-mode", role: "radiogroup", "aria-label": "Player software" });
    const modeButton = (mode, label, title) => h("button", { type: "button", role: "radio", class: "sim-mode-pos", "data-mode": mode, title, text: label,
      "aria-checked": String(mode === "mods"), onclick: () => setMode(mode) });
    modeGroup.append(modeButton("mods", "MODS", "RRMODS running, with your RRMODS.txt"), modeButton("stock", "STOCK", "The player as shipped: no mods"));
    const openMenuButton = button("Open MODS menu", { title: "Presses SHIFT + MENU for you", onclick: () => hints.demo({ run: openMenu }) });
    function setMode(mode) {
      dropInput();
      engine.setMode(mode);
      showMode();
    }
    function showMode() {
      for (const node of modeGroup.children) node.setAttribute("aria-checked", String(node.dataset.mode === engine.mode));
      root.dataset.mode = engine.mode;
      openMenuButton.disabled = engine.mode === "stock";
    }
    engine.on(() => { if (root.dataset.mode !== engine.mode) showMode(); });      /* a replay, or RRMODS stopping, changes it too */
    api.setMode = setMode;
    root.dataset.mode = "mods";

    const hold = button("HOLD", { class: "sim-button sim-hold", "aria-pressed": "false", title: "HOLD (H): clicked buttons stay down until clicked again, so you can press two at once. For SHIFT you can also just hold Shift on your keyboard.",
      onclick: () => controls.setHold(!controls.hold) });
    controls.onHoldChange = (on) => { hold.setAttribute("aria-pressed", String(on)); root.classList.toggle("is-holding", on); };
    hintsButton = button("Hints", { "aria-expanded": "true", "aria-controls": "sim-hints", onclick: () => setHints(hintsBox.hidden) });
    bigButton = button("Big screen", { "aria-pressed": "false", title: "Big screen (F): a large screen with compact controls. Esc goes back.",
      onclick: () => setBig(root.dataset.layout !== "big") });
    fullscreenButton = button("Fullscreen", { class: "sim-button sim-fullscreen", hidden: true, title: "Use the whole display",
      onclick: () => (document.fullscreenElement === root ? document.exitFullscreen() : root.requestFullscreen?.())?.catch?.(() => {}) });

    const badge = h("span", { class: "sim-badge", text: describeBuild(build.source), title: "RRMODS' own C code, compiled to WebAssembly, on Studio's simulated player" });
    const clock = button("Pause clock", { onclick: () => { running = !running; clock.textContent = running ? "Pause clock" : "Run clock"; } });
    perfBox = h("div", { class: "sim-drawer" }, perf.element);
    perfBox.hidden = true;
    const devBox = h("div", { class: "sim-drawer" }, dev.element);
    devBox.hidden = true;
    const drawer = (box, label) => button(label, { onclick: () => {
      box.hidden = !box.hidden;
      more.open = false;
      if (!box.hidden) box.scrollIntoView({ behavior: "smooth", block: "start" });
    } });
    const more = h("details", { class: "sim-more" }, h("summary", { class: "sim-button", text: "More" }),
      h("div", { class: "sim-more-menu" },
        button("Screenshot", { onclick: () => savePng(canvas, `rrmods-studio-${Math.round(engine.time)}.png`) }),
        button("Reboot", { onclick: () => api.reset() }),
        clock,
        button("Live effects", { "aria-expanded": "true", onclick: (event) => {
          liveEffects.element.hidden = !liveEffects.element.hidden;
          event.currentTarget.setAttribute("aria-expanded", String(!liveEffects.element.hidden));
          more.open = false;
          layout();
        } }),
        drawer(perfBox, "Performance"), drawer(devBox, "Developer tools"),
        h("dl", { class: "sim-keys" }, h("dt", { text: "Keyboard" }), h("dd"),
          SHORTCUTS.flatMap(([key, what]) => [h("dt", { text: key }), h("dd", { text: what })])),
        ));
    const toolbar = h("div", { class: "sim-toolbar", role: "toolbar", "aria-label": "Emulator" },
      modeGroup, openMenuButton, hold, hintsButton, bigButton, fullscreenButton, status, more, badge);

    device = h("div", { class: "sim-device" }, controller.element);
    fit = h("div", { class: "sim-fit" }, device);
    hintsBox = hints.element;
    hintsBox.id = "sim-hints";
    stage = h("div", { class: "sim-stage" }, h("div", { class: "sim-main" }, fit, log.element), hintsBox);
    root.replaceChildren(toolbar, liveEffects.element, stage, perfBox, devBox);
    resizeObserver = new ResizeObserver(layout);
    resizeObserver.observe(stage);
    resizeObserver.observe(toolbar);
    resizeObserver.observe(liveEffects.element);
    window.addEventListener("resize", layout);
    window.addEventListener("blur", dropInput);
    document.addEventListener("visibilitychange", onVisibility);
    document.addEventListener("fullscreenchange", onFullscreen);
    seen = new IntersectionObserver(([entry]) => { inView = entry.isIntersecting; });
    seen.observe(device);
    layout();
    root.addEventListener("pointerdown", onPointer, true);
    window.addEventListener("keydown", onKey, true);             /* before the focused button's own handler */
    window.addEventListener("keyup", onKey, true);
    if (document.querySelector('meta[name="rrmods-studio-live-menu"]')?.content === "true") watchBuild(build.etag, badge);
    requestAnimationFrame(loop);
  }

  /* Local development: when the checkout's C build or its RRMODS.txt changes,
   * reboot onto it (the decks keep their tracks; the C code starts fresh). */
  function watchBuild(etag, badge) {
    let current = etag;
    let pending = false;
    const timer = setInterval(async () => {
      if (destroyed) { clearInterval(timer); return; }
      if (pending) return;
      pending = true;
      try {
        const configUrl = followConfig;
        if (configUrl) {
          const response = await fetch(configUrl, { cache: "no-store" });
          if (response.ok) {
            const text = await response.text();
            if (!destroyed && followConfig === configUrl && text !== configText) { configText = text; dropInput(); engine.reset({ config: configText, modules: {} }); }
          }
        }
        const head = await fetch(MENU_WASM_URL, { method: "HEAD", cache: "no-store" });
        if (destroyed) return;
        if (!head.ok) throw new Error(`WASM check failed (HTTP ${head.status})`);
        const status = head.headers.get("X-Studio-Menu");
        const source = status === "bundled" ? "fallback" : status || "bundled";
        if (badge.textContent !== describeBuild(source)) badge.textContent = describeBuild(source);
        badge.removeAttribute("title");
        if (head.headers.get("ETag") === current) return;
        const build = await fetchMenu();
        const menu = await createMenu(build.module);
        if (destroyed) return;
        dropInput();
        engine.setMenu(menu);
        screen.waveforms = new Waveforms(menu);
        engine.reset({ config: configText });
        current = build.etag;
        badge.textContent = `${describeBuild(build.source)} · reloaded`;
      } catch (error) { badge.textContent = "C code: last loaded build"; badge.title = error.message; }
      finally { pending = false; }
    }, BUILD_POLL_MS);
  }

  api.ready = boot().catch((error) => {
    root.replaceChildren(h("div", { class: "notice warning", role: "alert" },
      h("strong", { text: "The emulator could not start. " }),
      `Studio runs the RRMODS C code as WebAssembly, and it did not load: ${error.message}. Use a current browser served over http(s).`));
    throw error;
  });
  return api;
}

export default mountSimulator;
