/* Hardware control primitives for the simulated XDJ-RR: buttons, knobs,
 * faders, switches, the rotary selector and the jog dial, with pointer, wheel
 * and keyboard input.
 *
 * HOLD: while hold mode is on, clicking a button latches it down; clicking it
 * again lets it go. That makes every two-button gesture (SHIFT + MENU, both
 * Beat arrows, SHIFT + a pad, a 1 s Color FX hold) possible with one pointer.
 *
 * Each control declares what it sends in its spec and reports through `send`:
 *   { key, channel }            -> { kind: "key", id, channel, op, value }    a firmware key event
 *   { down, up, action, deck }  -> { kind: "player", action, deck, value }   a control with no known key ID
 *   neither                     -> drawn only ("Visual only: not simulated")
 * `control` becomes data-control, the name lessons, hints and tests find it by.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { OP, hexId } from "./input.js";
import { h } from "../js/dom.js";

/* Knob travel: 0..1023 like the firmware's absolute controls, over 270 degrees. */
const KNOB_MAX = 1023;
const KNOB_CENTRE = 512;
const KNOB_STEP = 24;            /* one arrow key or wheel notch */
const KNOB_STEP_FAST = 128;      /* Shift + arrow */
const KNOB_DRAG = 4;             /* value per pixel dragged */
/* Degrees of rotation per step sent. */
const JOG_DEGREES = 3;           /* one jog pulse */
const SELECTOR_DEGREES = 15;     /* one rotary selector detent */
const JOG_KEY_PULSES = 4;        /* one arrow key or wheel notch on the jog */

/** What a control sends, for tooltips. */
function describe(spec) {
  if (spec.key != null) return `Firmware key ${hexId(spec.key)}${spec.channel ? ` ch ${spec.channel}` : ""}`;
  if (spec.action || spec.down) return "Studio player model (no firmware key ID known)";
  return "Visual only: not simulated";
}

/** data-fw: the key ID, "player" or "visual" (Developer tools outline these). */
function fwAttr(spec) {
  if (spec.key != null) return hexId(spec.key);
  return spec.action || spec.down ? "player" : "visual";
}

const tooltip = (spec) => `${spec.title || spec.label} · ${describe(spec)}`;

/**
 * Turn an element by dragging around its centre. Calls onSteps(n) with whole
 * steps of `degrees` each; ignores pointerdowns for which skip(event) is true.
 * keepFocus leaves the pointerdown's default (focus) alone.
 */
function rotaryDrag(element, degrees, onSteps, { skip = () => false, keepFocus = false } = {}) {
  let drag = null;
  element.addEventListener("pointerdown", (event) => {
    if (skip(event)) return;
    if (!keepFocus) event.preventDefault();
    const box = element.getBoundingClientRect();
    drag = { x: box.left + box.width / 2, y: box.top + box.height / 2, rest: 0 };
    drag.a = Math.atan2(event.clientY - drag.y, event.clientX - drag.x);
    element.setPointerCapture(event.pointerId);
  });
  element.addEventListener("pointermove", (event) => {
    if (!drag) return;
    const a = Math.atan2(event.clientY - drag.y, event.clientX - drag.x);
    let d = a - drag.a;
    if (d > Math.PI) d -= 2 * Math.PI;
    if (d < -Math.PI) d += 2 * Math.PI;
    drag.a = a;
    drag.rest += d * 180 / Math.PI / degrees;
    const steps = Math.trunc(drag.rest);
    drag.rest -= steps;
    if (steps) onSteps(steps);
  });
  const end = () => { drag = null; };
  element.addEventListener("pointerup", end);
  element.addEventListener("pointercancel", end);
}

export class Controls {
  constructor(send) {
    this.send = send;
    this.hold = false;
    this.latched = new Set();
    this.held = new Set();           /* pressed by the pointer or the keyboard right now */
    this.onHoldChange = null;
  }

  setHold(on) {
    this.hold = Boolean(on);
    if (!this.hold) this.releaseAll();
    this.onHoldChange?.(this.hold);
  }

  /** Let go of every latched and held control (HOLD off, focus lost, the page left, a mode switch). */
  releaseAll() {
    for (const node of [...this.latched]) this._release(node);
    for (const node of [...this.held]) this._up(node, true);
  }

  /** The player started over: nothing is pressed any more, and there is nothing to send. */
  forget() {
    for (const node of [...this.latched, ...this.held]) node.classList.remove("is-down", "is-latched");
    this.latched.clear();
    this.held.clear();
  }

  _down(node) {
    node.classList.add("is-down");
    if (!this.latched.has(node)) this.held.add(node);
    const spec = node._spec;
    if (spec.key != null) this.send({ kind: "key", id: spec.key, channel: spec.channel || 0, op: OP.DOWN, value: 0 });
    else if (spec.down) this.send({ kind: "player", action: spec.down, deck: spec.deck, value: spec.value });
  }

