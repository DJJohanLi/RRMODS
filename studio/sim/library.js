/* RRMODS Studio's sample library: synthetic tracks and playlists only, no
 * real music. loadSampleLibrary hands it to the production browser.c (via
 * the WASM library builder); engine.js loads decks from it. Keys are stored as
 * a rekordbox export would; keys.c (in the WASM build) converts them.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */

const TRACKS = [
  { id: 101, source: 2, title: "Blue Hour", artist: "Studio One", bpm: 122.0, exportedKey: "8A", seconds: 342, stems: true, playlist: "Warm Up" },
  { id: 102, source: 2, title: "Copper Sky", artist: "Studio One", bpm: 124.0, exportedKey: "8A", seconds: 371, stems: false, playlist: "Warm Up" },
  { id: 103, source: 2, title: "Night Circuit", artist: "Modular Lines", bpm: 126.5, exportedKey: "Cm", seconds: 405, stems: true, playlist: "Peak Time" },
  { id: 104, source: 2, title: "Soft Focus", artist: "North Window", bpm: 120.0, exportedKey: "3A", seconds: 298, stems: false, playlist: "Warm Up" },
  { id: 105, source: 2, title: "Parallel Motion", artist: "Modular Lines", bpm: 128.0, exportedKey: "Gbm", seconds: 388, stems: true, playlist: "Peak Time" },
  { id: 106, source: 2, title: "Low Tide", artist: "North Window", bpm: 118.0, exportedKey: "6A", seconds: 326, stems: false, playlist: "After Hours" },
  { id: 107, source: 2, title: "Signal Path", artist: "Modular Lines", bpm: 130.0, exportedKey: "2A", seconds: 361, stems: false, playlist: "Peak Time" },
  { id: 108, source: 2, title: "Glass Garden", artist: "Studio One", bpm: 123.0, exportedKey: "9A", seconds: 333, stems: false, playlist: "After Hours" },
  { id: 109, source: 2, title: "Afterimage", artist: "North Window", bpm: 125.0, exportedKey: "4A", seconds: 379, stems: true, playlist: "After Hours" },
  { id: 110, source: 2, title: "Open Channel", artist: "Modular Lines", bpm: 127.0, exportedKey: "10A", seconds: 352, stems: false, playlist: "Warm Up" },
  { id: 201, source: 3, title: "Test Tone Sunrise", artist: "Fixture Lab", bpm: 124.0, exportedKey: "8A", seconds: 241, stems: false, playlist: "Fixtures" },
  { id: 202, source: 3, title: "Metronome Park", artist: "Fixture Lab", bpm: 128.0, exportedKey: "5A", seconds: 263, stems: false, playlist: "Fixtures" },
];

export const SAMPLE_LIBRARY = Object.freeze({
  sources: [
    { source: 2, title: "USB1 (SAMPLE DATA)" },
    { source: 3, title: "USB2 (SAMPLE DATA)" },
  ],
  playlists: ["Warm Up", "Peak Time", "After Hours", "Fixtures"],
  tracks: TRACKS.map((track) => Object.freeze({ ...track })),
});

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
