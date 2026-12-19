/*
 * RRMODS Studio: telemetry in rrmods_log.txt (memory, CPU, screen, audio, Color
 * FX, stems). Each reader returns the newest sample with the line it came
 * from; an absent line stays "unknown". Every pattern matches a format the C
 * source writes. Pure. Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
import { UNKNOWN, proof } from "./diagnostics-lines.js";

const MEM = /\bMEM player rss (\d+) MB \(peak (\d+) MB\), free (\d+) MB, cache (\d+) MB, buffers (\d+) MB -> available about (\d+) MB/;
const CPU = /(?:^|\s)CPU (\d+(?:\.\d+)?) s: player (\d+(?:\.\d+)?) %.*threads (\d+) \((\d+) ended\)/;
const CPU_CORE = /cpu(\d+) busy (\d+(?:\.\d+)?) % iowait (\d+(?:\.\d+)?) %/g;
const CPU_THREAD = /\bCPU_T tid (\d+) '([^']*)' (\d+(?:\.\d+)?) %/;
const SCREEN_STAT = new RegExp([
  /\bSCREEN_STAT (\d+) s: (\d+) frames = (\d+(?:\.\d+)?)\/s, draw avg (\d+(?:\.\d+)?) ms max (\d+(?:\.\d+)?) ms, /.source,
  /(\d+) over 50 ms; playhead ([^;]+); columns on the GUI thread (\d+), other (\d+)/.source,
].join(""));
const PROF_SCREEN = new RegExp([
  /\bPROF_SCREEN (\d+) s: PLAY screen (\d+) frames, avg (\d+(?:\.\d+)?) ms max (\d+(?:\.\d+)?) ms; /.source,
  /update (\d+), avg (\d+(?:\.\d+)?) ms max (\d+(?:\.\d+)?) ms/.source,
].join(""));
const CFX_MEM = /\bCFX_MEM delay memory (\d+) bytes this install, (\d+) of (\d+) in all/;
const CFX_STATE = /\bCFX_STATE ch=(\d+) id=(\d+) type=(\d+) running=(\S+)/;
const CFX_CPU = new RegExp([
  /\bCFX_CPU (\S+) id=(\d+) blocks=(\d+) frames=(\d+) avg=(\d+(?:\.\d+)?)us max=(\d+)us /.source,
  /n=(\d+)\.\.(\d+) load=(\d+(?:\.\d+)?)% inits=(\d+) color=(\d+(?:\.\d+)?)/.source,
].join(""));
const STEMS_CACHE = /\bSTEMS_CACHE deck (\d+) (done|ready)(.*)$/;
const STEMS_CACHE_DONE = new RegExp([
  /\(([^)]+)\): (\d+) pages \((\d+) for cues\), (\d+) ms max, (\d+) ms avg per page, (\d+) replaced, (\d+) failed; /.source,
  /(\d+) jumps, (\d+) pages played backwards; (\d+) reads elsewhere held back, (\d+) moves after a hold/.source,
].join(""));
const STEMS_CACHE_READY = /play page (\d+) in (\d+) ms, window \((\d+) pages x (\d+) roles\) in (\d+) ms, (\d+) ms max per page; (\d+) cues known/;
const STEMS_SYNC_OK = new RegExp([
  /\bSTEMS_SYNC deck (\d+) confirmed: shift (-?\d+) frames \(predicted (-?\d+).*?corr (-?\d+(?:\.\d+)?) /.source,
  /\(next best (-?\d+(?:\.\d+)?)\).*?, (\d+) ms after load, (\d+) captures \((\d+) quiet, (\d+) unclear\)/.source,
].join(""));
const STEMS_SYNC_MISS = /\bSTEMS_SYNC deck (\d+) no match .*?best corr (-?\d+(?:\.\d+)?) at shift (-?\d+) \(predicted (-?\d+)\), miss (\d+) of (\d+)/;
const STEMS_SYNC_FAILED = /\bSTEMS_SYNC deck (\d+) no match in (\d+) loud captures \(round (\d+)\)/;
const STEMS_MIX = new RegExp([
  /\bSTEMS_MIX deck (\d+) done \(([^)]+)\): (\d+) calls mixed \((\d+(?:\.\d+)?) s read\), /.source,
  /(\d+) calls stock while a page was not ready, (\d+) while the timing was not confirmed/.source,
].join(""));
const PROF_AUDIO = /\bPROF_AUDIO (\d+) s: (\d+) writes, (\d+) frames\/s, underruns (\d+), other errors (\d+)/;  // prof.c:144
const PROF_XRUN = /\bPROF_XRUN audio underruns so far (\d+)/;                                                // prof.c:133

function latest(entries, parse) {
  let result = { value: UNKNOWN, evidence: null };
  for (const entry of entries) {
    const value = parse(entry.text);
    if (value !== undefined) result = { value, evidence: proof(entry) };
  }
  return result;
}

function latestByKey(entries, parse) {
  const result = {};
  for (const entry of entries) {
    const item = parse(entry.text);
    if (item) result[item.key] = { ...item.value, evidence: proof(entry) };
  }
  return Object.values(result);
}

function memory(entries) {
  return latest(entries, (s) => {
    const m = s.match(MEM);
    if (!m) return undefined;
    const [playerRssMB, peakRssMB, freeMB, cacheMB, buffersMB, availableMB] = m.slice(1).map(Number);
    return { playerRssMB, peakRssMB, freeMB, cacheMB, buffersMB, availableMB };
  });
}

function cpu(entries) {
  const result = latest(entries, (s) => {
    const m = s.match(CPU);
    if (!m) return undefined;
    const cores = [...s.matchAll(CPU_CORE)].map((c) => ({ core: +c[1], busyPercent: +c[2], iowaitPercent: +c[3] }));
    return { seconds: +m[1], playerPercent: +m[2], threads: +m[3], endedThreads: +m[4], cores };
  });
  result.threadsDetail = latestByKey(entries, (s) => {
    const m = s.match(CPU_THREAD);
    if (!m) return null;
    const value = { tid: +m[1], name: m[2], percent: +m[3], tag: s.match(/\[([^\]]+)\]/)?.[1], core: s.match(/\bcpu(\d+)\b/)?.[1] };
    return { key: m[1], value };
  });
  result.note = "CPU is a log sample; 100% means one core.";
  return result;
}

function screen(entries) {
  return latest(entries, (s) => {
    const m = s.match(SCREEN_STAT);
    if (m) {
      const [seconds, frames, fps, averageDrawMs, maxDrawMs, over50Ms] = m.slice(1, 7).map(Number);
      return { seconds, frames, fps, averageDrawMs, maxDrawMs, over50Ms, playhead: m[7], guiColumns: +m[8], otherColumns: +m[9] };
    }
    const p = s.match(PROF_SCREEN);
    if (!p) return undefined;
    const [seconds, frames, averageDrawMs, maxDrawMs, updates, averageUpdateMs, maxUpdateMs] = p.slice(1).map(Number);
    return { seconds, frames, averageDrawMs, maxDrawMs, updates, averageUpdateMs, maxUpdateMs };
  });
}

function audio(entries) {
  const result = latest(entries, (s) => {
    const m = s.match(PROF_AUDIO);
    if (!m) return undefined;
    const [seconds, writes, framesPerSecond, underruns, otherErrors] = m.slice(1).map(Number);
    return { seconds, writes, framesPerSecond, underruns, otherErrors };
  });
  const total = latest(entries, (s) => { const m = s.match(PROF_XRUN); return m ? Number(m[1]) : undefined; });
  return { ...result, underrunsSoFar: total.value, underrunEvidence: total.evidence };
}

function cfx(entries) {
  return {
    memory: latest(entries, (s) => {
      const m = s.match(CFX_MEM);
      return m ? { thisInstallBytes: +m[1], usedBytes: +m[2], budgetBytes: +m[3] } : undefined;
    }),
    states: latestByKey(entries, (s) => {
      const m = s.match(CFX_STATE);
      return m ? { key: m[1], value: { channel: +m[1], id: +m[2], type: +m[3], running: m[4] } } : null;
    }),
    cpu: latestByKey(entries, (s) => {
      const m = s.match(CFX_CPU);
      if (!m) return null;
      const [channel, blocks, frames, averageUs, maxUs, minFrames, maxFrames, loadPercent, inits, color] = m.slice(2).map(Number);
      return {
        key: `${m[1]}:${m[2]}`,
        value: { effect: m[1], channel, blocks, frames, averageUs, maxUs, minFrames, maxFrames, loadPercent, inits, color },
      };
    }),
    evidence: proof(entries.at(-1)),
  };
}

function stems(entries) {
  const misses = entries.filter((entry) => /\bSTEMS_SYNC deck \d+ no match at\b/.test(entry.text)).map(proof);
  return {
    cache: latestByKey(entries, (s) => {
      const m = s.match(STEMS_CACHE);
      if (!m) return null;
      const value = { deck: +m[1], state: m[2] };
      const done = m[3].match(STEMS_CACHE_DONE);
      if (done) {
        const [pages, cuePages, maxMs, averageMs, replaced, failed, jumps, backwards, heldReads, movesAfterHold] =
          done.slice(2).map(Number);
        Object.assign(value, {
          reason: done[1], pages, cuePages, maxMs, averageMs, replaced, failed, jumps, backwards, heldReads, movesAfterHold,
        });
      }
      const ready = m[3].match(STEMS_CACHE_READY);
      if (ready) {
        const [playPage, readyMs, windowPages, roles, windowMs, maxMs, cues] = ready.slice(1).map(Number);
        Object.assign(value, { playPage, readyMs, windowPages, roles, windowMs, maxMs, cues });
      }
      return { key: `cache:${m[1]}`, value };
    }),
    sync: latestByKey(entries, (s) => {
      const ok = s.match(STEMS_SYNC_OK);
      if (ok) {
        const [deck, shiftFrames, predictedShiftFrames, correlation, nextBestCorrelation, afterLoadMs, captures, quiet, unclear] =
          ok.slice(1).map(Number);
        return {
          key: `sync:${deck}`,
          value: { deck, state: "confirmed", shiftFrames, predictedShiftFrames, correlation, nextBestCorrelation, afterLoadMs, captures, quiet, unclear },
        };
      }
      const miss = s.match(STEMS_SYNC_MISS);
      if (miss) {
        const [deck, correlation, shiftFrames, predictedShiftFrames, misses, missLimit] = miss.slice(1).map(Number);
        return { key: `sync:${deck}`, value: { deck, state: "miss", correlation, shiftFrames, predictedShiftFrames, misses, missLimit } };
      }
      const failed = s.match(STEMS_SYNC_FAILED);
      if (!failed) return null;
      return { key: `sync:${failed[1]}`, value: { deck: +failed[1], state: "not confirmed", captures: +failed[2], round: +failed[3] } };
    }),
    mix: latestByKey(entries, (s) => {
      const m = s.match(STEMS_MIX);
      if (!m) return null;
      const [mixedCalls, readSeconds, pageNotReadyCalls, timingNotConfirmedCalls] = m.slice(3).map(Number);
      return { key: `mix:${m[1]}`, value: { deck: +m[1], reason: m[2], mixedCalls, readSeconds, pageNotReadyCalls, timingNotConfirmedCalls } };
    }),
    misses,
    missCount: misses.length,
    evidence: proof(entries.at(-1)),
  };
}

/** All telemetry from evidence groups (diagnostics-parse.js). */
export const readTelemetry = (groups) => ({
  memory: memory(groups.memory || []),
  cpu: cpu(groups.cpu || []),
  screen: screen(groups.screen || []),
  audio: audio(groups.audio || []),
  cfx: cfx(groups.cfx || []),
  stems: stems(groups.stems || []),
});
