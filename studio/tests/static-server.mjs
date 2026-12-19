/*
 * RRMODS Studio: a small static file server for the browser check. Serves the
 * repository root (Studio links to ../README.md, ../images and ../source) on
 * 127.0.0.1 and a free port. Development only; the site never needs Node.
 * Unlike dev-server.mjs it never rebuilds menu.wasm, so the check runs the
 * bundled build, as GitHub Pages would.
 */
import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

export const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const TYPES = {
  ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".mjs": "text/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8", ".json": "application/json; charset=utf-8", ".wasm": "application/wasm",
  ".png": "image/png", ".svg": "image/svg+xml", ".md": "text/plain; charset=utf-8", ".txt": "text/plain; charset=utf-8",
  ".zip": "application/zip",
};
/** Ports the check must never take; the user's own server runs on 8080. */
const RESERVED = new Set([8080]);

function handler(root, base) {
  return (request, response) => {
    try {
      const url = new URL(request.url, "http://localhost");
      if (!url.pathname.startsWith(base)) {
        response.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
        response.end("Outside the site");
        return;
      }
      let relative = decodeURIComponent(url.pathname.slice(base.length)).replace(/^\/+/, "");
      if (!relative || relative.endsWith("/")) relative += "index.html";
      const file = path.resolve(root, relative);
      if (!file.startsWith(`${root}${path.sep}`) || !fs.statSync(file, { throwIfNoEntry: false })?.isFile()) {
        response.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
        response.end("Not found");
        return;
      }
      response.writeHead(200, { "Content-Type": TYPES[path.extname(file)] || "application/octet-stream", "Cache-Control": "no-store" });
      if (request.method === "HEAD") response.end();
      else fs.createReadStream(file).pipe(response);
    } catch {
      response.writeHead(400, { "Content-Type": "text/plain; charset=utf-8" });
      response.end("Invalid request");
    }
  };
}

/**
 * Start serving root below base ("/", or "/RRMODS/" as GitHub Pages does).
 * Resolves to { url (of studio/), port, close() }. port 0 picks a free one.
 */
export function startStaticServer({ root = REPO_ROOT, port = 0, base = "/" } = {}) {
  if (RESERVED.has(Number(port))) return Promise.reject(new Error(`Port ${port} is reserved; choose another or use 0.`));
  const server = http.createServer(handler(path.resolve(root), base));
  return new Promise((resolve, reject) => {
    server.once("error", reject);
    server.listen(port, "127.0.0.1", () => {
      const { port: actual } = server.address();
      if (RESERVED.has(actual)) {
        server.close();
        reject(new Error(`The system chose reserved port ${actual}; run the check again.`));
        return;
      }
      resolve({
        url: `http://127.0.0.1:${actual}${base}studio/`,
        port: actual,
        close: () => new Promise((done) => { server.closeAllConnections?.(); server.close(() => done()); }),
      });
    });
  });
}

// `node tests/static-server.mjs [port]` serves until Ctrl+C, for poking at the check's view by hand.
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const { url } = await startStaticServer({ port: Number(process.argv[2] || 0) });
  console.log(`Serving the repository root: ${url}`);
}
