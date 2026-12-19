#!/usr/bin/env node
/*
 * RRMODS Studio browser check: `npm run check:browser`.
 * Starts its own static server for the repository root on a free port, opens
 * Studio in Chrome through Playwright, runs the step files in tests/browser/
 * in order, and shuts everything down. Development only: it never runs RRMODS
 * tests, firmware code, injection or debug scripts, and never uses the network
 * beyond 127.0.0.1: other requests are refused and fail the check, except
 * GitHub's API, which steps answer from a fixture. An error on any page a step
 * opens, or a step that skips itself, fails the check.
 *
 *   STUDIO_PLAYWRIGHT  path to Playwright's index.mjs when `import("playwright")` cannot find it
 *   STUDIO_CHROME      Chrome or Chromium executable; else common install paths, else Playwright's own
 *   STUDIO_URL         check an already running server instead, e.g. http://127.0.0.1:8080/studio/
 *   STUDIO_STEPS       comma-separated step names to run only those and the steps they need
 *   STUDIO_SCREENSHOT  save the simulator to this PNG path
 */
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { pathToFileURL } from "node:url";
import { allowedErrors } from "./browser/helpers.mjs";
import { startStaticServer } from "./static-server.mjs";

/** Steps in run order, each with the steps whose page state it builds on. */
const NEEDS = {
  shell: [], navigation: [], simulate: ["shell"], learn: ["simulate"], configure: ["shell"], install: ["configure"], "configure-install": ["install"],
  "usb-write": [], diagnose: ["shell"], "simulator-log": ["shell"], manual: ["shell"], "manual-contents": ["manual"], phone: [], "self-update": [], deploy: [],
};
const STEPS = Object.keys(NEEDS);

const CHROME_PATHS = {
  darwin: ["/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", "/Applications/Chromium.app/Contents/MacOS/Chromium",
    path.join(os.homedir(), "Applications/Google Chrome.app/Contents/MacOS/Google Chrome")],
  linux: ["/usr/bin/google-chrome", "/usr/bin/google-chrome-stable", "/usr/bin/chromium", "/usr/bin/chromium-browser", "/snap/bin/chromium"],
  win32: [`${process.env.PROGRAMFILES}\\Google\\Chrome\\Application\\chrome.exe`, `${process.env["PROGRAMFILES(X86)"]}\\Google\\Chrome\\Application\\chrome.exe`,
    `${process.env.LOCALAPPDATA}\\Google\\Chrome\\Application\\chrome.exe`],
};

function fail(message) {
  console.error(`\nbrowser check: ${message}\n`);
  process.exit(2);
}

/** Playwright from STUDIO_PLAYWRIGHT, a normal import, or the global npm folder. */
async function loadPlaywright() {
  const tried = [];
  const candidates = [process.env.STUDIO_PLAYWRIGHT, "playwright", "playwright-core"].filter(Boolean);
  try {
    const global = execFileSync("npm", ["root", "-g"], { encoding: "utf8", stdio: ["ignore", "pipe", "ignore"] }).trim();
    for (const name of ["playwright", "playwright-core"]) {
      const entry = path.join(global, name, "index.mjs");
      if (fs.existsSync(entry)) candidates.push(entry);
    }
  } catch { /* no npm on PATH: skip the global folder */ }
  for (const candidate of candidates) {
    const specifier = fs.existsSync(candidate) ? pathToFileURL(path.resolve(candidate)).href : candidate;
    try {
      const module = await import(specifier);
      const chromium = module.chromium ?? module.default?.chromium;
      if (chromium) return chromium;
      tried.push(`${candidate} (no chromium export)`);
    } catch (error) {
      tried.push(`${candidate} (${error.code || error.message})`);
    }
  }
  fail(`Playwright was not found. Tried: ${tried.join("; ")}.
  Install it outside Studio (it is never a site dependency), for example \`npm i -g playwright\`,
  or point STUDIO_PLAYWRIGHT at an existing copy: STUDIO_PLAYWRIGHT=/path/to/node_modules/playwright/index.mjs`);
}

