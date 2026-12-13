/* harness_pdb.c -- XDJ-RR Mods bench: a small rekordbox export.pdb (DeviceSQL) written for the browse,
 * 3-band and stems modes. Included by harness.c at this point (d35: moved out of harness.c, which had
 * grown past the 256 KB limit of tools/check_no_secrets.sh). Unchanged code.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
/* ---- browser probe bench (d16): a small rekordbox export.pdb (DeviceSQL), written here.
 * Layout per Deep Symmetry's export analysis: header page 0 with the table list, then per
 * table an index page and a data page; rows from byte 40, row index groups of 16 at the
 * page end (u16 presence flags at end-4, u16 offsets below). ---- */
#define PG 4096
static uint8_t pdb_img[PG * 32]; static int pdb_pages;   /* 17 pages used */
static void p16(uint8_t *b, int o, unsigned v) { b[o] = v; b[o + 1] = v >> 8; }
static void p32(uint8_t *b, int o, uint32_t v) { p16(b, o, v & 0xffff); p16(b, o + 2, v >> 16); }
static int dsql_str(uint8_t *o, const char *u8)          /* short ASCII, else UTF-16LE (BMP) */
{
    int ascii = 1; for (const unsigned char *c = (const unsigned char *)u8; *c; c++) if (*c > 127) ascii = 0;
    if (ascii) { int n = (int)strlen(u8); o[0] = (uint8_t)((n + 1) * 2 + 1); memcpy(o + 1, u8, n); return n + 1; }
    int n = 0; uint8_t w[512];
    for (const unsigned char *c = (const unsigned char *)u8; *c; ) {
        unsigned cp; if (*c < 0x80) cp = *c++; else if (*c < 0xe0) { cp = (*c & 31) << 6 | (c[1] & 63); c += 2; }
        else { cp = (*c & 15) << 12 | (c[1] & 63) << 6 | (c[2] & 63); c += 3; }
        w[n++] = cp; w[n++] = cp >> 8;
    }
    o[0] = 0x90; p16(o, 1, n + 4); o[3] = 0; memcpy(o + 4, w, n); return n + 4;
}
static void dsql_page(int num, int kind, uint8_t rows[][600], const int *len, int nrows, int next, int index)
{
    uint8_t *b = pdb_img + num * PG; memset(b, 0, PG);
    p32(b, 4, num); p32(b, 8, kind); p32(b, 12, next);
    p32(b, 24, nrows | nrows << 13); b[27] = index ? 0x40 : 0x24;
    int used = 40;
    for (int s = 0; s < nrows; s++) {
        int end = PG - s / 16 * 36;
        unsigned fl = b[end - 4] | b[end - 3] << 8; p16(b, end - 4, fl | 1u << (s % 16));
        p16(b, end - 6 - s % 16 * 2, used - 40);
        memcpy(b + used, rows[s], len[s]); used += len[s];
    }
    p16(b, 30, used - 40);
}
static const char *pdb_anlz[2];            /* d34 (wave3x): string 14 of tracks 101 and 303 */
static int dsql_track(uint8_t *r, uint32_t id, uint32_t artist, uint32_t key, unsigned bpm, unsigned secs, const char *title, const char *path)
{
    const char *an = id == 101 && pdb_anlz[0] ? pdb_anlz[0] : id == 303 && pdb_anlz[1] ? pdb_anlz[1] : "";
    memset(r, 0, 0x88); p16(r, 0, 0x24); p32(r, 8, 44100); p32(r, 0x20, key); p32(r, 0x30, 320);
    p32(r, 0x1c, id == 101 ? 106 : 0);       /* track 101 uses the last artwork row of a full page (d17 reader fix) */
    p32(r, 0x38, bpm); p32(r, 0x44, artist); p32(r, 0x48, id); p16(r, 0x54, secs); r[0x59] = 4;
    int n = 0x88;
    for (int i = 0; i < 21; i++) { p16(r, 0x5e + i * 2, n); n += dsql_str(r + n, i == 17 ? title : i == 20 ? path : i == 10 ? "2026-11-08" : i == 14 ? an : ""); }
    return n;
}
static void make_pdb(const char *file)
{
    static uint8_t rows[8][600]; int len[8];
    struct { int kind, n; } t[8]; int nt = 0;
    pdb_pages = 1; memset(pdb_img, 0, PG);
    #define TABLE(k, n_) do { int f_ = pdb_pages; dsql_page(f_, k, NULL, NULL, 0, f_ + 1, 1); dsql_page(f_ + 1, k, rows, len, n_, 0, 0); \
        p32(pdb_img, 28 + nt * 16, k); p32(pdb_img, 32 + nt * 16, 0); p32(pdb_img, 36 + nt * 16, f_); p32(pdb_img, 40 + nt * 16, f_ + 1); \
        t[nt].kind = k; t[nt].n = n_; nt++; pdb_pages += 2; } while (0)
    len[0] = dsql_track(rows[0], 101, 1, 30, 12800, 240, "Alpha Night", "/Contents/Alpha Night.mp3");
    len[1] = dsql_track(rows[1], 202, 2, 31, 12345, 301, "\xc3\x89t\xc3\xa9 \xe6\x9d\xb1\xe4\xba\xac", "/Contents/\xc3\x89t\xc3\xa9 \xe6\x9d\xb1\xe4\xba\xac.flac");
    len[2] = dsql_track(rows[2], 303, 1, 30, 9000, 99, "Beta", "/Contents/beta.wav");
    len[3] = dsql_track(rows[3], 404, 2, 0, 12800, 180, "Stra\xc3\x9f" "e", "/Contents/Deep/Cuts/strasse.mp3");
    TABLE(0, 4);
    for (int i = 0; i < 2; i++) { memset(rows[i], 0, 10); p16(rows[i], 0, 0x60); p32(rows[i], 4, i + 1); rows[i][9] = 10;
        len[i] = 10 + dsql_str(rows[i] + 10, i ? "Second Artist" : "Night Artist"); }
    TABLE(2, 2);
    for (int i = 0; i < 2; i++) { memset(rows[i], 0, 8); p32(rows[i], 0, 30 + i); p32(rows[i], 4, 30 + i); len[i] = 8 + dsql_str(rows[i] + 8, i ? "11B" : "8A"); }
    TABLE(5, 2);
    { /* artwork (13): one FULL page of 106 rows, written the way rekordbox does: the last,
         partial row-index group only 4 + 2 x 10 bytes, so the last row ends right at it. */
      static uint8_t art[106][600]; static int alen[106];
      for (int i = 0; i < 106; i++) { char pth[40]; snprintf(pth, sizeof pth, "/PIONEER/Artwork/00001/a%03d.jpg", i + 1);
          memset(art[i], 0, 40); p32(art[i], 0, i + 1); alen[i] = 4 + dsql_str(art[i] + 4, pth); alen[i] = (alen[i] + 3) & ~3; }
      int f_ = pdb_pages; dsql_page(f_, 13, NULL, NULL, 0, f_ + 1, 1); dsql_page(f_ + 1, 13, art, alen, 106, 0, 0);
      p32(pdb_img, 28 + nt * 16, 13); p32(pdb_img, 32 + nt * 16, 0); p32(pdb_img, 36 + nt * 16, f_); p32(pdb_img, 40 + nt * 16, f_ + 1);
      t[nt].kind = 13; t[nt].n = 106; nt++; pdb_pages += 2; }
    { static const struct { uint32_t id, parent, order, folder; const char *name; } P[5] = {
        { 1000, 0, 1, 1, "Sets" }, { 1001, 1000, 2, 1, "Summer" }, { 2000, 1000, 3, 0, "Opening" }, { 2001, 1001, 1, 0, "Late" }, { 2002, 0, 4, 0, "Empty" } };
      for (int i = 0; i < 5; i++) { uint8_t *r = rows[i]; memset(r, 0, 20); p32(r, 0, P[i].parent); p32(r, 8, P[i].order); p32(r, 12, P[i].id); p32(r, 16, P[i].folder);
        len[i] = 20 + dsql_str(r + 20, P[i].name); } }
    TABLE(7, 5);
    { static const uint32_t E[3][3] = { { 1, 101, 2000 }, { 2, 202, 2000 }, { 1, 303, 2001 } };
      for (int i = 0; i < 3; i++) { p32(rows[i], 0, E[i][0]); p32(rows[i], 4, E[i][1]); p32(rows[i], 8, E[i][2]); len[i] = 12; } }
    TABLE(8, 3);
    memset(rows[0], 0, 4); p32(rows[0], 0, 3000); len[0] = 4 + dsql_str(rows[0] + 4, "HISTORY 001");
    TABLE(11, 1);
    p32(rows[0], 0, 202); p32(rows[0], 4, 3000); p32(rows[0], 8, 1); len[0] = 12;
    TABLE(12, 1);
    p32(pdb_img, 4, PG); p32(pdb_img, 8, nt); p32(pdb_img, 12, pdb_pages);
    FILE *o = fopen(file, "wb"); fwrite(pdb_img, 1, (size_t)pdb_pages * PG, o); fclose(o);
}
