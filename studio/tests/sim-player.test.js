/* The stock player's side of the simulator, after the XDJ-RR Operating
 * Instructions (page numbers in the names): pads, cues, loops, Beat FX panel,
 * long presses, and what the play screen shows. */
import test from "node:test";
import assert from "node:assert/strict";
import { boot, press, withShift, shift, explained, KEY, OP } from "./fixtures/sim.mjs";
import * as Deck from "../sim/deck.js";
import * as Pads from "../sim/pads.js";
import { STOCK_FX, FX_CHANNELS, AUX_POSITIONS, MIC_POSITIONS } from "../sim/switches.js";
import { SAMPLE_LIBRARY } from "../sim/library.js";
import { PlayScreen, WIDTH, HEIGHT } from "../sim/screen.js";

const loaded = () => Deck.loadTrack(Deck.createDeck(), SAMPLE_LIBRARY.tracks[0]);
const held = (engine, action, deck, ms) => { engine.player(action, deck); engine.step(ms); engine.player("release", deck, action); };

test("E01: the switches read as on the panel (p.23)", () => {
  assert.deepEqual(STOCK_FX.map(([name]) => name), ["ECHO", "REVERB", "FLANGER"]);
  assert.deepEqual(STOCK_FX.map(([, type]) => type), [5, 1, 4]);
  assert.deepEqual([...AUX_POSITIONS], ["OFF", "LINE", "PORTABLE"]);
  assert.deepEqual([...MIC_POSITIONS], ["OFF", "ON", "TALK OVER"]);
  assert.deepEqual(FX_CHANNELS.map(([name]) => name), ["1", "2", "MASTER"]);
});

test("E02: pad modes and their second pages (p.14-16)", () => {
  const deck = loaded();
  const loops = (mode) => [0, 1].map(() => {
    Pads.setPadMode(deck, mode);
    return [0, 1, 2, 3].map((index) => { Pads.pad(deck, index, true); const { beats } = deck.loop; Pads.pad(deck, index, false); deck.loop = null; return beats; });
  });
  deck.positionMs = 60000;
  assert.deepEqual(loops("beat-loop"), [[2, 4, 8, 16], [1 / 8, 1 / 4, 1 / 2, 1]]);
  assert.deepEqual(loops("slip-loop"), [[1 / 16, 1 / 8, 1 / 4, 1 / 2], [1, 2, 1 / 3, 3 / 4]]);
  Pads.setPadMode(deck, "hot-cue"); Pads.setPadMode(deck, "hot-cue");
  assert.equal(Pads.pad(deck, 0, true), "HOT CUE E set");
  assert.deepEqual(Pads.padLights(deck), ["on", "", "", ""], "a set hot cue lights its pad");
  assert.equal(Pads.pad(deck, 0, true, { shift: true }), "HOT CUE E deleted");
  Pads.setPadMode(deck, "beat-loop");
  Pads.pad(deck, 1, true);
  assert.equal(Pads.padLights(deck).filter((light) => light === "blink").length, 1, "the running loop's pad blinks");
});

test("E02: a slip loop returns to where the track would be; one over 8 s does not start (p.15)", () => {
  const deck = loaded();
  Deck.play(deck);
  deck.positionMs = 30000;
  Pads.setPadMode(deck, "slip-loop");
  Pads.pad(deck, 3, true);
  Deck.stepDeck(deck, 1000, deck);
  Pads.pad(deck, 3, false);
  assert.ok(Math.abs(deck.positionMs - 31000) < 1);
  deck.analysis = { ...deck.analysis, beatMs: 4100 };
  Pads.setPadMode(deck, "slip-loop");
  assert.equal(Pads.pad(deck, 1, true), "", "2 beats at 4.1 s a beat");
  assert.equal(deck.loop, null);
});

test("E11: CUE/LOOP CALL goes to stored cues; in a loop it halves and doubles (p.14)", async () => {
  const engine = await boot();
  engine.player("play", 0);
  const deck = engine.decks[0];
  const [first, second] = deck.memoryCues;
  engine.player("call", 0, 1);
  assert.deepEqual([deck.positionMs, deck.playing], [second, false]);
  engine.player("call", 0, -1);
  assert.equal(deck.positionMs, first);
  held(engine, "loop-in", 0, 1050);
  assert.equal(deck.loop.beats, 4, "LOOP IN held over 1 s: a 4-beat loop (p.13)");
  engine.player("call", 0, -1);
  assert.equal(deck.loop.beats, 2);
  engine.player("call", 0, 1); engine.player("call", 0, 1);
  assert.equal(deck.loop.beats, 8);
  engine.player("call", 0, 1);
  assert.ok(Math.abs(deck.loop.outMs - deck.loop.inMs - 16 * deck.analysis.beatMs) < 1e-6);
});