/** Chrome from STUDIO_CHROME or a common install path; undefined lets Playwright use its own Chromium. */
function findChrome() {
  if (process.env.STUDIO_CHROME) {
    if (!fs.existsSync(process.env.STUDIO_CHROME)) fail(`STUDIO_CHROME does not exist: ${process.env.STUDIO_CHROME}`);
    return process.env.STUDIO_CHROME;
  }
  return (CHROME_PATHS[process.platform] || []).find((file) => file && fs.existsSync(file));
}

async function launch(chromium) {
  const executablePath = findChrome();
  try {
    return { browser: await chromium.launch({ executablePath, chromiumSandbox: true }), executablePath };
  } catch (error) {
    fail(`Chrome could not start${executablePath ? ` from ${executablePath}` : " (no Chrome found, and Playwright's own Chromium is not installed)"}.
  Set STUDIO_CHROME to a Chrome or Chromium executable, or run \`npx playwright install chromium\`.
  ${error.message.split("\n")[0]}`);
  }
}

const chromium = await loadPlaywright();
const only = process.env.STUDIO_STEPS?.split(",").map((name) => name.trim()).filter(Boolean);
const unknown = only?.filter((name) => !STEPS.includes(name)) ?? [];
if (unknown.length) fail(`Unknown step(s) ${unknown.join(", ")}. Steps: ${STEPS.join(", ")}.`);
const wanted = new Set();
const want = (name) => { for (const need of NEEDS[name]) want(need); wanted.add(name); };
for (const name of only ?? STEPS) want(name);
const server = process.env.STUDIO_URL ? null : await startStaticServer();
const base = process.env.STUDIO_URL || server.url;
const { browser: chrome, executablePath } = await launch(chromium);
console.log(`Studio ${base} · ${executablePath ? path.basename(executablePath) : "Playwright Chromium"}`);

const errors = [];
let passed = 0;
let current = "";
const isLocal = (url) => ["127.0.0.1", "localhost"].includes(url.hostname) || !/^https?:$/.test(url.protocol);
/** Steps open pages through this, so every page is kept offline and watched, not only the shared one. */
const browser = {
  async newPage(options) {
    const opened = await chrome.newPage(options);
    const report = (text) => {
      if (!(allowedErrors.get(opened) ?? []).some((pattern) => pattern.test(text))) errors.push(`${current}: ${text}`);
    };
    opened.on("pageerror", (error) => report(error.message));
    opened.on("console", (message) => { if (message.type() === "error") report(`${message.text()} ${message.location().url}`.trim()); });
    // A step's own route() for a host is added later and wins over this one.
    await opened.route((url) => !isLocal(url), (route) => {
      report(`request to another host: ${route.request().url()}`);
      return route.abort();
    });
    return opened;
  },
};
const page = await browser.newPage({ viewport: { width: 1280, height: 800 }, deviceScaleFactor: 1 });
page.setDefaultTimeout(10000);
try {
  for (const name of STEPS) {
    if (!wanted.has(name)) continue;
    current = name;
    const step = await import(`./browser/${name}.mjs`);
    const started = Date.now();
    const result = await step.default({ browser, page, base });
    const seconds = ((Date.now() - started) / 1000).toFixed(1);
    assert.ok(!result?.skipped, `a required step may not skip: ${result?.skipped}`);
    assert.deepEqual(errors, [], "no page logged an error (a step that expects one says so with allowErrors)");
    passed += 1;
    console.log(`PASS ${step.title} (${seconds} s)`);
  }
  console.log(`PASS browser check: ${passed} of ${STEPS.length} steps`);
} catch (error) {
  console.error(`FAIL ${current}`);
  if (errors.length) console.error(`Page errors so far: ${errors.join(" | ")}`);
  throw error;
} finally {
  await chrome.close();
  await server?.close();
}
