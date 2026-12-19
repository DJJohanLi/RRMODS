/*
 * RRMODS Studio: the application shell. Hash routing (#<section>/<detail>/<more>),
 * lazy mounting of each section into its root in index.html, keyboard focus on
 * navigation, and the few hand-offs between sections (Configure to Simulate and
 * Install, simulator logs to Diagnose). Sections keep their in-memory state
 * across navigation. No runtime dependencies or backend.
 */
import { mountSimulator } from "../sim/ui.js";
import { createConfigPanel } from "./config-panel.js";
import { mountManual } from "./manual.js";
import { installLightbox } from "./lightbox.js";
import { mountInstall } from "./install.js";
import { mountDiagnostics } from "./diagnostics.js";
import { mountFeatureDirectory, mountFeatureShowcase } from "./features.js";
import { startLesson } from "./lessons.js";
import { escapeHtml, routeHash } from "./dom.js";
import { clearPreferences } from "./preferences.js";
import { settingsVersion } from "./releases.js";
import { releasePicker } from "./release-picker.js";
import { RELEASE_CONFIG_URL, fetchText, releaseConfigText } from "./repo-files.js";

const $ = (selector) => document.querySelector(selector);
const mounted = {};   // route -> what its mount function returned; plus "manual"
let lesson;
let lastPath;
let configEdited = false;
let versions;
let configChosen = false;   // the user pressed "Install with these settings" in Configure

/**
 * The six sections, in page order. root: the element a section mounts into;
 * mount: called once, the first time the route is shown. Discover's showcase
 * is static enough to mount at startup.
 */
const SECTIONS = {
  discover: { root: null, mount: null },
  learn: { root: "#feature-directory-root", mount: (root) => mountFeatureDirectory(root) },
  simulate: { root: "#simulator-root", mount: mountSimulate },
  configure: { root: "#config-root", mount: mountConfigure },
  install: { root: "#install-root", mount: mountInstallSection },
  diagnose: { root: "#diagnostics-root", mount: (root) => mountDiagnostics(root) },
};

function mountSimulate(root) {
  // Boot from Configure's file once edited, else the release RRMODS.txt, as a stick would.
  const config = configEdited && mounted.configure ? Promise.resolve(mounted.configure.serialize()) : releaseConfigText();
  const simulator = mountSimulator(root, {
    config,
    followConfig: configEdited ? null : RELEASE_CONFIG_URL,
    onOpenLog: openLogInDiagnose,
  });
  // A failed start is on the page already (sim/ui.js); it is not an unhandled error as well.
  simulator.ready?.catch?.(() => {});
  window.rrmodsSimulator = simulator;      // for the browser check and the dev console
  root.setAttribute("aria-busy", "false");
  return simulator;
}

function mountConfigure(root) {
  return createConfigPanel(root, {
    onChange() {
      configEdited = true;
      mounted.simulate?.applyConfig(mounted.configure.serialize());
      mounted.install?.refreshConfig();   // Install drops a verification made with older settings
    },
    onInstall: installWithConfigure,
  });
}

function mountInstallSection(root) {
  return mountInstall(root, {
    picker: versions,
    // Read live at verify and plan time: { text, changes, problem } from Configure, or null.
    getConfig: () => (configEdited || configChosen ? mounted.configure?.installState() ?? null : null),
  });
}

/** Configure's "Install with these settings": show Install with Configure's file chosen. */
function installWithConfigure() {
  configChosen = true;
  navigate("install");
  versions?.useSourceRelease().then(() => mounted.install?.useConfigure());
}

/** The simulator's "Open in Diagnose": show Diagnose and analyse the simulated rrmods_log.txt there. */
function openLogInDiagnose(text) {
  navigate("diagnose");
  return mounted.diagnose?.loadLog(text, { source: "simulator" });
}

const isRoute = (path) => Object.hasOwn(SECTIONS, path.split("/")[0]);

function currentPath() {
  const path = location.hash.slice(1).replace(/^emulat(?:e|or)(?=\/|$)/, "simulate");
  if (path === "main" && lastPath) return lastPath;   // the skip link's target, not a section
  return isRoute(path) ? path : "discover";
}

/**
 * Move keyboard and screen-reader focus to what a navigation showed: the
 * heading or card it points at, the simulator (its shortcuts need focus), else
 * the section's title. Never on the first load.
 */
function focusView(route, target) {
  const view = $(`[data-view="${route}"]`);
  let element = target;
  if (route === "simulate" && mounted.simulate?.root) {
    element = mounted.simulate.root;
    element.setAttribute("role", "group");
    element.setAttribute("aria-labelledby", "simulate-title");
  }
  if (!element && route === "learn" && !$("#manual-root").hidden) element = $("#manual-root");
  element ||= view.querySelector("h1");
  if (!element) return;
  if (!element.matches("a, button, input, select, textarea, [tabindex]")) element.tabIndex = -1;
  element.focus({ preventScroll: true });
}

function closeMenu() {
  $("#primary-nav").classList.remove("open");
  $(".nav-toggle").setAttribute("aria-expanded", "false");
}

function navigate(path) {
  if (!isRoute(path)) path = "discover";
  if (currentPath() !== path) history.pushState(null, "", routeHash(path));
  renderRoute();
}

function mount(route) {
  const section = SECTIONS[route];
  if (!section.mount || mounted[route]) return;
  const root = $(section.root);
  try {
    mounted[route] = section.mount(root);
  } catch (error) {
    console.error(`Could not initialize ${route}`, error);
    root.innerHTML = `<div class="notice warning"><strong>This tool could not start.</strong><p>${escapeHtml(error.message)}</p><p>The rest of Studio and the documentation remain available.</p></div>`;
  }
}

