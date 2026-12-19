/*
 * RRMODS Studio: the Install section. Manual steps first, then an optional
 * assisted copy in browsers with File System Access. The version picker is
 * release-picker.js; the checks behind every write are release-verify.js
 * (ZIP), install-plan.js (what may change) and install-usb.js (the write and
 * read-back). Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { installProblem } from "./config-install.js";
import { getLoaderReport, CORE_CONFIG_MAX_BYTES } from "./config.js";
import { download as saveFile, el, routeLink } from "./dom.js";
import { ROOT_FILES, planInstall } from "./install-plan.js";
import { confirmInstall, inspectUsbRoot } from "./install-usb.js";
import { ReleaseMismatchError, verifyReleaseZip } from "./release-verify.js";
import { releasePolicy } from "./releases.js";
import { MAX_ZIP } from "./zip.js";

function recoveryView(title, error, recovery) {
  const list = (items) => el("ul", {}, items.map((item) => el("li", { text: item })));
  return el("div", { class: "notice error", role: "alert" }, [
    el("strong", { text: title }),
    error ? el("p", { text: error }) : null,
    recovery.changed.length ? el("p", { text: "Files changed at the top level of the stick:" }) : null,
    recovery.changed.length ? list(recovery.changed) : null,
    recovery.uncertain.length ? el("p", { text: `Not confirmed, may be partly written: ${recovery.uncertain.join(", ")}` }) : null,
    recovery.backups.length ? el("p", { text: `Checked backups: ${recovery.backups.join(", ")}` }) : null,
    el("p", { text: "What to do now:" }),
    el("ol", {}, recovery.steps.map((step) => el("li", { text: step }))),
  ]);
}

/** Why a ZIP did not match, naming the release it does match when Studio knows it. */
function mismatchMessage(error, chosen, picker) {
  const other = error instanceof ReleaseMismatchError ? picker.findBySha(error.sha256) : null;
  if (other && other !== chosen) return `This ZIP is RRMODS ${other.version}, not ${chosen.version}. Choose ${other.tag} in the version list above, or choose the ${chosen.zip.name} file.`;
  return error.message;
}

/**
 * Release ZIP and configuration choice for the version chosen in picker.
 * getConfig() returns Configure's { text, changes, problem } or null; it is
 * read live, so the latest edits are what gets verified and planned.
 * Calls onVerified({ files, sha256, configText, configFile, fromConfigure, version }) or onChange().
 */
