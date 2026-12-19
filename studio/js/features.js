/*
 * RRMODS Studio: Discover's feature showcase and Learn's feature directory.
 * FEATURES is hand-written: the showcase copy, lessons (#simulate/<id>) and
 * tools, each tied to README headings by id. The directory's cards, and
 * Discover's list of everything the showcase leaves out, are derived from
 * README.md (js/readme.js), so a new README feature shows up with no edit here.
 */
import { el, routeLink } from "./dom.js";
import { bestHeading, learnIndex } from "./readme.js";
import { loadReadme } from "./repo-files.js";

export const FEATURES = [
  {
    id: "mods", title: "Open the MODS menu", controls: ["SHIFT", "MENU"],
    summary: "Find live settings for the display, decks and effects.",
    heading: ["mods-menu"], interactive: true,
  },
  {
    id: "beat-fx", title: "Beat FX", before: "3 effects", after: "8 effects", controls: ["Hold BEAT ◀ + ▶ for 1.2 s", "SHIFT + LEVEL/DEPTH"],
    summary: "Pick from eight effects, including Delay, Roll and Pitch, with the BEAT arrows or in the MODS menu. SHIFT and LEVEL/DEPTH set a free effect time.",
    heading: ["all-8-beat-fx"], interactive: true,
  },
  {
    id: "color-fx", title: "Color FX banks", before: "4 effects", after: "16 effects", controls: ["Hold a Color FX button"],
    summary: "Switch among four banks using the same four hardware buttons.",
    heading: ["color-fx-12-new-effects-in-4-banks"], interactive: true,
  },
  {
    id: "aux", title: "AUX as PARAMETER", after: "Shared PARAMETER", controls: ["AUX switch OFF", "AUX TRIM"],
    summary: "Adjust the character of the selected Color FX on both channels.",
    heading: ["parameter-the-aux-knob"],
  },
  {
    id: "slip", title: "Slip and reverse", after: "Slip and reverse shortcuts", controls: ["SHIFT", "MEMORY / DELETE"],
    summary: "Reverse briefly in Slip mode and return to where the track would have been.",
    heading: ["slip-mode-reverse-and-vinyl-brake"], interactive: true,
  },
  {
    id: "jump", title: "Extended Beat Jump", before: "2 pages", after: "4 pages", controls: ["BEAT JUMP", "Performance pads"],
    summary: "Reach up to 128 beats forward or backward on pages 3 and 4.",
    heading: ["beat-jump-pages-3-and-4"], interactive: true,
  },
  {
    id: "mixer", title: "Mixer and performance controls", after: "DJM-600 EQ · MIC / AUX FX", controls: ["SHIFT + MENU > Mixer", "SHIFT + Beat FX channel switch"],
    summary: "Choose the DJM-600 channel EQ curve or route Beat FX to MIC or AUX.",
    heading: ["channel-eq-like-a-djm-600", "beat-fx-on-mic-or-aux"], interactive: true,
  },
  {
    id: "waveform", title: "Waveforms and playhead", after: "3-band waveform", controls: ["SHIFT", "MENU", "Waveform / Playhead"],
    summary: "Read lows, mids and highs separately and leave more room ahead of the playhead.",
    heading: ["3-band-waveforms", "playhead-to-the-left"], interactive: true,
  },
  {
    id: "browser", title: "MODS browser", after: "Alternate library view", controls: ["BROWSE", "LOAD 1 / 2"],
    summary: "See title, artist, tempo and key in the MODS library view.",
    heading: ["mods-browser-experimental"], interactive: true,
  },
  {
    id: "keys", title: "Key notation", after: "Camelot · Classic · Open Key", controls: ["SHIFT", "MENU", "Keys"],
    summary: "Change the notation on both loaded decks for harmonic mixing.",
    heading: ["key-notation"], interactive: true,
  },
  {
    id: "stems", title: "Stems", after: "Vocals · Harmonics · Drums", controls: ["Hold BEAT LOOP", "Performance pads"],
    summary: "Mute prepared stems from the deck pads.",
    heading: ["stems"], interactive: true,
  },
  {
    id: "flac", title: "FLAC playback", after: "FLAC support", controls: ["BROWSE", "LOAD 1 / 2"],
    summary: "Load FLAC tracks from a rekordbox USB or folder view.",
    heading: ["flac"],
  },
  {
    id: "config", title: "Settings and presets", controls: ["RRMODS.txt"],
    summary: "Choose which mods run. Settings apply when you put the stick in, some only after the player was switched off and on.",
    heading: ["settings-rrmodstxt"], destination: "configure",
  },
  {
    id: "stock", title: "Return to stock", controls: ["Power off", "Power on"],
    summary: "Power-cycle to clear the RAM-only mods. Boot before inserting the mods stick again.",
    heading: ["install-each-time-you-power-on"],
  },
  {
    id: "install", title: "Prepare a USB stick", controls: ["FAT32 USB", "autoexec.bin", "RRMODS.txt"],
    summary: "Check the release ZIP and copy the two files to the stick.",
    heading: ["install-each-time-you-power-on"], destination: "install",
  },
  {
    id: "logs", title: "Check a failed load", controls: ["USB stick", "RRMODS_LOG"],
    summary: "Read which modules loaded or refused using the files left on the stick.",
    heading: ["troubleshooting"], destination: "diagnose",
  },
];

