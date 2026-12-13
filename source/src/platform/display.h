/* display.h -- XDJ-RR Mods platform: fb1, the only screen plane we draw on.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * fb1 is "DISP3 FG", the i.MX foreground plane rbp leaves unused (d05). One
 * client view at a time: a w x h RGB565 picture at x,y with a global alpha.
 *
 * Memory rule (d18b): fb1 boots with smem 460,800 bytes; the driver
 * grows smem when a bigger mode is set. So show() sets the mode first and only
 * then checks line_length x h against smem. Never pre-check the boot smem.
 *
 * Settings (bench only): menu_fb = <device> (fake fb1, default /dev/fb1);
 * menu_dump = <file> (draw into a file instead of fb1).
 */
#ifndef RRP_DISPLAY_H
#define RRP_DISPLAY_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int w, h, x, y;                      /* picture size and position on the 800 x 480 screen */
    int alpha;                           /* plane global alpha 0..255 (255 = opaque) */
    const uint16_t *px;                  /* w * h RGB565, owned by the client */
    void (*render)(void);                /* fills px; called before every copy */
    const char *name;                    /* for logs and Screenshot ("menu", "browser") */
    int quiet;                           /* d28: no MENU_FB1 lines on success (short, frequent views) */
} rrp_view;

void rrp_fb1_set_device(const char *dev);    /* bench: menu_fb */
/* Show the view: mode set, memory check, position, alpha, map, first frame,
 * unblank. 0 = shown (or drawn to the bench file), -1 = not shown (plane left as it was). */
int  rrp_fb1_show(const rrp_view *v);
/* render + copy the shown view (call on change only) */
void rrp_fb1_present(void);
/* blank, unmap, back to 0,0 and the old mode */
void rrp_fb1_hide(void);
/* d16 probe: how big can fb1 get (800x308, 800x480)? Only while hidden. */
void rrp_fb1_probe(void);
/* Screenshot: paint what fb1 shows now over an 800 x 480 picture of fb0.
 * 1 = painted (what = description), 0 = nothing shown. Any thread. */
int  rrp_fb1_overlay(uint16_t *img, char *what, size_t n);

#endif