test("E09: long presses: TIME MODE is AUTO CUE, SYNC is instant doubles; SHIFT acts on one deck (p.16-18)", async () => {
  const engine = await boot();
  held(engine, "time-mode", 0, 100);
  assert.deepEqual(engine.decks.map((deck) => deck.elapsed), [true, true]);
  held(engine, "time-mode", 0, 1100);
  assert.deepEqual(engine.decks.map((deck) => deck.elapsed), [true, true], "a long press does not toggle the time");
  assert.equal(engine.autoCue, false);
  withShift(engine, () => held(engine, "time-mode", 0, 100), 2);
  assert.deepEqual(engine.decks.map((deck) => deck.elapsed), [true, false]);
  withShift(engine, () => engine.player("quantize"), 1);
  assert.deepEqual(engine.decks.map((deck) => deck.quantize), [false, true]);
  held(engine, "sync", 1, 1050);
  assert.equal(engine.decks[1].track, engine.decks[0].track);
  assert.ok(engine.decks[1].playing && Math.abs(engine.decks[1].positionMs - engine.decks[0].positionMs) < engine.decks[0].analysis.beatMs);
  engine.key(KEY.HOT_CUE, 1, OP.DOWN); engine.step(1100); engine.key(KEY.HOT_CUE, 1, OP.UP);
  engine.key(KEY.MENU, 0, OP.DOWN); engine.step(1100); engine.key(KEY.MENU, 0, OP.UP);
  engine.player("loop-in", 1);
  assert.match(explained(engine).join(" "), /AUTO CUE off.*HOT CUE held calls.*UTILITY/);
});

test("TRACK SEARCH: back goes to the start first, then to the track before, and the list ends (p.12)", async () => {
  const engine = await boot();
  const deck = engine.decks[1];
  const title = deck.track.title;
  deck.positionMs = 50000;
  engine.player("track-search", 1, -1);
  assert.deepEqual([deck.track.title, deck.positionMs], [title, 0]);
  engine.player("track-search", 1, -1);
  assert.notEqual(deck.track.title, title);
  for (let i = 0; i < 30; i += 1) engine.player("track-search", 1, 1);
  const last = deck.track.title;
  engine.player("track-search", 1, 1);
  assert.equal(deck.track.title, last);
  assert.equal(last, SAMPLE_LIBRARY.tracks.filter((track) => track.source === 2).at(-1).title);
});

test("E07: each stock Beat FX has its own range and unit; SHIFT + BEAT is AUTO and TAP (p.24-27)", async () => {
  const engine = await boot("", { mode: "stock" });
  const ends = () => [KEY.BEAT_LEFT, KEY.BEAT_RIGHT].map((id) => { for (let i = 0; i < 120; i += 1) press(engine, id, 0, 15); const { value, unit } = engine.fxView(); return `${value} ${unit}`; });
  assert.deepEqual(ends(), ["1/16 BEAT", "16 BEAT"]);
  engine.player("fx-switch", 0, 1); engine.step(15);
  assert.deepEqual(ends(), ["1 %", "100 %"]);
  assert.equal(engine.fxView().quantize, false, "no quantize for REVERB");
  engine.player("fx-switch", 0, 2); engine.step(15);
  assert.deepEqual(ends(), ["1/16 BEAT", "64 BEAT"]);
  shift(engine, true);
  for (let i = 0; i < 5; i += 1) { press(engine, KEY.BEAT_RIGHT, 0, 15); engine.step(470); }
  assert.equal(engine.fxView().tapped, true);
  assert.ok(Math.abs(engine.fxView().bpm - 120) < 2, `500 ms taps: ${engine.fxView().bpm} BPM`);
  press(engine, KEY.BEAT_LEFT);
  shift(engine, false);
  assert.equal(engine.fxView().tapped, false);
  assert.equal(engine.fxView().bpm, engine.decks[0].track.bpm);
});

