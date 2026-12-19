/* Public files shared by the development server and snapshot packager. */
import fs from "node:fs";
import path from "node:path";

const safePath = (file) => !file.split("/").some((part) => !part || part.startsWith("."));

export function isPublicSiteFile(file) {
  if (!safePath(file)) return false;
  return /^(?:README\.md|LICENSE|THIRD_PARTY_NOTICES\.md|RRMODS-v\d+\.\d+\.\d+(?:-[\w.-]+)?\.zip)$/.test(file)
    || /^images\/[\w./-]+\.(?:png|jpg|jpeg|webp|svg)$/i.test(file)
    || /^studio\/(?:index\.html|README\.md|CONTRIBUTING\.md|NOTICES\.txt|builds\.json|wasm\/menu\.wasm)$/.test(file)
    || /^studio\/(?:js|sim|css|assets)\/[\w./-]+\.(?:js|mjs|css|json|svg|png|webp|woff2)$/.test(file)
    || /^studio\/docs\/(?:ARCHITECTURE|ROADMAP)\.md$/.test(file)
    || /^source\/(?:build\.sh|README\.md|LICENSE|THIRD_PARTY_NOTICES\.md|config\/RRMODS\.txt)$/.test(file)
    || /^source\/src\/[\w./-]+\.[ch]$/.test(file);
}

/** Build source contains only checked-in public source and the companion's own build tools. */
function isBuildSource(file) {
  if (file === "studio/.gitignore" || file === "source/third_party/xz/upstream/pdb/.gitignore") return true;
  if (!safePath(file) || file.endsWith(".wasm") || file.endsWith(".zip")) return false;
  return isPublicSiteFile(file)
    || /^studio\/(?:AGENTS\.md|package\.json|dev-(?:menu|server)\.mjs)$/.test(file)
    || /^studio\/(?:wasm|tests|tools)\/[\w./-]+\.(?:c|h|mjs|js|sh|json|txt|md)$/.test(file)
    || /^source\/tools\/xz_sync\.sh$/.test(file)
    || /^source\/third_party\/(?:xz|dr_libs)\/(?:[\w./-]+\.(?:c|h|patch|py|md|txt|lock|list)|LICENSE)$/i.test(file);
}

/** Reject symlinks, including parent folders. */
function resolveRegularFile(root, relative) {
  const base = fs.realpathSync(root);
  const file = path.join(base, relative);
  try {
    return fs.realpathSync(file) === file && fs.statSync(file).isFile() ? file : null;
  } catch (error) {
    if (["ENOENT", "ENOTDIR", "ELOOP"].includes(error.code)) return null;
    throw error;
  }
}

export const resolvePublicFile = (root, relative) => isPublicSiteFile(relative) ? resolveRegularFile(root, relative) : null;
export const resolveBuildSourceFile = (root, relative) => isBuildSource(relative) ? resolveRegularFile(root, relative) : null;