/** The element a route's detail points at, if any: a lesson, a feature card, a manual heading or a setting. */
function routeTarget(route, detail, more) {
  if (route === "simulate" && mounted.simulate && lesson?.id !== detail) {
    lesson?.destroy();
    lesson = detail ? startLesson(mounted.simulate, detail, { onExit: () => navigate("simulate") }) : null;
  }
  if (route === "discover" && detail === "features") return $("#feature-showcase");
  if (route === "learn") {
    // #learn/manual/<heading> (and the older #learn/reference/<section>) open the manual;
    // #learn/<feature or heading id> finds a card.
    const manual = detail === "manual" || detail === "reference";
    $("#learn-index").hidden = manual;
    $("#manual-root").hidden = !manual;
    if (manual) {
      mounted.manual ||= mountManual($("#manual-root"));
      return mounted.manual.show(more);
    }
    return detail ? mounted.learn?.show(detail) : null;
  }
  if (route === "configure" && detail) {
    const row = [...document.querySelectorAll("#config-root [data-key]")].find((entry) => entry.dataset.key === detail);
    if (row?.closest("details")) row.closest("details").open = true;
    return row;
  }
  return null;
}

function renderRoute() {
  const path = currentPath();
  if (/^#(?:simulate|emulator)(?=\/|$)/.test(location.hash)) history.replaceState(history.state, "", routeHash(path));
  if (path === lastPath) return;
  const [route, detail, more] = path.split("/");
  const firstLoad = !lastPath;
  lastPath = path;
  for (const view of document.querySelectorAll("[data-view]")) view.hidden = view.dataset.view !== route;
  for (const link of document.querySelectorAll("[data-route]")) {
    const active = link.dataset.route === route;
    if (link.closest("#primary-nav")) link.classList.toggle("active", active);
    if (active) link.setAttribute("aria-current", "page");
    else link.removeAttribute("aria-current");
  }
  document.title = `${route === "simulate" ? "Emulator" : route[0].toUpperCase() + route.slice(1)} · RRMODS Studio`;
  closeMenu();
  if (["simulate", "configure", "install"].includes(route)) {
    versions ||= releasePicker({ allowBuildChange: () => !configEdited || window.confirm("Switch source builds? Download any edited settings you want to keep before switching.") });
    $(SECTIONS[route].root).before(versions.element);
    versions.setMode(route);
  }
  mount(route);
  if (route === "simulate") {
    mounted.simulate?.ready?.then(() => {
      if (currentPath().split("/")[0] === "simulate") mounted.simulate.root.querySelector(".sim-toolbar")?.prepend(versions.element);
    }).catch(() => {});
  }
  if (route === "install") mounted.install?.refreshConfig();
  mounted.simulate?.setActive(route === "simulate");
  const target = routeTarget(route, detail, more);
  if (!firstLoad) focusView(route, target);
  if (target) target.scrollIntoView({ block: "start" });
  else window.scrollTo({ top: 0, behavior: "instant" });
}

document.addEventListener("click", (event) => {
  const link = event.target.closest("a[data-route]");
  if (!link) return;
  event.preventDefault();
  navigate(link.dataset.route);
});

$(".nav-toggle").addEventListener("click", () => {
  const open = $("#primary-nav").classList.toggle("open");
  $(".nav-toggle").setAttribute("aria-expanded", String(open));
});
document.addEventListener("keydown", (event) => {
  if (event.key !== "Escape" || !$("#primary-nav").classList.contains("open")) return;
  closeMenu();
  $(".nav-toggle").focus();
});
$(".skip-link").addEventListener("click", (event) => {
  event.preventDefault();   // #main is not a section: the address keeps naming the one on screen
  $("#main").focus();
  $("#main").scrollIntoView({ block: "start" });
});
$("#clear-preferences").addEventListener("click", async () => {
  $("#preferences-status").textContent = await clearPreferences() ? "Cleared. Reload to see the defaults." : "This browser did not let Studio clear them.";
});
const noticesDialog = $("#notices-dialog");
$("#show-notices").addEventListener("click", async (event) => {
  if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey || !noticesDialog.showModal) return;
  event.preventDefault();
  noticesDialog.showModal();
  const content = $("#notices-content");
  try { content.textContent = await fetchText(new URL("../NOTICES.txt", import.meta.url), { name: "licence notices" }); }
  catch (error) { content.textContent = error.message; }
  try {
    const { current } = JSON.parse(await fetchText(new URL("../builds.json", import.meta.url)));
    if (current?.sourceArchive === "source.tar.gz") {
      $("#source-archive").href = "./source.tar.gz";
      $("#build-source").hidden = false;
      if (/^https:\/\/github\.com\/[\w.-]+\/[\w.-]+\/tree\/[a-f0-9]{40}$/i.test(current.sourceUrl)) {
        $("#source-revision").href = current.sourceUrl;
        $("#source-revision").textContent = current.dirty ? "Base source revision" : "Source revision";
        $("#source-revision").hidden = false;
      }
    }
  } catch { /* An unpackaged local checkout has no generated source archive. */ }
});
$("#close-notices").addEventListener("click", () => noticesDialog.close());
releaseConfigText().then((text) => {
  const version = settingsVersion(text);
  if (version) $(".version-tag").textContent = `SOURCE v${version}`;
  $(".version-tag").hidden = !version;
}, () => {});
window.addEventListener("popstate", renderRoute);
window.addEventListener("hashchange", renderRoute);
mountFeatureShowcase($("#feature-showcase-root"));
installLightbox();
renderRoute();

export { navigate };