function releaseChooser({ onVerified, onChange, getConfig, picker }) {
  const zip = el("input", { type: "file", accept: ".zip,application/zip", required: true });
  const config = el("input", { type: "file", accept: ".txt,text/plain" });
  const useEditor = el("input", { type: "checkbox" });
  const useLabel = el("label", { class: "check-field" }, [useEditor, " Use the configuration from Configure"]);
  const source = el("div", { class: "config-source", "aria-live": "polite", hidden: true });
  const verify = el("button", { type: "button", class: "button secondary", text: "Verify release" });
  const saveConfig = el("button", { type: "button", class: "button secondary", text: "Download RRMODS.txt" });
  let cached;
  const output = el("p", { class: "status-line", "aria-live": "polite" });
  let revision = 0;
  let seenText = getConfig?.()?.text;
  const clear = () => { revision += 1; output.textContent = ""; onChange(); };

  /** Show or hide the Configure option, and say plainly which settings Install will use. */
  function showSource() {
    const editor = picker.release?.version === picker.sourceVersion ? getConfig?.() ?? null : null;
    useLabel.hidden = !editor;
    if (!editor) useEditor.checked = false;
    source.hidden = !useEditor.checked;
    if (!useEditor.checked) return;
    const releaseOnly = el("button", { type: "button", class: "link-button", text: "Use the release's own RRMODS.txt", on: { click: useRelease } });
    source.replaceChildren(
      el("p", {}, [
        el("strong", { text: `Using your settings from Configure (${editor.changes} change${editor.changes === 1 ? "" : "s"}).` }), " ",
        routeLink("Edit in Configure →", "configure"), " · ", releaseOnly,
      ]),
      editor.problem ? el("p", { class: "notice error", role: "alert", text: `These settings cannot go on a stick. ${editor.problem}` }) : "",
    );
  }
  function useRelease() {
    useEditor.checked = false;
    config.value = "";
    clear();
    showSource();
  }
  zip.addEventListener("change", clear);
  config.addEventListener("change", () => { if (config.files?.[0]) useEditor.checked = false; clear(); showSource(); });
  useEditor.addEventListener("change", () => { clear(); showSource(); });
  showSource();
  async function prepare({ exportConfig = false } = {}) {
    if (!exportConfig) clear();
    const current = revision;
    const chosen = picker.release;
    verify.disabled = saveConfig.disabled = true;
    output.textContent = exportConfig ? "Preparing RRMODS.txt…" : "Checking release files…";
    try {
      if (!chosen) throw new Error("Choose an RRMODS version at the top of this page first.");
      if (!chosen.installable) throw new Error(chosen.problem);
      let verified;
      try {
        if (zip.files?.[0]) {
          if (zip.files[0].size > MAX_ZIP) throw new Error(`ZIP is too large (limit ${MAX_ZIP} bytes).`);
          verified = await verifyReleaseZip(await zip.files[0].arrayBuffer(), { release: releasePolicy(chosen) });
        } else if (cached?.record === chosen) {
          verified = cached.verified;
        } else {
          // Published snapshots include the original release ZIPs. Use those bytes
          // directly, with the same digest and entry checks as an imported file.
          const response = await fetch(new URL(`../../${chosen.zip.name}`, import.meta.url));
          if (!response.ok) throw new Error(`Download ${chosen.zip.name} and choose it under "Use a downloaded file" to continue.`);
          verified = await verifyReleaseZip(await response.arrayBuffer(), { release: releasePolicy(chosen) });
          cached = { record: chosen, verified };
        }
      } catch (error) {
        throw new Error(mismatchMessage(error, chosen, picker), { cause: error });
      }
      const editor = useEditor.checked ? getConfig?.() : null;
      if (useEditor.checked && !editor) throw new Error("Configure has no settings to use. Open Configure, or use the release's own RRMODS.txt.");
      const configFile = editor ? null : config.files?.[0] ?? null;
      const configText = editor ? editor.text : configFile ? await configFile.text() : undefined;
      if (current !== revision) return;
      const problem = installProblem(configText ?? new TextDecoder().decode(verified.files["RRMODS.txt"]));
      if (problem) {
        output.textContent = `Verified RRMODS ${verified.version} SHA-256. This configuration cannot be used: ${problem}`;
        return;
      }
      if (exportConfig) {
        saveFile("RRMODS.txt", configText ?? verified.files["RRMODS.txt"]);
        output.textContent = `Downloaded RRMODS.txt for RRMODS ${verified.version}. Copy it to the USB root.`;
        return;
      }
      output.textContent = `Verified RRMODS ${verified.version} SHA-256. ${configText === undefined
        ? "Ready to copy the release files. If the stick already has an RRMODS.txt, Studio keeps that one by default."
        : "Ready to copy your settings."}`;
      onVerified({ ...verified, configText, configFile, fromConfigure: Boolean(editor) });
    } catch (error) {
      if (current === revision) output.textContent = error.message;
    } finally { verify.disabled = saveConfig.disabled = false; }
  }
  verify.addEventListener("click", () => prepare());
  saveConfig.addEventListener("click", () => prepare({ exportConfig: true }));
  const element = el("div", { class: "form-stack" }, [
    useLabel,
    source,
    el("div", { class: "button-row" }, [saveConfig, verify]),
    el("details", { class: "install-file-options" }, [
      el("summary", { text: "Use a downloaded file or import settings" }),
      el("label", { class: "file-field" }, ["Release ZIP ", zip]),
      el("label", { class: "file-field" }, ["Optional RRMODS.txt ", config]),
    ]),
    output,
  ]);
  return {
    element,
    reset() { clear(); showSource(); },
    /** Configure changed: a verification made with older settings is dropped. */
    refreshConfig() {
      const next = getConfig?.()?.text;
      if (next !== seenText && useEditor.checked) clear();
      seenText = next;
      showSource();
    },
    /** Choose Configure's settings, as its "Install with these settings" button asks. */
    useConfigure() {
      config.value = "";
      useEditor.checked = picker.release?.version === picker.sourceVersion && Boolean(getConfig?.());
      clear();
      showSource();
    },
  };
}

/** Why a verified release and its settings are out of date, or "". Read right before the first write. */
async function outOfDate(release, { isCurrent, getConfig, backedUp }) {
  // A file changed on disk since it was chosen no longer reads, or reads differently.
  const text = release.configFile ? await release.configFile.text().catch(() => null) : release.configText;
  if (text !== release.configText) return "The chosen RRMODS.txt changed. Choose it and verify again.";
  if (!isCurrent()) return "The release or configuration changed. Verify it again.";
  if (release.fromConfigure && getConfig?.()?.text !== release.configText) return "Your settings changed in Configure. Verify the release again to use them.";
  return backedUp() ? "" : "Back up the entire USB stick and tick the box first.";
}

