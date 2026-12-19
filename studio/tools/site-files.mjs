/* Public files shared by the development server and snapshot packager. */
import fs from "node:fs";
import path from "node:path";

export function isPublicSiteFile(file) {
  if (file.split("/").some((part) => !part || part.startsWith("."))) return false;
  return /^(?:README\.md|LICENSE|THIRD_PARTY_NOTICES\.md|RRMODS-v\d+\.\d+\.\d+(?:-[\w.-]+)?\.zip)$/.test(file)
    || /^images\/[\w./-]+\.(?:png|jpg|jpeg|webp|svg)$/i.test(file)
    || /^studio\/(?:index\.html|README\.md|CONTRIBUTING\.md|NOTICES\.txt|builds\.json|wasm\/menu\.wasm)$/.test(file)
    || /^studio\/(?:js|sim|css|assets)\/[\w./-]+\.(?:js|mjs|css|json|svg|png|webp|woff2)$/.test(file)
    || /^studio\/docs\/(?:ARCHITECTURE|ROADMAP)\.md$/.test(file)
    || /^source\/(?:build\.sh|README\.md|LICENSE|THIRD_PARTY_NOTICES\.md|config\/RRMODS\.txt)$/.test(file)
    || /^source\/src\/[\w./-]+\.[ch]$/.test(file);
}

/** Reject symlinks, including parent folders, and all files outside the allowlist. */
export function resolvePublicFile(root, relative) {
  if (!isPublicSiteFile(relative)) return null;
  const base = fs.realpathSync(root);
  const file = path.join(base, relative);
  try {
    return fs.realpathSync(file) === file && fs.statSync(file).isFile() ? file : null;
  } catch (error) {
    if (["ENOENT", "ENOTDIR", "ELOOP"].includes(error.code)) return null;
    throw error;
  }
}
