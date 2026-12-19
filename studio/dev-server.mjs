/* Optional localhost development server (npm start). Serves the repository
 * root's public files, so Studio's links to the manual, release files and artwork
 * resolve, and (unless STUDIO_STATIC=1) serves menu.wasm rebuilt from this
 * checkout (dev-menu.mjs). Listens on 127.0.0.1 only; synchronous file reads
 * are fine at that scale. The deployed Studio needs no Node runtime. */
import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { createDevelopmentMenu } from "./dev-menu.mjs";
import { resolvePublicFile } from "./tools/site-files.mjs";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const port = Number(process.env.PORT || 8080);
const liveMenu = process.env.STUDIO_STATIC !== "1" ? createDevelopmentMenu(root) : null;
const MENU_PATH = "studio/wasm/menu.wasm";
const types = { ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".mjs": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8", ".json": "application/json; charset=utf-8", ".wasm": "application/wasm", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp", ".woff2": "font/woff2", ".png": "image/png", ".svg": "image/svg+xml", ".md": "text/plain; charset=utf-8", ".txt": "text/plain; charset=utf-8", ".zip": "application/zip" };

function plain(response, code, text) {
  response.writeHead(code, { "Content-Type": "text/plain; charset=utf-8" });
  response.end(text);
}

http.createServer(async (request, response) => {
  response.setHeader("X-Content-Type-Options", "nosniff");
  response.setHeader("Cross-Origin-Resource-Policy", "same-origin");
  response.setHeader("X-Frame-Options", "DENY");
  response.setHeader("Referrer-Policy", "no-referrer");
  // Accept only the address this loopback server actually listens on.
  // In particular, a public domain resolving to loopback cannot address it.
  const localPort = request.socket.localPort;
  if (![ `127.0.0.1:${localPort}`, `localhost:${localPort}` ].includes(request.headers.host)) {
    plain(response, 403, "Use the local Studio address"); return;
  }
  if (request.method !== "GET" && request.method !== "HEAD") { plain(response, 405, "Method not allowed"); return; }
  let relative;
  try {
    relative = decodeURIComponent(new URL(request.url, "http://localhost").pathname).replace(/^\/+/, "");
    if (relative.includes("\0")) throw new Error("NUL in path");
  } catch {
    plain(response, 400, "Invalid request");
    return;
  }
  try {
    if (!relative || relative === "studio") {
      response.writeHead(302, { Location: `/studio/${new URL(request.url, "http://localhost").search}` });
      response.end();
      return;
    }
    if (relative === "studio/") relative = "studio/index.html";
    const useBundled = new URL(request.url, "http://localhost").searchParams.get("build") === "bundled";
    if (liveMenu && !useBundled && relative === MENU_PATH) {
      const { bytes, etag, status } = await liveMenu.read();
      const same = request.headers["if-none-match"] === etag;
      response.writeHead(same ? 304 : 200, {
        "Content-Type": "application/wasm", "Cache-Control": "no-store", ETag: etag, "X-Studio-Menu": status,
      });
      response.end(same || request.method === "HEAD" ? undefined : bytes);
      return;
    }
    const file = resolvePublicFile(root, relative);
    if (!file) { plain(response, 404, "Not found"); return; }
    response.writeHead(200, { "Content-Type": types[path.extname(file)] || "text/plain; charset=utf-8", "Cache-Control": "no-store" });
    if (request.method === "HEAD") response.end();
    else if (liveMenu && relative === "studio/index.html") {
      /* Tells the simulator to poll for new builds (sim/ui.js watchBuild). */
      const html = fs.readFileSync(file, "utf8");
      response.end(html.replace("</head>", `  <meta name="rrmods-studio-live-menu" content="${!useBundled}">\n</head>`));
    } else fs.createReadStream(file).pipe(response);
  } catch (error) {
    console.error(`Studio dev server: ${request.method} /${relative}: ${error.message}`);
    if (!response.headersSent) plain(response, 500, "Server error");
    else response.end();
  }
}).listen(port, "127.0.0.1", () => {
  console.log(`RRMODS Studio: http://127.0.0.1:${port}/studio/`);
  console.log(liveMenu
    ? "menu.wasm is rebuilt from this checkout when Simulate asks for it and a C file changed (STUDIO_STATIC=1 serves the bundled file)."
    : "Serving the bundled menu.wasm (STUDIO_STATIC=1).");
});
