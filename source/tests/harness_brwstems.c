/* harness_brwstems.c -- XDJ-RR Mods bench: the stems mark in the MODS browser (d30 step 10 (d):
 * a teal four-bar glyph after the title). Included by harness.c before main().
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 */
#ifndef MCHECK
#define MCHECK(cond, what) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) fails++; } while (0)
#endif

/* every stick folder of mode `browse` gets CDJMODS/index.json listing track 303 (Beta) and 999 (not
 * in the export) */
static void brw_stems_index(const char *media)
{
    static const char *const dirs[] = { "usb2/sdb1", "usb1/sda", "usb1/mfi" };
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        char d[300], f[340];
        snprintf(d, sizeof d, "mkdir -p %s/%s/CDJMODS", media, dirs[i]); system(d);
        snprintf(f, sizeof f, "%s/%s/CDJMODS/index.json", media, dirs[i]);
        FILE *o = fopen(f, "w");
        if (o) { fputs("{\"schema\": \"overcue-index/1\", \"tracks\": {\"303\": {\"bundle\": \"aaaaaaaaaaaaaaaa\", \"x\": [1, {\"y\": 2}]}, \"999\": {}}}\n", o); fclose(o); }
    }
}

/* the TRACK list is on screen (rows: Alpha Night, Beta, ...): teal pixels only in Beta's row,
 * right of its title, left of the ARTIST column (x 368) */
static void brw_stems_checks(void)
{
    static uint16_t px[800 * 310];
    FILE *f = fopen("/dev/shm/rrmods/menu.raw", "rb");
    size_t got = f ? fread(px, 2, 800 * 310, f) : 0;
    if (f) fclose(f);
    const uint16_t teal = (uint16_t)(((63 >> 3) << 11) | ((208 >> 2) << 5) | (176 >> 3));
    int row[4] = { 0, 0, 0, 0 }, minx = 800, maxx = 0;
    for (int r = 0; r < 4 && got == 800 * 310; r++)
        for (int y = 54 + r * 32; y < 54 + r * 32 + 31; y++)
            for (int x = 0; x < 800; x++) if (px[y * 800 + x] == teal) { row[r]++; if (r == 1) { if (x < minx) minx = x; if (x > maxx) maxx = x; } }
    printf("  stems glyph pixels per row: %d %d %d %d (row 2 x %d..%d)\n", row[0], row[1], row[2], row[3], minx, maxx);
    MCHECK(system("grep -q 'BROWSE_STEMS .*/usb2/sdb1: 1 tracks have a stems bank listed' /dev/shm/rrmods/rrmods.log") == 0,
           "BS1 step 10 (d): stems = on (a setting change, no new library read): the libraries read CDJMODS/index.json; 1 track listed (999 is not in the export)");
    MCHECK(got == 800 * 310 && row[0] == 0 && row[1] > 0 && row[2] == 0 && row[3] == 0 && minx > 32 + 4 * 12 && maxx < 368,
           "BS2 step 10 (d): the teal four-bar glyph is drawn after Beta's title only, clear of the ARTIST column");
}

/* the stock browser (d30 step 10 (d)): a list on screen (uiBrowse +0 = 2, USB1),
 * the cursor on row 2 of list 0; the line holds the row's title (UTF-16) and the track flag.
 * Beta (303) has a bank: the badge shows (104 x 28 on the plane); Alpha Night has none: it goes */
static void brw_line(unsigned row, const char *title, int track)
{
    uint8_t *ln = (uint8_t *)(uintptr_t)(0x1e2f86c + (row + 1) * 0x224);
    memset(ln, 0, 0x224);
    if (track) ln[3] = 0x08;
    unsigned n = (unsigned)strlen(title);
    *(uint16_t *)(ln + 32) = (uint16_t)n;
    for (unsigned i = 0; i < n; i++) ((uint16_t *)(ln + 34))[i] = (uint8_t)title[i];
}
static void brw_stock_badge_checks(void)
{
    struct stat st;
    W32(0x1e2f67c + 16) = 0; W32(0x1e2f67c + 0x68) = 1;            /* list 0, cursor row 1 (the 2nd row) */
    brw_line(1, "Beta", 1);
    W32(0x1e2f67c + 4) = 3; W32(0x1e2f67c) = 2; usleep(500000);      /* USB1 list on screen */
    MCHECK(system("grep -q 'STEMS_BADGE on: the stock browser' /dev/shm/rrmods/rrmods.log") == 0 &&
           stat("/dev/shm/rrmods/menu.raw", &st) == 0 && st.st_size == 104 * 28 * 2,
           "BS3 step 10 (d): stock browser, cursor on Beta (stems bank listed): the STEMS badge (104 x 28) is on the plane");
    brw_line(1, "Beta", 0); usleep(400000);
    MCHECK(system("grep -q 'STEMS_BADGE shown [0-9]* ms (cursor left the track' /dev/shm/rrmods/rrmods.log") == 0,
           "BS4 step 10 (d): the same title on a row that is not a track (a folder or category): the badge goes");
    brw_line(1, "Alpha Night", 1); usleep(400000);
    MCHECK(system("test $(grep -c 'STEMS_BADGE on:' /dev/shm/rrmods/rrmods.log) -eq 1") == 0,
           "BS5 step 10 (d): cursor on a track without a bank: no badge");
    brw_line(1, "Beta", 1); usleep(400000);
    W32(0x1e2f67c) = 1; usleep(400000);                               /* back to the play screen */
    MCHECK(system("test $(grep -c 'STEMS_BADGE on:' /dev/shm/rrmods/rrmods.log) -eq 2") == 0 &&
           system("test $(grep -c 'STEMS_BADGE shown' /dev/shm/rrmods/rrmods.log) -eq 2") == 0,
           "BS6 step 10 (d): back on Beta the badge returns; leaving the browser (play screen) hides it");
}
