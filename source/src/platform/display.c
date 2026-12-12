/* display.c -- XDJ-RR Mods platform: fb1 owner.
 *
 * Copyright (C) 2026 Johan Li and contributors.
 * License: GPL-3.0-or-later (see LICENSE).
 *
 * Moved unchanged from src/mods/menu/menu.c in d19 (d05-d18c behaviour). The
 * log lines keep their MENU_FB1 names so logs stay comparable across builds.
 * Closing blanks fb1, moves it back to 0,0 and restores its old mode (moving
 * it first fixes d05's 240x300 read-back: the driver clipped the old 240x320
 * mode at y = 180).
 */
#include "../core/rrm.h"
#include "display.h"
#include <linux/fb.h>
#include <asm-generic/ioctl.h>
/* plain ioctl from the device's glibc 2.13 (the host headers would redirect
 * to __ioctl_time64, which the RR doesn't have) */
extern int dev_ioctl(int fd, unsigned long req, ...) __asm__("ioctl");
#define ioctl dev_ioctl

struct mxcfb_pos { uint16_t x, y; };
struct mxcfb_gbl_alpha { int enable; int alpha; };
#define MXCFB_SET_GBL_ALPHA   _IOW('F', 0x21, struct mxcfb_gbl_alpha)
#define MXCFB_SET_OVERLAY_POS _IOWR('F', 0x24, struct mxcfb_pos)

static int g_fd = -1;
static struct fb_var_screeninfo g_orig;
static uint16_t *g_fb;
static size_t g_fblen;
static unsigned g_stride;
static char g_dump[128];                     /* bench: draw into this file instead */
static char g_fbdev[128] = "/dev/fb1";       /* bench: menu_fb = fake device */
static rrp_view g_v;                         /* the view shown (or being shown) */
static volatile int g_shown;                 /* fb1 shows g_v (read by the Screenshot overlay) */

void rrp_fb1_set_device(const char *dev) { snprintf(g_fbdev, sizeof g_fbdev, "%s", dev); }

void rrp_fb1_present(void)
{
    const rrp_view *v = &g_v;
    if (v->render) v->render();
    size_t bytes = (size_t)v->w * v->h * 2;
    if (g_dump[0]) {
        char tmp[140]; snprintf(tmp, sizeof tmp, "%s.tmp", g_dump);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { ssize_t wr = write(fd, v->px, bytes); close(fd); if (wr == (ssize_t)bytes) rename(tmp, g_dump); }
        return;
    }
    if (!g_fb) return;
    for (int j = 0; j < v->h; j++) memcpy(g_fb + j * g_stride, v->px + j * v->w, (size_t)v->w * 2);
}

int rrp_fb1_show(const rrp_view *v)
{
    int W = v->w, H = v->h, X = v->x, Y = v->y;
    g_v = *v;
    g_dump[0] = 0;
    if (rrm_cfg("menu_dump", g_dump, sizeof g_dump) && g_dump[0] == '/') { if (!v->quiet) rrm_log("MENU_SHOWN bench: drawing %dx%d to %s", W, H, g_dump); g_shown = 1; return 0; }
    g_dump[0] = 0;
    int fd = open(g_fbdev, O_RDWR);
    if (fd < 0) { rrm_log("MENU_FB1 open failed errno=%d -- menu not shown", errno); return -1; }
    struct fb_var_screeninfo var; struct fb_fix_screeninfo fix;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) || ioctl(fd, FBIOGET_FSCREENINFO, &fix)) {
        rrm_log("MENU_FB1 get info failed -- menu not shown"); close(fd); return -1;
    }
    if (!v->quiet) rrm_log("MENU_FB1 before: id='%.16s' smem=%u line=%u var %ux%u virt %ux%u bpp=%u",
            fix.id, fix.smem_len, fix.line_length, var.xres, var.yres, var.xres_virtual, var.yres_virtual, var.bits_per_pixel);
    unsigned smem0 = fix.smem_len;
    g_orig = var;
    struct fb_var_screeninfo n = var;
    n.xres = n.xres_virtual = W; n.yres = n.yres_virtual = H; n.xoffset = n.yoffset = 0;
    n.bits_per_pixel = 16; n.activate = FB_ACTIVATE_NOW;
    int rp = ioctl(fd, FBIOPUT_VSCREENINFO, &n);
    if (rp) { rrm_log("MENU_FB1 set %dx%d rc=%d errno=%d -- menu not shown", W, H, rp, errno); ioctl(fd, FBIOPUT_VSCREENINFO, &g_orig); close(fd); return -1; }
    memset(&fix, 0, sizeof fix);
    int rf = ioctl(fd, FBIOGET_FSCREENINFO, &fix);
    if (fix.smem_len != smem0 && !v->quiet) rrm_log("MENU_FB1 set %dx%d: driver grew smem %u -> %u", W, H, smem0, fix.smem_len);
    if (rf || fix.line_length < (unsigned)W * 2 || fix.smem_len < fix.line_length * (unsigned)H) {
        rrm_log("MENU_FB1 too little memory after set %dx%d: smem=%u line=%u need %u -- not shown", W, H, fix.smem_len, fix.line_length, fix.line_length * (unsigned)H);
        ioctl(fd, FBIOPUT_VSCREENINFO, &g_orig); close(fd); return -1;
    }
    struct mxcfb_pos pos = { X, Y };
    int rpos = ioctl(fd, MXCFB_SET_OVERLAY_POS, &pos);
    struct mxcfb_gbl_alpha ga = { 1, v->alpha };
    int ra = ioctl(fd, MXCFB_SET_GBL_ALPHA, &ga);
    int ea = ra ? errno : 0;
    g_fblen = fix.smem_len;
    void *m = mmap(NULL, g_fblen, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) {
        rrm_log("MENU_FB1 mmap failed -- menu not shown");
        ioctl(fd, FBIOPUT_VSCREENINFO, &g_orig); close(fd); return -1;
    }
    g_fd = fd; g_fb = m; g_stride = fix.line_length / 2;
    rrp_fb1_present();
    int ru = ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
    if (!v->quiet || rpos || ra || ru) rrm_log("MENU_FB1 shown %dx%d at %d,%d: pos rc=%d, alpha %d rc=%d errno=%d, line=%u, unblank rc=%d",
            W, H, X, Y, rpos, v->alpha, ra, ea, fix.line_length, ru);
    g_shown = 1;
    return 0;
}

