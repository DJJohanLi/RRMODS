/*
 * RRMODS Studio: the repository files Studio reads at runtime: README.md, the
 * release source/config/RRMODS.txt and, for Configure, the C source. Studio is
 * served from the repository root, so all sit two folders above js/. Every
 * section fetches them through here; fetchImpl is injectable so Node tests never
 * touch the network.
 */

export const README_URL = new URL("../../README.md", import.meta.url);
export const SOURCE_URL = new URL("../../source/", import.meta.url);
export const RELEASE_CONFIG_URL = new URL("config/RRMODS.txt", SOURCE_URL);

/** Text of a file, or a plain-language error: "Could not load <name> (HTTP 404)." */
export async function fetchText(url, { name = String(url), fetchImpl = (...args) => globalThis.fetch(...args), cache } = {}) {
  let response;
  try {
    response = await fetchImpl(url, cache ? { cache } : undefined);
  } catch (error) {
    throw new Error(`Could not load ${name} (${error.message}).`);
  }
  if (!response.ok) throw new Error(`Could not load ${name} (HTTP ${response.status}).`);
  return response.text();
}

let readme;
/** README.md as text, fetched once per page and shared by Learn, the manual and Configure. A failed fetch can be retried. */
export function loadReadme() {
  readme ||= fetchText(README_URL, { name: "README.md" }).catch((error) => { readme = null; throw error; });
  return readme;
}

/** The release RRMODS.txt, or "" when it cannot load. For callers that work without it. */
export const releaseConfigText = () => fetchText(RELEASE_CONFIG_URL, { name: "the release RRMODS.txt" }).catch(() => "");