  _up(node, cancel = false) {
    if (!node.classList.contains("is-down")) return;      /* let go already (releaseAll) */
    node.classList.remove("is-down");
    this.held.delete(node);
    const spec = node._spec;
    if (spec.key != null) this.send({ kind: "key", id: spec.key, channel: spec.channel || 0, op: cancel ? OP.CANCEL : OP.UP, value: 0 });
    else if (spec.up) this.send({ kind: "player", action: spec.up, deck: spec.deck, value: spec.upValue ?? spec.value });
  }

  _release(node) {
    this.latched.delete(node);
    node.classList.remove("is-latched");
    this._up(node);
  }

  /* HOLD (or Alt + click): a click latches the control down, the next lets it go. */
  _toggleLatch(node) {
    if (this.latched.has(node)) { this._release(node); return; }
    this.latched.add(node);
    node.classList.add("is-latched");
    this._down(node);
  }

  /* Press while the pointer is down; HOLD or Alt latches instead. */
  _momentary(node, { alt = true } = {}) {
    let pointer = null;
    node.addEventListener("pointerdown", (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      if (this.hold || (alt && event.altKey) || this.latched.has(node)) { this._toggleLatch(node); return; }
      pointer = event.pointerId;
      node.setPointerCapture(pointer);
      this._down(node);
    });
    const end = (event) => {
      if (event.pointerId !== pointer) return;
      pointer = null;
      this._up(node, event.type === "pointercancel");
    };
    node.addEventListener("pointerup", end);
    node.addEventListener("pointercancel", end);
  }

  /** A momentary button. spec: see the header. */
  button(spec) {
    const button = h("button", {
      type: "button", class: `hw-button ${spec.class || ""} ${spec.key == null && !spec.down ? "is-visual" : ""}`, title: tooltip(spec),
      "data-fw": fwAttr(spec), "data-control": spec.control,
      "aria-label": spec.aria || spec.title || spec.label,
    }, h("span", { class: "hw-label", text: spec.label }));
    button._spec = spec;
    button.addEventListener("pointerdown", (event) => { if (event.button === 0) button.focus({ preventScroll: true }); });
    this._momentary(button);
    button.addEventListener("blur", () => { if (this.held.has(button)) this._up(button, true); });
    button.addEventListener("keydown", (event) => {
      if ((event.key === "Enter" || event.key === " ") && !event.repeat) { event.preventDefault(); this._down(button); }
    });
    button.addEventListener("keyup", (event) => {
      if (event.key === "Enter" || event.key === " ") { event.preventDefault(); this._up(button); }
    });
    return button;
  }

  /**
   * A rotary knob 0..1023. Drag up/down, scroll, or use the arrow keys;
   * double-click returns to centre. spec.key sends ABSOLUTE key events.
   */
  knob(spec) {
    let value = spec.value ?? KNOB_CENTRE;
    const indicator = h("span", { class: "hw-knob-mark" });
    const knob = h("div", {
      class: `hw-knob ${spec.class || ""} ${spec.key == null && !spec.action ? "is-visual" : ""}`, tabindex: "0", role: "slider",
      "aria-label": spec.title || spec.label, "aria-valuemin": "0", "aria-valuemax": String(KNOB_MAX),
      title: tooltip(spec), "data-control": spec.control, "data-fw": fwAttr(spec),
    }, h("span", { class: "hw-knob-cap" }, indicator));
    const show = () => { indicator.style.transform = `rotate(${-135 + value / KNOB_MAX * 270}deg)`; };
    const place = (next) => {
      value = Math.max(0, Math.min(KNOB_MAX, Math.round(next)));
      show();
      knob.setAttribute("aria-valuenow", String(value));
    };
    const set = (next) => {
      place(next);
      if (spec.key != null) this.send({ kind: "key", id: spec.key, channel: 0, op: OP.ABSOLUTE, value });
      else if (spec.action) this.send({ kind: "player", action: spec.action, deck: spec.deck, value });
    };
    let drag = null;
    knob.addEventListener("pointerdown", (event) => {
      event.preventDefault();
      knob.focus({ preventScroll: true });
      drag = { y: event.clientY, value };
      knob.setPointerCapture(event.pointerId);
    });
    knob.addEventListener("pointermove", (event) => { if (drag) set(drag.value + (drag.y - event.clientY) * KNOB_DRAG); });
    knob.addEventListener("pointerup", () => { drag = null; });
    knob.addEventListener("pointercancel", () => { drag = null; });
    knob.addEventListener("wheel", (event) => { event.preventDefault(); set(value - Math.sign(event.deltaY) * KNOB_STEP); }, { passive: false });
    knob.addEventListener("dblclick", () => set(KNOB_CENTRE));
    knob.addEventListener("keydown", (event) => {
      const step = event.shiftKey ? KNOB_STEP_FAST : KNOB_STEP;
      if (["ArrowUp", "ArrowRight"].includes(event.key)) { event.preventDefault(); set(value + step); }
      if (["ArrowDown", "ArrowLeft"].includes(event.key)) { event.preventDefault(); set(value - step); }
    });
    place(value);
    knob.place = place;               /* turn the drawing only */
    return h("label", { class: "hw-knob-wrap" }, knob, h("span", { class: "hw-caption", text: spec.label }));
  }

