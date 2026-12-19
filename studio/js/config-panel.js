/*
 * RRMODS Studio: the Configure section. Owns the panel's state (the parsed
 * RRMODS.txt and the baseline it is compared with), the groups, Find, import,
 * export and reset. Rows, Color FX banks and Review live in config-rows.js,
 * config-banks.js and config-review.js; grouping and help text in
 * config-groups.js. Settings the schema lacks are described by
 * config-derived.js, so a new RRMODS module shows up by itself. Reads only
 * local files and the repository files Studio is served with.
 */
import {
  SETTINGS_SCHEMA, SETTING_ORDER, parseConfig, serializeConfig, validateConfig, settingValue, effectiveConfig, diffConfig,
} from "./config.js";
import { installProblem } from "./config-install.js";
import { CONFIG_GROUPS, BANK_KEYS, fileNotes } from "./config-groups.js";
import { derivedWarnings, deriveSetting, extraKeys } from "./config-derived.js";
import { parseReadme } from "./config-details.js";
import { loadReleaseConfig, prepareExport } from "./config-io.js";
import { knownRow, syncRow, unknownRow, renderDetails } from "./config-rows.js";
import { buildBanks, syncBanks } from "./config-banks.js";
import { buildReview, confirmDialog, renderReview } from "./config-review.js";
import { loadSourceSettings } from "./config-source.js";
import { README_URL, fetchText, loadReadme } from "./repo-files.js";
import { el, download, routeLink } from "./dom.js";

const RELEASE_NAME = "the release file";

const own = (object, key) => Object.prototype.hasOwnProperty.call(object, key);
const plural = (count, word) => `${count} ${word}${count === 1 ? "" : "s"}`;

class ConfigPanel {
  /**
   * onChange(values, panel) receives effectiveConfig(): every known key, as the player will read it.
   * onInstall(), when given, adds "Install with these settings" to Review.
   */
  constructor(container, { onChange, onInstall, fetch: fetchImpl } = {}) {
    if (!container?.append) throw new TypeError("ConfigPanel needs a DOM container");
    this.onChange = onChange;
    this.onInstall = onInstall;
    this.state = null;
    this.baseline = null; // { name, state }: what Changed markers and Review compare against
    this.releaseText = null;
    this.notes = new Map(); // what RRMODS.txt's own comments say about each key
    this.source = new Map(); // what the RRMODS C source reads (config-source.js), once loaded
    this.rows = new Map(); // key -> { row, input, kind, changedEl, timingEl, keyEl, search, known }
    this.banks = new Map(); // bank key -> { line, summary, changedEl, selects, raw, search }
    this.groups = new Map(); // group id -> { box, rows, extra, more, summary, title }
    this.root = el("section", { class: "rrm-config-panel", "aria-label": "RRMODS configuration editor" });
    container.append(this.root);
    this._build();
    this.readme = null;
    this.ready = this._loadRelease(fetchImpl);
    this.readmeReady = this._loadReadme(fetchImpl);
    this.sourceReady = this.ready.then(() => this._loadSource(fetchImpl));
  }

  /** Rows for modules that are only in the C source so far. Runs last: the page is usable without it. */
  async _loadSource(fetchImpl) {
    this.source = await loadSourceSettings(fetchImpl);
    if (!this.state || !this.source.size) return;
    this._extraRows();
    this._sync();
    this._filter();
  }

  async _loadRelease(fetchImpl) {
    this.status.textContent = "Loading the release settings…";
    try {
      this.releaseText = await loadReleaseConfig(fetchImpl);
    } catch (error) {
      if (!this.state) {
        this.loadError.textContent = `${error.message} Import your RRMODS.txt to edit it.`;
        this.loadError.hidden = false;
        this.status.textContent = "";
      }
      return;
    }
    if (this.state) return; // the user imported a file while this was loading
    this._load(this.releaseText, RELEASE_NAME);
    this.status.textContent = "";
  }

  /** The manual, for Details. Optional: without it Details still work from the schema and RRMODS.txt. */
  async _loadReadme(fetchImpl) {
    try {
      this.readme = parseReadme(await (fetchImpl ? fetchText(README_URL, { fetchImpl }) : loadReadme()));
    } catch {
      this.readme = parseReadme("");
    }
    for (const key of this.rows.keys()) renderDetails(this, key);
  }

  /* ---------------------------------------------------------------- build */

