/*
 * RRMODS Studio: the one check a settings file must pass before Install writes
 * it to a stick. Used when a ZIP is verified, when the install is planned and
 * again right before the first write. Export and preview only warn about the
 * player's limits; here a setting that would not arrive as written stops the
 * install, including unfamiliar keys. Pure.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import {
  CORE_CONFIG_MAX_BYTES, LOADER_MAX_LINES, SETTINGS_SCHEMA, SETTING_ORDER, getLoaderReport, parseConfig, settingValue, unsafeConfigReason,
  validateConfig,
} from "./config.js";

/** Color FX reads each bank into 96 bytes (mods/colorfx/colorfx.c:581). */
const BANK_MAX_CHARS = 95;

/** Unknown keys, lowercase, with the value the file gives them last. */
const unknownValues = (state) => new Map(Object.entries(state)
  .filter(([key]) => !Object.hasOwn(SETTINGS_SCHEMA, key.toLowerCase())).map(([key, value]) => [key.toLowerCase(), value]));

/**
 * Settings the player would not read as the file says: [{ key, reason }].
 * reason is "lines" (past the loader's 40), "bytes" (past the core's read),
 * "characters" (the loader's filter changes the line) or "length".
 */
function lostSettings(source) {
  const full = parseConfig(source);
  const copied = getLoaderReport(String(source)).text;                  // what the loader puts in RAM
  const inRam = parseConfig(copied);
  const read = parseConfig(copied.slice(0, CORE_CONFIG_MAX_BYTES));     // what the core reads of it
  const everyLine = parseConfig(String(source).split("\n").map((line) => getLoaderReport(line).text.trimEnd()).join("\n"));
  const lost = [];
  for (const key of SETTING_ORDER) {
    const want = settingValue(full, key);
    // The loader itself reads rrfx_select from its copy, in lowercase only (autoexec.in.sh:144).
    const got = key === "rrfx_select" ? loaderSelection(copied) : settingValue(read, key);
    if (want !== got) {
      const reason = settingValue(everyLine, key) !== want || (key === "rrfx_select" && settingValue(inRam, key) === want) ? "characters"
        : settingValue(inRam, key) !== want ? "lines" : "bytes";
      lost.push({ key, reason });
    } else if (SETTINGS_SCHEMA[key].type === "bank" && bankText(read, copied, key).length > BANK_MAX_CHARS) lost.push({ key, reason: "length" });
  }
  const [wanted, filtered, ram, core] = [full, everyLine, inRam, read].map(unknownValues);
  for (const key of wanted.keys()) {
    const want = wanted.get(key);
    if (filtered.get(key) !== want) lost.push({ key, reason: "characters" });
    else if (ram.get(key) !== want) lost.push({ key, reason: "lines" });
    else if (core.get(key) !== want) lost.push({ key, reason: "bytes" });
  }
  return lost;
}

function loaderSelection(copied) {
  const values = [...copied.matchAll(/^ *rrfx_select *= *(.*)$/gm)].map((match) => match[1].replaceAll(" ", "").toLowerCase());
  return values.at(-1) ?? "";
}

function bankText(state, copied, key) {
  if (!Object.hasOwn(state, key)) return "";
  return [...copied.matchAll(new RegExp(`^ *${key} *= *(.*?) *$`, "gim"))].at(-1)?.[1] ?? "";
}

const REASONS = {
  lines: `would be lost. The player copies only the first ${LOADER_MAX_LINES} setting lines. Remove lines you do not need.`,
  bytes: `would be lost or cut. The player reads only the first ${CORE_CONFIG_MAX_BYTES} bytes. Shorten the file.`,
  characters: "would change, because the player drops some characters in the name or value. Use lowercase names and A-Z, 0-9, _ , ; . and spaces.",
  length: `would be cut. The player reads ${BANK_MAX_CHARS} characters of one bank. Remove spare spaces.`,
};

/** Why this RRMODS.txt must not go on a stick, in plain words, or "" when it may. */
export function installProblem(source) {
  const unsafe = unsafeConfigReason(source);
  if (unsafe) return unsafe;
  const full = parseConfig(source);
  // The loader removes every space from rrfx_select. Compare its effective
  // value with the literal input, not Studio's normalized enum value.
  const requested = String(source).split("\n").map((line) => /^[ \t]*rrfx_select[ \t]*=[ \t]*(.*)$/.exec(line)?.[1].replace(/[ \t\r]+$/g, "")).filter((value) => value !== undefined).at(-1) ?? "";
  const copied = getLoaderReport(String(source)).text;
  const effective = loaderSelection(copied);
  const literal = requested.toLowerCase();
  const withoutSpaces = literal.replaceAll(" ", "");
  if (literal !== effective && withoutSpaces === effective) {
    return "rrfx_select: the loader removes every space, changing its value from \"" + literal + "\" to \"" + effective + "\". Use the exact value the player will read.";
  }
  const cleaned = requested.replace(/[^A-Za-z0-9_,;. ]/g, "").replaceAll(" ", "").toLowerCase();
  if (literal !== effective && cleaned === effective) {
    return "rrfx_select: the loader removes unsupported characters, changing its value from \"" + literal + "\" to \"" + effective + "\". Use the exact value the player will read.";
  }
  const { errors } = validateConfig(full);
  if (errors.length) return errors.join(" ");
  const lost = lostSettings(source);
  return Object.keys(REASONS).map((reason) => {
    const keys = lost.filter((item) => item.reason === reason).map((item) => item.key);
    return keys.length ? `${keys.join(", ")}: ${keys.length === 1 ? "this setting" : "these settings"} ${REASONS[reason]}` : "";
  }).filter(Boolean).join(" ");
}