/**
 * The manifest review. show(manifest) resolves true only when the user presses
 * the confirm button; close() takes the question away, as a no.
 */
function manifestReview(container) {
  let answer = null;
  const finish = (value) => { container.replaceChildren(); answer?.(value); answer = null; };
  return {
    close: () => finish(false),
    show: (manifest) => new Promise((resolve) => {
      answer = resolve;
      const write = el("button", { type: "button", class: "button primary", text: "Write these changes", on: { click: () => finish(true) } });
      container.replaceChildren(el("div", { class: "notice warning" }, [
        el("strong", { text: `Review the changes to the selected stick (RRMODS ${manifest.version})` }),
        el("p", { text: `Destination folder: ${manifest.targetName || "Selected folder"}` }),
        el("ol", {}, manifest.operations.map((op) => el("li", { text: op.description }))),
        el("details", {}, [el("summary", { text: "Settings the player will read" }),
          el("p", { text: manifest.settingsOrigin }),
          el("pre", { text: manifest.effectiveSettings || "No effective settings in this file." })]),
        el("p", { text: "Nothing else on the stick is touched. Your full USB backup is the way back if anything goes wrong." }),
        el("div", { class: "button-row" }, [
          write,
          el("button", { type: "button", class: "button secondary", text: "Cancel", on: { click: () => finish(false) } }),
        ]),
      ]));
      write.focus();
    }),
  };
}

