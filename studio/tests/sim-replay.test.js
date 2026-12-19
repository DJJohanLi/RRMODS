/* Recording and replay, the log strip's bounded log, and the simulator's
 * start in a browser that blocks storage. */
import test from "node:test";
import assert from "node:assert/strict";
import { boot, press, withShift, openMenu, logged, RELEASE, KEY, OP } from "./fixtures/sim.mjs";
import { replay, replayInPieces, validateReplay, startRecording, endRecording, inputOf, REPLAY_SCHEMA, REPLAY_LIMITS } from "../sim/replay.js";

/** Record what run(engine) does, as Developer tools do. */
async function record(reset, run) {
  const engine = await boot("", reset);
  const recording = startRecording(engine);
  const stop = engine.on((event) => { const input = inputOf(event); if (input) recording.inputs.push(input); });
  engine.seen.length = 0;
  run(engine);
  stop();
  return { engine, recording: JSON.parse(JSON.stringify(endRecording(recording, engine))) };
}
async function same({ engine, recording }) {
  const again = await boot();
  again.seen.length = 0;
  replay(again, recording);
  assert.deepEqual(again.snapshot(), engine.snapshot());
  assert.deepEqual(logged(again), logged(engine), "the C code saw the same events at the same times");
  return again;
}

test("a live session replays to the same state and log: the player's HOLD, a READY module, samples", async () => {
  const session = await record({ config: RELEASE }, (engine) => {
    engine.step(3500);
    engine.key(KEY.INFO, 0, OP.DOWN); engine.step(400); engine.key(KEY.INFO, 0, OP.UP);
    engine.key(KEY.KNOB, 0, OP.TURN, 2); engine.step(100);
    engine.setStats({ cpu: 180 });
    engine.key(KEY.COLOR_PITCH, 1, OP.DOWN); engine.step(1100); engine.key(KEY.COLOR_PITCH, 1, OP.UP);
    for (let i = 0; i < 40; i += 1) engine.step(16.7);        /* frames, as on a page */
  });
  assert.equal(session.engine.snapshot().overlay, "menu");
  assert.ok(!session.recording.inputs.some((input) => input.op === OP.HOLD), "the player's own HOLD is not recorded");
  await same(session);
});

test("A04: a replay runs on to the recorded end: a screenshot, a readout's end and a load confirmation after the last input", async () => {
  const session = await record({ config: "splash = off\nbrowse = on\nbrowser = mods\nslip = on\n" }, (engine) => {
    engine.step(1500);
    press(engine, KEY.BROWSE); press(engine, KEY.KNOB); press(engine, KEY.KNOB); press(engine, KEY.LOAD, 2);
    withShift(engine, () => engine.key(KEY.AUX_LEVEL, 0, OP.ABSOLUTE, 700));
    withShift(engine, () => press(engine, KEY.TAG_LIST));
    engine.step(2500);
  });
  assert.equal(session.recording.endTime, session.engine.time);
  const again = await same(session);
  assert.equal(again.time, session.engine.time);
  assert.ok(again.seen.some((event) => event.type === "screenshot"));
  assert.ok(logged(again).some((line) => /BRW_LOAD deck=2 confirmed/.test(line)));
});

test("C01: STOCK and MODS switches are part of a recording, and so is the mode it starts in", async () => {
  const session = await record({ config: RELEASE, mode: "stock" }, (engine) => {
    engine.step(500); engine.setMode("mods"); engine.step(4000); openMenu(engine); engine.step(100); engine.setMode("stock"); engine.step(200); engine.setMode("mods"); engine.step(300);
  });
  assert.equal(session.recording.mode, "stock");
  assert.equal(session.recording.inputs.filter((input) => input.kind === "mode").length, 3);
  await same(session);
});

test("module switches are recorded as the changes they are, not as a full list", async () => {
  const engine = await boot("", { config: RELEASE, modules: { wave: 0 } });
  assert.deepEqual(startRecording(engine).modules, { wave: 0 });
  assert.equal(engine.snapshot().modules.wave, 0);
});