  /** A fader -1..1 (tempo) or 0..1, vertical or horizontal; player model only. */
  fader(spec) {
    const report = (input) => spec.action && this.send({ kind: "player", action: spec.action, deck: spec.deck, value: Number(input.value) });
    const input = h("input", {
      type: "range", class: `hw-fader ${spec.vertical ? "is-vertical" : ""} ${spec.action ? "" : "is-visual"}`, min: spec.min ?? 0, max: spec.max ?? 1,
      step: "0.001", value: spec.value ?? 0, "aria-label": spec.title || spec.label, "data-control": spec.control,
      title: tooltip(spec), "data-fw": fwAttr(spec),
      oninput: (event) => report(event.target),
      ondblclick: (event) => { event.target.value = spec.value ?? 0; report(event.target); },
    });
    return h("label", { class: `hw-fader-wrap ${spec.vertical ? "is-vertical" : ""}` }, input, spec.label ? h("span", { class: "hw-caption", text: spec.label }) : null);
  }

  /** A slide switch with named positions; player model only. */
  switch(spec) {
    const group = h("div", { class: `hw-switch ${spec.action ? "" : "is-visual"}`, role: "radiogroup", "aria-label": spec.title || spec.label, title: tooltip(spec), "data-control": spec.control, "data-fw": fwAttr(spec) });
    const place = (index) => { [...group.children].forEach((node, at) => node.setAttribute("aria-checked", String(at === index))); };
    group.place = place;               /* move the drawing only */
    spec.options.forEach((option, index) => {
      group.append(h("button", {
        type: "button", role: "radio", class: "hw-switch-pos", "aria-checked": String(index === (spec.value ?? 0)), text: option,
        onclick: () => {
          place(index);
          if (spec.action) this.send({ kind: "player", action: spec.action, deck: spec.deck, value: index });
        },
      }));
    });
    return h("div", { class: "hw-switch-wrap" }, group, h("span", { class: "hw-caption", text: spec.label }));
  }

  /**
   * The rotary selector: turn by dragging around it, scrolling or the arrow
   * keys (TURN, one detent per step); its centre is the PUSH button.
   * spec: { key, push: button spec }. The returned element has turn(detents).
   */
  selector({ key, push: pushSpec }) {
    const push = this.button({ key, ...pushSpec });
    const ring = h("div", { class: "hw-encoder", tabindex: "0", role: "slider", "aria-label": "Rotary selector", "data-control": "encoder", "data-fw": hexId(key),
      title: `Rotary selector: drag, scroll or arrow keys · firmware key ${hexId(key)} TURN` }, push);
    let angle = 0;
    const turn = (detents) => {
      if (!detents) return;
      angle += detents * SELECTOR_DEGREES;
      ring.style.setProperty("--enc-angle", `${angle}deg`);
      this.send({ kind: "key", id: key, channel: 0, op: OP.TURN, value: detents });
    };
    rotaryDrag(ring, SELECTOR_DEGREES, turn, { skip: (event) => push.contains(event.target), keepFocus: true });
    ring.addEventListener("wheel", (event) => { event.preventDefault(); turn(Math.sign(event.deltaY)); }, { passive: false });
    ring.addEventListener("keydown", (event) => {
      if (event.key === "ArrowDown" || event.key === "ArrowRight") { event.preventDefault(); turn(1); }
      if (event.key === "ArrowUp" || event.key === "ArrowLeft") { event.preventDefault(); turn(-1); }
    });
    ring.turn = turn;
    return ring;
  }

  /**
   * The jog dial: drag around it (or scroll) to turn; press the top plate to
   * touch it (VINYL mode holds the record). Sends JOG (op TURN, pulses) and
   * JOG TOUCH (DOWN/UP) firmware events for the deck's channel.
   */
  jog({ channel, keys }) {
    const plate = h("div", { class: "hw-jog-plate", title: `Jog top: touch · firmware key ${hexId(keys.touch)} ch ${channel}` });
    const jog = h("div", {
      class: "hw-jog", tabindex: "0", role: "slider", "aria-label": `Deck ${channel} jog dial`, "data-control": `jog-${channel}`,
      title: `Jog: drag around the ring or scroll · firmware key ${hexId(keys.turn)} ch ${channel}`, "data-fw": hexId(keys.turn),
    }, h("div", { class: "hw-jog-ring" }), plate);
    const turn = (pulses) => {
      if (!pulses) return;
      this.send({ kind: "key", id: keys.turn, channel, op: OP.TURN, value: pulses });
    };
    rotaryDrag(jog, JOG_DEGREES, turn, { skip: (event) => plate.contains(event.target) });
    jog.addEventListener("wheel", (event) => { event.preventDefault(); turn(-Math.sign(event.deltaY) * JOG_KEY_PULSES); }, { passive: false });
    jog.addEventListener("keydown", (event) => {
      if (event.key === "ArrowRight" || event.key === "ArrowUp") { event.preventDefault(); turn(JOG_KEY_PULSES); }
      if (event.key === "ArrowLeft" || event.key === "ArrowDown") { event.preventDefault(); turn(-JOG_KEY_PULSES); }
    });
    plate._spec = { key: keys.touch, channel };
    this._momentary(plate, { alt: false });
    return jog;
  }
}