/** Install section: manual steps first, then an optional assisted write. */
export function mountInstall(container, { getConfig, picker } = {}) {
  if (!container) throw new Error("mountInstall requires a browser container.");
  const supported = typeof globalThis.showDirectoryPicker === "function";
  const fullBackup = el("input", { type: "checkbox" });
  const keepExisting = el("input", { type: "checkbox", checked: true });
  const choose = el("button", { type: "button", class: "button primary", text: "Choose USB and review changes", disabled: true });
  const reviewBox = el("div");
  const review = manifestReview(reviewBox);
  const status = el("div", { class: "status-line", "aria-live": "polite" });
  let pendingRelease = null;
  const download = el("a", { class: "button primary", rel: "noopener", hidden: true });
  const chooser = releaseChooser({
    getConfig,
    picker,
    onChange() { pendingRelease = null; choose.disabled = true; status.replaceChildren(); review.close(); },
    onVerified(release) {
      pendingRelease = release;
      choose.disabled = !supported;
      status.textContent = `RRMODS ${release.version} verified. `
        + (supported ? "You can now choose the USB stick below." : "Follow the manual copy steps.");
    },
  });
  picker.subscribe((record) => {
    chooser.reset();
    download.hidden = !record?.zip?.url;
    if (record?.zip?.url) {
      download.href = record.zip.url;
      download.textContent = `Download ${record.zip.name}`;
    }
  });
  keepExisting.addEventListener("change", () => review.close());
  choose.addEventListener("click", async () => {
    choose.disabled = true;
    status.replaceChildren();
    try {
      const release = pendingRelease;
      if (!release) throw new Error("Verify the release ZIP before choosing a USB stick.");
      if (!fullBackup.checked) throw new Error("Back up the entire USB stick and tick the box first.");
      const root = await globalThis.showDirectoryPicker({ mode: "readwrite" });
      const inspection = await inspectUsbRoot(root);
      const keep = keepExisting.checked;
      const recheck = () => keepExisting.checked !== keep ? "The choice to keep existing settings changed. Review again."
        : outOfDate(release, { isCurrent: () => pendingRelease === release, getConfig, backedUp: () => fullBackup.checked });
      const stale = await recheck();
      if (stale) throw new Error(stale);
      if (inspection.errors.length) throw new Error("Studio could not read the selected folder. Nothing was changed.");
      const existing = Object.fromEntries(ROOT_FILES.map((name) => [name, inspection.files[name].exists]));
      const plan = planInstall({
        existing, configText: release.configText, preserveConfig: keep && release.configText === undefined && existing["RRMODS.txt"],
        version: release.version,
      });
      const configText = plan.preserveConfig
        ? await (await (await root.getFileHandle("RRMODS.txt", { create: false })).getFile()).text()
        : release.configText ?? new TextDecoder().decode(release.files["RRMODS.txt"]);
      const settingsOrigin = plan.preserveConfig ? "Existing RRMODS.txt on this stick" : release.configText != null ? "Your chosen RRMODS.txt" : "Settings included in the verified release";
      const effectiveSettings = getLoaderReport(configText).text.slice(0, CORE_CONFIG_MAX_BYTES);
      const settingsProblem = installProblem(configText);
      if (settingsProblem) throw new Error(`${settingsProblem} Choose compatible settings before preparing the USB.`);
      const result = await confirmInstall(root, plan, {
        releaseFiles: release.files, releaseIntegrity: release.sha256, fullUsbBackup: fullBackup.checked,
        inspection, inspectionToken: inspection.token,
        confirm: (manifest) => review.show({ ...manifest, targetName: root.name, settingsOrigin, effectiveSettings }), recheck,
      });
      if (!result.confirmed) {
        status.textContent = pendingRelease === release ? "Cancelled. Nothing was changed."
          : "The release or configuration changed, so this review was closed. Nothing was changed on the stick. Verify again.";
      }
      else if (!result.ok) status.replaceChildren(recoveryView("The files were written, but the check failed.", result.errors.join(" "), result.recovery));
      else {
        status.replaceChildren(el("p", { class: "notice ok" }, [
          `RRMODS ${plan.version} files written and read back. This does not prove the mods will load.`
            + " Safely eject, then follow step 4. ",
          routeLink("Check logs in Diagnose →", "diagnose"),
        ]));
      }
    } catch (error) {
      review.close();
      status.replaceChildren(error.recovery
        ? recoveryView("The install stopped part way.", error.message, error.recovery)
        : el("p", { class: "notice error", role: "alert", text: error.message }));
    } finally {
      choose.disabled = !pendingRelease || !supported;
    }
  });
  const phase = (title, open, children) => el("details", { class: "panel", open }, [el("summary", { text: title }), ...children]);
  const root = el("section", { class: "tool-panel", dataset: { rrmodsInstall: "" } }, [
    phase("1. Check the player and back up your USB", true, [
      el("p", { text: "Confirm XDJ-RR firmware 1.08 in UTILITY and a FAT32 USB in your computer’s drive info. Studio cannot check either." }),
      el("p", { text: "Back up the entire stick, including music. Try the prepared stick at home before using it live." }),
    ]),
    phase("2. Download and choose your configuration", true, [
      el("p", {}, download),
      el("p", {}, ["The ZIP contains the default settings. ", routeLink("Edit settings in Configure →", "configure"), " then download RRMODS.txt here to copy your changes."]),
      el("p", { text: "Studio can verify the included ZIP directly. If you downloaded a different copy, choose it below to check that file." }),
      chooser.element,
    ]),
    phase("3. Copy the files to USB", true, [
      el("p", { text: "Extract the ZIP and copy these two files to the top level of the backed-up USB. Save copies of any existing RRMODS files first." }),
      el("pre", { text: "USB root/\n├── autoexec.bin\n└── RRMODS.txt" }),
      el("p", { text: "Check those exact names at the USB root. Keep your music and other files where they are." }),
    ]),
    phase("Optional: let Studio copy the files", false, supported ? [
      el("p", { text: "Verify the release in step 2, then select your USB. Studio backs up the two root files and shows every change before writing." }),
      el("label", { class: "check-field" }, [keepExisting, " Keep existing RRMODS.txt if I have not chosen another configuration."]),
      el("label", { class: "check-field" }, [fullBackup, " I have backed up the entire USB stick and read the safety notes."]),
      el("div", { class: "button-row" }, choose),
      reviewBox, status,
    ] : [el("p", { text: "This browser cannot open a folder for writing. Use the manual copy in step 3." }), status]),
    phase("4. Load RRMODS and confirm it started", false, [
      el("p", {
        text: "Safely eject the USB. Boot the player fully, then insert the stick and wait for USB activity to settle. "
          + "Use SHIFT + MENU to check the mods.",
      }),
      el("p", {
        text: "If they do not load, take the stick out and open the newest RRMODS_LOG/attempt-N folder on it in Diagnose. "
          + "The player adds one such folder each time you insert the stick. You can delete RRMODS_LOG at any time.",
      }),
      el("p", { text: "Return to stock by powering the player off and on." }),
      routeLink("Check logs in Diagnose →", "diagnose"),
    ]),
  ]);
  container.append(root);
  return { element: root, refreshConfig: chooser.refreshConfig, useConfigure: chooser.useConfigure, destroy: () => root.remove() };
}
