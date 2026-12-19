/* Checkout-driven WASM builds for Studio's localhost development server
 * (dev-server.mjs). When a C source, header or the build script changes,
 * menu.wasm is rebuilt into a temporary file and served in place of the
 * bundled studio/wasm/menu.wasm, which is never overwritten. The terminal
 * says what changed and whether the build worked. Development only. */
import { execFile } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdtemp, readFile, readdir, rm, stat } from "node:fs/promises";
import { tmpdir } from "node:os";
import path from "node:path";
import { promisify } from "node:util";

const exec = promisify(execFile);
/* What menu.wasm is built from (wasm/build-menu.sh). */
const ROOTS = ["source/src", "source/config", "source/third_party/xz/upstream", "source/third_party/xz/patches", "studio/wasm"];
const INPUT = /\.(?:c|h|sh|mjs|patch)$|^RRMODS\.txt$/;
const BUILD_TIMEOUT_MS = 30000;
const LIST_CHANGED = 5;            /* name at most this many changed files */

/* Size and times of every input file, by path. */
async function sourceFiles(root) {
  const files = new Map();
  async function scan(directory) {
    for (const item of (await readdir(path.join(root, directory), { withFileTypes: true }))
      .sort((a, b) => a.name.localeCompare(b.name))) {
      if (item.name.startsWith(".") || item.name === "build") continue;
      const relative = path.join(directory, item.name);
      if (item.isDirectory()) await scan(relative);
      else if (item.isFile() && INPUT.test(item.name)) {
        const info = await stat(path.join(root, relative), { bigint: true });
        files.set(relative, `${info.size}:${info.mtimeNs}:${info.ctimeNs}`);
      }
    }
  }
  for (const directory of ROOTS) await scan(directory);
  return files;
}

function stampOf(files) {
  const hash = createHash("sha256");
  for (const [relative, stamp] of files) hash.update(`${relative}:\0${stamp}\n`);
  return hash.digest("hex");
}

/* Files added, removed or changed since `before` (null: the first build). */
function changes(before, after) {
  if (!before) return "first build";
  const changed = [...new Set([...before.keys(), ...after.keys()])].filter((file) => before.get(file) !== after.get(file));
  const shown = changed.slice(0, LIST_CHANGED).join(", ");
  return changed.length > LIST_CHANGED ? `${shown} and ${changed.length - LIST_CHANGED} more` : shown || "no file";
}

function artifact(bytes) {
  return { bytes, etag: `"${createHash("sha256").update(bytes).digest("hex")}"` };
}

async function build(root, output) {
  await exec("sh", [path.join(root, "studio/wasm/build-menu.sh")], {
    env: { ...process.env, STUDIO_WASM_OUTPUT: output },
    timeout: BUILD_TIMEOUT_MS,
  });
}

/**
 * A polling browser requests menu.wasm on this path; read() answers with
 * { bytes, etag, status }, status "source" (built from this checkout),
 * "previous" (the last good build, the newest one failed) or "bundled".
 * Concurrent reads share one build.
 */
export function createDevelopmentMenu(root, { compile = build, report = console.log } = {}) {
  let attempted;           /* stamp of the sources last built (or tried) */
  let attemptedFiles = null;
  let previous;
  let status = "bundled";
  let pending;

  async function update() {
    const files = await sourceFiles(root);
    const stamp = stampOf(files);
    if (stamp !== attempted) {
      const why = changes(attemptedFiles, files);
      attempted = stamp;
      attemptedFiles = files;
      const started = Date.now();
      const directory = await mkdtemp(path.join(tmpdir(), "rrmods-studio-dev-"));
      try {
        const output = path.join(directory, "menu.wasm");
        await compile(root, output);
        const bytes = await readFile(output);
        await WebAssembly.compile(bytes);
        if (stampOf(await sourceFiles(root)) === stamp) {
          previous = artifact(bytes);
          status = "source";
          report(`Studio rebuilt menu.wasm from this checkout in ${((Date.now() - started) / 1000).toFixed(1)} s (${bytes.length} bytes; ${why}).`);
        } else {
          // A file was saved during the build: never publish it as the current checkout. The next request rebuilds.
          attempted = undefined;
          status = previous ? "previous" : "bundled";
        }
      } catch (error) {
        status = previous ? "previous" : "bundled";
        report(`Studio menu.wasm build failed (${why}); serving the ${status === "previous" ? "last good" : "bundled"} build.\n${error.stderr?.trim() || error.message}`);
      } finally {
        await rm(directory, { recursive: true, force: true });
      }
    }
    return { ...(previous || artifact(await readFile(path.join(root, "studio/wasm/menu.wasm")))), status };
  }

  return {
    read() {
      pending ??= update().finally(() => { pending = null; });
      return pending;
    },
  };
}