const SHOWCASE = ["beat-fx", "color-fx", "waveform", "stems", "jump", "slip", "flac", "browser", "keys", "mixer"];
const BANKS = [
  ["Dub Echo", "Pitch", "Noise", "Filter"],
  ["Filter Echo", "Pitch+", "Noise+", "Gate/Comp"],
  ["Space", "Crush", "Sweep", "Jet"],
  ["Tremolo", "Zip", "Classic Sweep", "Vowel"],
];
export const featureById = (id) => FEATURES.find((feature) => feature.id === id);

function bankDiagram() {
  const switches = el("div", { class: "feature-banks-switches", role: "group", "aria-label": "Color FX bank" });
  const assignments = el("div", { class: "feature-banks-pads", "aria-live": "polite" });
  const select = (bank) => {
    [...switches.children].forEach((button, index) => button.setAttribute("aria-pressed", String(index === bank)));
    assignments.replaceChildren(...BANKS[bank].map((name, index) => el("span", {}, [
      el("kbd", { text: BANKS[0][index] }),
      el("strong", { text: name }),
    ])));
  };
  BANKS.forEach((_, index) => {
    switches.append(el("button", { type: "button", text: `Bank ${index + 1}`, on: { click: () => select(index) } }));
  });
  select(0);
  return el("div", { class: "feature-banks" }, [switches, assignments]);
}

function waveformDiagram() {
  const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  svg.setAttribute("viewBox", "0 0 340 42");
  svg.setAttribute("role", "img");
  svg.setAttribute("aria-label", "Example waveform with blue lows, amber mids and white highs");
  for (let band = 0; band < 3; band += 1) {
    const points = Array.from({ length: 57 }, (_, index) => {
      const power = (0.3 + 0.7 * Math.abs(Math.sin(index * 1.8) * Math.cos(index / 9))) * (19 - band * 5);
      const x = index * 6 + 2;
      return `M${x} ${21 - power}v${2 * power}`;
    });
    const line = document.createElementNS(svg.namespaceURI, "path");
    line.setAttribute("d", points.join(" "));
    line.setAttribute("stroke", ["#399ed1", "#eeb561", "#dbf3f4"][band]);
    line.setAttribute("stroke-width", "3");
    svg.append(line);
  }
  return svg;
}

/**
 * Feature id -> the README heading ids it belongs to, as far as they exist. A
 * renamed heading falls back to the closest title, so its lesson stays in Learn.
 */
export function placeFeatures(headings) {
  const ids = new Set(headings.map((heading) => heading.id));
  const place = (id) => (ids.has(id) ? id : bestHeading(id.replace(/-/g, " "), headings)?.id);
  return new Map(FEATURES.map((feature) => [feature.id, [...new Set(feature.heading.map(place).filter(Boolean))]]));
}

const action = (feature, many) => routeLink(
  many ? `${feature.title} →` : feature.destination ? "Open tool →" : feature.interactive ? "Try it →" : "Walk through →",
  feature.destination || `simulate/${feature.id}`,
);

/** The hand-written extras for one feature: its before/after line and diagram. */
function showcase(feature) {
  return [
    feature.before || feature.after
      ? el("div", { class: "feature-comparison" }, [
        feature.before ? el("span", { text: feature.before }) : null,
        feature.before ? el("span", { text: "→" }) : null,
        el("strong", { text: feature.after }),
      ])
      : null,
    feature.id === "color-fx" ? bankDiagram() : null,
    feature.id === "waveform" ? waveformDiagram() : null,
  ];
}

function featureView(feature) {
  const copy = el("div", { class: "feature-copy" }, [
    el("h3", { text: feature.title }),
    el("p", { text: feature.summary }),
    el("div", { class: "feature-shortcuts" }, feature.controls.map((control) => el("kbd", { text: control }))),
  ]);
  const aside = el("div", { class: "feature-example" }, [...showcase(feature), action(feature)]);
  return el("article", { class: "feature-row", dataset: { featureId: feature.id } }, [copy, aside]);
}

/** Extras that belong to a README section, from placeFeatures(). */
export const extrasFor = (headingId, places) => FEATURES.filter((feature) => places.get(feature.id).includes(headingId));