test("C06: an imported recording is bounded and checked, with a plain message", () => {
  const good = { schema: REPLAY_SCHEMA, config: "", modules: {}, mode: "mods", inputs: [], endTime: 0 };
  const bad = (change, message) => assert.throws(() => validateReplay({ ...good, ...change }), message);
  assert.equal(validateReplay(good), good);
  bad({ schema: "rrmods-studio-replay/2" }, /record it again/);
  bad({ endTime: REPLAY_LIMITS.minutes * 60000 + 1 }, /end time/);
  bad({ endTime: undefined }, /end time/);
  bad({ mode: "party" }, /MODS or STOCK/);
  bad({ config: "x".repeat(REPLAY_LIMITS.text + 1) }, /too large/);
  bad({ inputs: Array(REPLAY_LIMITS.inputs + 1).fill({}) }, /inputs at most/);
  bad({ inputs: [{ kind: "key", time: 5, id: 1, channel: 0, op: 0 }, { kind: "key", time: 1, id: 1, channel: 0, op: 0 }], endTime: 9 }, /time order/);
  bad({ inputs: [{ kind: "key", time: 1e12, id: 1, channel: 0, op: 0 }], endTime: 1e12 }, /minutes at most/);
  bad({ inputs: [{ kind: "key", time: 1, id: 1, channel: 9, op: 0 }], endTime: 9 }, /key input/);
  bad({ inputs: [{ kind: "player", time: 1, action: "<img>", deck: 0 }], endTime: 9 }, /panel input/);
  bad({ inputs: [{ kind: "player", time: 1, action: "play", deck: 7 }], endTime: 9 }, /panel input/);
  bad({ inputs: [{ kind: "eval", time: 1 }], endTime: 9 }, /Unknown input/);
});

test("C06: a long replay yields often and can be cancelled", async () => {
  const engine = await boot();
  const recording = { ...startRecording(engine), endTime: 600000 };
  let steps = 0;
  const done = await replayInPieces(engine, recording, { onProgress: () => { steps += 1; }, cancelled: () => steps >= 5 });
  assert.deepEqual([done, steps], [false, 5]);
  assert.ok(engine.time < 600000);
  assert.equal(await replayInPieces(engine, { ...recording, endTime: 2000 }), true);
  assert.equal(engine.time, 2000);
});

/* ------------------------------ the log strip ----------------------------- */
test("C08: a full log keeps the latest boot's lines and the newest, with one omitted line at the gap", async () => {
  const { LogStore } = await import("../sim/log-panel.js");
  const store = new LogStore({ max: 20, boot: 5 });
  const line = (text) => `0 tid=1 ${text}`;
  store.add(line("rrmods v1.1.0 (studio) loaded pid=1 is_msg_thread=0"));
  for (let i = 1; i < 60; i += 1) store.add(line(`L${i}`));
  const lines = store.lines();
  assert.deepEqual(lines.slice(0, 7), [line("rrmods v1.1.0 (studio) loaded pid=1 is_msg_thread=0"), ...[1, 2, 3, 4].map((i) => line(`L${i}`)), "# studio: 40 lines omitted", line("L45")]);
  assert.equal(lines.at(-1), line("L59"));
  assert.equal(lines.filter((text) => text.startsWith("# studio:")).length, 1);
  store.add(line("rrmods v1.1.0 (studio) loaded pid=1 is_msg_thread=0"));
  for (let i = 100; i < 130; i += 1) store.add(line(`L${i}`));
  const again = store.lines();
  assert.equal(again[1], line("L100"), "a reboot's own first lines are kept");
  assert.equal(again.filter((text) => text.startsWith("# studio:")).length, 1);
  assert.equal(store.length + store.omitted, 91);
});

test("Diagnose reads the omitted line of a cut simulator log", async () => {
  const { LogStore } = await import("../sim/log-panel.js");
  const { parseDiagnostics } = await import("../js/diagnostics-parse.js");
  const engine = await boot("", { config: RELEASE });
  engine.step(3000);
  const store = new LogStore({ max: 200, boot: 190 });
  for (const event of engine.seen) if (event.type === "log") store.add(event.line);
  for (let i = 0; i < 300; i += 1) store.add(`${4000 + i} tid=1 MENU_OPEN (SHIFT + MENU)`);
  const report = parseDiagnostics({ rrmodsLog: `${store.lines().join("\n")}\n`, origin: "simulator" });
  assert.equal(report.core.omitted, store.omitted);
});

test("blocked storage: preferences are not kept, and nothing throws", async () => {
  const { recall, remember, clearPreferences } = await import("../js/preferences.js");
  const before = Object.getOwnPropertyDescriptor(globalThis, "localStorage");
  Object.defineProperty(globalThis, "localStorage", { configurable: true, get() { throw new DOMException("blocked", "SecurityError"); } });
  try {
    assert.equal(recall("rrmods-studio-log"), null);
    remember("rrmods-studio-log", "open");
    assert.equal(clearPreferences(), false);
  } finally {
    if (before) Object.defineProperty(globalThis, "localStorage", before); else delete globalThis.localStorage;
  }
  const fs = await import("node:fs");
  for (const file of fs.readdirSync(new URL("../sim/", import.meta.url)).filter((name) => name.endsWith(".js"))) {
    assert.ok(!/localStorage/.test(fs.readFileSync(new URL(`../sim/${file}`, import.meta.url), "utf8")), `sim/${file}: use js/preferences.js, which works where storage is blocked`);
  }
});