  _build() {
    this.fileInput = el("input", {
      type: "file", accept: ".txt,text/plain", hidden: true, "aria-label": "Import RRMODS.txt",
      on: { change: () => this._importFile() },
    });
    this.exportButton = el("button", {
      type: "button", class: "button primary", text: "Export RRMODS.txt", on: { click: () => this.exportFile() },
    });
    this.resetButton = el("button", {
      type: "button", class: "button secondary", text: "Reset to release", on: { click: () => this._confirmReset() },
    });
    this.changeText = el("span");
    this.reviewLink = el("button", {
      type: "button", class: "rrm-cp-link", text: "Review", on: { click: () => this._openReview() },
    });
    this.changeSummary = el("p", { class: "rrm-cp-summary", role: "status" }, [this.changeText, " ", this.reviewLink]);
    const toolbar = el("div", { class: "rrm-cp-toolbar", role: "group", "aria-label": "Configuration actions" }, [
      el("button", { type: "button", class: "button secondary", text: "Import file", on: { click: () => this.fileInput.click() } }),
      this.exportButton, this.resetButton, this.fileInput, this.changeSummary,
    ]);
    const links = el("p", { class: "rrm-cp-links" }, [
      el("span", { class: "rrm-cp-note", text: "Display settings carry over to the Emulator." }),
      routeLink("Preview screen →", "simulate"),
      routeLink("Use in USB setup →", "install"),
    ]);
    this.loadError = el("p", { class: "notice warning", role: "alert", hidden: true });
    this.status = el("p", { class: "rrm-cp-status", role: "status", "aria-live": "polite" });
    this.messages = el("div", { class: "rrm-cp-messages", "aria-live": "polite" });

    this.find = el("input", {
      id: "rrm-cp-find", type: "search", autocomplete: "off", spellcheck: false,
      placeholder: "Name, button or word, e.g. waveform", on: { input: () => this._filter() },
    });
    this.findStatus = el("span", { class: "rrm-cp-find-status", "aria-live": "polite" });
    const findBox = el("div", { class: "rrm-cp-find", role: "search" }, [
      el("label", { htmlFor: "rrm-cp-find", text: "Find a setting" }), this.find, this.findStatus,
    ]);

    this.groupsBox = el("div", { class: "rrm-cp-groups" });
    for (const group of CONFIG_GROUPS) this.groupsBox.append(this._buildGroup(group));
    this.groupsBox.append(this._buildGroup({
      id: "other", title: "Other settings in this file", main: [], more: [],
      note: "Studio has no description for these yet. They are kept as written unless you change them.",
    }));
    // Any schema key not placed in a group still gets a row, so nothing is ever hidden.
    const placed = new Set(CONFIG_GROUPS.flatMap((group) => [...group.main, ...group.more]));
    for (const key of SETTING_ORDER) {
      if (!placed.has(key) && !BANK_KEYS.includes(key)) this.groups.get("other").rows.append(knownRow(this, key, "Other"));
    }
    this.noMatch = el("p", { class: "rrm-cp-note", hidden: true });

    this.root.append(
      toolbar, links, this.loadError, this.status, this.messages, findBox, this.noMatch, this.groupsBox, buildReview(this),
    );
    this._setEnabled(false);
  }

  _buildGroup(group) {
    const headingId = `rrm-cp-group-${group.id}`;
    const rows = el("div", { class: "rrm-cp-rows" });
    for (const key of group.main) {
      rows.append(knownRow(this, key, group.title));
      if (key === "colorfx") rows.append(buildBanks(this));
    }
    const extra = el("div", { class: "rrm-cp-rows", dataset: { extra: "" } });
    let more = null;
    let summary = null;
    if (group.more.length) {
      summary = el("summary", { text: "More options" });
      more = el("details", { class: "rrm-cp-more" }, [
        summary, el("div", { class: "rrm-cp-rows" }, group.more.map((key) => knownRow(this, key, group.title))),
      ]);
    }
    const note = group.note ? el("p", { class: "rrm-cp-group-note", text: group.note }) : null;
    const heading = el("h2", { id: headingId, text: group.title });
    let box;
    if (group.advanced) {
      summary = el("summary", {}, heading);
      box = el("details", { class: "rrm-cp-group is-advanced", dataset: { group: group.id } }, [summary, note, rows, extra]);
    } else {
      box = el("section", { class: "rrm-cp-group", "aria-labelledby": headingId, dataset: { group: group.id } },
        [heading, note, rows, extra, more]);
    }
    if (group.id === "other") box.classList.add("is-other");
    this.groups.set(group.id, { box, rows, extra, more, summary, title: group.title, advanced: !!group.advanced });
    return box;
  }

  /** The value a row shows: what the file sets, else the player's default where known. */
  valueOf(key) {
    const entry = this.rows.get(key);
    if (own(SETTINGS_SCHEMA, key)) return settingValue(this.state, key);
    return String(own(this.state, key) ? this.state[key] : entry?.spec.fallback ?? this.source.get(key.toLowerCase())?.fallback ?? "");
  }

