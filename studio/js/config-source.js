/*
 * RRMODS Studio: settings and modules the RRMODS C source reads, found by
 * reading the source files this site is served with. It lets Configure offer a
 * module that is not in RRMODS.txt yet, such as an experimental one. Loaded in
 * the background after Configure has started; without it nothing is missing but
 * those rows. Parsing is pure. Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { SOURCE_URL, fetchText } from "./repo-files.js";

const MODULE = /const rrm_module rrm_mod_(\w+)\s*=\s*\{\s*"(\w+)"\s*,\s*([01])\b/g;
const SWITCH = /rrm_cfg_on\(\s*"(\w+)"\s*,\s*([01])\s*\)/g;
const NUMBER = /\bnum\(\s*"(\w+)"\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)/g;   // key, default, lowest, highest (fxeq.c)
const TEXT = /rrm_cfg\(\s*"(\w+)"/g;
const COMPARED = /!strcmp\(\s*\w+\s*,\s*"(\w+)"\s*\)/g;

/** The library's own C files, from build.sh's SRCS list. Third-party files hold no RRMODS settings. */
export function sourceFiles(buildScript) {
  const list = /^SRCS="([^"]+)"/m.exec(String(buildScript ?? ""))?.[1] ?? "";
  return list.split(/\s+/).filter((file) => /^src\/[\w./-]+\.c$/.test(file) && !file.includes(".."));
}

/** A comment without the development build IDs in it, such as "(d35)". */
const tidy = (comment) => comment.replace(/\s*\([^)]*\bd\d+\w*[^)]*\)/g, "").replace(/\s+/g, " ").trim();

/**
 * Map(key -> { key, module, type, fallback, min, max, values, comment, file })
 * from C texts (Map or object of file name -> text). type is "boolean",
 * "integer" or "text"; fallback is the value an absent line has, or null;
 * readAsText is set when the code also reads the value itself, not just on/off.
 */
export function parseSource(files) {
  const found = new Map();
  const all = [...(files instanceof Map ? files : Object.entries(files))];
  const purpose = new Map(all.flatMap(([, code]) => [...code.matchAll(/extern const rrm_module rrm_mod_(\w+);\s*\/\*\s*(?:[\w/]+:\s*)?(.*?)\s*\*\//g)]
    .map((match) => [match[1], tidy(match[2])])));
  const add = (key, facts) => found.set(key, { key, module: false, type: "text", fallback: null, values: [], comment: "", ...found.get(key), ...facts });
  for (const [file, code] of all) {
    for (const [, id, key, on] of code.matchAll(MODULE)) add(key, { module: true, type: "boolean", fallback: on === "1" ? "on" : "off", comment: purpose.get(id) ?? "", file });
  }
  for (const [file, code] of all) {
    for (const line of code.split("\n")) {
      const comment = tidy(/\/\*\s*(.*?)\s*\*\/\s*$/.exec(line)?.[1] ?? "");
      const facts = (key) => ({ file: found.get(key)?.file ?? file, comment: found.get(key)?.comment || comment });
      for (const [, key, on] of line.matchAll(SWITCH)) if (!found.get(key)?.module) add(key, { type: "boolean", fallback: on === "1" ? "on" : "off", ...facts(key) });
      for (const [, key, fallback, min, max] of line.matchAll(NUMBER)) add(key, { type: "integer", fallback, min: Number(min), max: Number(max), ...facts(key) });
      for (const [, key] of line.matchAll(TEXT)) {
        const values = [...line.matchAll(COMPARED)].map((match) => match[1]);
        add(key, { readAsText: true, values: [...new Set([...(found.get(key)?.values ?? []), ...values])], ...facts(key) });
      }
    }
  }
  return found;
}

/** Fetch and parse the C source. Resolves to an empty Map when it is not served with the site. */
export async function loadSourceSettings(fetchImpl) {
  const options = fetchImpl ? { fetchImpl } : {};
  try {
    const files = sourceFiles(await fetchText(new URL("build.sh", SOURCE_URL), options));
    const texts = await Promise.all(files.map((file) => fetchText(new URL(file, SOURCE_URL), options).then((text) => [file, text], () => [file, ""])));
    return parseSource(new Map(texts));
  } catch {
    return new Map();
  }
}
