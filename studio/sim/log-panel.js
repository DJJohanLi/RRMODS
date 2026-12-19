/* The RRMODS log strip under the player: the C code's log lines in the
 * device's rrmods_log.txt form ("<ms> tid=<tid> <message>"), newest at the
 * bottom. Keeps the whole session (across reboots, as the device file
 * appends) up to MAX_LINES; past that the latest boot's first lines and the
 * newest lines stay, with one "# studio: <N> lines omitted" line at the gap
 * (Diagnose reads it). Copy, save as rrmods_log.txt, clear, and hand the
 * text to Diagnose when the page gives an onOpenLog callback. Until the user
 * opens or folds it, the layout (layout.js) folds it when it would cost the
 * player too much room.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { h, download } from "../js/dom.js";
import { recall, remember } from "../js/preferences.js";

const LOG_FILE_NAME = "rrmods_log.txt";
const MAX_LINES = 2000;
const LOG_STORAGE = "rrmods-studio-log";   /* "closed" keeps the strip folded */
const BOOT_LINES = 400;                    /* of those, kept from the start of the latest boot */
const BOOT_FIRST = / rrmods v[\d.]+ \(\S+\) loaded /;   /* rrm_core.c's first line of a boot */
const STICK_PX = 4;                        /* this close to the bottom counts as following */
const NOTE_MS = 2500;
const LINES_PX = 142;                      /* .sim-log-lines height before it is first measured */

/**
 * A log of at most `max` lines. When it overflows, the first `boot` lines of
 * the latest boot and the newest lines stay; what goes is counted.
 */
export class LogStore {
  constructor({ max = MAX_LINES, boot = BOOT_LINES } = {}) {
    this.max = max;
    this.bootMax = boot;
    this.clear();
  }

  clear() { this.head = []; this.tail = []; this.omitted = 0; }

  get length() { return this.head.length + this.tail.length; }

  add(line) {
    this.tail.push(line);
    if (this.length <= this.max) return;
    const last = this.tail.findLastIndex((item) => BOOT_FIRST.test(item));
    if (last >= 0 && (!this.head.length || last + this.bootMax < this.tail.length)) {
      /* a later boot fills the store: its first lines replace what was kept before */
      this.omitted += this.head.length + last;
      this.head = this.tail.slice(last, last + this.bootMax);
      this.tail = this.tail.slice(last + this.head.length);
      if (this.length <= this.max) return;
    }
    const extra = this.length - this.max;
    this.tail.splice(0, extra);
    this.omitted += extra;
  }

  /** The lines as they are shown and saved, the gap line included. */
  lines() { return this.omitted ? [...this.head, `# studio: ${this.omitted} lines omitted`, ...this.tail] : [...this.head, ...this.tail]; }
}

export class LogPanel {
  /** onOpenLog(text): optional; shows "Open in Diagnose". onToggle(): the strip changed height. */
  constructor({ onOpenLog = null, onToggle = null } = {}) {
    this.store = new LogStore();
    this.pending = [];
    this.onToggle = onToggle;
    this.body = h("pre", { class: "sim-log-lines", tabindex: "0", "aria-label": "RRMODS log lines, newest last" });
    this.count = h("span", { class: "sim-log-count" });
    this.note = h("span", { class: "sim-log-note", role: "status" });
    const button = (text, onclick, title) => h("button", { type: "button", class: "sim-log-button", text, title, onclick });
    this.toggle = h("button", { type: "button", class: "sim-log-toggle", "aria-expanded": "true", "aria-controls": "sim-log-lines", onclick: () => this.setOpen(this.body.hidden) },
      h("span", { class: "sim-log-title", text: "RRMODS log" }), this.count);
    this.body.id = "sim-log-lines";
    this.element = h("section", { class: "sim-log", "aria-label": "RRMODS log" },
      h("div", { class: "sim-log-head" }, this.toggle, this.note,
        h("div", { class: "sim-log-actions" },
          button("Copy", () => this.copy(), "Copy the log as text"),
          button("Save", () => download(LOG_FILE_NAME, new Blob([this.text()], { type: "text/plain" })), `Save as ${LOG_FILE_NAME}`),
          button("Clear", () => this.clear()),
          onOpenLog ? button("Open in Diagnose", () => onOpenLog(this.text()), "Read this log in Diagnose") : null)),
      this.body);
    this.bodyHeight = 0;
    this.setOpen(this.choice !== "closed", { quiet: true });
    this._showCount();
  }

  /** The user's choice: "open", "closed", or "auto" before they choose (the layout decides). */
  get choice() { return recall(LOG_STORAGE) || "auto"; }

  /** The strip's height folded (one line) and open, in px. */
  heights() {
    const head = this.element.offsetHeight - (this.body.hidden ? 0 : this.body.offsetHeight);
    if (!this.body.hidden) this.bodyHeight = this.body.offsetHeight;
    return { folded: head, open: head + (this.bodyHeight || LINES_PX) };
  }

  /** The log as rrmods_log.txt holds it: one line each, newline-terminated. */
  text() { return this.store.lines().map((line) => `${line}\n`).join(""); }

  add(line) {
    this.store.add(line);
    this.pending.push(line);
  }

  /** Put new lines on screen (once a frame at most), following the end unless scrolled up. */
  flush() {
    if (!this.pending.length) return;
    const { body } = this;
    const follow = body.scrollTop + body.clientHeight >= body.scrollHeight - STICK_PX;
    if (this.store.omitted) body.textContent = this.text();               /* a gap: show what is kept */
    else body.append(this.pending.map((line) => `${line}\n`).join(""));   /* one text node per flush */
    this.pending = [];
    if (follow) body.scrollTop = body.scrollHeight;
    this._showCount();
  }

  clear() {
    this.store.clear();
    this.pending = [];
    this.body.replaceChildren();
    this._showCount();
  }

  async copy() {
    try {
      await navigator.clipboard.writeText(this.text());
      this._say("Copied.");
    } catch {
      this._say("Copy is blocked here. Use Save instead.");
    }
  }

  /** Open or fold the strip. quiet: the layout's doing, not the user's, so not remembered. */
  setOpen(open, { quiet = false } = {}) {
    if (quiet && this.body.hidden === !open) return;
    this.body.hidden = !open;
    this.toggle.setAttribute("aria-expanded", String(open));
    this.element.classList.toggle("is-closed", !open);
    if (!quiet) remember(LOG_STORAGE, open ? "open" : "closed");
    if (open) this.body.scrollTop = this.body.scrollHeight;
    if (!quiet) this.onToggle?.();
  }

  _showCount() {
    const { length, omitted } = this.store;
    this.count.textContent = `${length} ${length === 1 ? "line" : "lines"}${omitted ? `, ${omitted} omitted` : ""}`;
  }

  _say(text) {
    this.note.textContent = text;
    clearTimeout(this.noteTimer);
    this.noteTimer = setTimeout(() => { this.note.textContent = ""; }, NOTE_MS);
  }
}