  /** The group box for a derived setting. A new "# --- Section ---" in RRMODS.txt gets a group of its own. */
  groupFor(spec) {
    if (this.groups.has(spec.group) && (spec.group !== "other" || !spec.section)) return this.groups.get(spec.group);
    const id = `file-${spec.section.toLowerCase().replace(/[^a-z0-9]+/g, "-")}`;
    if (!this.groups.has(id)) {
      const box = this._buildGroup({ id, title: spec.section, main: [], more: [] });
      this.groupsBox.insertBefore(box, this.groupsBox.querySelector(".is-advanced"));
    }
    return this.groups.get(id);
  }

  _switchOn(key) { return settingValue(this.state, key) === "on"; }

  _toggleColorFx() {
    const value = settingValue(this.state, "colorfx");
    this._set("colorfx", value === "off" ? this.previousColorFx || "stock" : "off");
  }

  _openReview() {
    this.review.open = true;
    renderReview(this);
    this.review.scrollIntoView({ block: "start" });
    this.reviewSummary.focus();
  }

  /* ----------------------------------------------------------------- state */

  /** Any value the user sets is written to the exported file, even if it matches the player default. */
  _set(key, value) {
    if (!this.state) return;
    this.state[key] = String(value);
    this._sync();
    this._notify();
  }

  _setEnabled(enabled) {
    for (const button of [this.exportButton, this.resetButton, this.loaderButton, this.installButton]) button.disabled = !enabled;
    this.groupsBox.hidden = !enabled;
    this.changeSummary.hidden = !enabled;
    this.find.disabled = !enabled;
  }

  _load(text, name) {
    this.state = parseConfig(text);
    this.baseline = { name, state: parseConfig(text) };
    this.notes = new Map([...fileNotes(this.releaseText), ...fileNotes(text)]);
    this.previousColorFx = null;
    this._extraRows();
    this.loadError.hidden = true;
    this._setEnabled(true);
    this._sync();
    this._filter();
  }

  /** Rebuild the rows the schema does not cover: keys in the open file, the release file and the C source. */
  _extraRows() {
    for (const [key, entry] of this.rows) {
      if (entry.known) continue;
      entry.row.remove();
      this.rows.delete(key);
    }
    for (const [id, group] of this.groups) {
      if (!id.startsWith("file-")) continue;
      group.box.remove();
      this.groups.delete(id);
    }
    const written = Object.keys(this.state).filter((key) => !own(SETTINGS_SCHEMA, key.toLowerCase()));
    const spelled = new Set(written.map((key) => key.toLowerCase()));
    for (const key of [...written, ...extraKeys(this).filter((key) => !spelled.has(key))]) {
      const lower = key.toLowerCase();
      unknownRow(this, key, deriveSetting(key, { note: this.notes.get(lower), source: this.source.get(lower), value: this.state[key] }));
    }
  }

  _sync() {
    const validation = validateConfig(this.state);
    const derived = new Map([...this.rows].filter(([, entry]) => !entry.known).map(([key, entry]) => [key, entry.spec]));
    for (const item of derivedWarnings(this.state, derived)) validation.issues.push({ level: "warning", code: "DERIVED", ...item });
    const invalid = new Set(validation.issues.filter((item) => item.level === "error" && item.key).map((item) => item.key));
    const changes = diffConfig(this.baseline.state, this.state);
    const changed = new Set(changes.map((change) => change.key));
    for (const [key, entry] of this.rows) syncRow(this, key, entry, changed.has(key), invalid.has(key));
    syncBanks(this, changed, invalid);
    this._syncGroups(changed);
    this.changeText.textContent = changes.length
      ? `${plural(changes.length, "change")} from ${this.baseline.name}.`
      : `No changes from ${this.baseline.name}.`;
    this.reviewLink.hidden = !changes.length;
    this._renderMessages(validation);
    renderReview(this);
  }

  /** "More options" and Advanced say how many changes they hold, so nothing changed is out of sight. */
  _syncGroups(changed) {
    for (const [id, group] of this.groups) {
      const inside = (container) => [...(container?.querySelectorAll("[data-key]") || [])]
        .filter((node) => changed.has(node.dataset.key)).length;
      if (group.more) {
        const count = inside(group.more);
        group.summary.textContent = count ? `More options · ${plural(count, "change")}` : "More options";
      }
      if (group.advanced) {
        const count = inside(group.box);
        group.summary.firstChild.textContent = count ? `${group.title} · ${plural(count, "change")}` : group.title;
      }
      if (id === "other") group.box.hidden = !group.rows.children.length && !group.extra.children.length;
    }
  }

  /* ------------------------------------------------------------------ find */