test("C03: letting go of the platter always clears the touch, also when VINYL went off in between", async () => {
  const engine = await boot();
  const deck = engine.decks[0];
  engine.key(KEY.JOG_TOUCH, 1, OP.DOWN);
  engine.step(100);
  const at = deck.positionMs;
  engine.step(100);
  assert.equal(deck.positionMs, at, "held");
  press(engine, KEY.VINYL, 1);
  engine.step(100);
  assert.ok(deck.positionMs > at, "VINYL off: a hand on the platter does not stop it");
  engine.key(KEY.JOG_TOUCH, 1, OP.UP);
  press(engine, KEY.VINYL, 1);
  engine.step(100);
  assert.equal(deck.touching, false);
  assert.ok(deck.playing && deck.spin === 1);
});

test("C04: releaseAll lets go of keys, SHIFT, CUE and SEARCH; a mode switch does it too", async () => {
  const engine = await boot();
  const hold = () => { shift(engine, true); engine.key(KEY.JOG_TOUCH, 1, OP.DOWN); engine.player("search", 1, 1); engine.player("time-mode"); };
  const free = () => {
    assert.deepEqual(engine.shift, [false, false, false]);
    assert.equal(engine.pressed.size + engine.longPress.size, 0);
    assert.equal(engine.decks[0].touching, false);
    assert.equal(engine.decks[1].scan, 0);
  };
  hold(); engine.releaseAll(); free();
  hold(); engine.setMode("stock"); free();
  engine.player("cue-down", 1);
  assert.equal(engine.decks[1].playing, true, "cue preview");
  engine.releaseAll();
  assert.equal(engine.decks[1].playing, false);
});

/* A canvas that writes down its text and colours. */
function recorder() {
  const texts = [];
  const ctx = new Proxy({ canvas: { width: WIDTH, height: HEIGHT } }, {
    get(target, name) {
      if (name === "fillText") return (text, x, y) => texts.push({ text: String(text), x, y, color: target.fillStyle });
      if (name === "measureText") return (text) => ({ width: String(text).length * 8 });
      if (name === "createImageData" || name === "getImageData") return (w, h) => new ImageData(typeof w === "number" ? w : w.width, typeof h === "number" ? h : w.height);
      if (name === "createLinearGradient") return () => ({ addColorStop() {} });
      return name in target ? target[name] : () => {};
    },
    set(target, name, value) { target[name] = value; return true; },
  });
  return { texts, canvas: { width: WIDTH, height: HEIGHT, getContext: () => ctx, ownerDocument: null } };
}
globalThis.ImageData ??= class { constructor(w, h) { this.width = w; this.height = h; this.data = new Uint8ClampedArray(w * h * 4); } };
globalThis.OffscreenCanvas ??= class { constructor(w, h) { return Object.assign(recorder().canvas, { width: w, height: h }); } };
globalThis.document ??= { createElement: () => recorder().canvas };
globalThis.CanvasRenderingContext2D ??= class {};

test("C09, E08: the screen names the track's own stick, A.HOTCUE is white, only REMAIN is a legend, a loop shows its beats (p.17-18)", async () => {
  const { Waveforms } = await import("../sim/wave.js");
  const engine = await boot();
  const usb2 = SAMPLE_LIBRARY.tracks.find((track) => track.source === 3);
  engine.load(1, usb2.id);
  engine.player("loop-in", 0); engine.step(1100); engine.player("release", 0, "loop-in");
  const draw = () => { const { texts, canvas } = recorder(); new PlayScreen(canvas, new Waveforms(engine.menu)).draw(engine.screenState()); return texts; };
  const texts = draw();
  const of = (text) => texts.filter((item) => item.text === text);
  assert.equal(of("USB 1").length, 1);
  assert.equal(of("USB 2").length, 1, "C09");
  assert.equal(of("REMAIN").length, 2);
  assert.ok(of("A.HOTCUE").every((item) => !/^#f{0,1}[a-f0-9]*0000$/i.test(item.color)) && of("A.HOTCUE").length === 2);
  assert.ok(of("4").length >= 1, "the loop's beat count");
  held(engine, "time-mode", 0, 50);
  assert.ok(!draw().some((item) => /ELAPSED|REMAIN/.test(item.text)), "elapsed time has no legend");
});