/** Features of the manual's grouped sections that the showcase does not cover: learnIndex() cards. */
export function otherFeatures(source) {
  const groups = learnIndex(source);
  const places = placeFeatures(groups.flatMap((group) => group.cards).map((card) => ({ id: card.id, text: card.title })));
  const shown = new Set(SHOWCASE.flatMap((id) => places.get(id)));
  return groups.filter((group) => group.id).flatMap((group) => group.cards).filter((card) => !shown.has(card.id));
}

/** One Learn card: README title, summary and usage, plus any lesson or tool for it. */
function cardView(card, places) {
  const extras = extrasFor(card.id, places);
  const primary = extras.find((feature) => places.get(feature.id)[0] === card.id);
  const copy = el("div", { class: "feature-copy" }, [
    el("h3", { text: card.title }),
    card.summary ? el("p", { text: card.summary }) : null,
    card.how.length ? el("dl", { class: "feature-how" }, card.how.flatMap((row) => [
      el("dt", { text: card.how.length > 1 ? row.name : "How" }), el("dd", { text: row.how }),
    ])) : null,
    routeLink("Read in the manual", `learn/manual/${card.id}`),
  ]);
  const aside = extras.length
    ? el("div", { class: "feature-example" }, [...(primary ? showcase(primary) : []), ...extras.map((feature) => action(feature, extras.length > 1))])
    : null;
  const ids = [...new Set([primary?.id ?? card.id, card.id, ...extras.map((feature) => feature.id)])];
  const search = [card.search, ...extras.map((feature) => `${feature.title} ${feature.summary} ${feature.controls.join(" ")}`)].join(" ").toLowerCase();
  return el("article", { class: `feature-row${aside ? "" : " is-plain"}`, dataset: { featureId: ids[0], featureIds: ids.join(" "), search } }, [copy, aside]);
}

/** Discover: the hand-written rows, then a plain list of every other feature in the manual. */
export function mountFeatureShowcase(container) {
  const more = el("section", { class: "feature-more", hidden: true, "aria-label": "More features" });
  container.replaceChildren(...SHOWCASE.map((id) => featureView(featureById(id))), more);
  return loadReadme().then((source) => {
    const cards = otherFeatures(source);
    more.hidden = !cards.length;
    more.replaceChildren(el("h3", { text: "Also in RRMODS" }), el("ul", {}, cards.map((card) => el("li", {}, [
      routeLink(card.title, `learn/${card.id}`), el("span", { text: card.how.map((row) => row.how).join(" · ") || card.summary }),
    ]))));
  }, () => {});   // without the README the showcase stands alone
}

/**
 * Learn's feature directory, built from README.md at runtime.
 * Returns { ready, show(id) }; show() finds a card by README heading id or feature id.
 */
export function mountFeatureDirectory(container) {
  const input = el("input", { type: "search", placeholder: "Search effects, decks or settings" });
  const label = el("label", { class: "feature-search", text: "Find a feature" }, input);
  const empty = el("p", { text: "No matching features.", hidden: true });
  const list = el("div", { "aria-busy": "true" }, el("p", { class: "loading-panel", text: "Loading features from the manual…" }));
  container.replaceChildren(label, empty, list);
  let groups = [];
  let pending;

  const filter = () => {
    const terms = input.value.toLowerCase().trim().split(/\s+/);
    for (const { section, entries } of groups) {
      for (const entry of entries) entry.hidden = !terms.every((term) => entry.dataset.search.includes(term));
      section.hidden = entries.every((entry) => entry.hidden);
    }
    empty.hidden = !groups.length || groups.some(({ section }) => !section.hidden);
  };
  const find = (id) => {
    const entry = id && groups.flatMap(({ entries }) => entries).find((row) => row.dataset.featureIds.split(" ").includes(id));
    if (entry?.hidden) {
      input.value = "";
      filter();
    }
    return entry || null;
  };
  input.addEventListener("input", filter);

  const ready = loadReadme().then((source) => {
    const index = learnIndex(source);
    const places = placeFeatures(index.flatMap((group) => group.cards).map((card) => ({ id: card.id, text: card.title })));
    groups = index.map((group) => {
      const entries = group.cards.map((card) => cardView(card, places));
      return { section: el("section", { class: "feature-group" }, [el("h2", { text: group.title }), ...entries]), entries };
    });
    list.replaceChildren(...groups.map(({ section }) => section));
    filter();
    if (pending) find(pending)?.scrollIntoView({ block: "start" });
  }, (error) => {
    list.replaceChildren(el("div", { class: "notice warning" }, [
      el("strong", { text: "The feature list could not load." }),
      el("p", { text: `${error.message} Serve Studio from the repository root so README.md is reachable.` }),
    ]));
  }).finally(() => list.setAttribute("aria-busy", "false"));

  return {
    ready,
    /** The card for a feature or README heading id, or null. Before loading ends, it scrolls once ready. */
    show(id) {
      if (!groups.length) { pending = id; return null; }
      return find(id);
    },
  };
}
