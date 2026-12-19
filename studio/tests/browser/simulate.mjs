/*
 * Browser check: the simulator. Keyboard, the HOLD chord, the rotary selector,
 * transport, explanations, STOCK and MODS, Hints "Show me", letting go of keys,
 * the fit to the window, still frames, and the Performance and Developer panels.
 */
import assert from "node:assert/strict";
import { fitsWidth, phonePage, sim } from "./helpers.mjs";

export const title = "simulator (keyboard, HOLD chord, selector, transport, hints, lifecycle, panels, blocked storage)";

export default async function simulate({ page, browser, base }) {
  const { snap, until, control, scroll } = sim(page);
  await page.locator('#primary-nav [data-route="simulate"]').click();
  assert.equal(new URL(page.url()).hash, "#emulate");
  await until(() => window.rrmodsSimulator?.engine && document.querySelector(".sim-badge")?.textContent.startsWith("C code"));
  await until(() => window.rrmodsSimulator.snapshot().time > 1200);
  await page.locator(".version-availability").hover();
  const sourceHint = page.locator(".version-tooltip");
  await sourceHint.waitFor();
  assert.match(await sourceHint.textContent(), /v1\.0\.0 · Source not available/);
  const tooltipBox = await sourceHint.boundingBox();
  assert.ok(tooltipBox.x >= 0 && tooltipBox.x + tooltipBox.width <= 1280, "source availability hint fits the viewport");
  await page.mouse.move(0, 0);
  const live = page.getByRole("region", { name: "Live effects" });
  await live.getByText("Control state · no audio").waitFor();
  await control("fx-on").click();
  await until(() => document.querySelector(".sim-live-card")?.classList.contains("is-active"));
  await control("fx-on").click();
  await until(() => !document.querySelector(".sim-live-card")?.classList.contains("is-active"));
  const box = await page.locator(".xdj").boundingBox();
  assert.ok(box.width <= 1280 && box.x >= 0, `controller fits the 1280 px viewport (${JSON.stringify(box)})`);
  if (process.env.STUDIO_SCREENSHOT) await page.locator(".sim").screenshot({ path: process.env.STUDIO_SCREENSHOT });

  // Keyboard: Shift + M opens the production menu, Backspace is BACK.
  await control("menu").focus();
  await page.keyboard.down("Shift");
  await page.keyboard.press("m");
  await page.keyboard.up("Shift");
  await until(() => window.rrmodsSimulator.snapshot().overlay === "menu");
  await page.keyboard.press("Backspace");
  await until(() => window.rrmodsSimulator.snapshot().overlay === "none");

  // Enter is PUSH after a click on another button; on a button reached with Tab it presses that button.
  await page.getByRole("button", { name: "Open MODS menu" }).click();
  await until(() => window.rrmodsSimulator.snapshot().overlay === "menu");
  for (let i = 0; i < 20 && (await snap()).menu.label !== "Keys"; i += 1) { await page.keyboard.press("ArrowDown"); await page.waitForTimeout(40); }
  await page.keyboard.press("Enter");
  await until(() => window.rrmodsSimulator.snapshot().menu.editing);
  await page.keyboard.press("Enter");
  await until(() => !window.rrmodsSimulator.snapshot().menu.editing);
  assert.equal((await snap()).overlay, "menu", "Enter did not press Open MODS menu again");
  await until(() => !document.querySelector(".is-busy"));      /* the button's own SHIFT + MENU is over */
  await page.keyboard.press("Tab");
  await page.keyboard.press("Shift+Tab");
  await page.keyboard.press("Enter");
  await until(() => window.rrmodsSimulator.snapshot().overlay === "none");
  assert.equal(await page.evaluate(() => document.activeElement.textContent), "Open MODS menu", "the focus stays on the button");

  // HOLD: one pointer presses SHIFT and MENU together.
  await page.getByRole("button", { name: "HOLD", exact: true }).click();
  await page.locator('.xdj-deck-1 [data-control~="shift"]').click();
  await control("menu").click();
  await control("menu").click();
  await page.locator('.xdj-deck-1 [data-control~="shift"]').click();
  await page.getByRole("button", { name: "HOLD", exact: true }).click();
  await until(() => window.rrmodsSimulator.snapshot().overlay === "menu");
  assert.equal(await page.locator(".hw-button.is-latched").count(), 0, "HOLD off releases every latched button");

  // The rotary selector: scroll turns, PUSH edits and applies.
  await until(() => window.rrmodsSimulator.snapshot().menu.label === "Beat FX mod");
  for (let i = 0; i < 20 && (await snap()).menu.label !== "Keys"; i += 1) { await scroll(1); await page.waitForTimeout(40); }
  const notation = (await snap()).settings.keyNotation;
  await control("knob").click();
  await until(() => window.rrmodsSimulator.snapshot().menu.editing);
  await scroll(1);
  await control("knob").click();
  await until((before) => !window.rrmodsSimulator.snapshot().menu.editing && window.rrmodsSimulator.snapshot().settings.keyNotation !== before, notation);
  await control("back").click();
  await until(() => window.rrmodsSimulator.snapshot().overlay === "none");

  // Transport: a lane holds its pixels while paused and scrolls while playing.
  const lane = (y) => page.evaluate((top) => {
    const canvas = document.querySelector(".sim-screen");
    const pixels = canvas.getContext("2d").getImageData(140, top, 520, 100).data;
    return pixels.reduce((sum, value) => (Math.imul(sum, 31) + value) | 0, 0);
  }, y);
  for (const [index, y] of [20, 156].entries()) {
    const play = control(`play-${index + 1}`);
    if ((await snap()).decks[index].playing) await play.click();
    await page.waitForTimeout(50);
    const paused = await lane(y);
    await page.waitForTimeout(150);
    assert.equal(await lane(y), paused, `Deck ${index + 1} holds its pixels while paused`);
    await play.click();
    await page.waitForTimeout(50);
    const playing = await lane(y);
    await page.waitForTimeout(180);
    assert.notEqual(await lane(y), playing, `Deck ${index + 1} scrolls while playing`);
    await play.click();
  }

  // C07: with both decks paused nothing is drawn again; a press draws at once.
  const draws = (ms) => page.evaluate(async (time) => {
    const context = CanvasRenderingContext2D.prototype, original = context.putImageData;
    let count = 0;
    context.putImageData = function counted(...args) { count += 1; return original.apply(this, args); };
    await new Promise((resolve) => { setTimeout(resolve, time); });
    context.putImageData = original;
    return count;
  }, ms);
  await page.waitForTimeout(1800);               // the last readout is gone
  const still = await draws(600);
  await control("play-1").click();
  const moving = await draws(600);
  await control("play-1").click();
  assert.ok(moving > still * 4 + 10, `a still player is not redrawn every frame (${still} against ${moving} drawings in 0.6 s)`);

  // C04: keys still held when the window loses focus or the page changes are let go.
  await page.evaluate(() => document.activeElement?.blur());
  await page.keyboard.down("Shift");
  await until(() => window.rrmodsSimulator.snapshot().shift[1]);
  await page.evaluate(() => window.dispatchEvent(new Event("blur")));
  await until(() => !window.rrmodsSimulator.snapshot().shift[1]);
  await page.keyboard.up("Shift");
  await page.getByRole("button", { name: "HOLD", exact: true }).click();
  await page.locator('.xdj-deck-1 [data-control~="shift"]').click();
  await page.evaluate(() => { location.hash = "#learn"; });
  await page.evaluate(() => { location.hash = "#simulate"; });
  await until(() => location.hash === "#emulate");
  await until(() => !window.rrmodsSimulator.snapshot().shift[1]);
  assert.equal(await page.locator(".is-latched").count(), 0, "and no button is left drawn as held");
  if (await page.locator('.sim-hold[aria-pressed="true"]').count()) await page.getByRole("button", { name: "HOLD", exact: true }).click();

  // Every press that does nothing visible explains itself.
  await control("menu").click();
  await page.locator(".sim-status.is-explain").getByText(/Hold SHIFT and press MENU/).waitFor();

  await page.locator(".sim-status.is-explain").waitFor({ state: "hidden", timeout: 3500 });

  // STOCK and MODS: the same decks, without and with RRMODS.
  await page.getByRole("radio", { name: "STOCK" }).click();
  await until(() => window.rrmodsSimulator.snapshot().mode === "stock");
  assert.equal(await page.getByRole("button", { name: "Open MODS menu" }).isDisabled(), true);
  await page.getByRole("radio", { name: "MODS" }).click();
  await until(() => window.rrmodsSimulator.snapshot().overlay === "none" || window.rrmodsSimulator.snapshot().overlay === "splash");
  await page.getByRole("button", { name: "Open MODS menu" }).click();
  await until(() => window.rrmodsSimulator.snapshot().overlay === "menu");
  // Hints gives way to the player in a tight window (sim/layout.js); open it to read it.
  if (!(await page.locator(".hint-now").isVisible())) await page.getByRole("button", { name: "Hints", exact: true }).click();
  await page.locator(".hint-now").getByText(/You're in the MODS menu/).waitFor();
  await control("back").click();

  // Hints: "Show me" performs a gesture on the real controls, and RRMODS' own code answers.
  const showMe = (text) => page.locator(".hint-list li", { hasText: text }).getByRole("button", { name: "Show me" }).click();
  const idle = () => page.locator(".sim-hints:not(.is-busy)").waitFor();
  const fxType = (await snap()).settings.beatFxType;
  await showMe("Pick one of 8 Beat FX");
  await until((before) => window.rrmodsSimulator.snapshot().settings.beatFxType !== before, fxType);
  await idle();
  await showMe("Slip and reverse");
  await until(() => window.rrmodsSimulator.snapshot().decks[0].reverse);
  await idle();
  assert.deepEqual([(await snap()).decks[0].slip, (await snap()).decks[0].reverse], [true, false]);
  await page.locator(".hint-others").getByText("flac", { exact: true }).waitFor();      // a module Studio has no demo for

  // The whole player fits the 1280 x 800 window.
  const device = await page.locator(".sim-fit").boundingBox();
  assert.ok(device.y + device.height <= 800 && device.x + device.width <= 1280, `player fits the window (${JSON.stringify(device)})`);

  // Big screen: a larger screen, the controls that matter, F and Esc, keys still reach the player.
  const screenWidth = (await page.locator(".sim-screen").boundingBox()).width;
  await page.getByRole("button", { name: "Big screen" }).click();
  assert.equal(await page.locator('.sim[data-layout="big"]').count(), 1);
  assert.ok((await page.locator(".sim-screen").boundingBox()).width > screenWidth * 1.5, "Big screen makes the screen larger");
  for (const name of ["load", "back", "encoder", "shift-1", "play-2", "pad-2-4"]) assert.ok(await control(name).first().isVisible(), `${name} stays in Big screen`);
  assert.ok(await page.locator(".xdj-mixer").isHidden(), "the mixer folds away");
  await page.getByRole("button", { name: "MIXER" }).click();
  await page.locator(".xdj-mixer").waitFor();
  await page.getByRole("button", { name: "MIXER" }).click();
  await page.evaluate(() => document.activeElement?.blur());
  await page.keyboard.down("Shift"); await page.keyboard.press("m"); await page.keyboard.up("Shift");
  await until(() => window.rrmodsSimulator.snapshot().overlay === "menu");
  await page.keyboard.press("Backspace");
  await page.keyboard.press("Escape");
  assert.equal(await page.locator('.sim[data-layout="full"]').count(), 1, "Esc leaves Big screen");
  await page.keyboard.press("f");
  assert.equal(await page.locator('.sim[data-layout="big"]').count(), 1, "F enters Big screen");
  await page.keyboard.press("f");

  // Performance and Developer panels; a recording replays on the page and can be downloaded.
  await page.locator(".sim-more summary").click();
  await page.getByRole("button", { name: "Performance", exact: true }).click();
  if (!(await snap()).decks[0].playing) await control("play-1").click();
  await until(() => Number(document.querySelector(".perf-head strong")?.textContent) > 0);
  await page.locator(".sim-more summary").click();
  await page.getByRole("button", { name: "Developer tools", exact: true }).click();
  await page.getByLabel("Show firmware key IDs on the controls").check();
  assert.equal(await page.locator(".sim.show-fw").count(), 1);
  await page.locator(".dev-log li").first().waitFor();
  await page.getByRole("button", { name: "Record", exact: true }).click();
  await control("play-2").click();
  await page.waitForTimeout(400);
  await page.getByRole("button", { name: "Stop", exact: true }).click();
  await page.getByRole("button", { name: "Replay", exact: true }).click();
  await page.locator(".dev-status").getByText(/^Replayed \d+ inputs/).waitFor();
  assert.equal((await snap()).decks[1].playing, true);

  // The simulator starts where storage is blocked, and Hints and the log strip still open and fold.
  const blocked = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  blocked.setDefaultTimeout(10000);
  await blocked.addInitScript(() => Object.defineProperty(window, "localStorage", { get() { throw new DOMException("blocked", "SecurityError"); } }));
  await blocked.goto(`${base}#simulate`, { waitUntil: "domcontentloaded" });
  await blocked.waitForFunction(() => window.rrmodsSimulator?.engine?.time > 100);
  const blockedHints = blocked.getByRole("button", { name: "Hints", exact: true });
  if (await blockedHints.getAttribute("aria-expanded") === "true") await blockedHints.click();
  await blockedHints.click();
  await blocked.locator(".hint-now").waitFor();
  await blocked.locator(".sim-log-toggle").click();
  // 1440 x 900: the player and the log strip's head need no scrolling.
  await blocked.getByRole("button", { name: "Hints", exact: true }).click();
  const foot = await blocked.locator(".sim-log-head").boundingBox();
  assert.ok(foot.y + foot.height <= 900, `the log strip is on screen (${JSON.stringify(foot)})`);
  await blocked.close();

  const phone = await phonePage(browser);
  await phone.goto(`${base}#simulate`, { waitUntil: "domcontentloaded" });
  await phone.waitForFunction(() => window.rrmodsSimulator?.engine?.time > 100);
  assert.ok(await fitsWidth(phone), "no sideways scrolling at 390 px");
  await phone.locator('[data-control="mic-switch"]').getByText("TALK OVER").click();
  await phone.waitForFunction(() => window.rrmodsSimulator.snapshot().panel["mic-switch"] === 2);
  await phone.close();
}
