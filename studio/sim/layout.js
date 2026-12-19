/* Fitting the simulator to the window. The player is drawn at a design size
 * and scaled as large as the window allows; Hints and the log strip give way
 * to it. planLayout() decides from sizes alone, so tests can check it;
 * fitToWindow() measures the page and applies the plan.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */

/* Design sizes, in CSS px before scaling. Keep in step with .sim-device in
 * panel.css and simulator.css. "big" (Big screen) is wider: the screen takes the centre and
 * the decks and browse controls shrink around it. */
export const DESIGNS = Object.freeze({
  full: Object.freeze({ w: 1360, h: 760 }),
  big: Object.freeze({ w: 1560, h: 780 }),
});
const HINTS_W = 292;           /* Hints column plus gap, when beside the player */
const MAIN_GAP = 10;           /* between the player and the log strip (.sim-main gap) */
const MAX_SCALE = 2;
const MIN_SCALE = 0.62;               /* below this, buttons get too small to hit: stack instead */
const NARROW_PX = 760;
const HINTS_COST = 0.03;              /* Hints sit beside the player only if that shrinks it by 3 % at most */
const LOG_COST = 0.12;                /* an unset log stays open only if that shrinks the player by 12 % at most */

/**
 * Where everything goes.
 *   viewW        window width
 *   width/height room for the stage (height already excludes the toolbar)
 *   layout       "full" or "big"
 *   hints        true (the user opened them), false (closed) or "auto" (never chosen)
 *   log          "open", "closed" or "auto" (never chosen)
 *   logHeights   { open, folded } of the log strip in px
 * Returns { scale, narrow, hints: "beside" | "below" | "closed", logOpen }.
 */
export function planLayout({ viewW, width, height, layout = "full", hints = "auto", log = "auto", logHeights }) {
  const design = DESIGNS[layout] || DESIGNS.full;
  const fits = (w, below) => Math.min(w / design.w, (height - below) / design.h, MAX_SCALE);
  const folded = logHeights.folded + MAIN_GAP;
  const open = logHeights.open + MAIN_GAP;
  /* Hints never cover controls. Before the user chooses, they show only where
   * they cost the player (almost) nothing; opened, they sit beside while the
   * player keeps a usable size, else below it. */
  const beside = fits(width - HINTS_W, folded);
  const besideFree = beside >= fits(width, folded) * (1 - HINTS_COST);
  let place = !hints ? "closed" : besideFree ? "beside" : hints === "auto" ? "closed" : beside >= MIN_SCALE ? "beside" : "below";
  const w = place === "beside" ? width - HINTS_W : width;
  let logOpen = log === "open" || (log === "auto" && fits(w, open) >= fits(w, folded) * (1 - LOG_COST));
  let scale = fits(w, logOpen ? open : folded);
  if (logOpen && scale < MIN_SCALE) scale = fits(w, folded);      /* an open log may sit below the fold */
  const narrow = viewW < NARROW_PX || scale < MIN_SCALE;
  if (narrow) {                                                      /* stacked: the page scrolls anyway */
    place = hints ? "below" : "closed";
    logOpen = log !== "closed";
  }
  return { scale, narrow, hints: place, logOpen };
}

const MIN_HEIGHT = 360;
const BOTTOM_GAP = 10;
const PIXELATED_FROM = 1.5;          /* device pixels per screen pixel from which the screen shows square pixels */

/**
 * Measure the page, plan, and apply: scale the player, place Hints, open or
 * fold the log. parts: { root, stage, fit, device, canvas, hintsBox,
 * hintsButton, log } (log: a LogPanel). hints: the user's Hints choice.
 * Returns the plan.
 */
export function fitToWindow(parts, hints) {
  const { root, stage, fit, device, canvas, hintsBox, hintsButton, log } = parts;
  const fullscreen = document.fullscreenElement === root;
  const top = stage.getBoundingClientRect().top + (fullscreen ? root.scrollTop : window.scrollY);
  const layout = root.dataset.layout === "big" ? "big" : "full";
  const plan = planLayout({
    viewW: window.innerWidth, width: stage.clientWidth, height: Math.max(MIN_HEIGHT, window.innerHeight - top - BOTTOM_GAP),
    layout, hints, log: log.choice, logHeights: log.heights(),
  });
  root.style.setProperty("--sim-room", `${Math.round(window.innerHeight - top - BOTTOM_GAP)}px`);   /* Hints never outgrow it */
  hintsBox.hidden = plan.hints === "closed";
  hintsButton.setAttribute("aria-expanded", String(!hintsBox.hidden));
  root.classList.toggle("hints-below", plan.hints === "below");
  log.setOpen(plan.logOpen, { quiet: true });
  root.classList.toggle("is-narrow", plan.narrow);
  if (plan.narrow) {
    device.style.transform = ""; fit.style.width = ""; fit.style.height = "";
  } else {
    const design = DESIGNS[layout];
    device.style.transform = `scale(${plan.scale})`;
    fit.style.width = `${design.w * plan.scale}px`;
    fit.style.height = `${design.h * plan.scale}px`;
  }
  const shown = canvas.getBoundingClientRect().width * (window.devicePixelRatio || 1) / canvas.width;
  canvas.classList.toggle("is-pixelated", shown >= PIXELATED_FROM);
  return plan;
}
