/* RRMODS Studio: puts a sample library on the simulated player's sticks
 * (wasm/library_host.c). Each source in the library becomes one stick's export
 * (2 = USB1, 3 = USB2); RRMODS' own browse.c then finds, reads and sorts it.
 * Synthetic sample data only: no rekordbox file is read.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */

import { SAMPLE_LIBRARY } from "./library.js";

/* studio_lib_track_text fields */
const FIELD = { title: 0, artist: 1, album: 2, genre: 3, key: 4, path: 5 };

/* Playlists may be names or folders ({ name, playlists: [...] }). Returns
 * [{ id, parent, order, folder, name }] in tree order, ids from 1. */
function flattenPlaylists(list, parent = 0, out = [], next = { id: 1 }) {
  list.forEach((entry, index) => {
    const folder = typeof entry === "object" && Array.isArray(entry.playlists);
    const name = typeof entry === "string" ? entry : entry.name;
    const row = { id: next.id++, parent, order: index + 1, folder, name };
    out.push(row);
    if (folder) flattenPlaylists(entry.playlists, row.id, out, next);
  });
  return out;
}

const playlistsOf = (track) => track.playlists ?? (track.playlist ? [track.playlist] : []);

/**
 * Describes one stick per source through the studio_lib_* exports and returns
 * { kind: trackCount }. Call before the C code boots.
 */
export function loadSampleLibrary(exports, memory, library = SAMPLE_LIBRARY) {
  const x = exports;
  const encoder = new TextEncoder();
  const cap = x.studio_lib_str_cap();
  const put = (text) => {
    const bytes = encoder.encode(String(text ?? ""));
    const n = Math.min(bytes.length, cap - 1);
    const view = new Uint8Array(memory.buffer, x.studio_lib_str(), cap);
    view.set(bytes.subarray(0, n));
    view[n] = 0;
  };
  const tree = flattenPlaylists(library.playlists ?? []);
  const kinds = library.sources?.map((s) => s.source) ?? [...new Set(library.tracks.map((t) => t.source))];
  const stored = {};

  for (const kind of kinds) {
    const tracks = library.tracks.filter((t) => t.source === kind);
    x.studio_lib_begin(kind);
    for (const t of tracks) {
      x.studio_lib_track(t.id, Math.round((t.bpm ?? 0) * 100), t.seconds ?? 0, t.rating ?? 0, t.color ?? 0);
      for (const [field, value] of [["title", t.title], ["artist", t.artist], ["album", t.album],
        ["genre", t.genre], ["key", t.exportedKey], ["path", t.path ?? `/Contents/${t.title}.mp3`]]) {
        if (value) { put(value); x.studio_lib_track_text(FIELD[field]); }
      }
      if (t.stems) x.studio_lib_stem(t.id);
    }
    /* This stick's playlists: those holding its tracks, and the folders above them. */
    const used = new Set();
    for (const row of tree) {
      if (row.folder || !tracks.some((t) => playlistsOf(t).includes(row.name))) continue;
      for (let r = row; r; r = tree.find((p) => p.id === r.parent)) used.add(r.id);
    }
    for (const row of tree) {
      if (!used.has(row.id)) continue;
      put(row.name);
      x.studio_lib_playlist(row.id, row.parent, row.order, row.folder ? 1 : 0);
      if (row.folder) continue;
      let order = 0;
      for (const t of tracks) if (playlistsOf(t).includes(row.name)) x.studio_lib_entry(row.id, t.id, ++order);
    }
    stored[kind] = tracks.length;
  }
  return stored;
}
