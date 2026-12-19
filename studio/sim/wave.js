/* The play screen's waveforms (wasm/screen_host.c). The 3-band drawing is
 * RRMODS' own wave.c, hooked into the simulated player's column and overview
 * calls; the stock waveform is Studio's plain blue stand-in. This wrapper turns
 * the RGB565 pictures into canvas ImageData.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
import { ENTRIES_PER_SECOND } from "./tracks.js";

/* The overview picture (wave.c OV_W x OV_H). */
export const OVERVIEW_SIZE = Object.freeze({ w: 300, h: 34 });

/* RGB565 -> canvas RGBA (little-endian Uint32), built once. */
const RGBA = new Uint32Array(65536);
for (let c = 0; c < 65536; c += 1) {
  const r = ((c >> 11) & 31) * 255 / 31;
  const g = ((c >> 5) & 63) * 255 / 63;
  const b = (c & 31) * 255 / 31;
  RGBA[c] = (255 << 24 | Math.round(b) << 16 | Math.round(g) << 8 | Math.round(r)) >>> 0;
}

/** Copy RGB565 pixels into an ImageData of the same size. */
export function toImageData(pixels, image) {
  const out = new Uint32Array(image.data.buffer);
  for (let index = 0; index < pixels.length; index += 1) out[index] = RGBA[pixels[index]];
  return image;
}

export class Waveforms {
  /** menu: a StudioMenu that has the decks' analysis (loadWave). */
  constructor(menu) {
    this.api = menu.api;
    this.width = this.api.studio_wave_width();
    this.height = this.api.studio_wave_height();
    this.extent = this.api.studio_wave_extent();
    this.centers = [this.api.studio_wave_center(0), this.api.studio_wave_center(1)];
    this.window = null;            /* view of the C window; remade if memory grows */
    this.overviews = [null, null];
    this.timing = { laneMs: 0 };
  }

  /**
   * Draw both lanes. positions: play position (ms) per deck; head: playhead
   * column (268 CENTRE, 144 LEFT); per: entries per column (zoom).
   * Returns the 536 x 268 RGB565 window (a live view: use before the next call).
   */
  lanes(positions, head, per) {
    const started = performance.now();
    for (const deck of [0, 1]) {
      const entry = Math.round(positions[deck] * ENTRIES_PER_SECOND / 1000);
      this.api.studio_wave_draw(deck, entry - head * per, per, 0);
    }
    this.timing.laneMs = performance.now() - started;
    if (this.window?.buffer !== this.api.memory.buffer) {
      this.window = new Uint16Array(this.api.memory.buffer, this.api.studio_wave_window(), this.width * this.height);
    }
    return this.window;
  }

  /** The deck's overview as ImageData. */
  overview(deck) {
    const { w, h } = OVERVIEW_SIZE;
    const pixels = new Uint16Array(this.api.memory.buffer, this.api.studio_wave_overview(deck), w * h);
    this.overviews[deck] ??= new ImageData(w, h);
    return toImageData(pixels, this.overviews[deck]);
  }
}