  _filter() {
    const words = this.find.value.trim().toLowerCase().split(/\s+/).filter(Boolean);
    const filtering = words.length > 0;
    const allDetails = [...this.groupsBox.querySelectorAll("details.rrm-cp-more, details.is-advanced")];
    if (filtering && !this.savedOpen) this.savedOpen = new Map(allDetails.map((details) => [details, details.open]));
    const hit = (text) => words.every((word) => text.includes(word));
    let matches = 0;
    for (const entry of this.rows.values()) {
      const show = !filtering || hit(entry.search);
      entry.row.hidden = !show;
      if (filtering && show) matches += 1;
    }
    for (const [key, bank] of this.banks) {
      const show = !filtering || hit(`${bank.search} ${bank.summary.textContent}`.toLowerCase())
        || (key === "colorfx" && !this.rows.get("colorfx").row.hidden);
      bank.line.hidden = !show;
      if (filtering && show && !this.bankBox.hidden) matches += 1;
    }
    for (const group of this.groups.values()) {
      const visible = [...group.box.querySelectorAll(".rrm-cp-field, .rrm-cp-bank-line")].some((node) => !node.hidden);
      group.box.classList.toggle("is-filtered-out", filtering && !visible);
    }
    for (const details of allDetails) {
      if (filtering) details.open = [...details.querySelectorAll(".rrm-cp-field")].some((node) => !node.hidden);
      else if (this.savedOpen) details.open = this.savedOpen.get(details) ?? false;
    }
    if (!filtering) this.savedOpen = null;
    this.findStatus.textContent = filtering ? `${plural(matches, "setting")} found.` : "";
    this.noMatch.textContent = `No setting matches "${this.find.value.trim()}". Try a shorter word.`;
    this.noMatch.hidden = !filtering || matches > 0;
  }

  /* -------------------------------------------------------------- messages */

  _renderMessages(validation) {
    this.messages.replaceChildren(...validation.issues.map((item) => el("p", {
      class: `notice ${item.level === "error" ? "error" : "warning"}`,
      role: item.level === "error" ? "alert" : null,
      text: `${item.level === "error" ? "Error" : "Warning"}: ${item.key ? `${SETTINGS_SCHEMA[item.key]?.label || this.rows.get(item.key)?.spec.label || item.key}: ` : ""}${item.message}`,
    })));
  }

  _notify() {
    if (typeof this.onChange === "function") this.onChange(effectiveConfig(this.state), this);
  }

  /* ------------------------------------------------------- import, export */

  _confirmReset() {
    confirmDialog(this.root, "Replace the current settings with the release RRMODS.txt? Unsaved changes are lost.", async () => {
      if (!this.releaseText) {
        try {
          this.releaseText = await loadReleaseConfig();
        } catch (error) {
          this.status.textContent = error.message;
          return;
        }
      }
      this._load(this.releaseText, RELEASE_NAME);
      this.status.textContent = "Reset to the release settings.";
      this._notify();
    });
  }

  importText(text, name = "the imported file") {
    this._load(text, name);
    this.status.textContent = "Imported locally. Comments, line order and unknown settings are kept.";
    this._notify();
    return this.state;
  }

  async _importFile() {
    const file = this.fileInput.files?.[0];
    if (!file) return;
    try {
      this.importText(await file.text(), `the imported ${file.name}`);
    } catch (error) {
      this.status.textContent = `Import failed: ${error.message}`;
    } finally {
      this.fileInput.value = "";
    }
  }

  /** Download only; no network or persistent storage is used. */
  exportFile({ loaderCopy = false } = {}) {
    const result = prepareExport(this.state, { loaderCopy });
    if (result.error) {
      this.status.textContent = result.error;
      return null;
    }
    download(result.filename, result.text);
    this.status.textContent = loaderCopy
      ? `Saved ${result.filename}: the ${result.lines} lines the loader copies, without comments.`
      : `Saved ${result.filename}. Comments, order and unknown settings are kept.`;
    return result;
  }

  /**
   * What Install needs: { text, changes, problem }. problem is why these settings
   * cannot be written to a stick (installProblem in config-install.js), else "".
   */
  installState() {
    if (!this.state) return null;
    const text = serializeConfig(this.state);
    const problem = installProblem(text);
    return { text, changes: diffConfig(this.baseline.state, this.state).length, problem };
  }

  getState() { return this.state; }
  validate() {
    return this.state ? validateConfig(this.state) : { valid: false, errors: ["No settings loaded."], warnings: [], issues: [] };
  }
  serialize() { return this.state ? serializeConfig(this.state) : ""; }
  destroy() { this.root.remove(); }
}

/** Mount Configure in container. callbacks.onChange runs on every edit. */
export function createConfigPanel(container, callbacks) {
  return new ConfigPanel(container, callbacks);
}
