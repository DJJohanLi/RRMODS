/* RRMODS Studio's sample library: synthetic tracks and playlists only, no
 * real music. browser-library.js hands it to the production browser.c (via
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