/* d18c: Screenshot composites fb1 over fb0 (the shot reads fb0 only). Called from
 * the browse worker; the picture may be mid-redraw, which is fine for a shot. */
int rrp_fb1_overlay(uint16_t *img, char *what, size_t n)
{
    if (!g_shown) return 0;
    int w = g_v.w, h = g_v.h, x = g_v.x, y = g_v.y; const uint16_t *px = g_v.px;
    int a = g_v.alpha;
    for (int j = 0; j < h && y + j < 480; j++)
        for (int i = 0; i < w && x + i < 800; i++) {
            uint16_t f = px[j * w + i], *b = &img[(y + j) * 800 + x + i];
            if (a >= 255) { *b = f; continue; }
            int r = (((f >> 11) & 31) * a + ((*b >> 11) & 31) * (255 - a)) / 255;
            int g = (((f >> 5) & 63) * a + ((*b >> 5) & 63) * (255 - a)) / 255;
            int bl = ((f & 31) * a + (*b & 31) * (255 - a)) / 255;
            *b = (uint16_t)(r << 11 | g << 5 | bl);
        }
    snprintf(what, n, "%s %dx%d at %d,%d alpha %d", g_v.name, w, h, x, y, a);
    return 1;
}

void rrp_fb1_hide(void)
{
    g_shown = 0;
    if (g_dump[0]) { g_dump[0] = 0; return; }
    if (g_fd < 0) return;
    int rb = ioctl(g_fd, FBIOBLANK, FB_BLANK_POWERDOWN);
    if (g_fb) munmap(g_fb, g_fblen);
    g_fb = NULL;
    struct mxcfb_pos pos = { 0, 0 };
    int rpos = ioctl(g_fd, MXCFB_SET_OVERLAY_POS, &pos);   /* first, so the old size fits again */
    int rv = ioctl(g_fd, FBIOPUT_VSCREENINFO, &g_orig);
    struct fb_var_screeninfo back; memset(&back, 0, sizeof back);
    ioctl(g_fd, FBIOGET_VSCREENINFO, &back);
    close(g_fd); g_fd = -1;
    if (!g_v.quiet || rb || rpos || rv) rrm_log("MENU_FB1 hidden: blank rc=%d, pos 0,0 rc=%d, old mode rc=%d, now %ux%u virt %ux%u (was %ux%u virt %ux%u)",
            rb, rpos, rv, back.xres, back.yres, back.xres_virtual, back.yres_virtual,
            g_orig.xres, g_orig.yres, g_orig.xres_virtual, g_orig.yres_virtual);
}

/* d16: how big can the fb1 plane get? Run only right after the menu closed
 * (plane blanked and back in its old mode). Tries 800x308 and 800x480 with
 * the plane hidden, logs what the driver gives, restores the old mode. */
void rrp_fb1_probe(void)
{
    char v[8];
    if (rrm_cfg("menu_dump", v, sizeof v)) { rrm_log("MENU_FB1_PROBE bench: skipped"); return; }
    int fd = open(g_fbdev, O_RDWR);
    if (fd < 0) { rrm_log("MENU_FB1_PROBE open failed errno=%d", errno); return; }
    struct fb_var_screeninfo orig, back; struct fb_fix_screeninfo fix;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &orig) || ioctl(fd, FBIOGET_FSCREENINFO, &fix)) { close(fd); rrm_log("MENU_FB1_PROBE get info failed"); return; }
    rrm_log("MENU_FB1_PROBE start: smem=%u var %ux%u virt %ux%u", fix.smem_len, orig.xres, orig.yres, orig.xres_virtual, orig.yres_virtual);
    static const int H[2] = { 308, 480 };
    for (int i = 0; i < 2; i++) {
        struct fb_var_screeninfo n = orig;
        n.xres = n.xres_virtual = 800; n.yres = n.yres_virtual = H[i]; n.xoffset = n.yoffset = 0;
        n.bits_per_pixel = 16; n.activate = FB_ACTIVATE_NOW;
        int rs = ioctl(fd, FBIOPUT_VSCREENINFO, &n), es = rs ? errno : 0;
        struct fb_fix_screeninfo f2; memset(&f2, 0, sizeof f2);
        ioctl(fd, FBIOGET_FSCREENINFO, &f2);
        ioctl(fd, FBIOBLANK, FB_BLANK_POWERDOWN);
        int rr = ioctl(fd, FBIOPUT_VSCREENINFO, &orig);
        memset(&back, 0, sizeof back); ioctl(fd, FBIOGET_VSCREENINFO, &back);
        rrm_log("MENU_FB1_PROBE 800x%d: set rc=%d errno=%d -> smem=%u line=%u (need %u); restore rc=%d now %ux%u",
                H[i], rs, es, f2.smem_len, f2.line_length, 800u * H[i] * 2, rr, back.xres, back.yres);
    }
    ioctl(fd, FBIOBLANK, FB_BLANK_POWERDOWN);
    close(fd);
}
