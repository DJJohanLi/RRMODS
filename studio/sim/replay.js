/* Recording and replaying a simulator session. A recording is the input
 * stream on the virtual clock with how it started (RRMODS.txt, module
 * switches, MODS or STOCK, sample numbers) and when it ended, so replaying it
 * gives the same result every time. A reboot ends a recording.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { SAMPLE_STATS, OP } from "./engine.js";

export const REPLAY_SCHEMA = "rrmods-studio-replay/3";
/* What an imported file may ask for. */
export const REPLAY_LIMITS = Object.freeze({ minutes: 60, inputs: 200000, text: 65536, fileBytes: 32 << 20 });
const CHUNK_MS = 500;                /* virtual time between pauses, so the page stays alive */
const CHUNK_INPUTS = 500;
const KINDS = ["key", "player", "stats", "mode"];

const fail = (message) => { throw new Error(message); };
const whole = (value, low, high) => Number.isInteger(value) && value >= low && value <= high;

function checkInput(input) {
  if (!KINDS.includes(input?.kind)) fail(`Unknown input kind ${String(input?.kind).slice(0, 40)}`);
  if (input.kind === "key" && !(whole(input.id, 0, 0xffff) && whole(input.channel, 0, 2) && whole(input.op, OP.DOWN, OP.ABSOLUTE) && whole(input.value ?? 0, -(2 ** 31), 2 ** 31 - 1))) fail("A key input is not valid");
  if (input.kind === "player" && !(/^[a-z-]{1,24}$/.test(input.action) && whole(input.deck, 0, 1) && (input.value == null || Number.isFinite(input.value) || /^[a-z-]{1,24}$/.test(input.value)))) fail("A panel input is not valid");
  if (input.kind === "stats" && (typeof input.values !== "object" || !input.values)) fail("A sample input is not valid");
  if (input.kind === "mode" && !["mods", "stock"].includes(input.mode)) fail("A mode input is not valid");
}

/** Check a recording (an object or JSON text) before replaying it. */
export function validateReplay(value) {
  if (typeof value === "string" && value.length > REPLAY_LIMITS.fileBytes) fail("The recording is too large");
  const replay = typeof value === "string" ? JSON.parse(value) : value;
  if (/^rrmods-studio-replay\//.test(replay?.schema) && replay.schema !== REPLAY_SCHEMA) fail(`This recording is ${replay.schema}. This Studio needs ${REPLAY_SCHEMA}: record it again.`);
  if (replay?.schema !== REPLAY_SCHEMA || !Array.isArray(replay.inputs)) fail(`Expected a ${REPLAY_SCHEMA} recording`);
  if (replay.inputs.length > REPLAY_LIMITS.inputs) fail(`A recording may hold ${REPLAY_LIMITS.inputs} inputs at most`);
  if (typeof replay.config !== "string" || replay.config.length > REPLAY_LIMITS.text) fail("The recording's RRMODS.txt is missing or too large");
  if (!["mods", "stock"].includes(replay.mode)) fail("The recording must say MODS or STOCK");
  const longest = REPLAY_LIMITS.minutes * 60000;
  let last = 0;
  for (const input of replay.inputs) {
    if (!Number.isFinite(input?.time) || input.time < last) fail("Inputs must be in time order");
    if (input.time > longest) fail(`A recording may last ${REPLAY_LIMITS.minutes} minutes at most`);
    checkInput(input);
    last = input.time;
  }
  if (!Number.isFinite(replay.endTime) || replay.endTime < last || replay.endTime > longest) fail(`The recording needs an end time, after its last input and within ${REPLAY_LIMITS.minutes} minutes`);
  return replay;
}

/* The replay in short pieces: yields the virtual time reached. */
function* pieces(engine, recording) {
  const { config, modules, stats, mode, inputs, endTime } = validateReplay(recording);
  engine.reset({ config, modules, mode, stats: stats || SAMPLE_STATS });
  const until = function* advance(time) {
    while (engine.time < time) {
      engine.step(Math.min(CHUNK_MS, time - engine.time));
      if (time - engine.time > 1e-6) yield engine.time;
    }
  };
  let count = 0;
  for (const input of inputs) {
    yield* until(input.time);
    if (input.kind === "key") engine.key(input.id, input.channel, input.op, input.value ?? 0);
    else if (input.kind === "stats") engine.setStats(input.values);
    else if (input.kind === "mode") engine.setMode(input.mode);
    else engine.player(input.action, input.deck, input.value);
    if (++count % CHUNK_INPUTS === 0) yield engine.time;
  }
  yield* until(endTime);
}

/** Replay from a fresh boot to the recorded end, at once. Returns the engine. */
export function replay(engine, recording) {
  for (const time of pieces(engine, recording)) void time;
  return engine;
}

/**
 * The same, pausing often so the page stays usable. cancelled(): stop early;
 * onProgress(time). Resolves to true, or false when cancelled.
 */
export async function replayInPieces(engine, recording, { cancelled = () => false, onProgress = () => {} } = {}) {
  for (const time of pieces(engine, recording)) {
    onProgress(time);
    await new Promise((resolve) => { setTimeout(resolve, 0); });
    if (cancelled()) return false;
  }
  return true;
}

/** An empty recording of the engine as it just booted. */
export function startRecording(engine) {
  return { schema: REPLAY_SCHEMA, config: engine.configText, modules: { ...engine.overrides }, mode: engine.mode, stats: { ...engine.stats }, inputs: [], endTime: engine.time };
}

/** Finish a recording: it lasts until now. */
export function endRecording(recording, engine) {
  recording.endTime = engine.time;
  return recording;
}

/**
 * The input an engine event records, or null. The HOLD the player sends by
 * itself (auto) is not an input: the replay's own clock sends it again.
 */
export function inputOf(event) {
  if (event.type === "key" && !event.auto) {
    return { kind: "key", time: event.time, id: event.id, channel: event.channel, op: event.op, value: event.value };
  }
  if (event.type === "player") return { kind: "player", time: event.time, action: event.action, deck: event.deck - 1, ...(event.value == null ? {} : { value: event.value }) };
  if (event.type === "stats") return { kind: "stats", time: event.time, values: Object.fromEntries(Object.entries(event).filter(([name]) => name in SAMPLE_STATS)) };
  if (event.type === "mode") return { kind: "mode", time: event.time, mode: event.mode };
  return null;
}
